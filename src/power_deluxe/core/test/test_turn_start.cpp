#include "game_fixture.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t fighter_type = 10; // fuel 22, refuel 10, hit points 10, repair 3

}

class Turn_start : public Game_fixture
{
protected:
    void next_turn()
    {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    }

    [[nodiscard]] auto outside() const -> Tile_coordinate { return Tile_coordinate{10, 10}; }
};

TEST_F(Turn_start, a_unit_in_its_own_city_repairs_up_to_the_maximum)
{
    // Infantry: hit points 5, repair 4, terrain defense 14
    Unit* unit = state.find_unit(infantry[0]);
    unit->hit_points      = 2;
    unit->terrain_defense = 5;
    next_turn();
    EXPECT_EQ(unit->hit_points,      5); // 2 + 4 is capped
    EXPECT_EQ(unit->terrain_defense, 7);

    unit->terrain_defense = 13;
    next_turn();
    EXPECT_EQ(unit->terrain_defense, 14);
}

TEST_F(Turn_start, a_unit_outside_a_city_does_not_repair)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->hit_points      = 4; // not under 3/4 of 5 hit points: 4 * 4 = 16 >= 15
    state.find_unit(unit)->terrain_defense = 5;
    next_turn();
    EXPECT_EQ(state.find_unit(unit)->hit_points,      4);
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 5);
}

TEST_F(Turn_start, a_city_of_the_enemy_does_not_repair)
{
    const unit_id_t unit = add(0, infantry_unit_type, get_city_location(1));
    state.find_unit(unit)->terrain_defense = 5;
    next_turn();
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 5);
}

TEST_F(Turn_start, a_carried_unit_repairs_anywhere)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->carrier         = infantry[0];
    state.find_unit(unit)->terrain_defense = 5;
    state.find_unit(unit)->hit_points      = 4;
    next_turn();
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 7);
    EXPECT_EQ(state.find_unit(unit)->hit_points,      5);
}

TEST_F(Turn_start, a_city_repairs_only_when_it_does_not_produce)
{
    // City 4: hit points 33, repair 10. 25 is not under 3/4 (25 * 4 = 100 > 99 = 33 * 3), so no random draw
    state.find_unit(cities[0])->hit_points = 25;
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->hit_points, 33);

    state.find_unit(cities[0])->hit_points  = 25;
    state.find_unit(cities[0])->production  = infantry_unit_type;
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->hit_points, 25);
}

// Rule R29
TEST_F(Turn_start, a_paused_city_repairs_and_keeps_its_progress)
{
    for (int turns = 1; turns <= max_pause_turn_count; ++turns) {
        Unit& city = *state.find_unit(cities[0]);
        city.hit_points          = 25; // not under 3/4, so no random draw
        city.production          = infantry_unit_type;
        city.production_progress = 1;
        ASSERT_EQ(send(0, Pause_city_command{.city = cities[0], .turns = turns}), Command_result::ok);
        for (int i = 1; i <= turns; ++i) {
            state.find_unit(cities[0])->hit_points = 25;
            next_turn();
            EXPECT_EQ(state.find_unit(cities[0])->hit_points,          33);
            EXPECT_EQ(state.find_unit(cities[0])->production,          infantry_unit_type);
            EXPECT_EQ(state.find_unit(cities[0])->production_progress, 1);
            EXPECT_EQ(state.find_unit(cities[0])->pause_turns_left,    turns - i);
        }
        state.find_unit(cities[0])->hit_points = 25;
        next_turn(); // it goes on by itself
        EXPECT_EQ(state.find_unit(cities[0])->hit_points,          25);
        EXPECT_EQ(state.find_unit(cities[0])->production_progress, 2);
    }
}

TEST_F(Turn_start, a_pause_can_be_changed_and_ended)
{
    state.find_unit(cities[0])->production = infantry_unit_type;
    ASSERT_EQ(send(0, Pause_city_command{.city = cities[0], .turns = 3}), Command_result::ok);
    ASSERT_EQ(send(0, Pause_city_command{.city = cities[0], .turns = 0}), Command_result::ok);
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 1);
    EXPECT_EQ(send(0, Pause_city_command{.city = cities[0],   .turns = max_pause_turn_count + 1}), Command_result::bad_pause_length);
    EXPECT_EQ(send(0, Pause_city_command{.city = cities[0],   .turns = -1}), Command_result::bad_pause_length);
    EXPECT_EQ(send(0, Pause_city_command{.city = infantry[0], .turns = 1}),  Command_result::not_a_city);
    EXPECT_EQ(send(0, Pause_city_command{.city = cities[1],   .turns = 1}),  Command_result::not_own_unit);
    EXPECT_EQ(state.find_unit(cities[0])->pause_turns_left, 0);
}

TEST_F(Turn_start, a_city_without_a_product_is_not_idle_in_a_pause)
{
    EXPECT_TRUE(is_idle_city(get_tiles(), *state.find_unit(cities[0])));
    ASSERT_EQ(send(0, Pause_city_command{.city = cities[0], .turns = 1}), Command_result::ok);
    EXPECT_FALSE(is_idle_city(get_tiles(), *state.find_unit(cities[0])));
    next_turn();
    EXPECT_TRUE(is_idle_city(get_tiles(), *state.find_unit(cities[0])));
    EXPECT_FALSE(is_idle_city(get_tiles(), *state.find_unit(infantry[0])));
}

// Rule R23
TEST_F(Turn_start, nothing_in_a_besieged_city_repairs)
{
    constexpr unit_t t_boat_type = 16;
    const Tile_coordinate city     = get_city_location(0);
    const Tile_coordinate neighbor = state.map.neighbor(city, direction_north);
    const auto damage = [this]() -> void {
        state.find_unit(infantry[0])->hit_points      = 4; // not under 3/4, so no random draw
        state.find_unit(infantry[0])->terrain_defense = 5;
        state.find_unit(cities[0])->hit_points        = 25;
    };

    damage();
    const unit_id_t besieger = add(1, infantry_unit_type, neighbor);
    next_turn();
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points,      4);
    EXPECT_EQ(state.find_unit(infantry[0])->terrain_defense, 7); // the rest of rule R5 goes on
    EXPECT_EQ(state.find_unit(cities[0])->hit_points,        25);

    // A ship besieges too
    state.remove_unit(besieger);
    const unit_id_t boat = add(1, t_boat_type, neighbor);
    next_turn();
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points, 4);

    // An aircraft, a carried unit, an own unit and a unit two hexes away do not
    state.remove_unit(boat);
    const unit_id_t fighter = add(1, fighter_type, neighbor);
    const unit_id_t carried = add(1, infantry_unit_type, neighbor);
    state.find_unit(carried)->carrier = fighter;
    static_cast<void>(add(0, infantry_unit_type, state.map.neighbor(city, direction_south)));
    static_cast<void>(add(1, infantry_unit_type, state.map.neighbor(neighbor, direction_north)));
    next_turn();
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points, 5);
    EXPECT_EQ(state.find_unit(cities[0])->hit_points,   33);
}

// Rule R23 is about cities
TEST_F(Turn_start, a_carried_unit_outside_a_city_repairs_next_to_an_enemy)
{
    const unit_id_t carrier = add(0, infantry_unit_type, outside());
    const unit_id_t unit    = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->carrier    = carrier;
    state.find_unit(unit)->hit_points = 4;
    static_cast<void>(add(1, infantry_unit_type, state.map.neighbor(outside(), direction_north)));
    next_turn();
    EXPECT_EQ(state.find_unit(unit)->hit_points, 5);
}

TEST_F(Turn_start, aircraft_in_a_city_refuel)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0));
    state.find_unit(fighter)->fuel = 5;
    next_turn();
    EXPECT_EQ(state.find_unit(fighter)->fuel, 15);
    next_turn();
    EXPECT_EQ(state.find_unit(fighter)->fuel, 22); // capped
}

TEST_F(Turn_start, aircraft_outside_a_city_lose_fuel_unless_they_moved)
{
    const unit_id_t idle  = add(0, fighter_type, outside());
    const unit_id_t moved = add(0, fighter_type, Tile_coordinate{12, 10});
    state.find_unit(moved)->moved = true;
    next_turn();
    EXPECT_EQ(state.find_unit(idle )->fuel, 21);
    EXPECT_EQ(state.find_unit(moved)->fuel, 22);
    EXPECT_FALSE(state.find_unit(moved)->moved);
    next_turn(); // it did not move in the last turn
    EXPECT_EQ(state.find_unit(moved)->fuel, 21);
}

TEST_F(Turn_start, an_aircraft_with_the_last_fuel_is_destroyed)
{
    const unit_id_t fighter = add(0, fighter_type, outside());
    const unit_id_t cargo   = add(0, infantry_unit_type, outside());
    state.find_unit(cargo)->carrier = fighter;
    state.find_unit(fighter)->fuel  = 1;
    next_turn();
    EXPECT_EQ(state.find_unit(fighter), nullptr);
    EXPECT_EQ(state.find_unit(cargo),   nullptr);
}

TEST_F(Turn_start, a_ship_loses_no_fuel_outside_a_city)
{
    const unit_id_t boat = add(0, 16, outside());
    state.find_unit(boat)->fuel = 10;
    next_turn();
    EXPECT_EQ(state.find_unit(boat)->fuel, 10);
}

TEST_F(Turn_start, move_points_and_loading_count_are_reset)
{
    state.find_unit(infantry[0])->move_points   = 0;
    state.find_unit(infantry[0])->moved         = true;
    state.find_unit(infantry[0])->loading_count = 3;
    next_turn();
    EXPECT_EQ(state.find_unit(infantry[0])->move_points,   30);
    EXPECT_EQ(state.find_unit(infantry[0])->loading_count, 0);
    EXPECT_FALSE(state.find_unit(infantry[0])->moved);
}

TEST_F(Turn_start, only_the_units_of_the_player_whose_turn_starts_change)
{
    state.find_unit(infantry[0])->move_points = 0;
    ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->move_points, 0);
}

TEST_F(Turn_start, a_wounded_unit_gets_one_hit_point_with_probability_one_half)
{
    // Outside a city 3/4 of 5 hit points is 3 in integers: 2 is under it, 3 is not
    int healed     = 0;
    int not_healed = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed) {
        make_game(2);
        const unit_id_t unit = add(0, infantry_unit_type, outside());
        state.find_unit(unit)->hit_points = 2;
        state.random = Random{seed};
        Random expected_random{seed};
        const bool heals = expected_random.uniform(2) == 0;
        next_turn();
        EXPECT_EQ(state.find_unit(unit)->hit_points, heals ? 3 : 2);
        EXPECT_TRUE(state.random == expected_random);
        (heals ? healed : not_healed) += 1;
    }
    EXPECT_GT(healed,     0);
    EXPECT_GT(not_healed, 0);
}

TEST_F(Turn_start, a_unit_at_three_quarters_is_not_wounded)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->hit_points = 3;
    const Random before = state.random;
    next_turn();
    EXPECT_EQ(state.find_unit(unit)->hit_points, 3);
    EXPECT_TRUE(state.random == before);
}

TEST_F(Turn_start, random_draws_follow_the_unit_ids)
{
    const unit_id_t first  = add(0, infantry_unit_type, outside());
    const unit_id_t second = add(0, infantry_unit_type, Tile_coordinate{12, 10});
    state.find_unit(first )->hit_points = 1;
    state.find_unit(second)->hit_points = 1;
    state.random = Random{3};
    Random expected_random{3};
    const int first_heal  = (expected_random.uniform(2) == 0) ? 1 : 0;
    const int second_heal = (expected_random.uniform(2) == 0) ? 1 : 0;
    next_turn();
    EXPECT_EQ(state.find_unit(first )->hit_points, 1 + first_heal);
    EXPECT_EQ(state.find_unit(second)->hit_points, 1 + second_heal);
}

} // namespace power_deluxe::test
