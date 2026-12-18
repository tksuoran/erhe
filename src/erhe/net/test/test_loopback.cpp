#include "erhe_net/client.hpp"
#include "erhe_net/select_sockets.hpp"
#include "erhe_net/server.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using namespace erhe::net;

namespace {

constexpr const char* c_address = "127.0.0.1";

auto find_free_port() -> int
{
    const SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in  address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    EXPECT_EQ(::bind(probe, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    socklen_t length = sizeof(address);
    EXPECT_EQ(getsockname(probe, reinterpret_cast<sockaddr*>(&address), &length), 0);
    closesocket(probe);
    return ntohs(address.sin_port);
}

auto make_message(const std::size_t index, const std::size_t size) -> std::string
{
    std::string message(size, '\0');
    for (std::size_t i = 0; i < size; ++i) {
        message[i] = static_cast<char>((i * 31 + index * 7 + (i >> 12)) & 0xff);
    }
    return message;
}

class Loopback : public testing::Test
{
protected:
    void SetUp() override
    {
        m_server.set_receive_handler(
            [this](const uint8_t* data, std::size_t length) {
                m_server_received.emplace_back(reinterpret_cast<const char*>(data), length);
            }
        );
        m_client.set_receive_handler(
            [this](const uint8_t* data, std::size_t length) {
                m_client_received.emplace_back(reinterpret_cast<const char*>(data), length);
            }
        );
        const int port = find_free_port();
        ASSERT_TRUE(m_server.listen(c_address, port));
        ASSERT_TRUE(m_client.connect(c_address, port));
    }

    // Polls both ends until the condition holds; false when it does not in 20 seconds
    auto poll_until(const std::function<bool()>& condition) -> bool
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
        while (!condition()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            m_client.poll(1);
            m_server.poll(1);
        }
        return true;
    }

    auto wait_connected() -> bool
    {
        return poll_until(
            [this]() {
                return (m_client.get_state() == Socket::State::CONNECTED) && (m_server.get_client_count() == 1);
            }
        );
    }

    Server                   m_server;
    Client                   m_client;
    std::vector<std::string> m_server_received;
    std::vector<std::string> m_client_received;
};

}

TEST_F(Loopback, messages_go_both_ways)
{
    ASSERT_TRUE(wait_connected());
    ASSERT_TRUE(m_client.send("to server"));
    ASSERT_TRUE(m_server.broadcast("to client"));
    ASSERT_TRUE(poll_until([this]() { return !m_server_received.empty() && !m_client_received.empty(); }));
    EXPECT_EQ(m_server_received.front(), "to server");
    EXPECT_EQ(m_client_received.front(), "to client");
}

// Both directions: the client socket is a connected one, the server's is an accepted one
TEST_F(Loopback, sending_to_a_stalled_reader_returns_and_loses_nothing)
{
    ASSERT_TRUE(wait_connected());

    constexpr std::size_t message_size = 300'007;
    constexpr std::size_t max_messages = 200; // more than all the buffers on the way hold

    std::size_t client_sent = 0;
    while ((client_sent < max_messages) && m_client.send(make_message(client_sent, message_size))) {
        ++client_sent;
    }
    ASSERT_LT(client_sent, max_messages);
    ASSERT_EQ(m_client.get_state(), Socket::State::CONNECTED);

    std::size_t server_sent = 0;
    while ((server_sent < max_messages) && m_server.broadcast(make_message(server_sent, message_size))) {
        ++server_sent;
    }
    ASSERT_LT(server_sent, max_messages);

    ASSERT_TRUE(
        poll_until(
            [&]() {
                return (m_server_received.size() == client_sent) && (m_client_received.size() == server_sent);
            }
        )
    );
    for (std::size_t i = 0; i < client_sent; ++i) {
        ASSERT_TRUE(m_server_received[i] == make_message(i, message_size)) << "client message " << i;
    }
    for (std::size_t i = 0; i < server_sent; ++i) {
        ASSERT_TRUE(m_client_received[i] == make_message(i, message_size)) << "server message " << i;
    }
}

TEST_F(Loopback, sending_to_a_disconnected_peer_fails_without_a_signal)
{
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();

    // The first sends may still succeed, until the reset of the peer arrives
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (m_server.broadcast("anyone there")) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
    }

    // The closed client is still listed until the next poll()
    EXPECT_TRUE(m_server.broadcast("nobody left"));
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 0; }));
}
