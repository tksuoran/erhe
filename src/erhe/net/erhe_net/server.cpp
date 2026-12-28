#include "erhe_net/server.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/poll_sockets.hpp"
#include "erhe_net/socket.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace erhe::net {

class Server::Impl
{
public:
    class Connection
    {
    public:
        Connection_id id{Connection_id::none};
        Socket        socket;
        std::string   address;
        bool          is_reported{false}; // as connected
    };

    auto listen(const char* const address, const int port, const std::shared_ptr<Tls_context>& tls_context) -> bool
    {
        m_listen_socket.close(Disconnect_reason::local_request);
        for (Connection& connection : m_connections) {
            connection.socket.close(Disconnect_reason::local_request);
        }
        return m_listen_socket.bind(address, port, tls_context);
    }

    void disconnect()
    {
        m_listen_socket.close(Disconnect_reason::local_request);
        for (Connection& connection : m_connections) {
            connection.socket.disconnect();
        }
    }

    [[nodiscard]] auto find(const Connection_id id) -> Socket*
    {
        for (Connection& connection : m_connections) {
            if (connection.id == id) {
                return &connection.socket;
            }
        }
        return nullptr;
    }

    auto broadcast(const std::span<const std::byte> message) -> std::size_t
    {
        std::size_t queued_count = 0;
        for (Connection& connection : m_connections) {
            if (connection.socket.send(message) == Send_result::queued) {
                ++queued_count;
            }
        }
        return queued_count;
    }

    // Only poll() adds and removes connections, so handlers may call everything else
    auto poll(const int timeout_ms) -> bool
    {
        for (Connection& connection : m_connections) {
            connection.socket.check_timeout();
        }
        report_and_remove_closed();

        // After disconnect() the remaining clients are in the closing state
        const bool is_listening = (m_listen_socket.get_state() != Connection_state::closed);
        if (!is_listening && m_connections.empty()) {
            return true; // NOP
        }

        // The listen socket is entry 0 when it is open, the connections follow in order
        const std::size_t first_connection = is_listening ? 1 : 0;
        m_poll_sockets.clear();
        m_listen_socket.pre_poll(m_poll_sockets);
        for (Connection& connection : m_connections) {
            connection.socket.pre_poll(m_poll_sockets);
        }

        // A handler closed a connection above: its missing entry would shift the others
        if (m_poll_sockets.size() != first_connection + m_connections.size()) {
            return true;
        }

        const int poll_res = m_poll_sockets.poll(timeout_ms);
        if (poll_res == SOCKET_ERROR) {
            log_server->trace("server poll() returned error {}", get_net_last_error_message());
            return false;
        }
        if (poll_res == 0) {
            return true; // NOP
        }

        for (std::size_t i = 0; i < m_connections.size(); ++i) {
            Connection&       connection = m_connections[i];
            const Poll_events events     = m_poll_sockets.get_events(first_connection + i);
            if (connection.socket.get_state() == Connection_state::connecting) {
                connection.socket.post_poll_connect(events);
                report_connected(connection);
                connection.socket.recv();
            } else {
                connection.socket.post_poll_send_recv(events);
            }
        }
        report_and_remove_closed();

        // A handler may have called disconnect()
        if (is_listening && (m_listen_socket.get_state() != Connection_state::closed)) {
            accept(m_poll_sockets.get_events(0));
        }
        return true;
    }

    [[nodiscard]] auto get_state() const -> Connection_state
    {
        if (m_listen_socket.get_state() != Connection_state::closed) {
            return m_listen_socket.get_state();
        }
        const bool is_closing = std::any_of(
            m_connections.begin(),
            m_connections.end(),
            [](const Connection& connection) {
                return connection.socket.get_state() != Connection_state::closed;
            }
        );
        return is_closing ? Connection_state::closing : Connection_state::closed;
    }

    [[nodiscard]] auto get_client_count() const -> std::size_t
    {
        return static_cast<std::size_t>(
            std::count_if(
                m_connections.begin(),
                m_connections.end(),
                [](const Connection& connection) {
                    return connection.socket.get_state() == Connection_state::connected;
                }
            )
        );
    }

    Socket               m_listen_socket;
    Receive_handler      m_receive_handler;
    Connected_handler    m_connected_handler;
    Disconnected_handler m_disconnected_handler;
    Connection_limits    m_limits;

private:
    void accept(const Poll_events& events)
    {
        std::optional<Socket> socket = m_listen_socket.post_poll_listen(events);
        if (!socket.has_value()) {
            return;
        }
        const std::string address = socket.value().get_address_string();
        if (!has_room(address)) {
            return; // closes the socket
        }
        const Connection_id id{++m_last_id};
        socket.value().set_receive_handler(
            [this, id](const std::span<const std::byte> message) {
                if (m_receive_handler) {
                    m_receive_handler(id, message);
                }
            }
        );
        m_connections.push_back(Connection{.id = id, .socket = std::move(socket.value()), .address = address});
        report_connected(m_connections.back());
        limit_handshakes(address);
    }

    [[nodiscard]] static auto is_handshaking(const Connection& connection) -> bool
    {
        return connection.socket.get_state() == Connection_state::connecting;
    }

    // Those that are closing count too, since they hold their descriptor
    [[nodiscard]] auto has_room(const std::string& address) const -> bool
    {
        std::size_t count         = 0;
        std::size_t address_count = 0;
        for (const Connection& connection : m_connections) {
            if (!is_handshaking(connection) && (connection.socket.get_state() != Connection_state::closed)) {
                ++count;
                address_count += (connection.address == address) ? 1 : 0;
            }
        }
        if ((count < m_limits.connections) && (address_count < m_limits.connections_per_address)) {
            return true;
        }
        log_server->warn("Too many connections, {} of them from {}: one more from there is not taken", address_count, address);
        return false;
    }

    // Who has the key or trusts the certificate is done in a few round trips, so the oldest one is the most likely stranger.
    // An address with too many loses its own, so that it does not take the places of others. The next poll() removes them.
    void limit_handshakes(const std::string& new_address)
    {
        const auto is_from_address = [&new_address](const Connection& connection) -> bool {
            return is_handshaking(connection) && (connection.address == new_address);
        };
        drop_oldest(is_from_address, m_limits.handshakes_per_address);
        drop_oldest(is_handshaking,  m_limits.handshakes);
    }

    template <typename Predicate>
    void drop_oldest(const Predicate& predicate, const std::size_t max_count)
    {
        if (std::count_if(m_connections.begin(), m_connections.end(), predicate) <= static_cast<std::ptrdiff_t>(max_count)) {
            return;
        }
        Connection& oldest = *std::find_if(m_connections.begin(), m_connections.end(), predicate);
        log_server->warn("Too many connections without a finished TLS handshake, dropping the one from {}", oldest.address);
        oldest.socket.close(Disconnect_reason::connect_failed);
    }

    void report_connected(Connection& connection)
    {
        if (!connection.is_reported && (connection.socket.get_state() == Connection_state::connected)) {
            connection.is_reported = true;
            if (m_connected_handler) {
                m_connected_handler(connection.id, connection.address);
            }
        }
    }

    void report_and_remove_closed()
    {
        for (Connection& connection : m_connections) {
            const std::optional<Disconnect_reason> reason = connection.socket.take_disconnect_reason();
            // A client that failed the TLS handshake was never reported
            if (reason.has_value() && connection.is_reported && m_disconnected_handler) {
                m_disconnected_handler(connection.id, reason.value());
            }
        }
        // A connection that a handler closed just now stays until it is reported
        std::erase_if(
            m_connections,
            [](const Connection& connection) {
                return
                    (connection.socket.get_state() == Connection_state::closed) &&
                    !connection.socket.has_disconnect_reason();
            }
        );
    }

    std::vector<Connection> m_connections;
    Poll_sockets            m_poll_sockets;
    uint64_t                m_last_id{0};
};

Server::Server()
    : m_impl{std::make_unique<Impl>()}
{
}

Server::~Server() noexcept = default;

Server::Server(Server&& other) noexcept = default;

auto Server::operator=(Server&& other) noexcept -> Server& = default;

void Server::set_receive_handler(Receive_handler handler)
{
    m_impl->m_receive_handler = std::move(handler);
}

void Server::set_connected_handler(Connected_handler handler)
{
    m_impl->m_connected_handler = std::move(handler);
}

void Server::set_disconnected_handler(Disconnected_handler handler)
{
    m_impl->m_disconnected_handler = std::move(handler);
}

auto Server::listen(const char* address, const int port) -> bool
{
    return m_impl->listen(address, port, {});
}

auto Server::listen(const char* address, const int port, const Tls_certificate& certificate) -> bool
{
    const std::shared_ptr<Tls_context> tls_context = Tls_context::make_server(certificate);
    return tls_context && m_impl->listen(address, port, tls_context);
}

auto Server::listen(const char* address, const int port, const Shared_key& key) -> bool
{
    const std::shared_ptr<Tls_context> tls_context = Tls_context::make_server(key);
    return tls_context && m_impl->listen(address, port, tls_context);
}

void Server::set_connect_timeout(const int timeout_ms)
{
    m_impl->m_listen_socket.set_connect_timeout(timeout_ms);
}

void Server::set_clock(const erhe::time::Clock& clock)
{
    m_impl->m_listen_socket.set_clock(clock);
}

void Server::set_connection_limits(const Connection_limits& limits)
{
    m_impl->m_limits = limits;
}

auto Server::send(const Connection_id client, const std::span<const std::byte> message) -> Send_result
{
    Socket* const socket = m_impl->find(client);
    return (socket != nullptr) ? socket->send(message) : Send_result::not_connected;
}

auto Server::send(const Connection_id client, const std::string_view message) -> Send_result
{
    return send(client, to_bytes(message));
}

auto Server::broadcast(const std::span<const std::byte> message) -> std::size_t
{
    return m_impl->broadcast(message);
}

auto Server::broadcast(const std::string_view message) -> std::size_t
{
    return broadcast(to_bytes(message));
}

void Server::disconnect()
{
    m_impl->disconnect();
}

void Server::disconnect(const Connection_id client)
{
    Socket* const socket = m_impl->find(client);
    if (socket != nullptr) {
        socket->disconnect();
    }
}

auto Server::poll(const int timeout_ms) -> bool
{
    return m_impl->poll(timeout_ms);
}

auto Server::get_state() const -> Connection_state
{
    return m_impl->get_state();
}

auto Server::get_client_count() const -> std::size_t
{
    return m_impl->get_client_count();
}

} // namespace erhe::net
