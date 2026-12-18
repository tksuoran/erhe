#include "game_fixture.hpp"

namespace hextiles::test {

class Turn_order : public Game_fixture {};

TEST_F(Turn_order, round_count)
{
    Game_parameters parameters;
    EXPECT_EQ(get_round_count(parameters, 1), 12);
    EXPECT_EQ(get_round_count(parameters, 2),  8);
    EXPECT_EQ(get_round_count(parameters, 3),  1);
    EXPECT_EQ(get_round_count(parameters, 4),  1);
    parameters.protection_turn_count = 0;
    EXPECT_EQ(get_round_count(parameters, 1),  1);
}

TEST_F(Turn_order, players_play_their_rounds_one_after_the_other)
{
    for (int turn = 1; turn <= 5; ++turn) {
        for (int player = 0; player < 2; ++player) {
            for (int round = 1; round <= get_round_count(state.parameters, turn); ++round) {
                ASSERT_EQ(state.turn,           turn);
                ASSERT_EQ(state.current_player, player);
                ASSERT_EQ(state.round,          round);
                const int technology = state.players[player].technology;
                ASSERT_EQ(send(player, End_round_command{}), Command_result::ok);
                ASSERT_EQ(state.players[player].technology, technology + 1);
            }
        }
    }
    EXPECT_EQ(state.players[0].technology, state.parameters.starting_technology + 12 + 8 + 3);
}

TEST_F(Turn_order, eliminated_players_are_skipped)
{
    make_game(4);
    state.turn = 5;
    state.players[0].eliminated = true;
    state.players[2].eliminated = true;
    state.current_player        = 1;
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.current_player, 3);
    EXPECT_EQ(state.turn, 5);
    EXPECT_EQ(send(3, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.current_player, 1);
    EXPECT_EQ(state.turn, 6);
    EXPECT_EQ(state.round, 1);
}

TEST_F(Turn_order, a_new_round_clears_the_moved_flags_of_its_player)
{
    state.turn = 5;
    const Tile_coordinate target = state.map.neighbor(get_city_location(0), direction_south);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = target}), Command_result::ok);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_TRUE(state.find_unit(infantry[0])->moved);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_FALSE(state.find_unit(infantry[0])->moved);
}

} // namespace hextiles::test
