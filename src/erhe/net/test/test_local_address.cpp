#include "erhe_net/local_address.hpp"
#include "erhe_net/net_os.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

using namespace erhe::net;

namespace {

[[nodiscard]] auto get_reachable(const char* const text) -> std::optional<Local_address>
{
    sockaddr_in ipv4{};
    ipv4.sin_family = AF_INET;
    if (inet_pton(AF_INET, text, &ipv4.sin_addr) == 1) {
        return get_reachable_address(reinterpret_cast<const sockaddr&>(ipv4));
    }
    sockaddr_in6 ipv6{};
    ipv6.sin6_family = AF_INET6;
    EXPECT_EQ(inet_pton(AF_INET6, text, &ipv6.sin6_addr), 1) << text;
    return get_reachable_address(reinterpret_cast<const sockaddr&>(ipv6));
}

}

TEST(Local_address, others_can_reach_it)
{
    for (const char* const text : {"192.168.1.20", "10.0.0.1", "169.253.0.1", "128.0.0.1"}) {
        EXPECT_EQ(get_reachable(text), (Local_address{.family = Address_family::ipv4, .address = text})) << text;
    }
    for (const char* const text : {"2001:db8::1", "fd00::2"}) {
        EXPECT_EQ(get_reachable(text), (Local_address{.family = Address_family::ipv6, .address = text})) << text;
    }
}

TEST(Local_address, loopback_and_link_local_are_left_out)
{
    for (const char* const text : {"0.0.0.0", "127.0.0.1", "127.1.2.3", "169.254.10.20", "::", "::1", "fe80::1", "febf::1"}) {
        EXPECT_FALSE(get_reachable(text).has_value()) << text;
    }
    sockaddr other{};
    other.sa_family = AF_UNSPEC;
    EXPECT_FALSE(get_reachable_address(other).has_value());
}

TEST(Local_address, the_system_lists_the_loopback_interface)
{
    bool has_loopback = false;
    for_each_interface_address(
        [&has_loopback](const sockaddr& address, const int prefix_length) -> void {
            const bool is_ipv4 = address.sa_family == AF_INET;
            has_loopback = has_loopback || (is_ipv4 && (prefix_length == 8) && (reinterpret_cast<const sockaddr_in&>(address).sin_addr.s_addr == htonl(INADDR_LOOPBACK)));
        }
    );
    EXPECT_TRUE(has_loopback);
}

TEST(Local_address, the_network_state_tells_what_is_wrong_on_this_side)
{
    const std::vector<Ipv4_network> wifi  {{.address = 0xc0a80114u, .prefix_length = 24}}; // 192.168.1.20
    const std::vector<Ipv4_network> mobile{{.address = 0x0a2a0007u, .prefix_length = 30}}; // 10.42.0.7
    const std::vector<Ipv4_network> none;
    EXPECT_EQ(get_network_state("192.168.1.197", wifi,   false), Network_state::possible);
    EXPECT_EQ(get_network_state("192.168.2.197", wifi,   false), Network_state::other_network);
    EXPECT_EQ(get_network_state("192.168.1.197", mobile, true),  Network_state::other_network);
    EXPECT_EQ(get_network_state("192.168.1.197", none,   true),  Network_state::other_network);
    EXPECT_EQ(get_network_state("192.168.1.197", none,   false), Network_state::no_network);
    for (const char* const elsewhere : {"8.8.8.8", "2001:db8::1", "host.example"}) {
        EXPECT_EQ(get_network_state(elsewhere, mobile, false), Network_state::possible)   << elsewhere;
        EXPECT_EQ(get_network_state(elsewhere, none,   false), Network_state::no_network) << elsewhere;
    }
    for (const char* const own : {"127.0.0.1", "127.1.2.3", "::1", "localhost"}) {
        EXPECT_EQ(get_network_state(own, none, false), Network_state::possible) << own;
    }
}

TEST(Local_address, an_own_address_is_in_an_own_network)
{
    for (const Local_address& address : get_local_addresses()) {
        EXPECT_EQ(get_network_state(address.address), Network_state::possible) << address.address;
    }
}

// Says nothing about how many there are: the machine can be without a network
TEST(Local_address, the_list_has_each_once_and_ipv4_first)
{
    const std::vector<Local_address> addresses = get_local_addresses();
    EXPECT_TRUE(
        std::is_sorted(
            addresses.begin(),
            addresses.end(),
            [](const Local_address& lhs, const Local_address& rhs) -> bool { return lhs.family < rhs.family; }
        )
    );
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        EXPECT_TRUE(get_reachable(addresses[i].address.c_str()) == addresses[i]);
        EXPECT_EQ(std::count(addresses.begin(), addresses.end(), addresses[i]), 1);
    }
}
