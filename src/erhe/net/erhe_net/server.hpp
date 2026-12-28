#pragma once

#include "erhe_net/connection.hpp"
#include "erhe_net/shared_key.hpp"
#include "erhe_net/tls.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace erhe::time { class Clock; }

namespace erhe::net {

// How many connections a server holds (doc/erhe/net.md "Limits of a server"). An address is that of a computer or of the router it is behind.
class Connection_limits
{
public:
    std::size_t handshakes             {32};  // encrypted connections that have not shown the key yet; one more drops the oldest of them
    std::size_t handshakes_per_address {16};  // the same for the connections from one address
    std::size_t connections            {128}; // all others; one more is closed at once
    std::size_t connections_per_address{64};
};

// Handlers run inside poll() only (doc/erhe/net.md "Connection rules").
// A moved-from Server may only be destroyed or assigned to.
class Server
{
public:
    using Receive_handler      = std::function<void(Connection_id client, std::span<const std::byte> message)>;
    using Connected_handler    = std::function<void(Connection_id client, const std::string& address)>;
    using Disconnected_handler = std::function<void(Connection_id client, Disconnect_reason reason)>;

    Server();
    ~Server() noexcept;
    Server(const Server&) = delete;
    auto operator=(const Server&) -> Server& = delete;
    Server(Server&& other) noexcept;
    auto operator=(Server&& other) noexcept -> Server&;

    void set_receive_handler     (Receive_handler      handler);
    void set_connected_handler   (Connected_handler    handler);
    void set_disconnected_handler(Disconnected_handler handler);

    // For the TLS handshake of a client and for closing after disconnect(); 10 seconds by default, set it before listen()
    void set_connect_timeout(int timeout_ms);

    // The clock of that timeout, for a test; before listen(). The steady clock by default.
    void set_clock(const erhe::time::Clock& clock);

    // For the connections that come after this
    void set_connection_limits(const Connection_limits& limits);

    // "::" takes IPv6 and IPv4 clients, "0.0.0.0" IPv4 clients only
    auto listen    (const char* address, int port) -> bool;

    // Encrypted; a client must trust the certificate
    auto listen    (const char* address, int port, const Tls_certificate& certificate) -> bool;

    // Encrypted; a client must have the same key
    auto listen    (const char* address, int port, const Shared_key& key) -> bool;

    auto send      (Connection_id client, std::span<const std::byte> message) -> Send_result;
    auto send      (Connection_id client, std::string_view message) -> Send_result;

    // Returns the number of clients the message was queued for
    auto broadcast (std::span<const std::byte> message) -> std::size_t;
    auto broadcast (std::string_view message) -> std::size_t;

    // Stops listening and disconnects every client
    void disconnect();
    void disconnect(Connection_id client);
    auto poll      (int timeout_ms) -> bool;

    // closing: no longer listening, some clients still have queued messages to send
    [[nodiscard]] auto get_state       () const -> Connection_state;
    [[nodiscard]] auto get_client_count() const -> std::size_t;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace erhe::net
