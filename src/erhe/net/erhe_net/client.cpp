#include "erhe_net/client.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/poll_sockets.hpp"
#include "erhe_net/socket.hpp"

#include <optional>
#include <vector>

namespace erhe::net {

class Client::Impl
{
public:
    auto connect(const char* const address, const int port, const std::shared_ptr<Tls_context>& tls_context) -> bool
    {
        // Keep the end of the previous connection for its disconnected event
        m_socket.close(Disconnect_reason::local_request);
        collect_disconnect();
        m_is_connected_reported = false;
        return m_socket.connect(address, port, tls_context);
    }

    auto poll(const int timeout_ms) -> bool
    {
        m_socket.check_timeout();
        report_events();
        if (m_socket.get_state() == Connection_state::closed) {
            return true; // NOP
        }

        m_poll_sockets.clear();
        m_socket.pre_poll(m_poll_sockets);
        const int poll_res = m_poll_sockets.poll(timeout_ms);
        if (poll_res == SOCKET_ERROR) {
            log_client->trace("client poll() returned error {}", get_net_last_error_message());
            return false;
        }
        if (poll_res == 0) {
            return true; // NOP
        }

        const Poll_events events = m_poll_sockets.get_events(0);
        if (m_socket.get_state() == Connection_state::connecting) {
            m_socket.post_poll_connect(events);
            report_events(); // connected comes before the first message
            m_socket.recv();
        } else {
            m_socket.post_poll_send_recv(events);
        }
        report_events();
        return true;
    }

    Socket               m_socket;
    Connected_handler    m_connected_handler;
    Disconnected_handler m_disconnected_handler;

private:
    void collect_disconnect()
    {
        const std::optional<Disconnect_reason> reason = m_socket.take_disconnect_reason();
        if (reason.has_value()) {
            m_unreported_disconnects.push_back(reason.value());
        }
    }

    void report_events()
    {
        collect_disconnect();
        while (!m_unreported_disconnects.empty()) {
            const Disconnect_reason reason = m_unreported_disconnects.front();
            m_unreported_disconnects.erase(m_unreported_disconnects.begin());
            if (m_disconnected_handler) {
                m_disconnected_handler(reason); // may call connect()
            }
        }
        if ((m_socket.get_state() == Connection_state::connected) && !m_is_connected_reported) {
            m_is_connected_reported = true;
            if (m_connected_handler) {
                m_connected_handler();
            }
        }
    }

    Poll_sockets                   m_poll_sockets;
    std::vector<Disconnect_reason> m_unreported_disconnects;
    bool                           m_is_connected_reported{false};
};

Client::Client()
    : m_impl{std::make_unique<Impl>()}
{
}

Client::~Client() noexcept = default;

Client::Client(Client&& other) noexcept = default;

auto Client::operator=(Client&& other) noexcept -> Client& = default;

void Client::set_receive_handler(Receive_handler handler)
{
    m_impl->m_socket.set_receive_handler(std::move(handler));
}

void Client::set_connected_handler(Connected_handler handler)
{
    m_impl->m_connected_handler = std::move(handler);
}

void Client::set_disconnected_handler(Disconnected_handler handler)
{
    m_impl->m_disconnected_handler = std::move(handler);
}

auto Client::connect(const char* address, const int port) -> bool
{
    return m_impl->connect(address, port, {});
}

auto Client::connect(const char* address, const int port, const Tls_client_config& tls) -> bool
{
    const std::shared_ptr<Tls_context> tls_context = Tls_context::make_client(tls, (address != nullptr) ? address : "");
    return tls_context && m_impl->connect(address, port, tls_context);
}

auto Client::connect(const char* address, const int port, const Shared_key& key) -> bool
{
    const std::shared_ptr<Tls_context> tls_context = Tls_context::make_client(key);
    return tls_context && m_impl->connect(address, port, tls_context);
}

void Client::set_connect_timeout(const int timeout_ms)
{
    m_impl->m_socket.set_connect_timeout(timeout_ms);
}

void Client::set_clock(const erhe::time::Clock& clock)
{
    m_impl->m_socket.set_clock(clock);
}

void Client::disconnect()
{
    m_impl->m_socket.disconnect();
}

auto Client::send(const std::span<const std::byte> message) -> Send_result
{
    return m_impl->m_socket.send(message);
}

auto Client::send(const std::string_view message) -> Send_result
{
    return send(to_bytes(message));
}

auto Client::poll(const int timeout_ms) -> bool
{
    return m_impl->poll(timeout_ms);
}

auto Client::get_state() const -> Connection_state
{
    return m_impl->m_socket.get_state();
}

} // namespace erhe::net
