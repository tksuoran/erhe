#include "session_fixture.hpp"

#include "definition_hash.hpp"

#include "erhe_net/net_os.hpp"

#include <chrono>
#include <utility>

namespace hextiles::test {

namespace {

constexpr const char* c_address = "127.0.0.1";

// The system gives a port no other test run uses
[[nodiscard]] auto find_free_port() -> int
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

}

Raw_client::Raw_client(const int port)
{
    m_client.set_receive_handler(
        [this](const std::span<const std::byte> message) -> void { received.emplace_back(erhe::net::to_string_view(message)); }
    );
    EXPECT_TRUE(m_client.connect(c_address, port));
}

void Raw_client::send(const std::string_view message)
{
    EXPECT_EQ(m_client.send(message), erhe::net::Send_result::queued);
}

void Raw_client::poll()
{
    m_client.poll(0);
}

void Raw_client::disconnect()
{
    m_client.disconnect();
}

auto Raw_client::is_connected() const -> bool
{
    return m_client.get_state() == erhe::net::Connection_state::connected;
}

auto Raw_client::is_closed() const -> bool
{
    return m_client.get_state() == erhe::net::Connection_state::closed;
}

auto Raw_client::get_refusal() const -> std::optional<Refusal_reason>
{
    const std::optional<Host_message> message = received.empty() ? std::nullopt : decode_host_message(received.back());
    if (!message.has_value() || !std::holds_alternative<Refusal_message>(message.value())) {
        return std::nullopt;
    }
    return std::get<Refusal_message>(message.value()).reason;
}

auto make_test_token() -> std::string
{
    return std::string(token_length, 'a');
}

auto make_test_parameters() -> Public_parameters
{
    return get_public_parameters(Game_parameters{});
}

auto make_join(const std::string& name, const Seat_kind kind) -> Join_message
{
    return Join_message{.definition_hash = get_definition_hash(get_tiles()), .name = name, .kind = kind};
}

auto make_rejoin(const std::string& token) -> Rejoin_message
{
    return Rejoin_message{.definition_hash = get_definition_hash(get_tiles()), .token = token};
}

auto Session_fixture::make_client() const -> std::unique_ptr<Client_session>
{
    std::unique_ptr<Client_session> client = std::make_unique<Client_session>(get_shared_tiles());
    client->set_alive_timing(alive_timing);
    return client;
}

void Session_fixture::SetUp()
{
    open(Host_settings{});
}

void Session_fixture::open(Host_settings settings)
{
    port                  = find_free_port();
    settings.address      = c_address;
    settings.port         = port;
    settings.player_name  = "Host";
    settings.alive_timing = alive_timing;
    settings.clock        = [this]() -> std::chrono::steady_clock::time_point { return std::chrono::steady_clock::now() + clock_offset; };
    ASSERT_EQ(host.open(settings), Host_result::ok);
}

void Session_fixture::advance_clock(const std::chrono::seconds time)
{
    clock_offset += time;
}

auto Session_fixture::add_client(const std::string& name, const Seat_kind kind) -> Client_session&
{
    clients.push_back(make_client());
    EXPECT_TRUE(clients.back()->connect(c_address, port, name, kind, host.get_key()));
    return *clients.back();
}

auto Session_fixture::add_rejoin(const std::string& token) -> Client_session&
{
    clients.push_back(make_client());
    EXPECT_TRUE(clients.back()->rejoin(c_address, port, token, host.get_key()));
    return *clients.back();
}

auto Session_fixture::add_raw() -> Raw_client&
{
    raw_clients.push_back(std::make_unique<Raw_client>(port));
    Raw_client& raw_client = *raw_clients.back();
    EXPECT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.is_connected(); }));
    return raw_client;
}

void Session_fixture::join(const std::string& name, const Seat_kind kind)
{
    Client_session& client = add_client(name, kind);
    ASSERT_TRUE(poll_until([&client]() -> bool { return client.get_session_state() == Session_state::lobby; }));
}

void Session_fixture::start(const Map& map, const Game_parameters& parameters)
{
    ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    ASSERT_TRUE(
        poll_until(
            [this]() -> bool {
                for (const std::unique_ptr<Client_session>& client : clients) {
                    const bool is_playing = (client->get_view() != nullptr) && !client->get_view()->own_units.empty();
                    if (!is_playing && (client->get_session_state() != Session_state::closed)) {
                        return false;
                    }
                }
                return (host.get_view() == nullptr) || !host.get_view()->own_units.empty(); // a host that observes has none
            }
        )
    );
}

auto Session_fixture::poll_until(const std::function<bool()>& condition, const std::chrono::seconds timeout) -> bool
{
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + timeout;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        host.poll(0);
        for (const std::unique_ptr<Client_session>& client : clients) {
            client->poll(0);
        }
        for (const std::unique_ptr<Raw_client>& raw_client : raw_clients) {
            raw_client->poll();
        }
    }
    return true;
}

} // namespace hextiles::test
