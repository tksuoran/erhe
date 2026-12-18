#pragma once

#include "erhe_net/ring_buffer.hpp"
#include "erhe_net/net_os.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::net {

using Receive_handler = std::function<void(const uint8_t* data, std::size_t length)>;

class Poll_events;
class Poll_sockets;

class Socket
{
public:
    enum class State : int {
        CLOSED            = 0,
        SERVER_LISTENING  = 1,
        CLIENT_CONNECTING = 2,
        CONNECTED         = 3,
        CLOSING           = 4  // disconnect() was called, queued data is still being sent
    };

    Socket();
    Socket(const SOCKET& socket, const sockaddr_in& address_in);
    ~Socket() noexcept;
    Socket(const Socket&) = delete;
    void operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept;
    auto operator=(Socket&& other) noexcept -> Socket&;

    [[nodiscard]] auto get_state           () const -> State                 { return m_state; }
    void set_receive_handler (Receive_handler receive_handler) { m_receive_handler = receive_handler; }
    [[nodiscard]] auto get_socket          () const -> SOCKET                { return m_socket; }
    [[nodiscard]] auto get_sockaddr_in     () const -> const sockaddr_in&    { return m_address_in; }
    [[nodiscard]] auto get_address_string  () const -> const std::string&    { return m_address; }
    [[nodiscard]] auto get_send_buffer_size() const -> size_t                { return m_send_buffer ? m_send_buffer->size() : 0; }

    // Queues a message; false when not connected, the message does not fit, or the connection is lost
    auto send                (const char* data, int length) -> bool;
    auto send_pending        () -> bool;
    auto recv                () -> bool;

    // Closes once the queued data is sent, which takes further polls; a second call closes at once
    void disconnect          ();

    // Closes at once and drops queued data
    void close               ();
    auto has_pending_writes  () -> bool         { return m_send_buffer ? !m_send_buffer->empty() : false; }

    // Adds one entry, or none when the socket is closed
    void pre_poll             (Poll_sockets& poll_sockets);
    auto post_poll_send_recv  (const Poll_events& events) -> bool;
    auto post_poll_connect    (const Poll_events& events) -> bool;
    auto post_poll_listen     (const Poll_events& events) -> std::optional<Socket>;

    auto connect(const char* address, int port) -> bool; // for client
    auto bind   (const char* address, int port) -> bool; // for server

private:
    auto connect              () -> bool;
    void set_state            (State state);
    void on_state_changed     (State old_state, State new_state);
    auto process_received     () -> bool;
    auto discard_received     () -> bool;

    SOCKET                       m_socket    {INVALID_SOCKET};
    sockaddr_in                  m_address_in{};
    addrinfo*                    m_addr_info {nullptr};
    std::string                  m_address;
    State                        m_state     {State::CLOSED};
    std::unique_ptr<Ring_buffer> m_send_buffer;
    std::unique_ptr<Ring_buffer> m_receive_buffer;
    Receive_handler              m_receive_handler;
};

[[nodiscard]] auto c_str(const Socket::State state) -> const char*;

} // namespace erhe::net
