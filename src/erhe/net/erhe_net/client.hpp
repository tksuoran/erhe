#pragma once

#include "erhe_net/connection.hpp"
#include "erhe_net/shared_key.hpp"
#include "erhe_net/tls.hpp"

#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace erhe::time { class Clock; }

namespace erhe::net {

// Handlers run inside poll() only (doc/erhe/net.md "Connection rules").
// A moved-from Client may only be destroyed or assigned to.
class Client
{
public:
    using Receive_handler      = std::function<void(std::span<const std::byte> message)>;
    using Connected_handler    = std::function<void()>;
    using Disconnected_handler = std::function<void(Disconnect_reason reason)>;

    Client();
    ~Client() noexcept;
    Client(const Client&) = delete;
    auto operator=(const Client&) -> Client& = delete;
    Client(Client&& other) noexcept;
    auto operator=(Client&& other) noexcept -> Client&;

    void set_receive_handler     (Receive_handler      handler);
    void set_connected_handler   (Connected_handler    handler);
    void set_disconnected_handler(Disconnected_handler handler);

    // For each address of the server, again for the TLS handshake, and for closing after disconnect(); 10 seconds by default
    void set_connect_timeout(int timeout_ms);

    // The clock of that timeout, for a test; before connect(). The steady clock by default.
    void set_clock(const erhe::time::Clock& clock);

    // Starts connecting, and closes the current connection; false when it could not start
    auto connect   (const char* address, int port) -> bool;

    // Encrypted; connects only to a server whose certificate the configuration trusts
    auto connect   (const char* address, int port, const Tls_client_config& tls) -> bool;

    // Encrypted; connects only to a server that has the same key
    auto connect   (const char* address, int port, const Shared_key& key) -> bool;
    void disconnect();
    auto send      (std::span<const std::byte> message) -> Send_result;
    auto send      (std::string_view message) -> Send_result;
    auto poll      (int timeout_ms) -> bool;

    [[nodiscard]] auto get_state() const -> Connection_state;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace erhe::net
