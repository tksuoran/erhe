#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace erhe::net {

// Call once before any connection; starts Winsock on Windows
auto initialize_net() -> bool;

enum class Connection_state : unsigned int {
    closed     = 0,
    listening  = 1,
    connecting = 2,
    connected  = 3,
    closing    = 4 // disconnect() was called: queued messages are being sent, or the peer has not closed yet
};

// Identifies a client of a Server; a Server never uses a value twice
enum class Connection_id : uint64_t {
    none = 0
};

enum class Send_result : unsigned int {
    queued          = 0,
    queue_full      = 1, // the peer reads too slowly, try again after a poll()
    too_large       = 2,
    not_connected   = 3,
    connection_lost = 4
};

enum class Disconnect_reason : unsigned int {
    local_request   = 0,
    peer_closed     = 1,
    connect_failed  = 2,
    connection_lost = 3,
    protocol_error  = 4  // the peer sent something that is not a valid packet
};

[[nodiscard]] auto c_str(Connection_state  state ) -> const char*;
[[nodiscard]] auto c_str(Send_result       result) -> const char*;
[[nodiscard]] auto c_str(Disconnect_reason reason) -> const char*;

[[nodiscard]] inline auto to_bytes(const std::string_view text) -> std::span<const std::byte>
{
    return std::as_bytes(std::span{text.data(), text.size()});
}

[[nodiscard]] inline auto to_string_view(const std::span<const std::byte> bytes) -> std::string_view
{
    return std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

} // namespace erhe::net
