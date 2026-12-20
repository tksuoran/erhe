#pragma once

#include <string>
#include <vector>

namespace erhe::net {

enum class Address_family : unsigned int {
    ipv4 = 0,
    ipv6 = 1
};

class Local_address
{
public:
    Address_family family{Address_family::ipv4};
    std::string    address; // numeric, as Client::connect() takes it

    auto operator==(const Local_address& other) const -> bool = default;
};

// Addresses other computers can connect to, IPv4 first and then in the order of the system.
// Asks the system at each call; empty without a network.
[[nodiscard]] auto get_local_addresses() -> std::vector<Local_address>;

enum class Ipv4_scope : unsigned int {
    not_ipv4 = 0, // also a name
    local,        // private, shared by a provider, loopback, link-local, multicast or reserved
    internet
};

// Where a numeric IPv4 address leads; asks nobody
[[nodiscard]] auto get_ipv4_scope(const std::string& address) -> Ipv4_scope;

} // namespace erhe::net
