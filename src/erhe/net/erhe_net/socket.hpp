#pragma once

#include "erhe_net/connection.hpp"
#include "erhe_net/ring_buffer.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/tls_connection.hpp"
#include "erhe_time/clock.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace erhe::net {

using Socket_receive_handler = std::function<void(std::span<const std::byte> message)>;

class Poll_events;
class Poll_sockets;

class Socket
{
public:
    Socket();

    // For a client that a server accepted; with a tls_context the handshake follows, in the connecting state
    Socket(SOCKET socket, const std::string& address, const std::shared_ptr<Tls_context>& tls_context, int connect_timeout_ms, const erhe::time::Clock& clock);
    ~Socket() noexcept;
    Socket(const Socket&) = delete;
    void operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept;
    auto operator=(Socket&& other) noexcept -> Socket&;

    [[nodiscard]] auto get_state           () const -> Connection_state      { return m_state; }
    void set_receive_handler (Socket_receive_handler receive_handler) { m_receive_handler = std::move(receive_handler); }
    [[nodiscard]] auto get_address_string  () const -> const std::string&    { return m_address; }

    auto send                (std::span<const std::byte> message) -> Send_result;
    auto send_pending        () -> bool;
    auto recv                () -> bool;

    // For each address of the server, for the TLS handshake, and from disconnect() until the peer has closed
    void set_connect_timeout (int timeout_ms)  { m_connect_timeout_ms = timeout_ms; }
    void set_clock           (const erhe::time::Clock& clock) { m_clock = &clock; }
    void check_timeout       ();

    // Closes once the queued data is sent and the peer has closed, or at the timeout, which takes further polls; a second call closes at once
    void disconnect          ();

    // Closes at once and drops queued data
    void close               (Disconnect_reason reason);

    [[nodiscard]] auto has_disconnect_reason () const -> bool { return m_disconnect_reason.has_value(); }
    [[nodiscard]] auto take_disconnect_reason() -> std::optional<Disconnect_reason>;
    [[nodiscard]] auto has_pending_writes    () const -> bool;

    // Adds one entry, or none when the socket is closed
    void pre_poll             (Poll_sockets& poll_sockets);
    auto post_poll_send_recv  (const Poll_events& events) -> bool;
    auto post_poll_connect    (const Poll_events& events) -> bool;
    auto post_poll_listen     (const Poll_events& events) -> std::optional<Socket>;

    // A null tls_context means an unencrypted connection
    auto connect(const char* address, int port, const std::shared_ptr<Tls_context>& tls_context) -> bool; // for client
    auto bind   (const char* address, int port, const std::shared_ptr<Tls_context>& tls_context) -> bool; // for server

private:
    auto connect_next_address () -> bool;
    auto start_session        () -> bool;
    auto continue_handshake   () -> bool;
    auto post_poll_handshake  (const Poll_events& events) -> bool;
    void restart_timeout      ();
    void close_descriptor     ();
    void queue_tls_output     ();
    auto read_decrypted       () -> bool;
    void set_state            (Connection_state state);
    void on_state_changed     (Connection_state old_state, Connection_state new_state);
    auto process_received     () -> bool;
    auto discard_received     () -> bool;
    void finish_sending       ();

    SOCKET                       m_socket    {INVALID_SOCKET};
    addrinfo*                    m_addr_info {nullptr};
    addrinfo*                    m_next_address{nullptr}; // in m_addr_info, to try when the current one fails
    std::string                  m_address;
    Connection_state             m_state     {Connection_state::closed};
    std::unique_ptr<Ring_buffer> m_send_buffer;
    std::unique_ptr<Ring_buffer> m_receive_buffer;
    Socket_receive_handler       m_receive_handler;
    std::shared_ptr<Tls_context>    m_tls_context;
    std::unique_ptr<Tls_connection> m_tls;
    bool                            m_is_handshaking    {false};
    bool                            m_is_sending_over   {false}; // in the closing state: the peer has been told
    int                             m_connect_timeout_ms{10'000};
    const erhe::time::Clock*        m_clock{&erhe::time::get_steady_clock()};
    std::chrono::steady_clock::time_point m_deadline;

    // Set when a connection or a connection attempt ends
    std::optional<Disconnect_reason> m_disconnect_reason;
};

} // namespace erhe::net
