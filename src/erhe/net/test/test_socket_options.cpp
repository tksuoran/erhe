#include "erhe_net/net_os.hpp"

#include <gtest/gtest.h>

#if !defined(ERHE_OS_WINDOWS)

#include <sys/time.h>

using namespace erhe::net;

namespace {

class Socket_options : public testing::Test
{
protected:
    void SetUp   () override { m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); ASSERT_GE(m_socket, 0); }
    void TearDown() override { closesocket(m_socket); }

    [[nodiscard]] auto get_timeout_ms(const int option_name) const -> long
    {
        timeval   timeout{};
        socklen_t length = sizeof(timeout);
        EXPECT_EQ(getsockopt(m_socket, SOL_SOCKET, option_name, &timeout, &length), 0);
        return (static_cast<long>(timeout.tv_sec) * 1000) + (static_cast<long>(timeout.tv_usec) / 1000);
    }

    [[nodiscard]] auto is_non_blocking() const -> bool
    {
        return (fcntl(m_socket, F_GETFL, 0) & O_NONBLOCK) != 0;
    }

    SOCKET m_socket{INVALID_SOCKET};
};

}

TEST_F(Socket_options, non_blocking_follows_the_value)
{
    ASSERT_TRUE(set_socket_option(m_socket, Socket_option::NonBlocking, 1));
    EXPECT_TRUE(is_non_blocking());
    ASSERT_TRUE(set_socket_option(m_socket, Socket_option::NonBlocking, 0));
    EXPECT_FALSE(is_non_blocking());
}

// Linux rounds a timeout up to its timer tick; whole tenths of a second are exact
TEST_F(Socket_options, timeouts_are_milliseconds)
{
    ASSERT_TRUE(set_socket_option(m_socket, Socket_option::ReceiveTimeout, 1500));
    ASSERT_TRUE(set_socket_option(m_socket, Socket_option::SendTimeout,    2500));
    EXPECT_EQ(get_timeout_ms(SO_RCVTIMEO), 1500);
    EXPECT_EQ(get_timeout_ms(SO_SNDTIMEO), 2500);
}

TEST_F(Socket_options, prepare_socket_makes_it_non_blocking)
{
    ASSERT_TRUE(prepare_socket(m_socket));
    EXPECT_TRUE(is_non_blocking());
}

TEST(Socket_range, prepare_socket_refuses_what_select_cannot_hold)
{
    EXPECT_FALSE(prepare_socket(INVALID_SOCKET));
    EXPECT_FALSE(prepare_socket(FD_SETSIZE));
    EXPECT_TRUE (is_socket_good(FD_SETSIZE)); // valid, so close() releases it
}

#endif
