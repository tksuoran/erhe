#include "game_fixture.hpp"
#include "random_game.hpp"

#include "game_recording.hpp"
#include "replay.hpp"
#include "state_hash.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hextiles::test {

namespace {

constexpr int attempt_count = 40000;

[[nodiscard]] auto make_start(const uint64_t seed, const int player_count, const Start start, Game_recording& out_recording) -> Game_state
{
    std::vector<Recorded_player> players;
    std::vector<std::string>     names;
    for (int player = 0; player < player_count; ++player) {
        names.push_back("Bot " + std::to_string(player));
        players.push_back(Recorded_player{.name = names.back(), .kind = Seat_kind::bot});
    }
    const Map             map        = make_random_game_map(start);
    const Game_parameters parameters = make_random_game_parameters(seed, start);
    out_recording = Game_recording{.header = make_recording_header(get_tiles(), map, parameters, players)};
    Game_state state;
    EXPECT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    return state;
}

// Calls on_command() after each accepted command
template <typename F>
void play(const uint64_t seed, const int attempts, const Start start, Game_state& state, Game_recording& recording, const F& on_command)
{
    Random                  random{seed + 1000};
    std::vector<Game_event> events;
    for (int attempt = 0; (attempt < attempts) && (state.winner == no_player); ++attempt) {
        const Game_command   command = make_random_command_of_any_kind(state, start, random);
        const std::size_t    count   = recording.commands.size();
        const Command_result result  = execute_and_record(
            get_tiles(), state, state.current_player, Command_issuer::player, command, recording, events
        );
        ASSERT_EQ(recording.commands.size(), count + ((result == Command_result::ok) ? 1u : 0u));
        if (result == Command_result::ok) {
            on_command();
            if (testing::Test::HasFatalFailure()) {
                return;
            }
        }
    }
}

void play(const uint64_t seed, const int attempts, const Start start, Game_state& state, Game_recording& recording)
{
    play(seed, attempts, start, state, recording, []() -> void {});
}

// A game that starts from its header and has a winner or many commands
class Recorded_game
{
public:
    explicit Recorded_game(const uint64_t seed)
    {
        Game_state state = make_start(seed, 3, Start::with_city, recording);
        hashes.push_back(get_state_hash(state));
        states.emplace(0, state);
        play(
            seed, 8000, Start::with_city, state, recording,
            [this, &state]() -> void {
                const std::size_t position = recording.commands.size();
                hashes.push_back(get_state_hash(state));
                if ((position % 25) == 0) {
                    states.emplace(position, state);
                }
            }
        );
        states.insert_or_assign(recording.commands.size(), state);
    }

    Game_recording                    recording;
    std::vector<uint64_t>             hashes; // of every position
    std::map<std::size_t, Game_state> states; // of some positions
};

template <typename T>
void shuffle(std::vector<T>& items, Random& random)
{
    for (std::size_t i = items.size(); i > 1; --i) {
        std::swap(items[i - 1], items[static_cast<std::size_t>(random.uniform(static_cast<int>(i)))]);
    }
}

// The recording replays to the position and no farther, where its state is the one of the game
void expect_end(const Recorded_game& game, const Game_recording& recording, const std::size_t position)
{
    Replay replay{get_tiles(), recording, Replay_settings{.keyframe_interval = 16}};
    EXPECT_TRUE(replay.get_error().empty());
    EXPECT_EQ(replay.go_to(recording.commands.size()), position);
    EXPECT_EQ(replay.get_position(),                   position);
    EXPECT_EQ(replay.get_end(),                        position);
    EXPECT_EQ(replay.get_index().size(),               position);
    EXPECT_EQ(get_state_hash(replay.get_state()),      game.hashes[position]);
    EXPECT_NE(replay.get_error().find("command " + std::to_string(position + 1) + " of"), std::string::npos) << replay.get_error();
    EXPECT_EQ(replay.go_to(position / 2),              position / 2);
    EXPECT_EQ(get_state_hash(replay.get_state()),      game.hashes[position / 2]);
    EXPECT_EQ(replay.go_to(position + 1),              position);
    EXPECT_EQ(get_state_hash(replay.get_state()),      game.hashes[position]);
}

void expect_refused(const Game_recording& recording, const std::string& reason)
{
    Replay replay{get_tiles(), recording};
    EXPECT_FALSE(replay.has_game());
    EXPECT_NE(replay.get_error().find(reason), std::string::npos) << replay.get_error();
    EXPECT_EQ(replay.get_end(), 0u);
    EXPECT_EQ(replay.go_to(5),  0u);
    EXPECT_TRUE(replay.get_events().empty());
    EXPECT_TRUE(replay.get_index().empty());
    EXPECT_TRUE(replay.get_state() == Game_state{});
}

}

TEST(Replay, follows_random_games_with_the_same_state_after_every_command)
{
    std::size_t command_count = 0;
    int         winner_count  = 0;
    for (const Start start : {Start::with_city, Start::without_city}) {
        for (int player_count = 2; player_count <= 4; ++player_count) {
            const uint64_t   seed        = uint64_t{10} + static_cast<uint64_t>(player_count);
            const Game_state start_state = make_random_game_state(seed, player_count, start);
            Game_state       state       = start_state;
            Game_recording   recording;
            Replay           replay{get_tiles(), recording, start_state};
            play(
                seed, attempt_count, start, state, recording,
                [&state, &recording, &replay]() -> void {
                    const std::size_t count = recording.commands.size();
                    ASSERT_EQ(replay.get_end(),    count);
                    ASSERT_EQ(replay.go_to(count), count) << replay.get_error();
                    ASSERT_TRUE(replay.get_state() == state) << "command " << count;
                }
            );
            ASSERT_FALSE(HasFatalFailure());
            command_count += recording.commands.size();
            winner_count  += (state.winner != no_player) ? 1 : 0;
            if (state.winner != no_player) {
                EXPECT_TRUE(recording.commands.back().state_hash.has_value());
                EXPECT_TRUE(replay.get_index().back().has_event(Event_type::game_won));
            }
        }
    }
    EXPECT_GT(command_count, 5000u);
    EXPECT_GT(winner_count,  0);
}

TEST(Replay, a_game_is_made_again_from_its_header)
{
    const Recorded_game game{1};
    Replay              replay{get_tiles(), game.recording};
    ASSERT_TRUE(replay.has_game());
    for (std::size_t position = 0; position <= game.recording.commands.size(); ++position) {
        ASSERT_EQ(replay.go_to(position), position) << replay.get_error();
        ASSERT_EQ(get_state_hash(replay.get_state()), game.hashes[position]) << "position " << position;
        const std::map<std::size_t, Game_state>::const_iterator i = game.states.find(position);
        ASSERT_TRUE((i == game.states.end()) || (replay.get_state() == i->second)) << "position " << position;
    }
    const Recorded_game same_game{1};
    EXPECT_TRUE(same_game.recording == game.recording);
}

TEST(Replay, seeks_in_any_order)
{
    const Recorded_game      game{2};
    std::vector<std::size_t> positions;
    for (const std::pair<const std::size_t, Game_state>& item : game.states) {
        positions.push_back(item.first);
    }
    ASSERT_GT(positions.size(), 40u);
    Random random{5};
    // The default, keyframes that are thinned out many times, also to an odd count, and one for each command
    for (const Replay_settings& settings : {
        Replay_settings{},
        Replay_settings{.keyframe_interval = 4, .max_keyframe_count = 5},
        Replay_settings{.keyframe_interval = 1, .max_keyframe_count = 2},
        Replay_settings{.keyframe_interval = 1, .max_keyframe_count = 100000}
    }) {
        shuffle(positions, random);
        Replay replay{get_tiles(), game.recording, settings};
        for (const std::size_t position : positions) {
            ASSERT_EQ(replay.go_to(position), position) << replay.get_error();
            ASSERT_EQ(replay.get_position(),  position);
            ASSERT_TRUE(replay.get_state() == game.states.at(position)) << "position " << position;
            const std::vector<Game_event> events = (position > 0) ? game.recording.commands[position - 1].events : std::vector<Game_event>{};
            ASSERT_TRUE(std::equal(events.begin(), events.end(), replay.get_events().begin(), replay.get_events().end()));
        }
        EXPECT_EQ(replay.go_to(std::numeric_limits<std::size_t>::max()), game.recording.commands.size());
        EXPECT_EQ(replay.get_index().size(), game.recording.commands.size());
    }
}

TEST(Replay, the_index_tells_when_each_command_was_given)
{
    const Recorded_game game{3};
    Replay              replay{get_tiles(), game.recording};
    Replay              stepping_replay{get_tiles(), game.recording};
    const std::size_t   count = replay.go_to(game.recording.commands.size());
    ASSERT_EQ(count, game.recording.commands.size());
    ASSERT_EQ(replay.go_to(count / 3), count / 3); // keeps the index
    ASSERT_EQ(replay.get_index().size(), count);
    for (std::size_t i = 0; i < count; ++i) {
        const Replay_index_entry&      entry  = replay.get_index()[i];
        const std::vector<Game_event>& events = game.recording.commands[i].events;
        ASSERT_EQ(stepping_replay.go_to(i), i);
        ASSERT_EQ(entry.turn,           stepping_replay.get_state().turn);
        ASSERT_EQ(entry.round,          stepping_replay.get_state().round);
        ASSERT_EQ(entry.current_player, stepping_replay.get_state().current_player);
        for (uint32_t type = 0; type <= static_cast<uint32_t>(Event_type::game_won); ++type) {
            const Event_type event_type = static_cast<Event_type>(type);
            const bool       has_event  = std::any_of(
                events.begin(), events.end(), [event_type](const Game_event& event) -> bool { return event.type == event_type; }
            );
            ASSERT_EQ(entry.has_event(event_type), has_event);
        }
        const bool is_turn_end = (i + 1 < count) && (replay.get_index()[i + 1].turn != entry.turn);
        ASSERT_TRUE(!is_turn_end || game.recording.commands[i].state_hash.has_value()) << "command " << i;
    }
}

TEST(Replay, ends_at_a_changed_command)
{
    const Recorded_game game{4};
    const std::size_t   count = game.recording.commands.size();
    ASSERT_GT(count, 200u);
    const unit_id_t             bad_unit = 1000000;
    const Tile_coordinate       bad_place{-1, 30000};
    const std::vector<Game_command> bad_commands{
        Move_command{.unit = bad_unit, .target = Tile_coordinate{1, 1}},
        Move_command{.unit = 1, .target = bad_place},
        Move_command{},
        Set_production_command{.city = 1, .type = -1},
        Set_production_command{.city = 1, .type = std::numeric_limits<int>::max()},
        Set_production_command{.city = bad_unit},
        Capture_command{.unit = bad_unit},
        Rename_city_command{.city = 1, .name = std::string(1000, 'x')},
        Load_command{},
        Load_command{.carrier = 1, .unit = 1},
        Load_command{.carrier = bad_unit, .unit = bad_unit},
        Unload_command{.unit = bad_unit, .target = bad_place},
        Unload_command{.unit = 1, .target = bad_place}
    };
    Random random{6};
    for (const Game_command& command : bad_commands) {
        const std::size_t position = static_cast<std::size_t>(random.uniform(static_cast<int>(count)));
        Game_recording    changed  = game.recording;
        changed.commands[position].command = command;
        expect_end(game, changed, position);
    }
    for (const int player : {-1, 3, 4, 31, 32, 1000000, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
        const std::size_t position = static_cast<std::size_t>(random.uniform(static_cast<int>(count)));
        Game_recording    changed  = game.recording;
        changed.commands[position].player = player;
        expect_end(game, changed, position);
        changed.commands[position].command = Resign_command{};
        expect_end(game, changed, position);
    }
    for (const std::size_t position : {std::size_t{0}, std::size_t{16}, count - 1}) { // the first one, at a keyframe, the last one
        Game_recording changed = game.recording;
        changed.commands[position].command = Move_command{};
        expect_end(game, changed, position);
    }
}

TEST(Replay, ends_where_the_events_or_the_state_differ)
{
    const Recorded_game game{4};
    const std::size_t   count = game.recording.commands.size();
    int                 event_change_count = 0;
    int                 hash_change_count  = 0;
    for (std::size_t position = 0; position < count; ++position) {
        const Recorded_command& command = game.recording.commands[position];
        if (!command.events.empty() && ((event_change_count++ % 10) == 0)) {
            Game_recording changed = game.recording;
            ++changed.commands[position].events.back().amount;
            expect_end(game, changed, position);
        }
        if (command.state_hash.has_value() && ((hash_change_count++ % 5) == 0)) {
            Game_recording changed = game.recording;
            ++changed.commands[position].state_hash.value();
            expect_end(game, changed, position);
        }
    }
    EXPECT_GT(event_change_count, 0);
    EXPECT_GT(hash_change_count,  0);
}

TEST(Replay, finds_a_change_without_events_at_the_end_of_the_turn)
{
    Game_recording          recording;
    Game_state              state = make_start(1, 2, Start::with_city, recording);
    std::vector<Game_event> events;
    const unit_id_t         city  = state.units[0].id;
    const auto record = [&recording, &state, &events](const Game_command& command) -> void {
        ASSERT_EQ(
            execute_and_record(get_tiles(), state, state.current_player, Command_issuer::player, command, recording, events),
            Command_result::ok
        );
    };
    record(Rename_city_command{.city = city, .name = "Old"});
    record(End_round_command{});
    record(End_round_command{});
    record(End_round_command{});
    ASSERT_EQ(state.turn, 2);
    EXPECT_FALSE(recording.commands[1].state_hash.has_value());
    EXPECT_TRUE (recording.commands[2].state_hash.has_value());
    EXPECT_FALSE(recording.commands[3].state_hash.has_value());

    Game_recording changed = recording;
    changed.commands[0].command = Rename_city_command{.city = city, .name = "New"};
    Replay replay{get_tiles(), changed};
    EXPECT_EQ(replay.go_to(4), 2u);
    EXPECT_FALSE(replay.get_error().empty());
    EXPECT_EQ(replay.get_state().find_unit(city)->name, "New");
}

TEST(Replay, refuses_an_impossible_header)
{
    Game_recording   good;
    const Game_state state = make_start(1, 2, Start::with_city, good);
    ASSERT_FALSE(state.units.empty());
    ASSERT_TRUE((Replay{get_tiles(), good}).has_game());

    Game_recording changed = good;
    ++changed.header.rules_version;
    expect_refused(changed, "version " + std::to_string(rules_version + 1));

    changed = good;
    ++changed.header.definition_hash;
    expect_refused(changed, "definitions");

    changed = good;
    changed.header.map.set_terrain_tile(Tile_coordinate{3, 3}, std::numeric_limits<terrain_tile_t>::max());
    expect_refused(changed, "terrain");

    changed = good;
    changed.header.map = Map{};
    expect_refused(changed, c_str(Setup_result::too_few_cities));

    changed = good;
    changed.header.map = make_map(21, 20, Terrain_default);
    expect_refused(changed, c_str(Setup_result::odd_map_width));

    changed = good;
    changed.header.players.clear();
    expect_refused(changed, c_str(Setup_result::bad_player_count));
    changed.header.players.resize(1000);
    expect_refused(changed, c_str(Setup_result::bad_player_count));

    for (int Game_parameters::* const parameter : {
        &Game_parameters::coastal_city_count,    &Game_parameters::land_city_count,     &Game_parameters::minimum_city_distance,
        &Game_parameters::starting_city_count,   &Game_parameters::protection_turn_count, &Game_parameters::starting_technology,
        &Game_parameters::technology_factor,     &Game_parameters::production_factor
    }) {
        changed = good;
        changed.header.parameters.*parameter = std::numeric_limits<int>::min();
        expect_refused(changed, c_str(Setup_result::bad_parameters));
        changed.header.parameters.*parameter = std::numeric_limits<int>::max();
        expect_refused(changed, "can not be created");
    }
}

TEST(Recording, marks_the_commands_of_the_host)
{
    Game_recording          recording;
    Game_state              state = make_start(1, 3, Start::with_city, recording);
    std::vector<Game_event> events;
    ASSERT_EQ(
        execute_and_record(get_tiles(), state, 2, Command_issuer::host, Resign_command{}, recording, events),
        Command_result::ok
    );
    EXPECT_EQ(
        execute_and_record(get_tiles(), state, 2, Command_issuer::host, Resign_command{}, recording, events),
        Command_result::player_is_out
    );
    ASSERT_EQ(recording.commands.size(), 1u);
    EXPECT_EQ(recording.commands[0].player, 2);
    EXPECT_EQ(recording.commands[0].issuer, Command_issuer::host);
    EXPECT_FALSE(recording.commands[0].events.empty());
    EXPECT_EQ(recording.header.players[2].kind, Seat_kind::bot);

    Replay replay{get_tiles(), recording};
    EXPECT_EQ(replay.go_to(1), 1u);
    EXPECT_TRUE(replay.get_state() == state);
    EXPECT_EQ(replay.get_index()[0].current_player, 0);
}

} // namespace hextiles::test
