#include "game_fixture.hpp"

namespace power_deluxe::test {

class Turn_order : public Game_fixture {};

TEST_F(Turn_order, players_play_their_turns_one_after_the_other)
{
    for (int turn = 1; turn <= 5; ++turn) {
        for (int player = 0; player < 2; ++player) {
            ASSERT_EQ(state.turn,           turn);
            ASSERT_EQ(state.current_player, player);
            const int technology = state.players[player].technology;
            ASSERT_EQ(send(player, End_round_command{}), Command_result::ok);
            ASSERT_EQ(state.players[player].technology, technology + 1);
        }
    }
    EXPECT_EQ(state.players[0].technology, state.parameters.starting_technology + 5);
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
}

TEST_F(Turn_order, a_new_turn_clears_the_moved_flags_of_its_player)
{
    state.turn = 5;
    const Tile_coordinate target = state.map.neighbor(get_city_location(0), direction_south);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = target}), Command_result::ok);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_TRUE(state.find_unit(infantry[0])->moved);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_FALSE(state.find_unit(infantry[0])->moved);
}

} // namespace power_deluxe::test
