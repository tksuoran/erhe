#include "game_fixture.hpp"

namespace hextiles::test {

namespace {

constexpr unit_t fighter_type = 10; // fuel 22, refuel 10, hit points 10, repair 3

}

class Round_start : public Game_fixture
{
protected:
    auto add(const int player, const unit_t type, const Tile_coordinate position) -> unit_id_t
    {
        return state.add_unit(get_tiles(), player, type, position);
    }

    void next_round()
    {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(state.current_player, 0);
    }

    [[nodiscard]] auto outside() const -> Tile_coordinate { return Tile_coordinate{10, 10}; }
};

TEST_F(Round_start, a_unit_in_its_own_city_repairs_up_to_the_maximum)
{
    // Infantry: hit points 5, repair 4, terrain defense 14
    Unit* unit = state.find_unit(infantry[0]);
    unit->hit_points      = 2;
    unit->terrain_defense = 5;
    next_round();
    EXPECT_EQ(unit->hit_points,      5); // 2 + 4 is capped
    EXPECT_EQ(unit->terrain_defense, 7);

    unit->terrain_defense = 13;
    next_round();
    EXPECT_EQ(unit->terrain_defense, 14);
}

TEST_F(Round_start, a_unit_outside_a_city_does_not_repair)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->hit_points      = 4; // not under 3/4 of 5 hit points: 4 * 4 = 16 >= 15
    state.find_unit(unit)->terrain_defense = 5;
    next_round();
    EXPECT_EQ(state.find_unit(unit)->hit_points,      4);
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 5);
}

TEST_F(Round_start, a_city_of_the_enemy_does_not_repair)
{
    const unit_id_t unit = add(0, infantry_unit_type, get_city_location(1));
    state.find_unit(unit)->terrain_defense = 5;
    next_round();
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 5);
}

TEST_F(Round_start, a_carried_unit_repairs_anywhere)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->carrier         = infantry[0];
    state.find_unit(unit)->terrain_defense = 5;
    state.find_unit(unit)->hit_points      = 4;
    next_round();
    EXPECT_EQ(state.find_unit(unit)->terrain_defense, 7);
    EXPECT_EQ(state.find_unit(unit)->hit_points,      5);
}

TEST_F(Round_start, a_city_repairs_only_when_it_does_not_produce)
{
    // City 4: hit points 24, repair 8. 18 is not under 3/4 (18 * 4 = 72 = 24 * 3), so no random draw
    state.find_unit(cities[0])->hit_points = 18;
    next_round();
    EXPECT_EQ(state.find_unit(cities[0])->hit_points, 24);

    state.find_unit(cities[0])->hit_points  = 18;
    state.find_unit(cities[0])->production  = infantry_unit_type;
    next_round();
    EXPECT_EQ(state.find_unit(cities[0])->hit_points, 18);
}

TEST_F(Round_start, aircraft_in_a_city_refuel)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0));
    state.find_unit(fighter)->fuel = 5;
    next_round();
    EXPECT_EQ(state.find_unit(fighter)->fuel, 15);
    next_round();
    EXPECT_EQ(state.find_unit(fighter)->fuel, 22); // capped
}

TEST_F(Round_start, aircraft_outside_a_city_lose_fuel_unless_they_moved)
{
    const unit_id_t idle  = add(0, fighter_type, outside());
    const unit_id_t moved = add(0, fighter_type, Tile_coordinate{12, 10});
    state.find_unit(moved)->moved = true;
    next_round();
    EXPECT_EQ(state.find_unit(idle )->fuel, 21);
    EXPECT_EQ(state.find_unit(moved)->fuel, 22);
    EXPECT_FALSE(state.find_unit(moved)->moved);
    next_round(); // it did not move in the last round
    EXPECT_EQ(state.find_unit(moved)->fuel, 21);
}

TEST_F(Round_start, an_aircraft_with_the_last_fuel_is_destroyed)
{
    const unit_id_t fighter = add(0, fighter_type, outside());
    const unit_id_t cargo   = add(0, infantry_unit_type, outside());
    state.find_unit(cargo)->carrier = fighter;
    state.find_unit(fighter)->fuel  = 1;
    next_round();
    EXPECT_EQ(state.find_unit(fighter), nullptr);
    EXPECT_EQ(state.find_unit(cargo),   nullptr);
}

TEST_F(Round_start, a_ship_loses_no_fuel_outside_a_city)
{
    const unit_id_t boat = add(0, 16, outside());
    state.find_unit(boat)->fuel = 10;
    next_round();
    EXPECT_EQ(state.find_unit(boat)->fuel, 10);
}

TEST_F(Round_start, move_points_and_loading_count_are_reset)
{
    state.find_unit(infantry[0])->move_points   = 0;
    state.find_unit(infantry[0])->moved         = true;
    state.find_unit(infantry[0])->loading_count = 3;
    next_round();
    EXPECT_EQ(state.find_unit(infantry[0])->move_points,   30);
    EXPECT_EQ(state.find_unit(infantry[0])->loading_count, 0);
    EXPECT_FALSE(state.find_unit(infantry[0])->moved);
}

TEST_F(Round_start, only_the_units_of_the_player_whose_round_starts_change)
{
    state.find_unit(infantry[1])->move_points = 0;
    next_round();
    EXPECT_EQ(state.find_unit(infantry[1])->move_points, 0);
}

TEST_F(Round_start, a_wounded_unit_gets_one_hit_point_with_probability_one_half)
{
    // Outside a city 3/4 of 5 hit points is 3.75: 3 is under it, 4 is not
    int healed     = 0;
    int not_healed = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed) {
        make_game(2);
        const unit_id_t unit = add(0, infantry_unit_type, outside());
        state.find_unit(unit)->hit_points = 3;
        state.random = Random{seed};
        Random expected_random{seed};
        const bool heals = expected_random.uniform(2) == 0;
        next_round();
        EXPECT_EQ(state.find_unit(unit)->hit_points, heals ? 4 : 3);
        EXPECT_TRUE(state.random == expected_random);
        (heals ? healed : not_healed) += 1;
    }
    EXPECT_GT(healed,     0);
    EXPECT_GT(not_healed, 0);
}

TEST_F(Round_start, a_unit_at_three_quarters_is_not_wounded)
{
    const unit_id_t unit = add(0, infantry_unit_type, outside());
    state.find_unit(unit)->hit_points = 4;
    const Random before = state.random;
    next_round();
    EXPECT_EQ(state.find_unit(unit)->hit_points, 4);
    EXPECT_TRUE(state.random == before);
}

TEST_F(Round_start, random_draws_follow_the_unit_ids)
{
    const unit_id_t first  = add(0, infantry_unit_type, outside());
    const unit_id_t second = add(0, infantry_unit_type, Tile_coordinate{12, 10});
    state.find_unit(first )->hit_points = 1;
    state.find_unit(second)->hit_points = 1;
    state.random = Random{3};
    Random expected_random{3};
    const int first_heal  = (expected_random.uniform(2) == 0) ? 1 : 0;
    const int second_heal = (expected_random.uniform(2) == 0) ? 1 : 0;
    next_round();
    EXPECT_EQ(state.find_unit(first )->hit_points, 1 + first_heal);
    EXPECT_EQ(state.find_unit(second)->hit_points, 1 + second_heal);
}

} // namespace hextiles::test
