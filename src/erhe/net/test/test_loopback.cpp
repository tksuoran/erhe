#include "erhe_net/client.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/server.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#if !defined(ERHE_OS_WINDOWS)
#   include <sys/resource.h>
#   include <sys/select.h>
#endif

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

// A peer that does not follow the packet protocol
class Raw_peer
{
public:
    explicit Raw_peer(const int port)
        : m_socket{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)}
    {
        sockaddr_in address{};
        address.sin_family      = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port        = htons(static_cast<uint16_t>(port));
        EXPECT_EQ(::connect(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    }
    ~Raw_peer() { closesocket(m_socket); }

    void send(const void* data, const std::size_t size)
    {
        EXPECT_EQ(::send(m_socket, static_cast<const char*>(data), static_cast<int>(size), ERHE_NET_SEND_FLAGS), static_cast<Socket_io_result>(size));
    }

private:
    SOCKET m_socket;
};

class Loopback : public testing::Test
{
protected:
    void SetUp() override
    {
        m_server.set_receive_handler(
            [this](Connection_id, std::span<const std::byte> message) {
                m_server_received.emplace_back(to_string_view(message));
            }
        );
        m_client.set_receive_handler(
            [this](std::span<const std::byte> message) {
                m_client_received.emplace_back(to_string_view(message));
            }
        );
        m_port = find_free_port();
        ASSERT_TRUE(m_server.listen(c_address, m_port));
        ASSERT_TRUE(m_client.connect(c_address, m_port));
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
                return (m_client.get_state() == Connection_state::connected) && (m_server.get_client_count() == 1);
            }
        );
    }

    int                      m_port{0};
    Server                   m_server;
    Client                   m_client;
    std::vector<std::string> m_server_received;
    std::vector<std::string> m_client_received;
};

}

TEST_F(Loopback, messages_go_both_ways)
{
    ASSERT_TRUE(wait_connected());
    ASSERT_EQ(m_client.send("to server"), Send_result::queued);
    ASSERT_GT(m_server.broadcast("to client"), 0u);
    ASSERT_TRUE(poll_until([this]() { return !m_server_received.empty() && !m_client_received.empty(); }));
    EXPECT_EQ(m_server_received.front(), "to server");
    EXPECT_EQ(m_client_received.front(), "to client");
}

TEST_F(Loopback, connecting_to_a_closed_port_closes_the_client)
{
    Client client;
    ASSERT_TRUE(client.connect(c_address, find_free_port()));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (client.get_state() != Connection_state::closed) {
        ASSERT_NE(client.get_state(), Connection_state::connected);
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        client.poll(1);
    }
}

TEST_F(Loopback, server_serves_several_clients_and_drops_the_one_that_leaves)
{
    ASSERT_TRUE(wait_connected());
    std::vector<Client>      clients(3);
    std::vector<std::size_t> received(3, 0);
    for (std::size_t i = 0; i < clients.size(); ++i) {
        clients[i].set_receive_handler([&received, i](std::span<const std::byte>) { ++received[i]; });
        ASSERT_TRUE(clients[i].connect(c_address, m_port));
    }
    const auto poll_all_until = [&](const std::function<bool()>& condition) {
        return poll_until(
            [&]() {
                for (Client& client : clients) {
                    client.poll(0);
                }
                return condition();
            }
        );
    };
    ASSERT_TRUE(poll_all_until([&]() { return m_server.get_client_count() == 4; }));

    clients[1].disconnect();
    ASSERT_TRUE(poll_all_until([&]() { return m_server.get_client_count() == 3; }));
    ASSERT_GT(m_server.broadcast("hello"), 0u);
    ASSERT_TRUE(poll_all_until([&]() { return (received[0] == 1) && (received[2] == 1) && (m_client_received.size() == 1); }));
    EXPECT_EQ(received[1], 0u);

    ASSERT_EQ(clients[2].send("from the last"), Send_result::queued);
    ASSERT_TRUE(poll_all_until([&]() { return !m_server_received.empty(); }));
    EXPECT_EQ(m_server_received.front(), "from the last");
}

#if !defined(ERHE_OS_WINDOWS)
TEST(Loopback_descriptors, descriptors_above_the_select_limit_work)
{
    rlimit limit{};
    ASSERT_EQ(getrlimit(RLIMIT_NOFILE, &limit), 0);
    const rlimit  original = limit;
    const rlim_t  needed   = FD_SETSIZE + 64;
    if ((limit.rlim_max != RLIM_INFINITY) && (limit.rlim_max < needed)) {
        GTEST_SKIP() << "the hard descriptor limit is too low";
    }
    if ((limit.rlim_cur != RLIM_INFINITY) && (limit.rlim_cur < needed)) {
        limit.rlim_cur = needed;
        ASSERT_EQ(setrlimit(RLIMIT_NOFILE, &limit), 0);
    }

    std::vector<int> fillers;
    while (fillers.empty() || (fillers.back() < FD_SETSIZE)) {
        const int filler = dup(STDOUT_FILENO);
        ASSERT_GE(filler, 0);
        fillers.push_back(filler);
    }

    {
        Server      server;
        Client      client;
        std::string received;
        server.set_receive_handler(
            [&received](Connection_id, std::span<const std::byte> message) {
                received = to_string_view(message);
            }
        );
        const int port = find_free_port();
        ASSERT_TRUE(server.listen(c_address, port));
        ASSERT_TRUE(client.connect(c_address, port));
        bool       sent     = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
        while (received.empty()) {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            client.poll(1);
            server.poll(1);
            if (!sent && (client.get_state() == Connection_state::connected)) {
                sent = (client.send("high descriptor") == Send_result::queued);
            }
        }
        EXPECT_EQ(received, "high descriptor");
    }

    for (const int filler : fillers) {
        close(filler);
    }
    setrlimit(RLIMIT_NOFILE, &original);
}
#endif

TEST_F(Loopback, bad_input_closes_only_the_connection_it_came_from)
{
    ASSERT_TRUE(wait_connected());
    const std::string               text = "GET / HTTP/1.1\r\n\r\n";
    const std::array<uint32_t, 2>   oversized{0x45726865u, 0xffffffffu};
    Raw_peer                        web_browser{m_port};
    Raw_peer                        liar       {m_port};
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 3; }));
    web_browser.send(text.data(), text.size());
    liar       .send(oversized.data(), sizeof(oversized));
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 1; }));
    ASSERT_EQ(m_client.send("still here"), Send_result::queued);
    ASSERT_TRUE(poll_until([this]() { return !m_server_received.empty(); }));
    EXPECT_EQ(m_server_received, std::vector<std::string>{"still here"});
}

TEST_F(Loopback, empty_and_largest_messages_arrive)
{
    ASSERT_TRUE(wait_connected());
    const std::string largest = make_message(0, (4 * 1024 * 1024) - 8);
    ASSERT_EQ(m_client.send(""), Send_result::queued);
    ASSERT_EQ(m_client.send(largest + "x"), Send_result::too_large);
    ASSERT_EQ(m_client.send(largest), Send_result::queued);
    ASSERT_TRUE (poll_until([this]() { return m_server_received.size() == 2; }));
    ASSERT_EQ(m_client.send("after"), Send_result::queued);
    ASSERT_TRUE (poll_until([this]() { return m_server_received.size() == 3; }));
    EXPECT_EQ  (m_server_received[0], "");
    EXPECT_TRUE(m_server_received[1] == largest);
    EXPECT_EQ  (m_server_received[2], "after");
}

TEST_F(Loopback, handlers_may_disconnect)
{
    ASSERT_TRUE(wait_connected());
    std::string seen_after_disconnect;
    m_client.set_receive_handler(
        [&](std::span<const std::byte> message) {
            m_client.disconnect();
            seen_after_disconnect = to_string_view(message);
        }
    );
    ASSERT_GT(m_server.broadcast("one"), 0u);
    ASSERT_GT(m_server.broadcast("two"), 0u);
    ASSERT_TRUE(poll_until([this]() { return m_client.get_state() == Connection_state::closed; }));
    EXPECT_EQ(seen_after_disconnect, "one");
}

TEST_F(Loopback, server_handler_may_disconnect_the_server)
{
    m_server.set_receive_handler([this](Connection_id, std::span<const std::byte>) { m_server.disconnect(); });
    ASSERT_TRUE(wait_connected());
    Client other;
    ASSERT_TRUE(other.connect(c_address, m_port));
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return m_server.get_client_count() == 2; }));
    ASSERT_EQ(m_client.send("stop"), Send_result::queued);
    ASSERT_TRUE(poll_until([this]() { return m_server.get_state() == Connection_state::closed; }));
    EXPECT_EQ(m_server.get_client_count(), 0u);
}

TEST_F(Loopback, sending_without_a_connection_fails)
{
    Client client;
    EXPECT_EQ(client.send("nobody"), Send_result::not_connected);
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();
    EXPECT_EQ(m_client.send("too late"), Send_result::not_connected);
}

TEST_F(Loopback, disconnect_sends_what_is_queued)
{
    ASSERT_TRUE(wait_connected());
    const std::string message = make_message(0, 1'000'000);
    std::size_t       sent    = 0;
    while (m_client.send(message) == Send_result::queued) {
        ++sent;
    }
    m_client.disconnect();
    EXPECT_EQ(m_client.get_state(), Connection_state::closing);
    ASSERT_TRUE(poll_until([&]() { return (m_server_received.size() == sent) && (m_client.get_state() == Connection_state::closed); }));

    // The same from the server, which stops listening meanwhile
    ASSERT_TRUE(m_client.connect(c_address, m_port));
    ASSERT_TRUE(wait_connected());
    sent = 0;
    while (m_server.broadcast(message) == 1) {
        ++sent;
    }
    m_server.disconnect();
    EXPECT_EQ(m_server.get_state(), Connection_state::closing);
    ASSERT_TRUE(poll_until([&]() { return (m_client_received.size() == sent) && (m_server.get_state() == Connection_state::closed); }));
}

TEST_F(Loopback, a_second_disconnect_closes_at_once)
{
    ASSERT_TRUE(wait_connected());
    while (m_client.send(make_message(0, 1'000'000)) == Send_result::queued) {}
    m_client.disconnect();
    ASSERT_EQ(m_client.get_state(), Connection_state::closing);
    m_client.disconnect();
    EXPECT_EQ(m_client.get_state(), Connection_state::closed);
}

// A free descriptor number is the lowest one, so it tells whether any was leaked
TEST_F(Loopback, failed_listen_and_move_assignment_release_their_sockets)
{
    const SOCKET before = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    closesocket(before);
    {
        Server second;
        for (int i = 0; i < 10; ++i) {
            EXPECT_FALSE(second.listen(c_address, m_port));
        }
        ASSERT_TRUE(second.listen(c_address, find_free_port()));
        Server third;
        ASSERT_TRUE(third.listen(c_address, find_free_port()));
        second = std::move(third);
    }
    const SOCKET after = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    closesocket(after);
#if !defined(ERHE_OS_WINDOWS)
    EXPECT_EQ(before, after);
#endif
}

TEST_F(Loopback, server_answers_the_client_that_asked)
{
    m_server.set_receive_handler(
        [this](Connection_id client, std::span<const std::byte> message) {
            EXPECT_EQ(m_server.send(client, "re: " + std::string{to_string_view(message)}), Send_result::queued);
        }
    );
    Client      other;
    std::string other_received;
    other.set_receive_handler([&](std::span<const std::byte> message) { other_received = to_string_view(message); });
    ASSERT_TRUE(wait_connected());
    ASSERT_TRUE(other.connect(c_address, m_port));
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return other.get_state() == Connection_state::connected; }));
    ASSERT_EQ(other.send("question"), Send_result::queued);
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return !other_received.empty(); }));
    EXPECT_EQ(other_received, "re: question");
    EXPECT_TRUE(m_client_received.empty());
    EXPECT_EQ(m_server.send(Connection_id::none, "x"), Send_result::not_connected);
}

TEST_F(Loopback, server_reports_each_client_once_with_the_reason)
{
    std::vector<Connection_id>                                 connected;
    std::vector<std::pair<Connection_id, Disconnect_reason>>   disconnected;
    m_server.set_connected_handler(
        [&](Connection_id client, const std::string& address) {
            EXPECT_EQ(address, c_address);
            connected.push_back(client);
        }
    );
    m_server.set_disconnected_handler(
        [&](Connection_id client, Disconnect_reason reason) { disconnected.emplace_back(client, reason); }
    );
    ASSERT_TRUE(wait_connected());
    const std::string text = "not a packet";
    Raw_peer          stranger{m_port};
    ASSERT_TRUE(poll_until([&]() { return connected.size() == 2; }));
    stranger.send(text.data(), text.size());
    ASSERT_TRUE(poll_until([&]() { return disconnected.size() == 1; }));
    m_client.disconnect();
    ASSERT_TRUE(poll_until([&]() { return disconnected.size() == 2; }));
    ASSERT_TRUE(m_client.connect(c_address, m_port));
    ASSERT_TRUE(poll_until([&]() { return connected.size() == 3; }));
    m_server.disconnect(connected[2]);
    ASSERT_TRUE(poll_until([&]() { return disconnected.size() == 3; }));

    EXPECT_NE(connected[0], connected[2]);
    EXPECT_EQ(disconnected[0], std::make_pair(connected[1], Disconnect_reason::protocol_error));
    EXPECT_EQ(disconnected[1], std::make_pair(connected[0], Disconnect_reason::peer_closed));
    EXPECT_EQ(disconnected[2], std::make_pair(connected[2], Disconnect_reason::local_request));
}

TEST_F(Loopback, disconnected_handlers_may_close_other_clients)
{
    std::vector<Connection_id> connected;
    std::size_t                disconnected_count = 0;
    m_server.set_connected_handler([&](Connection_id client, const std::string&) { connected.push_back(client); });
    m_server.set_disconnected_handler(
        [&](Connection_id, Disconnect_reason) {
            ++disconnected_count;
            for (const Connection_id client : connected) {
                m_server.disconnect(client);
            }
        }
    );
    ASSERT_TRUE(wait_connected());
    Raw_peer second{m_port};
    Raw_peer third {m_port};
    ASSERT_TRUE(poll_until([&]() { return connected.size() == 3; }));
    m_server.disconnect(connected[1]);
    ASSERT_TRUE(poll_until([&]() { return disconnected_count == 3; }));
    EXPECT_EQ(m_server.get_client_count(), 0u);
    EXPECT_EQ(m_server.get_state(), Connection_state::listening);
}

TEST_F(Loopback, client_reports_its_connections)
{
    std::vector<std::string> events;
    m_client.set_connected_handler   ([&]() { events.emplace_back("connected"); });
    m_client.set_disconnected_handler(
        [&](Disconnect_reason reason) {
            events.emplace_back(c_str(reason));
            if (reason == Disconnect_reason::peer_closed) {
                EXPECT_TRUE(m_client.connect(c_address, m_port)); // reconnect from the handler
            }
        }
    );
    ASSERT_TRUE(wait_connected());
    m_server.disconnect();
    ASSERT_TRUE(poll_until([&]() { return m_server.get_state() == Connection_state::closed; }));
    ASSERT_TRUE(m_server.listen(c_address, m_port));
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();
    ASSERT_TRUE(poll_until([&]() { return events.size() == 4; }));
    m_server.disconnect();
    ASSERT_TRUE(m_client.connect(c_address, m_port));
    ASSERT_TRUE(poll_until([&]() { return events.size() == 5; }));
    EXPECT_EQ(events, (std::vector<std::string>{"connected", "peer closed", "connected", "local request", "connect failed"}));
}

// Both directions: the client socket is a connected one, the server's is an accepted one
TEST_F(Loopback, sending_to_a_stalled_reader_returns_and_loses_nothing)
{
    ASSERT_TRUE(wait_connected());

    constexpr std::size_t message_size = 300'007;
    constexpr std::size_t max_messages = 200; // more than all the buffers on the way hold

    std::size_t client_sent = 0;
    while ((client_sent < max_messages) && (m_client.send(make_message(client_sent, message_size)) == Send_result::queued)) {
        ++client_sent;
    }
    ASSERT_LT(client_sent, max_messages);
    ASSERT_EQ(m_client.get_state(), Connection_state::connected);

    std::size_t server_sent = 0;
    while ((server_sent < max_messages) && (m_server.broadcast(make_message(server_sent, message_size)) == 1)) {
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
    while (m_server.broadcast("anyone there") == 1) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
    }

    // The closed client is still listed until the next poll()
    EXPECT_EQ(m_server.broadcast("nobody left"), 0u);
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 0; }));
}
