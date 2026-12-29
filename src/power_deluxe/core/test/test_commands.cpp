#include "game_fixture.hpp"

namespace power_deluxe::test {

class Commands : public Game_fixture {};

TEST_F(Commands, move_to_every_neighbor_and_over_the_edge)
{
    const unit_id_t unit = infantry[0]; // in column 0
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        state.find_unit(unit)->move_points = 30;
        const Tile_coordinate target = state.map.neighbor(state.find_unit(unit)->location, direction);
        EXPECT_EQ(send(0, Move_command{.unit = unit, .target = target}), Command_result::ok);
        EXPECT_TRUE(state.find_unit(unit)->location == target);
        EXPECT_TRUE(state.find_unit(unit)->moved);
    }
    // Once around
    EXPECT_TRUE(state.find_unit(unit)->location == get_city_location(0));

    const Tile_coordinate west = state.map.neighbor(get_city_location(0), direction_north_west);
    EXPECT_EQ(west.x, state.map.width() - 1);
    state.find_unit(unit)->move_points = 30;
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = west}), Command_result::ok);
}

TEST_F(Commands, refusals)
{
    const Tile_coordinate home   = get_city_location(0);
    const Tile_coordinate target = state.map.neighbor(home, direction_north);

    EXPECT_EQ(send( 1, Move_command{.unit = infantry[1], .target = target}), Command_result::not_current_player);
    EXPECT_EQ(send( 1, End_round_command{}),                                 Command_result::not_current_player);
    EXPECT_EQ(send(-1, End_round_command{}),                                 Command_result::not_current_player);
    EXPECT_EQ(send( 2, End_round_command{}),                                 Command_result::not_current_player);

    EXPECT_EQ(send(0, Move_command{.unit = no_unit_id,  .target = target}), Command_result::no_such_unit);
    EXPECT_EQ(send(0, Move_command{.unit = 12345,       .target = target}), Command_result::no_such_unit);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[1], .target = target}), Command_result::not_own_unit);
    EXPECT_EQ(send(0, Move_command{.unit = cities[0],   .target = target}), Command_result::city_can_not_move);

    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = Tile_coordinate{-1,  4}}), Command_result::target_not_on_map);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = Tile_coordinate{ 0, 16}}), Command_result::target_not_on_map);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = home}),                    Command_result::target_not_neighbor);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = Tile_coordinate{ 2,  4}}), Command_result::target_not_neighbor);
}

TEST_F(Commands, no_game)
{
    state = Game_state{};
    EXPECT_EQ(send(0, End_round_command{}), Command_result::not_current_player);
}

TEST_F(Commands, unit_ids_are_never_used_again)
{
    const unit_id_t last_id = infantry[1];
    state.units.pop_back();
    EXPECT_EQ(state.find_unit(last_id), nullptr);
    EXPECT_EQ(state.add_unit(get_tiles(), 1, infantry_unit_type, Tile_coordinate{0, 0}), last_id + 1);
}

} // namespace power_deluxe::test
