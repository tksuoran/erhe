#pragma once

#include "erhe_net/net_os.hpp"
#include "erhe_net/port_mapping.hpp"

#include <cstdint>
#include <span>

namespace erhe::net {

class Request_limit;

// The client side of NAT-PMP (RFC 6886); each call waits for the answer
class Nat_pmp
{
public:
    class Mapping
    {
    public:
        int      external_port{0};
        uint32_t lease_s      {0}; // of the router, can be shorter than asked for
    };

    Nat_pmp(const Request_limit& limit, in_addr router, int router_port);

    // Port_mapping_failure::none: the answer is in the last argument
    [[nodiscard]] auto get_external_address(in_addr& out_address) const -> Port_mapping_failure;

    // The router gives another external port when the preferred one is taken. The same port again renews it.
    [[nodiscard]] auto map  (int port, int preferred_external_port, uint32_t lease_s, Mapping& out_mapping) const -> Port_mapping_failure;
    [[nodiscard]] auto unmap(int port) const -> Port_mapping_failure;

private:
    // Fills in the answer, which has the size that is expected
    [[nodiscard]] auto exchange(std::span<const uint8_t> request, std::span<uint8_t> out_answer) const -> Port_mapping_failure;

    const Request_limit& m_limit;
    in_addr              m_router;
    int                  m_router_port;
};

} // namespace erhe::net
