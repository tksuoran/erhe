#include "game_fixture.hpp"
#include "random_game.hpp"

#include "bot.hpp"
#include "game_recording.hpp"
#include "player_view.hpp"
#include "replay.hpp"
#include "state_hash.hpp"
#include "stream.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

constexpr int small_turn_limit   = 150;
constexpr int shipped_turn_limit = 120;

class Bot_game
{
public:
    int                     winner       {no_player};
    int                     turn         {0};
    int                     refused_count{0};
    Game_recording          recording;
    std::vector<uint64_t>   hashes;        // of every 50th position
    Game_state              final_state;
};

// Each bot gets make_player_view() of its turn and its commands go to execute(); no network
void play_bots(const Map& map, const Game_parameters& parameters, const int player_count, const uint64_t bot_seed, const int turn_limit, Bot_game& out_game)
{
    std::vector<std::string>     names;
    std::vector<Recorded_player> players;
    for (int player = 0; player < player_count; ++player) {
        names.push_back("Bot " + std::to_string(player));
        players.push_back(Recorded_player{.name = names.back(), .kind = Seat_kind::bot});
    }
    out_game = Bot_game{};
    out_game.recording = Game_recording{.header = make_recording_header(get_tiles(), map, parameters, players)};
    Game_state state;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    std::vector<Bot> bots;
    bots.reserve(static_cast<std::size_t>(player_count));
    for (int player = 0; player < player_count; ++player) {
        bots.emplace_back(get_tiles(), bot_seed, player);
    }
    std::vector<Game_event> events;
    Player_view             view;
    out_game.hashes.push_back(get_state_hash(state));
    while ((state.winner == no_player) && (state.turn <= turn_limit)) {
        const int player = state.current_player;
        make_player_view(get_tiles(), state, player, events, view);
        const Game_command   command = bots[static_cast<std::size_t>(player)].next_command(view);
        const std::size_t    count   = out_game.recording.commands.size();
        const Command_result result  = execute_and_record(get_tiles(), state, player, Command_issuer::player, command, out_game.recording, events);
        bots[static_cast<std::size_t>(player)].on_result(result);
        if (result != Command_result::ok) {
            ++out_game.refused_count;
            ASSERT_LT(out_game.refused_count, 100000) << "the bots keep sending refused commands";
            continue;
        }
        ASSERT_EQ(out_game.recording.commands.size(), count + 1);
        if ((out_game.recording.commands.size() % 50) == 0) {
            out_game.hashes.push_back(get_state_hash(state));
        }
    }
    out_game.winner      = state.winner;
    out_game.turn        = state.turn;
    out_game.final_state = state;
}

void expect_winner(const Map& map, const Game_parameters& parameters, const int player_count, const uint64_t seed, const int turn_limit)
{
    Bot_game game;
    play_bots(map, parameters, player_count, seed, turn_limit, game);
    ASSERT_FALSE(testing::Test::HasFatalFailure());
    GTEST_LOG_(INFO) << player_count << " bots, seed " << seed << ": winner " << game.winner << " in turn " << game.turn
                     << ", " << game.recording.commands.size() << " commands, " << game.refused_count << " refused";
    EXPECT_NE(game.winner, no_player) << "seed " << seed << " has no winner in " << turn_limit << " turns";
}

[[nodiscard]] auto make_small_map() -> Map
{
    return make_random_game_map(Start::with_city);
}

[[nodiscard]] auto make_small_parameters(const uint64_t seed, const int player_count) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.land_city_count   = 3 + player_count;
    parameters.coastal_city_count = 0;
    return parameters;
}

[[nodiscard]] auto read_shipped_map() -> Map
{
    Map              map;
    File_read_stream file{std::string{HEXTILES_TEST_RESOURCE_DIR} + "/map_new"};
    map.read(file);
    return map;
}

}

TEST(Bot, two_bots_play_to_a_winner)
{
    for (const uint64_t seed : {1, 2, 3, 4}) {
        expect_winner(make_small_map(), make_small_parameters(seed, 2), 2, seed, small_turn_limit);
    }
}

TEST(Bot, four_bots_play_to_a_winner)
{
    for (const uint64_t seed : {1, 2, 3}) {
        expect_winner(make_small_map(), make_small_parameters(seed, 4), 4, seed, small_turn_limit);
    }
}

// The shipped map is islands and the bots use no cargo, so there is no winner: the game must go on without refusals
TEST(Bot, two_bots_play_the_shipped_map_without_refused_commands)
{
    Game_parameters parameters;
    parameters.seed = 7;
    Bot_game        game;
    play_bots(read_shipped_map(), parameters, 2, 7, shipped_turn_limit, game);
    ASSERT_FALSE(HasFatalFailure());
    GTEST_LOG_(INFO) << "shipped map: " << game.recording.commands.size() << " commands, " << game.refused_count << " refused, turn " << game.turn;
    EXPECT_EQ(game.refused_count, 0);
    EXPECT_GT(game.turn, shipped_turn_limit);
    Replay replay{get_tiles(), game.recording, Replay_settings{.keyframe_interval = 64}};
    EXPECT_EQ(replay.go_to(game.recording.commands.size()), game.recording.commands.size()) << replay.get_error();
    EXPECT_TRUE(replay.get_state() == game.final_state);
}

TEST(Bot, the_same_seeds_give_the_same_recording)
{
    for (const int player_count : {2, 4}) {
        Bot_game first;
        Bot_game second;
        Bot_game other;
        const Map             map        = make_small_map();
        const Game_parameters parameters = make_small_parameters(5, player_count);
        play_bots(map, parameters, player_count, 5, small_turn_limit, first);
        play_bots(map, parameters, player_count, 5, small_turn_limit, second);
        ASSERT_FALSE(HasFatalFailure());
        EXPECT_FALSE(first.recording.commands.empty());
        EXPECT_TRUE(first.recording == second.recording);
        EXPECT_TRUE(first.final_state == second.final_state);

        play_bots(map, parameters, player_count, 6, small_turn_limit, other); // other bot seed, same game
        EXPECT_FALSE(first.recording == other.recording);
    }
}

TEST(Bot, the_recording_is_scrubbed_to_every_position_it_was_hashed_at)
{
    const Map             map        = make_small_map();
    const Game_parameters parameters = make_small_parameters(8, 3);
    Bot_game              game;
    play_bots(map, parameters, 3, 8, small_turn_limit, game);
    ASSERT_FALSE(HasFatalFailure());
    ASSERT_GT(game.hashes.size(), 3u);

    Replay replay{get_tiles(), game.recording, Replay_settings{.keyframe_interval = 16}};
    ASSERT_TRUE(replay.get_error().empty()) << replay.get_error();
    // Forward, backward and by jumps
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < game.hashes.size(); ++i) {
        order.push_back(i);
    }
    Random random{99};
    for (std::size_t i = order.size(); i > 1; --i) {
        std::swap(order[i - 1], order[static_cast<std::size_t>(random.uniform(static_cast<int>(i)))]);
    }
    for (const std::size_t i : order) {
        const std::size_t position = i * 50;
        ASSERT_EQ(replay.go_to(position), position) << replay.get_error();
        EXPECT_EQ(get_state_hash(replay.get_state()), game.hashes[i]) << "position " << position;
    }
    ASSERT_EQ(replay.go_to(game.recording.commands.size()), game.recording.commands.size());
    EXPECT_TRUE(replay.get_state() == game.final_state);
}

TEST(Bot, a_refused_command_makes_its_unit_done_for_the_round)
{
    Game_state state = make_random_game_state(3, 2, Start::with_city);
    Bot        bot{get_tiles(), 3, 0};
    Player_view view;
    std::vector<Game_event> events;
    make_player_view(get_tiles(), state, 0, events, view);

    std::map<unit_id_t, int> unit_counts;
    int                      call_count = 0;
    for (; call_count < 1000; ++call_count) {
        const Game_command command = bot.next_command(view);
        if (std::holds_alternative<End_round_command>(command)) {
            break;
        }
        if (const Move_command* move = std::get_if<Move_command>(&command)) {
            ++unit_counts[move->unit];
        } else if (const Set_production_command* production = std::get_if<Set_production_command>(&command)) {
            ++unit_counts[production->city];
        } else if (const Capture_command* capture = std::get_if<Capture_command>(&command)) {
            ++unit_counts[capture->unit];
        }
        bot.on_result(Command_result::not_enough_move_points); // whatever the host says, the command does not happen
    }
    EXPECT_LT(call_count, 1000);
    EXPECT_GT(call_count, 0);
    for (const std::pair<const unit_id_t, int>& entry : unit_counts) {
        EXPECT_EQ(entry.second, 1) << "unit " << entry.first;
    }
}

} // namespace hextiles::test
