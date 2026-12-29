#include "listen_address.hpp"

#include "host_session.hpp"

#include <gtest/gtest.h>

namespace power_deluxe::test {

TEST(Listen_address, is_all_interfaces_unless_the_variable_names_one)
{
    EXPECT_EQ(make_listen_address(nullptr), Host_settings{}.address);
    EXPECT_EQ(make_listen_address(nullptr), "0.0.0.0");
    EXPECT_EQ(make_listen_address("127.0.0.1"), "127.0.0.1");
    EXPECT_EQ(make_listen_address("0.0.0.0"), "0.0.0.0");
    EXPECT_EQ(make_listen_address("no address"), "no address"); // the listen fails, it is not replaced
    EXPECT_EQ(make_listen_address(""), "");

    EXPECT_TRUE (is_all_interfaces(make_listen_address(nullptr)));
    EXPECT_FALSE(is_all_interfaces("127.0.0.1"));
    EXPECT_FALSE(is_all_interfaces(""));
}

TEST(Listen_address, a_client_of_the_own_process_connects_to_where_the_lobby_listens)
{
    EXPECT_EQ(get_own_host_address("0.0.0.0"),   "127.0.0.1");
    EXPECT_EQ(get_own_host_address("127.0.0.1"), "127.0.0.1");
    EXPECT_EQ(get_own_host_address("192.0.2.7"), "192.0.2.7");
}

} // namespace power_deluxe::test
