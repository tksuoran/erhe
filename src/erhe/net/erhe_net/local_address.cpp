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

auto get_local_addresses() -> std::vector<Local_address>
{
    std::vector<Local_address> addresses;
    for_each_interface_address(
        [&addresses](const sockaddr& interface_address) -> void {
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

} // namespace erhe::net
