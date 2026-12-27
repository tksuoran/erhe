#include "erhe_net/local_address.hpp"
#include "erhe_net/net_os.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace erhe::net {

namespace {

[[nodiscard]] auto is_reachable(const in_addr& address) -> bool
{
    const uint32_t value         = ntohl(address.s_addr);
    const bool     is_any        = value == INADDR_ANY;
    const bool     is_loopback   = (value >> 24u) == 127u;
    const bool     is_link_local = (value >> 16u) == 0xa9feu; // 169.254.0.0/16
    return !is_any && !is_loopback && !is_link_local;
}

[[nodiscard]] auto is_reachable(const in6_addr& address) -> bool
{
    return !IN6_IS_ADDR_UNSPECIFIED(&address) && !IN6_IS_ADDR_LOOPBACK(&address) && !IN6_IS_ADDR_LINKLOCAL(&address);
}

}

auto get_reachable_address(const sockaddr& address) -> std::optional<Local_address>
{
    std::array<char, INET6_ADDRSTRLEN> text{};
    if (address.sa_family == AF_INET) {
        const in_addr& ipv4 = reinterpret_cast<const sockaddr_in&>(address).sin_addr;
        if (is_reachable(ipv4) && (inet_ntop(AF_INET, &ipv4, text.data(), static_cast<socklen_t>(text.size())) != nullptr)) {
            return Local_address{.family = Address_family::ipv4, .address = text.data()};
        }
    }
    if (address.sa_family == AF_INET6) {
        const in6_addr& ipv6 = reinterpret_cast<const sockaddr_in6&>(address).sin6_addr;
        if (is_reachable(ipv6) && (inet_ntop(AF_INET6, &ipv6, text.data(), static_cast<socklen_t>(text.size())) != nullptr)) {
            return Local_address{.family = Address_family::ipv6, .address = text.data()};
        }
    }
    return std::nullopt;
}

auto is_public_address(const in_addr& address) -> bool
{
    class Range
    {
    public:
        uint32_t first;
        uint32_t prefix_length;
    };
    constexpr std::array<Range, 9> c_other_ranges{{
        {0x00000000u,  8}, // 0.0.0.0, no address
        {0x0a000000u,  8}, // 10.0.0.0, private
        {0x64400000u, 10}, // 100.64.0.0, shared by the customers of a provider
        {0x7f000000u,  8}, // 127.0.0.0, loopback
        {0xa9fe0000u, 16}, // 169.254.0.0, link-local
        {0xac100000u, 12}, // 172.16.0.0, private
        {0xc0000000u, 24}, // 192.0.0.0, for the protocols of providers
        {0xc0a80000u, 16}, // 192.168.0.0, private
        {0xe0000000u,  3}  // 224.0.0.0, multicast and reserved
    }};
    const uint32_t value = ntohl(address.s_addr);
    return std::none_of(
        c_other_ranges.begin(),
        c_other_ranges.end(),
        [value](const Range& range) -> bool { return ((value ^ range.first) >> (32u - range.prefix_length)) == 0; }
    );
}

auto get_ipv4_scope(const std::string& address) -> Ipv4_scope
{
    in_addr ipv4{};
    if (inet_pton(AF_INET, address.c_str(), &ipv4) != 1) {
        return Ipv4_scope::not_ipv4;
    }
    return is_public_address(ipv4) ? Ipv4_scope::internet : Ipv4_scope::local;
}

auto get_local_addresses() -> std::vector<Local_address>
{
    std::vector<Local_address> addresses;
    for_each_interface_address(
        [&addresses](const sockaddr& interface_address, int) -> void {
            std::optional<Local_address> address = get_reachable_address(interface_address);
            if (address.has_value() && (std::find(addresses.begin(), addresses.end(), address.value()) == addresses.end())) {
                addresses.push_back(std::move(address.value()));
            }
        }
    );
    std::stable_sort(
        addresses.begin(),
        addresses.end(),
        [](const Local_address& lhs, const Local_address& rhs) -> bool { return lhs.family < rhs.family; }
    );
    return addresses;
}

auto get_network_state(const std::string& host_address, const std::span<const Ipv4_network> networks, const bool has_ipv6) -> Network_state
{
    in_addr    host{};
    const bool is_ipv4 = inet_pton(AF_INET, host_address.c_str(), &host) == 1;
    const uint32_t value = ntohl(host.s_addr);
    if ((is_ipv4 && ((value >> 24u) == 127u)) || (host_address == "::1") || (host_address == "localhost")) {
        return Network_state::possible;
    }
    if (networks.empty() && !has_ipv6) {
        return Network_state::no_network;
    }
    if (!is_ipv4 || is_public_address(host)) {
        return Network_state::possible;
    }
    const bool is_in_network = std::any_of(
        networks.begin(),
        networks.end(),
        [value](const Ipv4_network& network) -> bool {
            return (network.prefix_length > 0) && (((value ^ network.address) >> (32 - network.prefix_length)) == 0);
        }
    );
    return is_in_network ? Network_state::possible : Network_state::other_network;
}

auto get_network_state(const std::string& host_address) -> Network_state
{
    std::vector<Ipv4_network> networks;
    bool                      has_ipv6 = false;
    for_each_interface_address(
        [&networks, &has_ipv6](const sockaddr& address, const int prefix_length) -> void {
            if (!get_reachable_address(address).has_value()) {
                return;
            }
            if (address.sa_family == AF_INET) {
                networks.push_back(Ipv4_network{.address = ntohl(reinterpret_cast<const sockaddr_in&>(address).sin_addr.s_addr), .prefix_length = prefix_length});
            } else {
                has_ipv6 = true;
            }
        }
    );
    return get_network_state(host_address, networks, has_ipv6);
}

} // namespace erhe::net
