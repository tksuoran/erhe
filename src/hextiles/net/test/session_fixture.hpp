#pragma once

#include "client_session.hpp"
#include "game_fixture.hpp"
#include "host_session.hpp"
#include "protocol.hpp"
#include "random_game.hpp"

#include "erhe_net/client.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hextiles::test {

// A client that sends any text and keeps the text of every message it gets
class Raw_client
{
public:
    explicit Raw_client(int port);

    void send(std::string_view message);
    void poll();
    void disconnect();

    [[nodiscard]] auto is_connected() const -> bool;
    [[nodiscard]] auto is_closed   () const -> bool;
    [[nodiscard]] auto get_refusal () const -> std::optional<Refusal_reason>; // from the last message

    std::vector<std::string> received;

private:
    erhe::net::Client m_client;
};

// Of a host that is not a Host_session: a token as a host makes it, and the default parameters of a game
[[nodiscard]] auto make_test_token     () -> std::string;
[[nodiscard]] auto make_test_parameters() -> Public_parameters;

[[nodiscard]] auto make_join  (const std::string& name, Seat_kind kind = Seat_kind::human) -> Join_message;
[[nodiscard]] auto make_rejoin(const std::string& token) -> Rejoin_message;

// A host with an open lobby at 127.0.0.1; everything runs in the thread of the test
class Session_fixture : public testing::Test
{
protected:
    void SetUp() override;

    void open(Host_settings settings); // fills in the address, the port, the name and the timing

    // With the key of the host, when it has one; neither waits
    auto add_client(const std::string& name, Seat_kind kind = Seat_kind::human) -> Client_session&;
    auto add_rejoin(const std::string& token) -> Client_session&;

    auto add_raw   () -> Raw_client&;                            // waits until it is connected
    void join      (const std::string& name, Seat_kind kind = Seat_kind::human); // waits until it is in the lobby
    void start     (const Map& map, const Game_parameters& parameters);

    // Polls every end until the condition holds; false when it does not in time
    [[nodiscard]] auto poll_until(const std::function<bool()>& condition, std::chrono::seconds timeout = std::chrono::seconds{20}) -> bool;

    // Moves the clock of the host, which every timeout of the host reads, without waiting
    void advance_clock(std::chrono::seconds time);

    [[nodiscard]] auto make_client() const -> std::unique_ptr<Client_session>;

    // For open() and make_client(): no signs of life, which would disturb tests that count messages
    Alive_timing                                 alive_timing{.interval = std::chrono::hours{1}, .silence_limit = std::chrono::hours{1}};
    Host_session                                 host{get_shared_tiles()};
    std::chrono::steady_clock::duration          clock_offset{};
    int                                          port{0};
    std::vector<std::unique_ptr<Client_session>> clients;
    std::vector<std::unique_ptr<Raw_client>>     raw_clients;
};

} // namespace hextiles::test
