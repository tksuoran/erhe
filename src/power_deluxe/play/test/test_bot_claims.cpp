#include "bot_plan_fixture.hpp"

#include "bot.hpp"
#include "player_view.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t panzer = 7;

}

// The Infantry in the city is the older unit and chooses first; the other one waits out of reach of the Panzer
TEST_F(Bot_plan, the_nearer_unit_takes_the_city_that_another_one_goes_to)
{
    const Tile_coordinate free_city{11, 4};
    add_free_city(free_city);
    learn(free_city, known_radius);
    const Game_state start = state;
    for (const Claim_policy policy : {Claim_policy::nearest, Claim_policy::first_come}) {
        state = start;
        const unit_id_t near_unit = add(0, infantry_unit_type, Tile_coordinate{9, 4});
        static_cast<void>(add(1, panzer, Tile_coordinate{9, 7}));
        Bot bot{get_tiles(), 1, 0, Bot_settings{.digging = Digging_policy::never, .siege = Siege_policy::never, .scouts = Scout_policy::never, .claims = policy}};
        for (int turn = 0; turn < 3; ++turn) {
            play_turn(bot);
        }
        EXPECT_EQ(has_own_city_at(free_city), policy == Claim_policy::nearest);
        ASSERT_NE(state.find_unit(near_unit), nullptr);
        EXPECT_EQ(is_city(get_tiles(), *state.find_unit(near_unit)), policy == Claim_policy::nearest); // it has become the city
    }
}

// The walker chooses the city and is lost; the other unit is farther away and waits out of reach of the Panzer
TEST_F(Bot_plan, another_unit_takes_the_city_that_a_lost_unit_went_to)
{
    const Tile_coordinate free_city{7, 4};
    add_free_city(free_city);
    state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    state.remove_unit(infantry[0]);
    const Game_state start = state;
    for (const Claim_policy policy : {Claim_policy::nearest, Claim_policy::first_come}) {
        state = start;
        const unit_id_t walker = add(0, infantry_unit_type, Tile_coordinate{3, 4});
        const unit_id_t other  = add(0, infantry_unit_type, Tile_coordinate{2, 6});
        static_cast<void>(add(1, panzer, Tile_coordinate{2, 9}));
        const Goal_policy goals = (policy == Claim_policy::nearest) ? Goal_policy::pursued : Goal_policy::kept;
        Bot bot{get_tiles(), 1, 0, Bot_settings{.digging = Digging_policy::never, .siege = Siege_policy::never, .scouts = Scout_policy::never, .goals = goals, .claims = policy}};
        Player_view view;
        make_player_view(get_tiles(), state, 0, {}, view);
        bot.on_view(view);
        Game_command command = bot.next_command(view);
        while (!std::holds_alternative<Move_command>(command) || (std::get<Move_command>(command).unit != walker)) { // until the walker has chosen
            ASSERT_FALSE(std::holds_alternative<End_round_command>(command));
            ASSERT_EQ(execute(get_tiles(), state, 0, command, events), Command_result::ok);
            bot.on_result(Command_result::ok);
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            command = bot.next_command(view);
        }
        bot.on_result(Command_result::not_enough_move_points);
        state.remove_unit(walker);
        for (int turn = 0; turn < 6; ++turn) {
            play_turn(bot);
        }
        EXPECT_EQ(has_own_city_at(free_city), policy == Claim_policy::nearest);
        ASSERT_NE(state.find_unit(other), nullptr);
    }
}

// With the claims of the first unit, the goal of a unit that is gone holds the city for good unless goals are pruned
TEST_F(Bot_plan, the_goal_of_a_lost_unit_holds_no_city_when_goals_are_pruned)
{
    const Tile_coordinate free_city{7, 4};
    add_free_city(free_city);
    state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    state.remove_unit(infantry[0]);
    const Game_state start = state;
    for (const Goal_policy policy : {Goal_policy::pursued, Goal_policy::kept}) {
        state = start;
        const unit_id_t walker = add(0, infantry_unit_type, Tile_coordinate{3, 4});
        static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{2, 6}));
        static_cast<void>(add(1, panzer, Tile_coordinate{2, 9}));
        Bot bot{get_tiles(), 1, 0, Bot_settings{.digging = Digging_policy::never, .siege = Siege_policy::never, .scouts = Scout_policy::never, .goals = policy, .claims = Claim_policy::first_come}};
        play_turn(bot);
        ASSERT_NE(state.find_unit(walker), nullptr);
        ASSERT_FALSE(has_own_city_at(free_city));
        state.remove_unit(walker);
        for (int turn = 0; turn < 6; ++turn) {
            play_turn(bot);
        }
        EXPECT_EQ(has_own_city_at(free_city), policy == Goal_policy::pursued);
    }
}

} // namespace power_deluxe::test
