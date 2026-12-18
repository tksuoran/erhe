#include "session_fixture.hpp"

#include "game_recording.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

constexpr std::chrono::seconds over_the_limit{61};

}

// The host observes and players 0 and 1 are agents that do what a test makes them do
class Turn_limit : public Session_fixture
{
protected:
    void SetUp() override
    {
        open(Host_settings{.role = Host_role::observer});
    }

    void start_two(const int protection_turn_count, const Seat_kind kind_1 = Seat_kind::agent)
    {
        ASSERT_NO_FATAL_FAILURE(join("Zero", Seat_kind::agent));
        ASSERT_NO_FATAL_FAILURE(join("One", kind_1));
        Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
        parameters.protection_turn_count = protection_turn_count;
        ASSERT_NO_FATAL_FAILURE(start(make_random_game_map(Start::with_city), parameters));
        recording = host.get_live_recording();
    }

    [[nodiscard]] auto count() const -> std::size_t
    {
        return recording->commands.size();
    }

    // A turn of a player who does nothing; the host ends it
    void cut_off()
    {
        const std::size_t before = count();
        advance_clock(over_the_limit);
        ASSERT_TRUE(poll_until([this, before]() -> bool { return count() > before; }));
    }

    // Sends a command that the host refuses and waits for the answer
    void send_sign(Client_session& client, const Game_command& command)
    {
        int answers = 0;
        client.set_result_handler([&answers](uint32_t, Command_result) -> void { ++answers; });
        ASSERT_NE(client.send_command(command), no_request);
        ASSERT_TRUE(poll_until([&answers]() -> bool { return answers == 1; }));
        client.set_result_handler({});
    }

    [[nodiscard]] auto current_player() -> int
    {
        return clients[0]->get_view()->current_player;
    }

    void wait_for_turn_of(const int player)
    {
        ASSERT_TRUE(poll_until([this, player]() -> bool { return (clients[0]->get_view()->current_player == player) && (clients[1]->get_view()->current_player == player); }));
    }

    std::shared_ptr<const Game_recording> recording;
};

TEST_F(Turn_limit, a_silent_agent_is_cut_off_three_times_and_then_resigned)
{
    ASSERT_NO_FATAL_FAILURE(start_two(2));
    ASSERT_NE(recording, nullptr);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_turn_seconds_left().has_value(); }));
    EXPECT_GE(clients[0]->get_turn_seconds_left().value(), 59);
    EXPECT_LE(clients[0]->get_turn_seconds_left().value(), 60);
    EXPECT_FALSE(clients[1]->get_turn_seconds_left().has_value()) << "not its turn";

    // Four turns of two silent seats; the fifth cut-off finds player 0 silent for the third time
    for (int turn = 0; turn < 4; ++turn) {
        const int player = turn % 2;
        ASSERT_NO_FATAL_FAILURE(cut_off());
        ASSERT_EQ(count(), static_cast<std::size_t>(turn + 1));
        EXPECT_EQ(recording->commands.back().player, player);
        ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(1 - player));
        EXPECT_EQ(host.get_live_recording()->commands.size(), count());
    }
    EXPECT_EQ(clients[0]->get_view()->winner, no_player);
    ASSERT_NO_FATAL_FAILURE(cut_off()); // player 0, third time: the end of the turn and the resignation
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->get_view()->winner != no_player; }));
    EXPECT_EQ(clients[1]->get_view()->winner, 1);
    ASSERT_EQ(count(), 6u);
    for (std::size_t i = 0; i < 5; ++i) {
        EXPECT_TRUE(std::holds_alternative<End_round_command>(recording->commands[i].command)) << i;
    }
    EXPECT_TRUE(std::holds_alternative<Resign_command>(recording->commands[5].command));
    EXPECT_EQ(recording->commands[5].player, 0);
    for (const Recorded_command& command : recording->commands) {
        EXPECT_EQ(command.issuer, Command_issuer::host);
    }
    EXPECT_FALSE(clients[1]->get_turn_seconds_left().has_value()) << "the game is over";

    // Nothing runs after the game has a winner
    advance_clock(std::chrono::minutes{30});
    ASSERT_TRUE(poll_until([]() -> bool { return true; }));
    host.poll(0);
    EXPECT_EQ(count(), 6u);
}

TEST_F(Turn_limit, a_slow_seat_that_sends_commands_stays)
{
    ASSERT_NO_FATAL_FAILURE(start_two(2));
    for (int turn = 0; turn < 8; ++turn) {
        const int player = turn % 2;
        ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(player));
        // Refused, and still a sign
        ASSERT_NO_FATAL_FAILURE(send_sign(*clients[static_cast<std::size_t>(player)], Rename_city_command{.city = 9999, .name = "x"}));
        ASSERT_NO_FATAL_FAILURE(cut_off());
    }
    EXPECT_EQ(count(), 8u);
    EXPECT_EQ(clients[0]->get_view()->winner, no_player);
    for (const Recorded_command& command : recording->commands) {
        EXPECT_EQ(command.issuer, Command_issuer::host);
    }
}

TEST_F(Turn_limit, a_turn_with_a_command_starts_the_count_again)
{
    ASSERT_NO_FATAL_FAILURE(start_two(2));
    // Player 0: silent, silent, a sign, silent, silent: never three in a row. Player 1 always signs.
    const std::vector<bool> signs{false, false, true, false, false};
    for (const bool sign : signs) {
        ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(0));
        if (sign) {
            ASSERT_NO_FATAL_FAILURE(send_sign(*clients[0], Rename_city_command{.city = 9999, .name = "x"}));
        }
        ASSERT_NO_FATAL_FAILURE(cut_off());
        ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(1));
        ASSERT_NO_FATAL_FAILURE(send_sign(*clients[1], Rename_city_command{.city = 9999, .name = "x"}));
        ASSERT_NO_FATAL_FAILURE(cut_off());
    }
    EXPECT_EQ(count(), 10u);
    EXPECT_EQ(clients[0]->get_view()->winner, no_player);
    // The third silent turn in a row
    ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(0));
    ASSERT_NO_FATAL_FAILURE(cut_off());
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->get_view()->winner == 1; }));
    EXPECT_TRUE(std::holds_alternative<Resign_command>(recording->commands.back().command));
}

TEST_F(Turn_limit, a_command_that_comes_after_the_turn_was_ended_is_refused)
{
    ASSERT_NO_FATAL_FAILURE(start_two(2));
    ASSERT_NO_FATAL_FAILURE(cut_off());
    ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(1));
    std::vector<Command_result> results;
    clients[0]->set_result_handler([&results](uint32_t, const Command_result result) -> void { results.push_back(result); });
    ASSERT_NE(clients[0]->send_command(End_round_command{}), no_request);
    ASSERT_TRUE(poll_until([&results]() -> bool { return !results.empty(); }));
    EXPECT_EQ(results[0], Command_result::not_current_player);
    EXPECT_EQ(count(), 1u);
    EXPECT_EQ(clients[0]->get_view()->current_player, 1);
}

TEST_F(Turn_limit, the_limit_covers_all_rounds_of_a_turn)
{
    ASSERT_NO_FATAL_FAILURE(start_two(4)); // 12 rounds in turn 1
    ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(0));
    advance_clock(std::chrono::seconds{40});
    send_sign(*clients[0], End_round_command{}); // a player's own end of round
    ASSERT_EQ(count(), 1u);
    EXPECT_EQ(recording->commands[0].issuer, Command_issuer::player);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_turn_seconds_left().has_value() && (clients[0]->get_view()->round == 2); }));
    EXPECT_GE(clients[0]->get_turn_seconds_left().value(), 19);
    EXPECT_LE(clients[0]->get_turn_seconds_left().value(), 20);

    advance_clock(std::chrono::seconds{30}); // 70 seconds since the turn began
    ASSERT_TRUE(poll_until([this]() -> bool { return count() >= 12; }));
    ASSERT_NO_FATAL_FAILURE(wait_for_turn_of(1));
    EXPECT_EQ(count(), 12u); // 1 by the player and the 11 rounds that were left
    for (std::size_t i = 1; i < count(); ++i) {
        EXPECT_EQ(recording->commands[i].issuer, Command_issuer::host) << i;
        EXPECT_EQ(recording->commands[i].player, 0) << i;
    }
    EXPECT_EQ(clients[1]->get_view()->round, 1);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->get_turn_seconds_left().has_value(); }));
    EXPECT_GE(clients[1]->get_turn_seconds_left().value(), 59);
}

TEST_F(Turn_limit, an_away_seat_is_under_the_same_rule)
{
    ASSERT_NO_FATAL_FAILURE(start_two(2, Seat_kind::bot));
    clients[0]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(0); }));
    ASSERT_NO_FATAL_FAILURE(cut_off());
    EXPECT_EQ(recording->commands[0].issuer, Command_issuer::host);
    EXPECT_EQ(recording->commands[0].player, 0);
}

TEST_F(Turn_limit, no_limit_in_the_settings_means_no_limit)
{
    open(Host_settings{.role = Host_role::observer, .turn_limit = std::chrono::seconds{0}});
    clients.clear();
    ASSERT_NO_FATAL_FAILURE(start_two(2));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_view()->current_player == 0; }));
    advance_clock(std::chrono::minutes{30});
    host.poll(0);
    ASSERT_TRUE(poll_until([]() -> bool { return true; }));
    EXPECT_EQ(count(), 0u);
    EXPECT_FALSE(clients[0]->get_turn_seconds_left().has_value());
}

TEST_F(Turn_limit, a_human_seat_has_no_limit)
{
    ASSERT_NO_FATAL_FAILURE(join("Zero", Seat_kind::human));
    ASSERT_NO_FATAL_FAILURE(join("One", Seat_kind::agent));
    Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
    ASSERT_NO_FATAL_FAILURE(start(make_random_game_map(Start::with_city), parameters));
    advance_clock(std::chrono::minutes{30});
    for (int i = 0; i < 20; ++i) {
        host.poll(0);
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_view()->current_player == 0; }));
    EXPECT_EQ(clients[1]->get_view()->current_player, 0);
    EXPECT_FALSE(clients[0]->get_turn_seconds_left().has_value()) << "told that there is none";
}

// The host plays as player 0 and is human; the agent is player 1
TEST_F(Turn_limit, a_human_host_has_no_limit)
{
    clients.clear();
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(join("Agent", Seat_kind::agent));
    ASSERT_NO_FATAL_FAILURE(start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)));
    advance_clock(std::chrono::minutes{30});
    for (int i = 0; i < 20; ++i) {
        host.poll(0);
    }
    EXPECT_EQ(host.get_view()->current_player, 0);
    // The agent gets its turn at once when the host ends its own, and then has the limit
    std::vector<Command_result> results;
    host.set_result_handler([&results](uint32_t, const Command_result result) -> void { results.push_back(result); });
    ASSERT_NE(host.send_command(End_round_command{}), no_request);
    ASSERT_TRUE(poll_until([&results]() -> bool { return !results.empty(); }));
    EXPECT_EQ(results[0], Command_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_turn_seconds_left().has_value(); }));
    EXPECT_GE(clients[0]->get_turn_seconds_left().value(), 59);
    advance_clock(over_the_limit);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_view()->current_player == 0; }));
}

} // namespace hextiles::test
