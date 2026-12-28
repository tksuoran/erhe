#include "erhe_net/datagram_socket.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>

using namespace erhe::net;

namespace {

[[nodiscard]] auto wait_for_datagram(Datagram_socket& socket, Datagram& out_datagram) -> bool
{
    const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + std::chrono::minutes{5};
    while (std::chrono::steady_clock::now() < end) {
        if (socket.receive(out_datagram)) {
            return true;
        }
        std::this_thread::yield();
    }
    return false;
}

}

TEST(Datagram_socket, a_request_and_its_answer)
{
    constexpr int port = 47321;
    Datagram_socket host;
    Datagram_socket client;
    ASSERT_TRUE(host  .open("127.0.0.1", port));
    ASSERT_TRUE(client.open("127.0.0.1", 0));
    Datagram request;
    EXPECT_FALSE(host.receive(request));
    ASSERT_TRUE(client.send("127.0.0.1", port, "who is there"));
    ASSERT_TRUE(wait_for_datagram(host, request));
    EXPECT_EQ(request.data, "who is there");
    EXPECT_EQ(request.address, "127.0.0.1");
    ASSERT_TRUE(host.send(request.address, request.port, "a host"));
    Datagram answer;
    ASSERT_TRUE(wait_for_datagram(client, answer));
    EXPECT_EQ(answer.data, "a host");
    EXPECT_EQ(answer.port, port);
}

TEST(Datagram_socket, what_is_not_possible)
{
    Datagram_socket socket;
    Datagram        datagram;
    EXPECT_FALSE(socket.is_open());
    EXPECT_FALSE(socket.send("127.0.0.1", 47322, "x"));
    EXPECT_FALSE(socket.receive(datagram));
    EXPECT_FALSE(socket.open("not an address", 0));
    ASSERT_TRUE (socket.open("127.0.0.1", 47322));
    EXPECT_FALSE(socket.send("127.0.0.1", 47322, std::string(Datagram_socket::max_size + 1, 'x')));
    Datagram_socket second;
    EXPECT_FALSE(second.open("127.0.0.1", 47322));
    socket.close();
    EXPECT_TRUE(second.open("127.0.0.1", 47322));
}
