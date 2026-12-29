#pragma once

#include "client_session.hpp"
#include "game_fixture.hpp"
#include "host_session.hpp"
#include "program_clock.hpp"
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

namespace power_deluxe::test {

constexpr std::chrono::minutes guard_time{10}; // ends a test whose condition never holds; no test waits for it

// A client that sends any text and keeps the text of every message it gets
class Raw_client
{
public:
    Raw_client(int port, const Program_clock& clock);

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

    // Polls every end, each time in a new frame of the clock, until the condition holds; false after the guard_time
    [[nodiscard]] auto poll_until(const std::function<bool()>& condition) -> bool;

    // For every timeout of all ends, also those of erhe::net, without waiting; what has arrived meanwhile was sent before
    void advance_clock(Program_clock::Duration duration);

    [[nodiscard]] auto make_client() const -> std::unique_ptr<Client_session>;

    // For open() and make_client(): no signs of life, which would disturb tests that count messages
    Alive_timing                                 alive_timing{.interval = std::chrono::hours{1}, .silence_limit = std::chrono::hours{1}};
    Program_clock                                clock{Clock_mode::deterministic, Clock_scope::all_ends};
    Host_session                                 host{get_shared_tiles(), clock};
    int                                          port{0};
    std::vector<std::unique_ptr<Client_session>> clients;
    std::vector<std::unique_ptr<Raw_client>>     raw_clients;
};

} // namespace power_deluxe::test
