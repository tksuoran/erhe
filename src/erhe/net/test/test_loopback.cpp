#include "erhe_net/client.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/server.hpp"
#include "erhe_time/manual_clock.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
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

constexpr const char*          c_address = "127.0.0.1";
constexpr std::chrono::minutes c_hang_limit{5};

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

    auto is_closed_by_server() -> bool
    {
        EXPECT_TRUE(prepare_socket(m_socket));
        char byte{0};
        return ::recv(m_socket, &byte, 1, 0) == 0;
    }

    // Takes what has arrived, at most the size of the buffer
    auto receive(const std::span<char> buffer) -> std::size_t
    {
        EXPECT_TRUE(prepare_socket(m_socket));
        const Socket_io_result result = ::recv(m_socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        return (result > 0) ? static_cast<std::size_t>(result) : 0;
    }

    void send(const void* data, const std::size_t size)
    {
        EXPECT_EQ(::send(m_socket, static_cast<const char*>(data), static_cast<int>(size), ERHE_NET_SEND_FLAGS), static_cast<Socket_io_result>(size));
    }

private:
    SOCKET m_socket;
};

enum class Transport : unsigned int {
    ipv4     = 0,
    ipv6     = 1,
    ipv4_tls = 2,
    ipv6_tls = 3,
    ipv4_key = 4
};

[[nodiscard]] auto is_ipv6(const Transport transport) -> bool
{
    return (transport == Transport::ipv6) || (transport == Transport::ipv6_tls);
}

[[nodiscard]] auto is_tls(const Transport transport) -> bool
{
    return (transport == Transport::ipv4_tls) || (transport == Transport::ipv6_tls);
}

[[nodiscard]] auto make_key(const uint8_t first_byte) -> Shared_key
{
    std::array<uint8_t, Shared_key::byte_count> bytes{};
    bytes[0] = first_byte;
    return Shared_key{bytes};
}

[[nodiscard]] auto has_ipv6() -> bool
{
    Server server;
    return server.listen("::1", 0);
}

// Every test shares one, made for both loopback addresses
[[nodiscard]] auto get_certificate() -> const Tls_certificate&
{
    static const Tls_certificate certificate = []() {
        const std::array<std::string, 3> names{"127.0.0.1", "::1", "erhe.test"};
        return make_self_signed_certificate(names, 1).value_or(Tls_certificate{});
    }();
    return certificate;
}

// Polls the end that closes until its timeout is over, which the clock reaches in two steps: it has not closed after the first one
template <typename End>
void expect_close_at_timeout(End& end, erhe::time::Manual_clock& clock, const std::chrono::milliseconds timeout)
{
    clock.advance(timeout - std::chrono::milliseconds{1});
    for (int i = 0; i < 10; ++i) {
        end.poll(1);
    }
    EXPECT_EQ(end.get_state(), Connection_state::closing);
    clock.advance(std::chrono::milliseconds{1});
    end.poll(1);
    EXPECT_EQ(end.get_state(), Connection_state::closed);
    end.poll(0); // tells the reason
}

class Loopback : public testing::TestWithParam<Transport>
{
protected:
    void SetUp() override
    {
        if (is_ipv6(GetParam()) && !has_ipv6()) {
            GTEST_SKIP() << "no IPv6 on this machine";
        }
        m_address = is_ipv6(GetParam()) ? "::1" : "127.0.0.1";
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
        ASSERT_TRUE(listen(m_server, m_port));
        ASSERT_TRUE(connect(m_client));
    }

    auto listen(Server& server, const int port) -> bool
    {
        server.set_clock(m_clock);
        if (GetParam() == Transport::ipv4_key) {
            return server.listen(m_address, port, make_key(1));
        }
        return is_tls(GetParam()) ? server.listen(m_address, port, get_certificate()) : server.listen(m_address, port);
    }

    auto connect_to(Client& client, const int port) -> bool
    {
        client.set_clock(m_clock);
        if (GetParam() == Transport::ipv4_key) {
            return client.connect(m_address, port, make_key(1));
        }
        return is_tls(GetParam())
            ? client.connect(m_address, port, Tls_client_config{.trusted_certificates = get_certificate().certificate, .server_name = {}})
            : client.connect(m_address, port);
    }

    auto connect(Client& client) -> bool
    {
        return connect_to(client, m_port);
    }

    // Polls both ends until the condition holds; false when it never does
    auto poll_until(const std::function<bool()>& condition) -> bool
    {
        const auto deadline = std::chrono::steady_clock::now() + c_hang_limit;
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

    const char*              m_address{nullptr};
    int                      m_port{0};
    erhe::time::Manual_clock m_clock; // of every timeout: none is over unless the test moves it
    Server                   m_server;
    Client                   m_client;
    std::vector<std::string> m_server_received;
    std::vector<std::string> m_client_received;
};

}

TEST_P(Loopback, messages_go_both_ways)
{
    ASSERT_TRUE(wait_connected());
    ASSERT_EQ(m_client.send("to server"), Send_result::queued);
    ASSERT_GT(m_server.broadcast("to client"), 0u);
    ASSERT_TRUE(poll_until([this]() { return !m_server_received.empty() && !m_client_received.empty(); }));
    EXPECT_EQ(m_server_received.front(), "to server");
    EXPECT_EQ(m_client_received.front(), "to client");
}

TEST_P(Loopback, connecting_to_a_closed_port_closes_the_client)
{
    Client client;
    ASSERT_TRUE(connect_to(client, find_free_port()));
    const auto deadline = std::chrono::steady_clock::now() + c_hang_limit;
    while (client.get_state() != Connection_state::closed) {
        ASSERT_NE(client.get_state(), Connection_state::connected);
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        client.poll(1);
    }
}

TEST_P(Loopback, server_serves_several_clients_and_drops_the_one_that_leaves)
{
    ASSERT_TRUE(wait_connected());
    std::vector<Client>      clients(3);
    std::vector<std::size_t> received(3, 0);
    for (std::size_t i = 0; i < clients.size(); ++i) {
        clients[i].set_receive_handler([&received, i](std::span<const std::byte>) { ++received[i]; });
        ASSERT_TRUE(connect(clients[i]));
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
        const erhe::time::Manual_clock clock;
        Server      server;
        Client      client;
        server.set_clock(clock);
        client.set_clock(clock);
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
        const auto deadline = std::chrono::steady_clock::now() + c_hang_limit;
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

TEST_P(Loopback, bad_input_closes_only_the_connection_it_came_from)
{
    if (GetParam() != Transport::ipv4) {
        GTEST_SKIP() << "Raw_peer speaks plain IPv4";
    }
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

TEST_P(Loopback, empty_and_largest_messages_arrive)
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

TEST_P(Loopback, handlers_may_disconnect)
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

TEST_P(Loopback, server_handler_may_disconnect_the_server)
{
    m_server.set_receive_handler([this](Connection_id, std::span<const std::byte>) { m_server.disconnect(); });
    ASSERT_TRUE(wait_connected());
    Client other;
    ASSERT_TRUE(connect(other));
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return m_server.get_client_count() == 2; }));
    ASSERT_EQ(m_client.send("stop"), Send_result::queued);
    // The other client closes its end too, or the server waits for it until the timeout
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return m_server.get_state() == Connection_state::closed; }));
    EXPECT_EQ(m_server.get_client_count(), 0u);
}

TEST_P(Loopback, sending_without_a_connection_fails)
{
    Client client;
    EXPECT_EQ(client.send("nobody"), Send_result::not_connected);
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();
    EXPECT_EQ(m_client.send("too late"), Send_result::not_connected);
}

TEST_P(Loopback, disconnect_sends_what_is_queued)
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
    ASSERT_TRUE(connect(m_client));
    ASSERT_TRUE(wait_connected());
    sent = 0;
    while (m_server.broadcast(message) == 1) {
        ++sent;
    }
    m_server.disconnect();
    EXPECT_EQ(m_server.get_state(), Connection_state::closing);
    ASSERT_TRUE(poll_until([&]() { return (m_client_received.size() == sent) && (m_server.get_state() == Connection_state::closed); }));
}

TEST_P(Loopback, disconnect_delivers_the_queue_to_a_peer_that_reads_late)
{
    std::vector<Disconnect_reason> client_reasons;
    std::vector<Disconnect_reason> server_reasons;
    m_client.set_disconnected_handler([&client_reasons](const Disconnect_reason reason) -> void { client_reasons.push_back(reason); });
    m_server.set_disconnected_handler([&server_reasons](Connection_id, const Disconnect_reason reason) -> void { server_reasons.push_back(reason); });
    ASSERT_TRUE(wait_connected());
    std::vector<std::string> sent;
    for (std::string message = make_message(0, 300'000); m_server.broadcast(message) == 1; message = make_message(sent.size(), 300'000)) {
        sent.push_back(message);
    }
    m_server.disconnect();
    for (int i = 0; i < 10; ++i) {
        m_server.poll(1);
    }
    EXPECT_EQ(m_server.get_state(), Connection_state::closing);
    ASSERT_TRUE(poll_until([&]() -> bool { return (client_reasons.size() == 1) && (server_reasons.size() == 1); }));
    EXPECT_TRUE(m_client_received == sent); // not EXPECT_EQ, which prints megabytes
    EXPECT_EQ(client_reasons.front(), Disconnect_reason::peer_closed);
    EXPECT_EQ(server_reasons.front(), Disconnect_reason::local_request);
}

// Catches: queued data that keeps a closing connection open for good
TEST_P(Loopback, disconnect_of_the_server_ends_when_the_client_does_not_read)
{
    constexpr std::chrono::milliseconds timeout{500};
    m_server.set_connect_timeout(static_cast<int>(timeout.count()));
    std::vector<Disconnect_reason> reasons;
    m_server.set_disconnected_handler([&reasons](Connection_id, const Disconnect_reason reason) -> void { reasons.push_back(reason); });
    ASSERT_TRUE(wait_connected());
    while (m_server.broadcast(make_message(0, 300'000)) == 1) {} // the client is not polled from here on
    m_server.disconnect();
    expect_close_at_timeout(m_server, m_clock, timeout);
    EXPECT_EQ(reasons, std::vector<Disconnect_reason>{Disconnect_reason::local_request});
}

TEST_P(Loopback, disconnect_of_the_client_ends_when_the_server_does_not_read)
{
    constexpr std::chrono::milliseconds timeout{500};
    std::vector<Disconnect_reason> reasons;
    m_client.set_disconnected_handler([&reasons](const Disconnect_reason reason) -> void { reasons.push_back(reason); });
    ASSERT_TRUE(wait_connected());
    m_client.set_connect_timeout(static_cast<int>(timeout.count()));
    while (m_client.send(make_message(0, 300'000)) == Send_result::queued) {} // the server is not polled from here on
    m_client.disconnect();
    expect_close_at_timeout(m_client, m_clock, timeout);
    EXPECT_EQ(reasons, std::vector<Disconnect_reason>{Disconnect_reason::local_request});
}

// Catches: a close that resets the connection, after which Windows drops what the peer has not read
TEST_P(Loopback, the_last_message_reaches_a_peer_that_still_sends)
{
    std::vector<Disconnect_reason> reasons;
    m_client.set_disconnected_handler([&reasons](const Disconnect_reason reason) { reasons.push_back(reason); });
    ASSERT_TRUE(wait_connected());
    ASSERT_EQ(m_client.send("unread"), Send_result::queued);
    ASSERT_EQ(m_server.broadcast("the reason"), 1u);
    m_server.disconnect();
    for (int i = 0; i < 10; ++i) {
        m_server.poll(1);
        EXPECT_EQ(m_client.send("late"), Send_result::queued) << i;
    }
    ASSERT_TRUE(poll_until([&]() { return (reasons.size() == 1) && (m_server.get_state() == Connection_state::closed); }));
    EXPECT_EQ(m_client_received, std::vector<std::string>{"the reason"});
    EXPECT_EQ(reasons.front(), Disconnect_reason::peer_closed);
}

// Catches: a peer that holds a closing connection open for good
TEST_P(Loopback, a_peer_that_does_not_close_is_dropped_after_the_timeout)
{
    if (GetParam() != Transport::ipv4) {
        GTEST_SKIP() << "Raw_peer speaks plain IPv4";
    }
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();
    m_client.disconnect();
    constexpr std::chrono::milliseconds timeout{200};
    m_server.set_connect_timeout(static_cast<int>(timeout.count()));
    std::vector<Disconnect_reason> reasons;
    m_server.set_disconnected_handler([&reasons](Connection_id, const Disconnect_reason reason) { reasons.push_back(reason); });
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 0; }));
    Raw_peer peer{m_port};
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 1; }));
    reasons.clear();
    m_server.disconnect();
    expect_close_at_timeout(m_server, m_clock, timeout);
    m_server.poll(0);
    EXPECT_EQ(reasons, std::vector<Disconnect_reason>{Disconnect_reason::local_request});
}

TEST_P(Loopback, a_second_disconnect_closes_at_once)
{
    ASSERT_TRUE(wait_connected());
    while (m_client.send(make_message(0, 1'000'000)) == Send_result::queued) {}
    m_client.disconnect();
    ASSERT_EQ(m_client.get_state(), Connection_state::closing);
    m_client.disconnect();
    EXPECT_EQ(m_client.get_state(), Connection_state::closed);
}

// A free descriptor number is the lowest one, so it tells whether any was leaked
TEST_P(Loopback, failed_listen_and_move_assignment_release_their_sockets)
{
    const SOCKET before = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    closesocket(before);
    {
        Server second;
        for (int i = 0; i < 10; ++i) {
            EXPECT_FALSE(listen(second, m_port));
        }
        ASSERT_TRUE(listen(second, find_free_port()));
        Server third;
        ASSERT_TRUE(listen(third, find_free_port()));
        second = std::move(third);
    }
    const SOCKET after = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    closesocket(after);
#if !defined(ERHE_OS_WINDOWS)
    EXPECT_EQ(before, after);
#endif
}

TEST_P(Loopback, server_answers_the_client_that_asked)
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
    ASSERT_TRUE(connect(other));
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return other.get_state() == Connection_state::connected; }));
    ASSERT_EQ(other.send("question"), Send_result::queued);
    ASSERT_TRUE(poll_until([&]() { other.poll(0); return !other_received.empty(); }));
    EXPECT_EQ(other_received, "re: question");
    EXPECT_TRUE(m_client_received.empty());
    EXPECT_EQ(m_server.send(Connection_id::none, "x"), Send_result::not_connected);
}

TEST_P(Loopback, server_reports_each_client_once_with_the_reason)
{
    if (GetParam() != Transport::ipv4) {
        GTEST_SKIP() << "Raw_peer speaks plain IPv4";
    }
    std::vector<Connection_id>                                 connected;
    std::vector<std::pair<Connection_id, Disconnect_reason>>   disconnected;
    m_server.set_connected_handler(
        [&](Connection_id client, const std::string& address) {
            EXPECT_EQ(address, m_address);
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
    ASSERT_TRUE(connect(m_client));
    ASSERT_TRUE(poll_until([&]() { return connected.size() == 3; }));
    m_server.disconnect(connected[2]);
    ASSERT_TRUE(poll_until([&]() { return disconnected.size() == 3; }));

    EXPECT_NE(connected[0], connected[2]);
    EXPECT_EQ(disconnected[0], std::make_pair(connected[1], Disconnect_reason::protocol_error));
    EXPECT_EQ(disconnected[1], std::make_pair(connected[0], Disconnect_reason::peer_closed));
    EXPECT_EQ(disconnected[2], std::make_pair(connected[2], Disconnect_reason::local_request));
}

TEST_P(Loopback, disconnected_handlers_may_close_other_clients)
{
    if (GetParam() != Transport::ipv4) {
        GTEST_SKIP() << "Raw_peer speaks plain IPv4";
    }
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
    m_server.set_connect_timeout(200); // a Raw_peer does not close its end: the time passes below
    ASSERT_TRUE(wait_connected());
    Raw_peer second{m_port};
    Raw_peer third {m_port};
    ASSERT_TRUE(poll_until([&]() { return connected.size() == 3; }));
    m_server.disconnect(connected[1]);
    ASSERT_TRUE(poll_until([&]() { m_clock.advance(std::chrono::milliseconds{5}); return disconnected_count == 3; }));
    EXPECT_EQ(m_server.get_client_count(), 0u);
    EXPECT_EQ(m_server.get_state(), Connection_state::listening);
}

TEST_P(Loopback, client_reports_its_connections)
{
    std::vector<std::string> events;
    m_client.set_connected_handler   ([&]() { events.emplace_back("connected"); });
    m_client.set_disconnected_handler(
        [&](Disconnect_reason reason) {
            events.emplace_back(c_str(reason));
            if (reason == Disconnect_reason::peer_closed) {
                EXPECT_TRUE(connect(m_client)); // reconnect from the handler
            }
        }
    );
    std::vector<Connection_id> clients;
    m_server.set_connected_handler([&clients](const Connection_id client, const std::string&) { clients.push_back(client); });
    ASSERT_TRUE(poll_until([&]() { return (events.size() == 1) && (clients.size() == 1); }));
    m_server.disconnect(clients.front()); // the server listens on, for the connect() of the handler
    ASSERT_TRUE(poll_until([&]() { return (events.size() == 3) && (clients.size() == 2); }));
    m_client.disconnect();
    ASSERT_TRUE(poll_until([&]() { return events.size() == 4; }));
    m_server.disconnect();
    ASSERT_TRUE(connect(m_client));
    ASSERT_TRUE(poll_until([&]() { return events.size() == 5; }));
    EXPECT_EQ(events, (std::vector<std::string>{"connected", "peer closed", "connected", "local request", "connect failed"}));
}

// Both directions: the client socket is a connected one, the server's is an accepted one
TEST_P(Loopback, sending_to_a_stalled_reader_returns_and_loses_nothing)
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

TEST_P(Loopback, sending_to_a_disconnected_peer_fails_without_a_signal)
{
    ASSERT_TRUE(wait_connected());
    m_client.disconnect();
    m_client.disconnect(); // at once

    // The first sends may still succeed, until the reset of the peer arrives
    const auto deadline = std::chrono::steady_clock::now() + c_hang_limit;
    while (m_server.broadcast("anyone there") == 1) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
    }

    // The closed client is still listed until the next poll()
    EXPECT_EQ(m_server.broadcast("nobody left"), 0u);
    ASSERT_TRUE(poll_until([this]() { return m_server.get_client_count() == 0; }));
}

INSTANTIATE_TEST_SUITE_P(
    Transports,
    Loopback,
    testing::Values(Transport::ipv4, Transport::ipv6, Transport::ipv4_tls, Transport::ipv6_tls, Transport::ipv4_key),
    [](const testing::TestParamInfo<Transport>& info) -> std::string {
        return std::string{is_ipv6(info.param) ? "ipv6" : "ipv4"} + (is_tls(info.param) ? "_tls" : "") + ((info.param == Transport::ipv4_key) ? "_key" : "");
    }
);

namespace {

// One server and one client that connect in different ways, with the events of both
class Connect_test : public testing::Test
{
protected:
    void SetUp() override
    {
        m_port = find_free_port();
        m_server.set_clock(m_clock);
        m_client.set_clock(m_clock);
        m_server.set_connected_handler   ([this](Connection_id, const std::string& address) { m_server_events.push_back(address); });
        m_server.set_disconnected_handler([this](Connection_id, Disconnect_reason reason)   { m_server_events.emplace_back(c_str(reason)); });
        m_client.set_connected_handler   ([this]()                         { m_client_events.emplace_back("connected"); });
        m_client.set_disconnected_handler([this](Disconnect_reason reason) { m_client_events.emplace_back(c_str(reason)); });
    }

    // False when neither end ever has an event
    auto poll_until_client_event() -> bool
    {
        return poll_until([this]() { return !m_client_events.empty(); });
    }

    auto poll_until(const std::function<bool()>& condition) -> bool
    {
        const auto deadline = std::chrono::steady_clock::now() + c_hang_limit;
        while (!condition()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            m_client.poll(1);
            m_server.poll(1);
        }
        return true;
    }

    // Polls on, so that events that should not come would show
    void poll_some_more()
    {
        for (int i = 0; i < 20; ++i) {
            m_client.poll(1);
            m_server.poll(1);
        }
    }

    using Events = std::vector<std::string>;

    int    m_port{0};
    erhe::time::Manual_clock m_clock; // of every timeout: none is over unless the test moves it
    Server m_server;
    Client m_client;
    Events m_server_events;
    Events m_client_events;
};

}

TEST_F(Connect_test, an_ipv6_server_takes_ipv4_clients)
{
    if (!has_ipv6()) {
        GTEST_SKIP() << "no IPv6 on this machine";
    }
    // An IPv6 socket that is for IPv6 only takes neither this address nor the client. The server does not listen at "::":
    // a firewall can ask the user about a program that others may reach.
    ASSERT_TRUE(m_server.listen("::ffff:127.0.0.1", m_port));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port));
    ASSERT_TRUE(poll_until([this]() { return m_server_events.size() == 1; }));
    EXPECT_EQ(m_server_events[0], "127.0.0.1");
}

TEST_F(Connect_test, a_name_is_tried_with_each_of_its_addresses)
{
    // localhost is ::1 and 127.0.0.1 on most machines, and the server is at the second only
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port));
    ASSERT_TRUE(m_client.connect("localhost", m_port));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connected"});
}

TEST_F(Connect_test, tls_refuses_an_untrusted_certificate)
{
    const std::array<std::string, 1>     names{"127.0.0.1"};
    const std::optional<Tls_certificate> other = make_self_signed_certificate(names, 1);
    ASSERT_TRUE(other.has_value());
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, get_certificate()));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, Tls_client_config{.trusted_certificates = other->certificate, .server_name = {}}));
    ASSERT_TRUE(poll_until_client_event());
    poll_some_more();
    EXPECT_EQ(m_client_events, Events{"connect failed"});
    EXPECT_EQ(m_server.get_client_count(), 0u);
}

TEST_F(Connect_test, tls_checks_the_name_of_the_server)
{
    const std::array<std::string, 1>     names{"erhe.test"};
    const std::optional<Tls_certificate> certificate = make_self_signed_certificate(names, 1);
    ASSERT_TRUE(certificate.has_value());
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, certificate.value()));
    Tls_client_config config{.trusted_certificates = certificate->certificate, .server_name = {}};
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, config));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connect failed"});

    m_client_events.clear();
    config.server_name = "other.test";
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, config));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connect failed"});

    m_client_events.clear();
    config.server_name = "erhe.test";
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, config));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connected"});
}

TEST_F(Connect_test, tls_needs_usable_certificates)
{
    Tls_certificate mixed = get_certificate();
    const std::array<std::string, 1> names{"127.0.0.1"};
    mixed.private_key = make_self_signed_certificate(names, 1).value_or(Tls_certificate{}).private_key;
    EXPECT_FALSE(m_server.listen("127.0.0.1", m_port, Tls_certificate{}));
    EXPECT_FALSE(m_server.listen("127.0.0.1", m_port, mixed));
    EXPECT_EQ   (m_server.get_state(), Connection_state::closed);
    EXPECT_FALSE(m_client.connect("127.0.0.1", m_port, Tls_client_config{}));
    EXPECT_EQ   (m_client.get_state(), Connection_state::closed);
    EXPECT_FALSE(make_self_signed_certificate({}, 1).has_value());
}

TEST_F(Connect_test, a_tls_server_refuses_a_plain_client)
{
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, get_certificate()));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port));
    ASSERT_TRUE(poll_until_client_event());
    m_client.send("in the clear");
    ASSERT_TRUE(poll_until([this]() { return m_client_events.size() == 2; }));
    EXPECT_EQ(m_server_events, Events{});
}

TEST_F(Connect_test, a_tls_client_refuses_a_plain_server)
{
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, Tls_client_config{.trusted_certificates = get_certificate().certificate, .server_name = {}}));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connect failed"});
}

// The wrong key, no key and a certificate at one end, the key at the other; each fails for the client and the server never has it as a client
TEST_F(Connect_test, a_key_is_needed_at_both_ends)
{
    const Tls_client_config config{.trusted_certificates = get_certificate().certificate, .server_name = {}};
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, make_key(1)));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, make_key(2)));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connect failed"});
    m_client_events.clear();
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, config));
    ASSERT_TRUE(poll_until_client_event());
    EXPECT_EQ(m_client_events, Events{"connect failed"});
    m_client_events.clear();
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port)); // only its TCP connection is made
    ASSERT_TRUE(poll_until_client_event());
    m_client.send("in the clear");
    ASSERT_TRUE(poll_until([this]() { return m_client_events.size() == 2; }));
    EXPECT_EQ(m_server_events, Events{});

    m_client_events.clear();
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, make_key(1)));
    ASSERT_TRUE(poll_until([this]() { return !m_client_events.empty() && !m_server_events.empty(); }));
    EXPECT_EQ(m_client_events, Events{"connected"});
    EXPECT_EQ(m_server_events, Events{"127.0.0.1"});

    const int certificate_port = find_free_port();
    Server    certificate_server;
    certificate_server.set_clock(m_clock);
    ASSERT_TRUE(certificate_server.listen("127.0.0.1", certificate_port, get_certificate()));
    Client client;
    client.set_clock(m_clock);
    ASSERT_TRUE(client.connect("127.0.0.1", certificate_port, make_key(1)));
    ASSERT_TRUE(poll_until([&]() { client.poll(1); certificate_server.poll(1); return client.get_state() == Connection_state::closed; }));
    EXPECT_EQ(certificate_server.get_client_count(), 0u);

    const int plain_port = find_free_port();
    Server    plain_server;
    plain_server.set_clock(m_clock);
    ASSERT_TRUE(plain_server.listen("127.0.0.1", plain_port));
    ASSERT_TRUE(client.connect("127.0.0.1", plain_port, make_key(1)));
    ASSERT_TRUE(poll_until([&]() { client.poll(1); plain_server.poll(1); return client.get_state() == Connection_state::closed; }));
}

TEST_F(Connect_test, strangers_that_hold_handshakes_do_not_keep_others_out)
{
    std::vector<std::string> received;
    m_server.set_receive_handler([&received](Connection_id, std::span<const std::byte> message) { received.emplace_back(to_string_view(message)); });
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, make_key(1)));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, make_key(1)));
    ASSERT_TRUE(poll_until([this]() { return m_server_events.size() == 1; }));

    constexpr std::size_t                  held_count  = Connection_limits{}.handshakes_per_address;
    static_assert(held_count < Connection_limits{}.handshakes);
    constexpr std::size_t                  extra_count = 3;
    std::vector<std::unique_ptr<Raw_peer>> strangers;
    for (std::size_t i = 0; i < held_count + extra_count; ++i) {
        strangers.push_back(std::make_unique<Raw_peer>(m_port));
        m_server.poll(0); // the system holds a few connections only until the server accepts them
    }
    for (std::size_t i = 0; i < extra_count; ++i) {
        EXPECT_TRUE(poll_until([&]() { return strangers[i]->is_closed_by_server(); })) << i; // the oldest ones
    }
    poll_some_more();
    EXPECT_FALSE(strangers[extra_count]->is_closed_by_server());
    EXPECT_FALSE(strangers.back()->is_closed_by_server());

    Client late;
    late.set_clock(m_clock);
    ASSERT_TRUE(late.connect("127.0.0.1", m_port, make_key(1)));
    ASSERT_TRUE(poll_until([&]() { late.poll(1); return m_server_events.size() == 2; }));
    EXPECT_EQ(m_server.get_client_count(), 2u);
    ASSERT_EQ(m_client.send("still here"), Send_result::queued);
    ASSERT_TRUE(poll_until([&received]() { return !received.empty(); }));
    EXPECT_EQ(received.front(), "still here");
    EXPECT_EQ(m_client_events, Events{"connected"});
}

// All of the addresses together, also when no address has too many
TEST_F(Connect_test, the_unfinished_handshakes_of_all_addresses_are_limited)
{
    m_server.set_connection_limits(Connection_limits{.handshakes = 4, .handshakes_per_address = 100});
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, make_key(1)));
    std::vector<std::unique_ptr<Raw_peer>> strangers;
    for (std::size_t i = 0; i < 5; ++i) {
        strangers.push_back(std::make_unique<Raw_peer>(m_port));
        ASSERT_TRUE(poll_until([&]() -> bool { return (i < 4) || strangers.front()->is_closed_by_server(); })) << i;
        m_server.poll(100);
    }
    poll_some_more();
    EXPECT_FALSE(strangers[1]->is_closed_by_server());
    EXPECT_FALSE(strangers[4]->is_closed_by_server());
}

TEST_F(Connect_test, connections_without_a_key_are_limited)
{
    class Case
    {
    public:
        const char*       name;
        Connection_limits limits;
    };
    constexpr std::size_t held_count = 6;
    const std::vector<Case> cases{
        {"of all addresses", Connection_limits{.connections = held_count}},
        {"of one address",   Connection_limits{.connections_per_address = held_count}}
    };
    for (const Case& test_case : cases) {
        SCOPED_TRACE(test_case.name);
        const int port = find_free_port();
        Server    server;
        server.set_clock(m_clock);
        server.set_connection_limits(test_case.limits);
        ASSERT_TRUE(server.listen("127.0.0.1", port));
        std::vector<std::unique_ptr<Raw_peer>> peers;
        for (std::size_t i = 0; i < held_count; ++i) {
            peers.push_back(std::make_unique<Raw_peer>(port));
            ASSERT_TRUE(poll_until([&]() -> bool { server.poll(1); return server.get_client_count() == peers.size(); }));
        }
        Raw_peer refused{port};
        ASSERT_TRUE(poll_until([&]() -> bool { server.poll(1); return refused.is_closed_by_server(); }));
        EXPECT_EQ(server.get_client_count(), held_count);
        EXPECT_FALSE(peers.front()->is_closed_by_server()) << "who is there stays";

        // A place that is free again can be taken
        peers.erase(peers.begin());
        ASSERT_TRUE(poll_until([&]() -> bool { server.poll(1); return server.get_client_count() == (held_count - 1); }));
        peers.push_back(std::make_unique<Raw_peer>(port));
        ASSERT_TRUE(poll_until([&]() -> bool { server.poll(1); return server.get_client_count() == held_count; }));
    }
}

TEST_F(Connect_test, a_silent_peer_does_not_hold_a_tls_handshake)
{
    // The time passes as each end polls. The system accepts the connection, and this server is never polled.
    constexpr std::chrono::milliseconds step{5};
    Server silent;
    ASSERT_TRUE(silent.listen("127.0.0.1", m_port));
    m_client.set_connect_timeout(50);
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, Tls_client_config{.trusted_certificates = get_certificate().certificate, .server_name = {}}));
    poll_some_more(); // into the handshake
    EXPECT_EQ(m_client_events, Events{});
    ASSERT_TRUE(poll_until([&]() { m_clock.advance(step); return !m_client_events.empty(); }));
    EXPECT_EQ(m_client_events, Events{"connect failed"});

    const int port = find_free_port();
    m_server.set_connect_timeout(50);
    ASSERT_TRUE(m_server.listen("127.0.0.1", port, get_certificate()));
    Raw_peer peer{port};
    poll_some_more();
    EXPECT_FALSE(peer.is_closed_by_server());
    ASSERT_TRUE(poll_until([&]() { m_clock.advance(step); return peer.is_closed_by_server(); }));
    EXPECT_EQ(m_server_events, Events{});
}

// Catches: a deadline that a peer moves by reading a little at a time
TEST_F(Connect_test, disconnect_ends_when_the_peer_reads_slowly)
{
    constexpr std::chrono::milliseconds timeout{500};
    m_server.set_connect_timeout(static_cast<int>(timeout.count()));
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port));
    Raw_peer peer{m_port};
    ASSERT_TRUE(poll_until([this]() -> bool { return m_server_events.size() == 1; }));
    while (m_server.broadcast(make_message(0, 300'000)) == 1) {}
    std::array<char, 256> buffer{};
    std::size_t           read_byte_count = 0;
    ASSERT_TRUE(poll_until([&]() -> bool { read_byte_count += peer.receive(buffer); return read_byte_count > 0; }));
    m_server.disconnect();
    constexpr int         step_count = 100;
    for (int i = 0; i < step_count; ++i) {
        EXPECT_EQ(m_server_events.size(), 1u) << i;
        read_byte_count += peer.receive(buffer);
        m_clock.advance(timeout / step_count);
        m_server.poll(1);
    }
    EXPECT_GT(read_byte_count, 0u);
    EXPECT_EQ(m_server_events, (Events{"127.0.0.1", c_str(Disconnect_reason::local_request)}));
}

TEST_F(Connect_test, tls_tells_a_cut_connection_from_an_orderly_end)
{
    const Tls_client_config config{.trusted_certificates = get_certificate().certificate, .server_name = {}};
    ASSERT_TRUE(m_server.listen("127.0.0.1", m_port, get_certificate()));
    ASSERT_TRUE(m_client.connect("127.0.0.1", m_port, config));
    ASSERT_TRUE(poll_until([this]() { return m_server_events.size() == 1; }));
    m_client.disconnect();
    ASSERT_TRUE(poll_until([this]() { return m_server_events.size() == 2; }));
    {
        Client cut;
        cut.set_clock(m_clock);
        ASSERT_TRUE(cut.connect("127.0.0.1", m_port, config));
        ASSERT_TRUE(poll_until([&]() { cut.poll(1); return m_server_events.size() == 3; }));
    }
    ASSERT_TRUE(poll_until([this]() { return m_server_events.size() == 4; }));
    EXPECT_EQ(m_server_events, (Events{"127.0.0.1", "peer closed", "127.0.0.1", "connection lost"}));
}
