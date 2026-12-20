#pragma once

#include "erhe_net/net_os.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace erhe::net {

class Request_limit;

enum class Receive_result : unsigned int {
    received = 0,
    timed_out,
    stopped, // by the Request_limit
    failed
};

// A UDP socket that takes datagrams from one IPv4 address only
class Udp_exchange
{
public:
    Udp_exchange(const Request_limit& limit, in_addr router);
    ~Udp_exchange() noexcept;
    Udp_exchange  (const Udp_exchange&) = delete;
    auto operator=(const Udp_exchange&) -> Udp_exchange& = delete;

    [[nodiscard]] auto send   (in_addr address, int port, std::span<const uint8_t> datagram) -> bool;
    [[nodiscard]] auto receive(std::chrono::steady_clock::time_point deadline, std::span<uint8_t> buffer, std::size_t& out_size) -> Receive_result;

private:
    const Request_limit& m_limit;
    in_addr              m_router;
    SOCKET               m_socket;
};

// The IPv4 address that this computer has in the network of the router
[[nodiscard]] auto get_address_towards(in_addr router) -> std::optional<in_addr>;

} // namespace erhe::net
