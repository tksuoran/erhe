#include "session_fixture.hpp"

#include "bot_player.hpp"
#include "game_recording.hpp"
#include "replay.hpp"
#include "state_hash.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

constexpr std::chrono::seconds game_timeout{60}; // a whole game of bots

[[nodiscard]] auto make_bot_parameters(const uint64_t seed, const int player_count) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.land_city_count    = 3 + player_count;
    parameters.coastal_city_count = 0;
    return parameters;
}

[[nodiscard]] auto decode_all(const std::vector<std::string>& texts) -> std::vector<Host_message>
{
    std::vector<Host_message> messages;
    for (const std::string& text : texts) {
        messages.push_back(decode_host_message(text).value());
    }
    return messages;
}

}

// The host has no seat; its client i is player i
class Observer : public Session_fixture
{
protected:
    void SetUp() override
    {
        open(Host_settings{.role = Host_role::observer});
    }

    void join_all(const std::vector<Seat_kind>& kinds)
    {
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(join("Player " + std::to_string(i), kinds[i]));
        }
    }

    void start_small()
    {
        start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city));
    }

    [[nodiscard]] auto poll_bots_until(const std::function<bool()>& condition) -> bool
    {
        return poll_until(
            [this, &condition]() -> bool {
                for (const std::unique_ptr<Bot_player>& bot : bots) {
                    bot->poll(0);
                }
                return condition();
            },
            game_timeout
        );
    }

    void play_bots(const int bot_count, const Enemy_health enemy_health = Enemy_health::hidden)
    {
        for (int i = 0; i < bot_count; ++i) {
            bots.push_back(std::make_unique<Bot_player>(get_shared_tiles(), uint64_t{7}));
            ASSERT_TRUE(bots.back()->connect("127.0.0.1", port, "Bot " + std::to_string(i)));
            ASSERT_TRUE(poll_bots_until([this]() -> bool { return bots.back()->get_session().get_session_state() == Session_state::lobby; }));
        }
        Game_parameters parameters = make_bot_parameters(1, bot_count);
        parameters.enemy_health = enemy_health;
        ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), parameters), Host_result::ok);
        ASSERT_EQ(host.start_game(), Host_result::ok);
        const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
        ASSERT_NE(recording, nullptr);
        Replay live{get_tiles(), *recording}; // follows the game as it goes on
        ASSERT_TRUE(
            poll_bots_until(
                [this, &live, &recording]() -> bool {
                    static_cast<void>(live.go_to(recording->commands.size()));
                    return std::all_of(
                        bots.begin(),
                        bots.end(),
                        [](const std::unique_ptr<Bot_player>& bot) -> bool {
                            const Player_view* const view = bot->get_session().get_view();
                            return (view != nullptr) && (view->winner != no_player);
                        }
                    );
                }
            )
        ) << "no winner after " << recording->commands.size() << " commands";
        EXPECT_TRUE(live.get_error().empty()) << live.get_error();
        EXPECT_EQ(live.get_position(), recording->commands.size());

        // The host is the same after the game, and its last state hash is that of a replay from the start
        EXPECT_EQ(host.get_live_recording(), recording);
        Replay replay{get_tiles(), *recording};
        ASSERT_EQ(replay.go_to(recording->commands.size()), recording->commands.size()) << replay.get_error();
        ASSERT_TRUE(recording->commands.back().state_hash.has_value());
        EXPECT_EQ(get_state_hash(replay.get_state()), recording->commands.back().state_hash.value());
        GTEST_LOG_(INFO) << bot_count << " bots: winner " << replay.get_state().winner << " in turn " << replay.get_state().turn << ", "
                         << recording->commands.size() << " commands";
        Player_view expected;
        for (int player = 0; player < bot_count; ++player) {
            const Player_view& view = *bots[static_cast<std::size_t>(player)]->get_session().get_view();
            make_player_view(get_tiles(), replay.get_state(), player, {}, expected);
            expected.events = view.events;
            EXPECT_TRUE(view == expected) << "player " << player;
            EXPECT_EQ(recording->header.players[static_cast<std::size_t>(player)].kind, Seat_kind::bot);
        }
        for (const Recorded_command& command : recording->commands) {
            EXPECT_EQ(command.issuer, Command_issuer::player);
        }
    }

    std::vector<std::unique_ptr<Bot_player>> bots;
};

TEST_F(Observer, two_bots_play_to_a_winner_and_the_recording_replays)
{
    play_bots(2);
}

// The clients check the hit points of every enemy in sight (apply_view_update())
TEST_F(Observer, two_bots_that_see_the_health_of_enemies_play_to_a_winner_and_the_recording_replays)
{
    play_bots(2, Enemy_health::shown);
}

TEST_F(Observer, four_bots_play_to_a_winner_and_the_recording_replays)
{
    play_bots(4);
}

TEST_F(Observer, a_bot_that_lost_its_connection_rejoins_and_the_game_goes_on)
{
    for (int i = 0; i < 2; ++i) {
        bots.push_back(std::make_unique<Bot_player>(get_shared_tiles(), uint64_t{7}));
        ASSERT_TRUE(bots.back()->connect("127.0.0.1", port, "Bot " + std::to_string(i)));
        ASSERT_TRUE(poll_bots_until([this]() -> bool { return bots.back()->get_session().get_session_state() == Session_state::lobby; }));
    }
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_bot_parameters(1, 2)), Host_result::ok);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    ASSERT_TRUE(poll_bots_until([&recording]() -> bool { return recording->commands.size() >= 30; }));

    // The connection is gone as it is when the process stands still for too long; the bot comes back with its token, as Game does
    const std::string token  = bots[0]->get_session().get_token();
    const int         player = bots[0]->get_session().get_player();
    ASSERT_FALSE(token.empty());
    bots[0]->close();
    ASSERT_TRUE(poll_bots_until([this, player]() -> bool { return host.is_away(player); }));
    const std::size_t commands_when_lost = recording->commands.size();
    ASSERT_TRUE(bots[0]->rejoin("127.0.0.1", port, token));
    ASSERT_TRUE(
        poll_bots_until(
            [this, player]() -> bool {
                const Player_view* const view = bots[0]->get_session().get_view();
                return !host.is_away(player) && (bots[0]->get_session().get_session_state() == Session_state::playing) && (view != nullptr) && !view->own_units.empty();
            }
        )
    );
    EXPECT_EQ(bots[0]->get_session().get_player(), player);
    ASSERT_TRUE(
        poll_bots_until(
            [this]() -> bool {
                return std::all_of(
                    bots.begin(), bots.end(),
                    [](const std::unique_ptr<Bot_player>& bot) -> bool {
                        const Player_view* const view = bot->get_session().get_view();
                        return (view != nullptr) && (view->winner != no_player);
                    }
                );
            }
        )
    ) << recording->commands.size() << " commands";
    const bool has_played_again = std::any_of(
        recording->commands.begin() + static_cast<std::ptrdiff_t>(commands_when_lost), recording->commands.end(),
        [player](const Recorded_command& command) -> bool { return command.player == player; }
    );
    EXPECT_TRUE(has_played_again);
    for (const Recorded_command& command : recording->commands) {
        EXPECT_EQ(command.issuer, Command_issuer::player) << "the host did not take its turns";
    }
    Replay replay{get_tiles(), *recording};
    EXPECT_EQ(replay.go_to(recording->commands.size()), recording->commands.size()) << replay.get_error();
}

TEST_F(Observer, the_host_has_no_player)
{
    ASSERT_EQ(host.get_player(), no_player);
    EXPECT_TRUE(host.get_lobby().player_names.empty());
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::agent}));
    EXPECT_EQ(clients[0]->get_player(), 0);
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)), Host_result::ok);
    EXPECT_EQ(host.start_game(), Host_result::setup_failed); // one player is not enough
    EXPECT_EQ(host.get_setup_result(), Setup_result::bad_player_count);

    // The place of the first player is free again when it leaves
    ASSERT_NO_FATAL_FAILURE(join("Host", Seat_kind::bot)); // nobody else has the name
    clients[0]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->get_player() == 0; }));
    ASSERT_NO_FATAL_FAILURE(join("Last", Seat_kind::agent));
    ASSERT_NO_FATAL_FAILURE(start_small());
    EXPECT_EQ(host.get_player(), no_player);
    EXPECT_EQ(host.get_view(), nullptr);
    EXPECT_EQ(host.send_command(End_round_command{}), no_request);
    EXPECT_EQ(clients[1]->get_view()->players.size(), 2u);
}

TEST_F(Observer, kinds_and_the_role_reach_every_lobby_and_the_game)
{
    const std::vector<Seat_kind> kinds{Seat_kind::agent, Seat_kind::human, Seat_kind::bot};
    ASSERT_NO_FATAL_FAILURE(join_all(kinds));
    const auto is_told = [this, &kinds](const Session& session) -> bool {
        const Lobby_state& lobby = session.get_lobby();
        return (lobby.player_kinds == kinds) && (lobby.host_role == Host_role::observer) && (lobby.player_names == host.get_lobby().player_names);
    };
    EXPECT_TRUE(is_told(host));
    EXPECT_TRUE(poll_until([this, &is_told]() -> bool { return is_told(*clients[0]) && is_told(*clients[1]) && is_told(*clients[2]); }));

    ASSERT_NO_FATAL_FAILURE(start_small());
    Client_session& back = add_rejoin(clients[0]->get_token());
    ASSERT_TRUE(poll_until([&back]() -> bool { return (back.get_view() != nullptr) && !back.get_view()->own_units.empty(); }));
    EXPECT_TRUE(is_told(back));

    // A host that plays is human
    clients.clear();
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(join("Bot", Seat_kind::bot));
    EXPECT_EQ(clients[0]->get_lobby().host_role, Host_role::player);
    EXPECT_EQ(clients[0]->get_lobby().player_kinds, (std::vector<Seat_kind>{Seat_kind::human, Seat_kind::bot}));
}

TEST_F(Observer, the_gate_is_open_only_for_an_observer_in_a_game_without_humans)
{
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::agent, Seat_kind::bot}));
    EXPECT_EQ(host.get_live_recording(), nullptr) << "before the map is chosen";
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)), Host_result::ok);
    EXPECT_EQ(host.get_live_recording(), nullptr) << "before the start";
    ASSERT_NO_FATAL_FAILURE(start_small());
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    EXPECT_EQ(recording->header.players[0].kind, Seat_kind::agent);

    host.close();
    EXPECT_EQ(host.get_live_recording(), nullptr) << "after the host has closed the game";

    // Who follows the recording of a game keeps it
    const Game_recording before = *recording;
    clients.clear();
    open(Host_settings{.role = Host_role::observer});
    EXPECT_EQ(host.get_live_recording(), nullptr) << "in the next lobby";
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::bot, Seat_kind::bot}));
    ASSERT_NO_FATAL_FAILURE(start_small());
    EXPECT_NE(host.get_live_recording(), nullptr);
    EXPECT_NE(host.get_live_recording(), recording);
    EXPECT_TRUE(*recording == before);
}

TEST_F(Observer, the_gate_is_closed_with_one_human)
{
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::bot, Seat_kind::agent, Seat_kind::human}));
    ASSERT_NO_FATAL_FAILURE(start_small());
    EXPECT_EQ(host.get_live_recording(), nullptr);

    // What every player knows is left
    const Public_status status = host.get_public_status();
    EXPECT_EQ(status.turn,           clients[2]->get_view()->turn);
    EXPECT_EQ(status.current_player, clients[2]->get_view()->current_player);
    EXPECT_EQ(status.winner,         no_player);
    EXPECT_FALSE(status.eliminated[2]);

    // Also when the human is away or out
    clients[2]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(2); }));
    EXPECT_EQ(host.get_live_recording(), nullptr);
    ASSERT_EQ(host.resign_away_player(2), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_view()->players[2].eliminated; }));
    EXPECT_TRUE(host.get_public_status().eliminated[2]);
    EXPECT_EQ(host.get_live_recording(), nullptr);
}

TEST_F(Observer, the_gate_is_closed_for_a_host_that_plays)
{
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::bot, Seat_kind::bot}));
    ASSERT_NO_FATAL_FAILURE(start_small());
    EXPECT_EQ(host.get_live_recording(), nullptr);
}

TEST_F(Observer, a_player_comes_back_and_one_who_does_not_is_resigned)
{
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::agent, Seat_kind::agent}));
    ASSERT_NO_FATAL_FAILURE(start_small());
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);

    // Player 0, whose turn it is
    const std::string token = clients[0]->get_token();
    clients[0]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(0) && clients[1]->is_away(0); }));
    Client_session& back = add_rejoin("");
    ASSERT_TRUE(poll_until([&back]() -> bool { return back.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(back.get_refusal(), Refusal_reason::bad_token);
    ASSERT_TRUE(back.rejoin("127.0.0.1", port, token));
    ASSERT_TRUE(poll_until([this, &back]() -> bool { return !clients[1]->is_away(0) && (back.get_view() != nullptr) && !back.get_view()->own_units.empty(); }));
    EXPECT_EQ(back.get_player(), 0);
    ASSERT_NE(back.send_command(End_round_command{}), no_request);
    ASSERT_TRUE(poll_until([&recording]() -> bool { return recording->commands.size() == 1; }));
    EXPECT_EQ(recording->commands[0].issuer, Command_issuer::player);

    EXPECT_EQ(host.resign_away_player(0), Host_result::player_not_away);
    back.close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(0); }));
    ASSERT_EQ(host.resign_away_player(0), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->get_view()->winner == 1; }));
    ASSERT_EQ(recording->commands.size(), 2u);
    EXPECT_EQ(recording->commands[1].player, 0);
    EXPECT_EQ(recording->commands[1].issuer, Command_issuer::host);
    EXPECT_EQ(host.get_live_recording(), recording) << "the end of the game can be watched";
    Replay replay{get_tiles(), *recording};
    EXPECT_EQ(replay.go_to(2), 2u) << replay.get_error();
    EXPECT_EQ(replay.get_state().winner, 1);
}

TEST_F(Observer, a_note_reaches_the_recording_and_no_player)
{
    ASSERT_NO_FATAL_FAILURE(join("Ann", Seat_kind::agent));
    EXPECT_FALSE(clients[0]->send_note("Hello")) << "in the lobby";
    Raw_client& raw_client = add_raw();
    raw_client.send(encode(make_join("Bob", Seat_kind::agent)));
    ASSERT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.received.size() >= 2; })); // welcome and lobby
    ASSERT_NO_FATAL_FAILURE(start_small());
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    std::size_t told_count = 0;
    host.set_recording_handler(
        [&told_count, &recording]() -> void {
            ++told_count;
            EXPECT_EQ(told_count, recording->commands.size() + recording->notes.size());
        }
    );

    EXPECT_FALSE(clients[0]->send_note(""));
    EXPECT_FALSE(clients[0]->send_note(std::string(max_note_length + 1, 'x')));
    const std::string secret = "SECRET \"plan\"\nto win";
    ASSERT_TRUE(clients[0]->send_note(secret));
    ASSERT_NE(clients[0]->send_command(End_round_command{}), no_request);
    ASSERT_TRUE(clients[0]->send_note("later"));
    ASSERT_TRUE(poll_until([&recording]() -> bool { return recording->notes.size() == 2; }));
    EXPECT_EQ(recording->notes[0], (Recorded_note{.player = 0, .position = 0, .text = secret}));
    EXPECT_EQ(recording->notes[1], (Recorded_note{.player = 0, .position = 1, .text = "later"}));

    // After the game too, also from the one who is out
    raw_client.send(encode(Command_message{.request = 1, .command = Resign_command{}}));
    raw_client.send(encode(Note_message{.text = "The fighters are too strong"}));
    ASSERT_TRUE(poll_until([this, &recording]() -> bool { return (clients[0]->get_view()->winner == 0) && (recording->notes.size() == 3); }));
    EXPECT_EQ(recording->notes[2], (Recorded_note{.player = 1, .position = 2, .text = "The fighters are too strong"}));
    ASSERT_TRUE(clients[0]->send_note("Well played"));
    ASSERT_TRUE(poll_until([&recording]() -> bool { return recording->notes.size() == 4; }));
    EXPECT_EQ(told_count, recording->commands.size() + 4) << "once for each command and note";

    // Bob has the result of its command, so everything from before it as well
    ASSERT_TRUE(
        poll_until(
            [&raw_client]() -> bool {
                const std::vector<Host_message> messages = decode_all(raw_client.received);
                return std::any_of(messages.begin(), messages.end(), [](const Host_message& message) -> bool { return std::holds_alternative<Result_message>(message); });
            }
        )
    );
    for (const std::string& text : raw_client.received) {
        EXPECT_EQ(text.find("SECRET"), std::string::npos) << text;
        EXPECT_EQ(text.find("later"),  std::string::npos) << text;
    }

    Game_recording without_notes = *recording;
    without_notes.notes.clear();
    Replay with   {get_tiles(), *recording};
    Replay without{get_tiles(), without_notes};
    EXPECT_EQ(with.go_to(2),    2u) << with.get_error();
    EXPECT_EQ(without.go_to(2), 2u) << without.get_error();
    EXPECT_TRUE(with.get_state() == without.get_state());
}

TEST_F(Observer, the_notes_of_one_player_are_limited)
{
    ASSERT_NO_FATAL_FAILURE(join_all({Seat_kind::agent, Seat_kind::agent}));
    ASSERT_NO_FATAL_FAILURE(start_small());
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    std::size_t last_count = 0;
    for (int i = 0; i < (max_note_count + 10); ++i) {
        ASSERT_TRUE(clients[0]->send_note("note " + std::to_string(i)));
        last_count = std::min(last_count + 1, static_cast<std::size_t>(max_note_count));
        ASSERT_TRUE(poll_until([&recording, last_count]() -> bool { return recording->notes.size() >= last_count; }));
    }
    // The others and the commands of the writer are not affected. This command follows the notes that are dropped.
    ASSERT_TRUE(clients[1]->send_note("mine"));
    ASSERT_NE(clients[0]->send_command(End_round_command{}), no_request);
    ASSERT_TRUE(poll_until([&recording]() -> bool { return (recording->commands.size() == 1) && (recording->notes.back().player == 1); }));
    EXPECT_EQ(recording->notes.size(), static_cast<std::size_t>(max_note_count) + 1);
}

} // namespace hextiles::test
