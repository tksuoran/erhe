#include "network_game_fixture.hpp"

#include "bot_player.hpp"
#include "bot_style.hpp"
#include "continued_game.hpp"
#include "definition_hash.hpp"
#include "game_recording.hpp"
#include "random.hpp"
#include "recording_file.hpp"
#include "replay.hpp"
#include "state_hash.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

[[nodiscard]] auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream     file{path, std::ios::binary};
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream file{path, std::ios::binary};
    file << text;
}

[[nodiscard]] auto get_lines_behind_header(const std::string& text) -> std::string
{
    return text.substr(text.find('\n') + 1);
}

[[nodiscard]] auto replace_first(std::string text, const std::string& from, const std::string& to) -> std::string
{
    const std::size_t position = text.find(from);
    EXPECT_NE(position, std::string::npos) << from;
    return (position == std::string::npos) ? text : text.replace(position, from.size(), to);
}

}

// A game of "Host", "Client 1" and so on that is stopped, and goes on in another host session
class Continue : public Network_game
{
protected:
    void SetUp() override
    {
        directory = std::filesystem::temp_directory_path() / ("power_deluxe_continue_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        open(Host_settings{.recording_directory = directory});
    }

    void TearDown() override
    {
        host.close();
        std::filesystem::remove_all(directory);
    }

    void play_random(const int attempt_count)
    {
        for (int attempt = 0; (attempt < attempt_count) && (truth.winner == no_player); ++attempt) {
            ASSERT_NO_FATAL_FAILURE(play(make_random_command_of_any_kind(truth, Start::with_city, random))) << "attempt " << attempt;
        }
    }

    // What is left of a host that goes away: its file
    [[nodiscard]] auto stop() -> std::filesystem::path
    {
        const std::filesystem::path path = host.get_recording_path();
        host.close();
        clients.clear();
        sessions.assign(sessions.size(), nullptr);
        return path;
    }

    void open_continued(const std::filesystem::path& path)
    {
        std::string error;
        const std::shared_ptr<const Continued_game> game = load_continued_game(get_shared_tiles(), path, error);
        ASSERT_NE(game, nullptr) << error;
        open(Host_settings{.recording_directory = directory, .continued_game = game});
    }

    void come_back(const int player, const std::string& name, const Seat_kind kind = Seat_kind::human)
    {
        ASSERT_NO_FATAL_FAILURE(join(name, kind));
        EXPECT_EQ(clients.back()->get_player(), player);
        set_session(player, clients.back().get());
    }

    void expect_refused(const std::string& name, const Seat_kind kind, const std::vector<std::string>& free_names)
    {
        Client_session& client = add_client(name, kind);
        ASSERT_TRUE(poll_until([&client]() -> bool { return client.get_session_state() == Session_state::closed; }));
        EXPECT_EQ(client.get_refusal(), Refusal_reason::no_seat) << c_str(client.get_refusal());
        EXPECT_EQ((std::vector<std::string>{client.get_free_names().begin(), client.get_free_names().end()}), free_names);
        clients.pop_back();
    }

    [[nodiscard]] auto get_error(const std::filesystem::path& path) const -> std::string
    {
        std::string error;
        EXPECT_EQ(load_continued_game(get_shared_tiles(), path, error), nullptr);
        return error;
    }

    // The file that a program with the tiles of the fixture leaves, of a game that it has just begun; the truth is its state
    [[nodiscard]] auto write_beginning(const std::vector<Recorded_player>& players, const Map& map, const Game_parameters& parameters, const Host_role host_role, const int end_count) -> std::filesystem::path
    {
        std::vector<std::string> names;
        for (const Recorded_player& player : players) {
            names.push_back(player.name);
        }
        Game_recording recording{.header = make_recording_header(*tiles, map, parameters, players)};
        recording.header.host_role = host_role;
        EXPECT_EQ(create_game(*tiles, map, parameters, names, truth), Setup_result::ok);
        Recording_writer writer;
        EXPECT_TRUE(writer.open(directory, recording.header, tiles->get_definition_texts(), 1'750'000'000)) << writer.get_error();
        for (int i = 0; i < end_count; ++i) {
            EXPECT_EQ(execute_and_record(*tiles, truth, truth.current_player, Command_issuer::player, End_round_command{}, recording, events), Command_result::ok);
            writer.write_command(*tiles, truth, recording.commands.size(), recording.commands.back());
        }
        EXPECT_FALSE(writer.has_failed()) << writer.get_error();
        return writer.get_path();
    }

    // To the end, by the definitions of the file, which are not those of the program
    void expect_replays_to(const std::filesystem::path& path, const Game_state& state)
    {
        const Recording_result result = read_recording_file(get_shared_tiles(), path);
        ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
        EXPECT_EQ(get_definition_hash(*result.tiles), get_definition_hash(*tiles));
        Replay replay{*result.tiles, *result.recording};
        ASSERT_EQ(replay.go_to(result.recording->commands.size()), result.recording->commands.size()) << replay.get_error();
        EXPECT_EQ(get_state_hash(replay.get_state()), get_state_hash(state));
    }

    std::filesystem::path directory;
    Random                random{71};
};

TEST_F(Continue, a_game_with_other_definitions_goes_on_with_them_and_a_new_one_has_those_of_the_program)
{
    const std::shared_ptr<const Tiles> own_tiles = make_other_tiles();
    const uint64_t                     own_hash  = get_definition_hash(*own_tiles);
    const uint64_t                     hash      = get_definition_hash(get_tiles());
    ASSERT_NE(own_hash, hash);
    tiles = own_tiles;
    const std::vector<Recorded_player> players{{.name = "Host"}, {.name = "Client 1"}};
    std::filesystem::path path = write_beginning(players, make_random_game_map(Start::without_city), make_fast_parameters(5), Host_role::player, 3);
    ASSERT_NO_FATAL_FAILURE(expect_replays_to(path, truth));

    // The host and the client are programs with the shipped definitions; the truth goes on without a stop
    sessions       .resize(2);
    received_events.resize(2);
    for (int part = 0; part < 2; ++part) {
        ASSERT_NO_FATAL_FAILURE(open_continued(path));
        EXPECT_TRUE(host.has_own_definitions());
        EXPECT_EQ(get_definition_hash(*host.get_tiles()), own_hash);
        ASSERT_NO_FATAL_FAILURE(come_back(1, "Client 1"));
        EXPECT_TRUE(clients.back()->has_own_definitions());
        EXPECT_EQ(get_definition_hash(*clients.back()->get_tiles()), own_hash);
        set_session(0, &host);
        ASSERT_EQ(host.start_game(), Host_result::ok);
        ASSERT_TRUE(poll_until([this]() -> bool { return has_true_view(0) && has_true_view(1); }));
        ASSERT_NO_FATAL_FAILURE(play_random(400));
        const std::filesystem::path next_path = stop();
        ASSERT_NE(next_path, path);
        path = next_path;
        ASSERT_NO_FATAL_FAILURE(expect_replays_to(path, truth));
    }
    EXPECT_GT(command_count, 100);

    tiles = get_shared_tiles();
    open(Host_settings{.recording_directory = directory});
    EXPECT_FALSE(host.has_own_definitions());
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 1));
    EXPECT_FALSE(clients.back()->has_own_definitions());
    EXPECT_EQ(get_definition_hash(*clients.back()->get_tiles()), hash);
    ASSERT_NO_FATAL_FAILURE(play_random(50));
    ASSERT_NO_FATAL_FAILURE(expect_replays_to(stop(), truth));
}

TEST_F(Continue, bots_with_the_shipped_definitions_play_a_game_with_other_ones)
{
    tiles = make_other_tiles();
    const std::vector<Recorded_player> players{{.name = "Bot 1", .kind = Seat_kind::bot}, {.name = "Bot 2", .kind = Seat_kind::bot}};
    Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
    parameters.coastal_city_count = 0;
    const std::filesystem::path path = write_beginning(players, make_random_game_map(Start::with_city), parameters, Host_role::observer, 1);
    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    std::vector<std::unique_ptr<Bot_player>> bots;
    const auto poll_bots_until = [this, &bots](const std::function<bool()>& condition) -> bool {
        return poll_until(
            [&bots, &condition]() -> bool {
                for (const std::unique_ptr<Bot_player>& bot : bots) {
                    bot->poll(0);
                }
                return condition();
            }
        );
    };
    for (const Recorded_player& player : players) {
        bots.push_back(std::make_unique<Bot_player>(get_shared_tiles(), clock, uint64_t{7}));
        ASSERT_TRUE(bots.back()->connect("127.0.0.1", port, player.name));
        ASSERT_TRUE(poll_bots_until([&bots]() -> bool { return bots.back()->get_session().get_session_state() == Session_state::lobby; }));
        EXPECT_EQ(get_definition_hash(*bots.back()->get_session().get_tiles()), get_definition_hash(*tiles));
    }
    ASSERT_EQ(host.start_game(), Host_result::ok);
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    ASSERT_TRUE(poll_bots_until([&recording]() -> bool { return recording->commands.size() > 200; }));
    const std::filesystem::path next_path = host.get_recording_path();
    host.close();
    Replay replay{*tiles, *recording};
    ASSERT_EQ(replay.go_to(recording->commands.size()), recording->commands.size()) << replay.get_error();
    ASSERT_NO_FATAL_FAILURE(expect_replays_to(next_path, replay.get_state()));
}

class Continue_bot : public Continue, public ::testing::WithParamInterface<Style_display>
{
};

INSTANTIATE_TEST_SUITE_P(Displays, Continue_bot, ::testing::Values(Style_display::shown, Style_display::by_seed));

TEST_P(Continue_bot, keeps_its_style_and_whether_the_lobby_tells_it)
{
    Bot_player bot{get_shared_tiles(), clock, 1, Bot_style::raider, GetParam()};
    const auto join_bot = [this, &bot]() -> void {
        ASSERT_TRUE(bot.connect("127.0.0.1", port, "Robot"));
        ASSERT_TRUE(poll_until([this, &bot]() -> bool { bot.poll(0); return (host.get_lobby().player_kinds.size() == 2) && (host.get_lobby().player_kinds[1] == Seat_kind::bot) && (bot.get_session().get_lobby().player_names.size() == 2); }));
    };
    ASSERT_NO_FATAL_FAILURE(join_bot());
    const std::vector<std::string> styles{"", (GetParam() == Style_display::shown) ? "raider" : c_style_by_seed};
    EXPECT_EQ(host.get_lobby().player_styles,              styles);
    EXPECT_EQ(bot.get_session().get_lobby().player_styles, styles);
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)), Host_result::ok);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    const std::filesystem::path path = stop();
    bot.close();

    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    EXPECT_EQ(host.get_lobby().player_styles, styles) << "before the bot is back";
    ASSERT_NO_FATAL_FAILURE(join_bot());
    ASSERT_EQ(host.start_game(), Host_result::ok);
    std::string error;
    const std::shared_ptr<const Continued_game> again = load_continued_game(get_shared_tiles(), stop(), error);
    ASSERT_NE(again, nullptr) << error;
    EXPECT_EQ(again->recording.header.players[1].style, "raider");
    EXPECT_EQ(again->recording.header.players[1].style_display, GetParam());
}

TEST_F(Continue, a_game_that_was_stopped_goes_on_as_the_one_that_was_not)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 2));
    ASSERT_NO_FATAL_FAILURE(play_random(700));
    ASSERT_NE(clients[0]->send_message(0, "before"), no_request);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_messages().size() == 1; }));
    const std::filesystem::path old_path = stop();
    const std::string           old_text = read_text(old_path);

    ASSERT_NO_FATAL_FAILURE(open_continued(old_path));
    EXPECT_EQ(host.get_lobby().turn, truth.turn);
    EXPECT_EQ(host.get_lobby().player_names, (std::vector<std::string>{"Host", "Client 1", "Client 2"}));
    EXPECT_EQ(host.get_lobby().seat_states,  (std::vector<Seat_state>{Seat_state::taken, Seat_state::open, Seat_state::open}));
    EXPECT_EQ(host.get_view(), nullptr) << "the lobby shows nothing of the game";
    EXPECT_EQ(host.start_game(), Host_result::seats_are_open);
    EXPECT_EQ(host.set_game(truth.map, truth.parameters), Host_result::game_goes_on);
    ASSERT_NO_FATAL_FAILURE(come_back(2, "Client 2")); // in any order
    ASSERT_NO_FATAL_FAILURE(come_back(1, "Client 1"));
    set_session(0, &host);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return has_true_view(0) && has_true_view(1) && has_true_view(2); }));
    EXPECT_EQ(host.get_messages().size(), 1u) << "the messages are there again";
    EXPECT_EQ(clients[1]->get_messages()[0].text, "before");

    // The truth was never stopped
    ASSERT_NO_FATAL_FAILURE(play_random(700));
    ASSERT_NO_FATAL_FAILURE(end_turn());
    ASSERT_NE(clients[0]->send_message(0, "after"), no_request);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_messages().size() == 2; }));
    EXPECT_EQ(host.get_messages()[1].sender, 2);
    EXPECT_EQ(host.get_messages()[1].number, 2);
    const std::filesystem::path new_path = stop();
    EXPECT_NE(new_path, old_path);
    EXPECT_EQ(read_text(old_path), old_text) << "the old file is not touched";
    EXPECT_TRUE(get_lines_behind_header(read_text(new_path)).starts_with(get_lines_behind_header(old_text)));
    const Recording_result result = read_recording_file(get_shared_tiles(), new_path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_EQ(result.recording->commands.size(), static_cast<std::size_t>(command_count));
    Replay replay{get_tiles(), *result.recording};
    ASSERT_EQ(replay.go_to(result.recording->commands.size()), result.recording->commands.size()) << replay.get_error();
    EXPECT_EQ(get_state_hash(replay.get_state()), get_state_hash(truth));

    // And again from the new one
    std::string error;
    EXPECT_NE(load_continued_game(get_shared_tiles(), new_path, error), nullptr) << error;
}

TEST_F(Continue, only_old_names_have_a_seat)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 2));
    ASSERT_NO_FATAL_FAILURE(play_random(50));
    const std::filesystem::path path = stop();
    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    ASSERT_NO_FATAL_FAILURE(expect_refused("Mallory", Seat_kind::human, {"Client 1", "Client 2"}));
    ASSERT_NO_FATAL_FAILURE(expect_refused("Host",    Seat_kind::human, {"Client 1", "Client 2"}));
    ASSERT_NO_FATAL_FAILURE(expect_refused("Client 1", Seat_kind::bot,  {}));
    ASSERT_NO_FATAL_FAILURE(come_back(1, "Client 1"));
    ASSERT_NO_FATAL_FAILURE(expect_refused("Client 1", Seat_kind::human, {"Client 2"}));
    Client_session& ticket = add_rejoin("");
    ASSERT_TRUE(poll_until([&ticket]() -> bool { return ticket.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(ticket.get_refusal(), Refusal_reason::bad_token);
    EXPECT_EQ((std::vector<std::string>{ticket.get_free_names().begin(), ticket.get_free_names().end()}), (std::vector<std::string>{"Client 2"})); // to come back by name

    // One who leaves the lobby frees the seat
    clients[0]->close();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_lobby().seat_states[1] == Seat_state::open; }));
    EXPECT_EQ(host.get_lobby().player_names.size(), 3u);
}

TEST_F(Continue, a_dropped_seat_is_away_and_its_player_can_still_come)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 2));
    ASSERT_NO_FATAL_FAILURE(play_random(50));
    const std::filesystem::path path = stop();
    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    EXPECT_EQ(host.drop_seat(0), Host_result::seat_not_open);
    ASSERT_EQ(host.drop_seat(2), Host_result::ok);
    EXPECT_EQ(host.get_lobby().seat_states[2], Seat_state::dropped);
    ASSERT_NO_FATAL_FAILURE(come_back(1, "Client 1"));
    ASSERT_EQ(host.start_game(), Host_result::ok);
    EXPECT_TRUE(host.is_away(2));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->is_away(2) && (clients[0]->get_view() != nullptr) && !clients[0]->get_view()->own_units.empty(); }));

    Client_session& stranger = add_client("Mallory");
    ASSERT_TRUE(poll_until([&stranger]() -> bool { return stranger.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(stranger.get_refusal(), Refusal_reason::game_running);
    Client_session& no_ticket = add_rejoin("");
    ASSERT_TRUE(poll_until([&no_ticket]() -> bool { return no_ticket.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(no_ticket.get_refusal(), Refusal_reason::bad_token) << "an empty token opens no seat";
    EXPECT_EQ((std::vector<std::string>{no_ticket.get_free_names().begin(), no_ticket.get_free_names().end()}), (std::vector<std::string>{"Client 2"}));

    Client_session& late = add_client("Client 2");
    ASSERT_TRUE(poll_until([this, &late]() -> bool { return !host.is_away(2) && (late.get_view() != nullptr) && !late.get_view()->own_units.empty(); }));
    EXPECT_EQ(late.get_player(), 2);
    set_session(2, &late);
    set_session(0, &host);
    set_session(1, clients[0].get());
    ASSERT_TRUE(poll_until([this]() -> bool { return has_true_view(0) && has_true_view(1) && has_true_view(2); }));
    ASSERT_NO_FATAL_FAILURE(end_turn());

    // With a place of its own it comes back with the token only
    late.close();
    set_session(2, nullptr);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(2); }));
    Client_session& again = add_client("Client 2");
    ASSERT_TRUE(poll_until([&again]() -> bool { return again.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(again.get_refusal(), Refusal_reason::game_running);
    EXPECT_EQ(host.resign_away_player(2), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_view()->players[2].eliminated; }));
}

TEST_F(Continue, one_who_is_out_is_not_waited_for)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 2));
    ASSERT_NO_FATAL_FAILURE(play(1, Resign_command{}));
    const std::filesystem::path path = stop();
    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    EXPECT_EQ(host.get_lobby().seat_states, (std::vector<Seat_state>{Seat_state::taken, Seat_state::dropped, Seat_state::open}));
}

TEST_F(Continue, the_files_that_can_not_go_on)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 1));
    ASSERT_NO_FATAL_FAILURE(end_turn());
    const std::filesystem::path path = host.get_recording_path();
    EXPECT_NE(get_error(path).find("still being played"), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(play(1, Resign_command{}));
    static_cast<void>(stop());
    EXPECT_EQ(get_error(path), "The game is over: Host has won it");
    const std::string text = read_text(path);
    write_text(path, text.substr(0, text.rfind("{", text.size() - 3))); // without the line that tells the end
    EXPECT_EQ(get_error(path), "The game is over: Host has won it") << "the state tells it";
    write_text(path, replace_first(text, "\"rules_version\":" + std::to_string(rules_version) + ",", "\"rules_version\":1,"));
    EXPECT_NE(get_error(path).find("version 1 of the rules"), std::string::npos);
    const std::size_t hash = text.find("\"state_hash\":") + 13;
    write_text(path, text.substr(0, hash) + "1" + text.substr(text.find_first_not_of("0123456789", hash)));
    EXPECT_NE(get_error(path).find("is not the one of the recording"), std::string::npos) << get_error(path);
    EXPECT_FALSE(get_error(directory / "none.jsonl").empty());
}

// The host writes a command before anyone is told what it did, so a cut line is a command that nobody saw
TEST_F(Continue, a_cut_last_line_is_played_again)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(5), 1));
    ASSERT_NO_FATAL_FAILURE(play(Set_production_command{.city = host.get_view()->own_units.front().id, .type = infantry_unit_type}));
    const std::filesystem::path path = host.get_recording_path();
    const Game_state            before = truth;
    const std::string           whole  = read_text(path);
    ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
    static_cast<void>(stop());
    write_text(path, read_text(path).substr(0, whole.size() + 20));
    std::string error;
    const std::shared_ptr<const Continued_game> game = load_continued_game(get_shared_tiles(), path, error);
    ASSERT_NE(game, nullptr) << error;
    EXPECT_TRUE(game->state == before);
    EXPECT_EQ(game->lines, get_lines_behind_header(whole));
}

class Continue_observed : public Continue
{
protected:
    void SetUp() override
    {
        directory = std::filesystem::temp_directory_path() / ("power_deluxe_observed_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        open(Host_settings{.role = Host_role::observer, .recording_directory = directory});
    }

    [[nodiscard]] auto record(const std::vector<Seat_kind>& kinds) -> std::filesystem::path
    {
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            join("Player " + std::to_string(i + 1), kinds[i]);
        }
        start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city));
        sessions.resize(kinds.size());
        return stop();
    }

    void continue_with(const std::filesystem::path& path, const std::vector<Seat_kind>& kinds)
    {
        ASSERT_NO_FATAL_FAILURE(open_continued(path));
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            ASSERT_NO_FATAL_FAILURE(join("Player " + std::to_string(i + 1), kinds[i]));
        }
        ASSERT_EQ(host.start_game(), Host_result::ok);
    }
};

TEST_F(Continue_observed, the_host_observes_again_and_watches_agents)
{
    const std::filesystem::path path = record({Seat_kind::agent, Seat_kind::bot});
    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    EXPECT_EQ(host.get_lobby().host_role, Host_role::observer);
    EXPECT_EQ(host.get_player(), no_player);
    ASSERT_NO_FATAL_FAILURE(expect_refused("Player 2", Seat_kind::agent, {"Player 1"})); // a bot plays there
    ASSERT_NO_FATAL_FAILURE(join("Player 1", Seat_kind::agent));
    ASSERT_NO_FATAL_FAILURE(join("Player 2", Seat_kind::bot));
    EXPECT_EQ(host.get_live_recording(), nullptr) << "not in the lobby";
    ASSERT_EQ(host.start_game(), Host_result::ok);
    EXPECT_NE(host.get_live_recording(), nullptr);
}

// The gate: a human who played, or who plays now, closes it
TEST_F(Continue_observed, the_gate_stays_closed_for_the_seat_of_a_human)
{
    const std::filesystem::path path = record({Seat_kind::human, Seat_kind::agent});
    ASSERT_NO_FATAL_FAILURE(continue_with(path, {Seat_kind::human, Seat_kind::agent}));
    EXPECT_EQ(host.get_lobby().host_role, Host_role::observer) << "the file tells it, though the first player is a human";
    EXPECT_EQ(host.get_view(), nullptr);
    EXPECT_EQ(host.get_live_recording(), nullptr);
    static_cast<void>(stop());
    ASSERT_NO_FATAL_FAILURE(continue_with(path, {Seat_kind::agent, Seat_kind::agent}));
    EXPECT_EQ(host.get_lobby().player_kinds[0], Seat_kind::human) << "an agent in the seat of a human opens nothing";
    EXPECT_EQ(host.get_live_recording(), nullptr);
    const std::filesystem::path second = stop();
    ASSERT_NO_FATAL_FAILURE(continue_with(second, {Seat_kind::agent, Seat_kind::agent}));
    EXPECT_EQ(host.get_live_recording(), nullptr) << "nor the next time";
}

TEST_F(Continue_observed, a_human_in_the_seat_of_an_agent_closes_the_gate_and_can_not_come_late)
{
    const std::filesystem::path path = record({Seat_kind::agent, Seat_kind::agent});
    ASSERT_NO_FATAL_FAILURE(continue_with(path, {Seat_kind::agent, Seat_kind::human}));
    EXPECT_EQ(host.get_live_recording(), nullptr);
    static_cast<void>(stop());

    ASSERT_NO_FATAL_FAILURE(open_continued(path));
    ASSERT_NO_FATAL_FAILURE(join("Player 1", Seat_kind::agent));
    ASSERT_EQ(host.drop_seat(1), Host_result::ok);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    ASSERT_NE(host.get_live_recording(), nullptr);
    Client_session& human = add_client("Player 2", Seat_kind::human);
    ASSERT_TRUE(poll_until([&human]() -> bool { return human.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(human.get_refusal(), Refusal_reason::game_running) << "the host sees the whole game";
    Client_session& agent = add_client("Player 2", Seat_kind::agent);
    ASSERT_TRUE(poll_until([&agent]() -> bool { return agent.get_view() != nullptr; }));
    EXPECT_NE(host.get_live_recording(), nullptr);
}

// The recordings of real games, as in Recorded_games; they are only read
TEST(Recorded_games, those_without_a_winner_can_go_on)
{
    const char* const recordings = std::getenv("ERHE_POWER_DELUXE_RECORDINGS");
    if (recordings == nullptr) {
        GTEST_SKIP() << "ERHE_POWER_DELUXE_RECORDINGS is not set";
    }
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{recordings}) {
        std::string error;
        const std::shared_ptr<const Continued_game> game = load_continued_game(get_shared_tiles(), entry.path(), error);
        EXPECT_EQ(game != nullptr, error.empty());
        GTEST_LOG_(INFO) << entry.path().filename() << ": " << (game ? "goes on in turn " + std::to_string(game->state.turn) : error);
    }
}

} // namespace power_deluxe::test
