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
    };

    auto listen(const char* const address, const int port) -> bool
    {
        for (Connection& connection : m_connections) {
            connection.socket.close(Disconnect_reason::local_request);
        }
        return m_listen_socket.bind(address, port);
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
        report_and_remove_closed();

        // After disconnect() the remaining clients are sending their queued messages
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
            m_connections[i].socket.post_poll_send_recv(m_poll_sockets.get_events(first_connection + i));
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

    Receive_handler      m_receive_handler;
    Connected_handler    m_connected_handler;
    Disconnected_handler m_disconnected_handler;

private:
    void accept(const Poll_events& events)
    {
        std::optional<Socket> socket = m_listen_socket.post_poll_listen(events);
        if (!socket.has_value()) {
            return;
        }
        const Connection_id id{++m_last_id};
        socket.value().set_receive_handler(
            [this, id](const std::span<const std::byte> message) {
                if (m_receive_handler) {
                    m_receive_handler(id, message);
                }
            }
        );
        const std::string address = socket.value().get_address_string();
        m_connections.push_back(Connection{.id = id, .socket = std::move(socket.value())});
        if (m_connected_handler) {
            m_connected_handler(id, address);
        }
    }

    void report_and_remove_closed()
    {
        for (Connection& connection : m_connections) {
            const std::optional<Disconnect_reason> reason = connection.socket.take_disconnect_reason();
            if (reason.has_value() && m_disconnected_handler) {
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

    Socket                  m_listen_socket;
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
    return m_impl->listen(address, port);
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
