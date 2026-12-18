#include "game_fixture.hpp"

namespace hextiles::test {

namespace {

constexpr unit_t   fighter_type  = 10;
constexpr unit_t   boat_type     = 16;
constexpr terrain_t water_low    = 5;  // mask 163, cost 20, threat 5
constexpr terrain_t forest       = 41; // mask 15, cost 30, threat 12
constexpr terrain_t peak         = 28; // mask 7, cost 30, threat 19

}

class Movement : public Game_fixture
{
protected:
    [[nodiscard]] auto north_of_city() const -> Tile_coordinate
    {
        return state.map.neighbor(get_city_location(0), direction_north);
    }

    void set_terrain(const Tile_coordinate position, const terrain_t terrain)
    {
        state.map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(terrain));
    }

    auto add(const int player, const unit_t type, const Tile_coordinate position) -> unit_id_t
    {
        return state.add_unit(get_tiles(), player, type, position);
    }

    [[nodiscard]] auto move(const unit_id_t unit, const Tile_coordinate target) -> Command_result
    {
        return send(0, Move_command{.unit = unit, .target = target});
    }
};

TEST_F(Movement, terrain_mask_needs_a_common_bit)
{
    set_terrain(north_of_city(), water_low); // allows air, advanced air, sea, submarine, not ground
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::terrain_not_passable);

    const unit_id_t fighter = add(0, fighter_type, get_city_location(0));
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::ok);
}

TEST_F(Movement, ground_unit_pays_the_move_cost_of_the_terrain)
{
    // Infantry has 30 move points, plain costs 15
    const Tile_coordinate first  = north_of_city();
    const Tile_coordinate second = state.map.neighbor(first, direction_north);
    const Tile_coordinate third  = state.map.neighbor(second, direction_north);
    EXPECT_EQ(move(infantry[0], first), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->move_points, 15);
    EXPECT_EQ(move(infantry[0], second), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->move_points, 0);
    EXPECT_EQ(move(infantry[0], third), Command_result::not_enough_move_points);
}

TEST_F(Movement, move_cost_must_be_covered_exactly_or_more)
{
    set_terrain(north_of_city(), forest); // cost 30
    state.find_unit(infantry[0])->move_points = 29;
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::not_enough_move_points);
    state.find_unit(infantry[0])->move_points = 30;
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->move_points, 0);
}

TEST_F(Movement, aircraft_needs_and_uses_one_move_point)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0));
    set_terrain(north_of_city(), forest); // costs 30 for ground units
    state.find_unit(fighter)->move_points = 0;
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::not_enough_move_points);
    state.find_unit(fighter)->move_points = 1;
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->move_points, 0);
}

TEST_F(Movement, a_unit_with_a_tank_uses_one_fuel_per_move)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0)); // fuel 22
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->fuel, 21);
    EXPECT_EQ(move(fighter, state.map.neighbor(north_of_city(), direction_north)), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->fuel, 20);
}

TEST_F(Movement, moving_into_an_own_city_uses_no_fuel)
{
    const unit_id_t fighter = add(0, fighter_type, north_of_city());
    EXPECT_EQ(move(fighter, get_city_location(0)), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->fuel, 22);
}

TEST_F(Movement, an_aircraft_is_destroyed_when_the_fuel_ends)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0));
    const unit_id_t cargo   = add(0, infantry_unit_type, get_city_location(0));
    state.find_unit(cargo)->carrier = fighter;
    state.find_unit(fighter)->fuel  = 1;
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter), nullptr);
    EXPECT_EQ(state.find_unit(cargo),   nullptr); // cargo goes with its carrier
}

TEST_F(Movement, a_ship_without_fuel_is_stuck)
{
    const Tile_coordinate water_a = north_of_city();
    const Tile_coordinate water_b = state.map.neighbor(water_a, direction_north);
    set_terrain(water_a, water_low);
    set_terrain(water_b, water_low);
    const unit_id_t boat = add(0, boat_type, water_a); // fuel 70, 80 move points, cost 20, threat 5 < defense 13
    state.find_unit(boat)->fuel = 1;
    EXPECT_EQ(move(boat, water_b), Command_result::ok);
    EXPECT_EQ(state.find_unit(boat)->fuel, 0);
    ASSERT_NE(state.find_unit(boat), nullptr);
    EXPECT_EQ(move(boat, water_a), Command_result::out_of_fuel);
}

TEST_F(Movement, no_two_units_of_one_battle_type_outside_a_city)
{
    const Tile_coordinate target = north_of_city();
    add(0, infantry_unit_type, target);
    EXPECT_EQ(move(infantry[0], target), Command_result::battle_type_taken);

    const unit_id_t fighter = add(0, fighter_type, get_city_location(0)); // another battle type
    EXPECT_EQ(move(fighter, target), Command_result::ok);
}

TEST_F(Movement, carried_units_do_not_take_a_battle_type)
{
    const Tile_coordinate target  = north_of_city();
    const unit_id_t       carried = add(0, infantry_unit_type, target);
    state.find_unit(carried)->carrier = cities[0];
    EXPECT_EQ(move(infantry[0], target), Command_result::ok);
}

TEST_F(Movement, a_carried_unit_can_not_move_by_itself_yet)
{
    const unit_id_t carried = add(0, infantry_unit_type, get_city_location(0));
    state.find_unit(carried)->carrier = cities[0];
    EXPECT_EQ(move(carried, north_of_city()), Command_result::unit_is_carried);
}

TEST_F(Movement, an_own_city_holds_fourteen_units)
{
    const Tile_coordinate city  = get_city_location(0);
    const unit_id_t       mover = add(0, infantry_unit_type, north_of_city());
    // The city and infantry[0] are there; 11 more make 13
    for (int i = 0; i < 11; ++i) {
        add(0, infantry_unit_type, city);
    }
    // Carried units are not in the hex
    for (int i = 0; i < 3; ++i) {
        state.find_unit(add(0, infantry_unit_type, city))->carrier = cities[0];
    }
    EXPECT_EQ(move(mover, city), Command_result::ok); // 14th
    const unit_id_t another = add(0, infantry_unit_type, north_of_city());
    EXPECT_EQ(move(another, city), Command_result::stack_full);
}

TEST_F(Movement, an_enemy_in_the_target_refuses_the_move_for_now)
{
    const unit_id_t enemy = add(1, infantry_unit_type, north_of_city());
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::target_has_enemy);

    // A carried enemy is not in the hex
    state.find_unit(enemy)->carrier = cities[1];
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
}

TEST_F(Movement, an_enemy_city_is_an_enemy_in_the_hex)
{
    state.find_unit(cities[1])->location = north_of_city();
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::target_has_enemy);
}

TEST_F(Movement, a_move_is_checked_for_terrain_move_points_fuel_then_enemy)
{
    set_terrain(north_of_city(), water_low);
    add(1, infantry_unit_type, north_of_city());
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::terrain_not_passable);
}

TEST_F(Movement, threat_at_or_below_the_defense_does_no_damage)
{
    // Plain threat 9, infantry defense 14
    const Random before = state.random;
    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points,      5);
    EXPECT_EQ(state.find_unit(infantry[0])->terrain_defense, 14);
    EXPECT_TRUE(state.random == before); // no draw
}

TEST_F(Movement, an_aircraft_takes_no_threat_damage)
{
    const unit_id_t fighter = add(0, fighter_type, get_city_location(0)); // defense 11
    set_terrain(north_of_city(), peak); // threat 19
    const Random before = state.random;
    EXPECT_EQ(move(fighter, north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->hit_points, 10);
    EXPECT_TRUE(state.random == before);
}

TEST_F(Movement, threat_above_the_defense_damages_by_a_draw_below_the_difference)
{
    // Peak mask 7 allows light ground. Threat 19, defense 4: damage is uniform in [0, 15)
    set_terrain(north_of_city(), peak);
    Unit* unit = state.find_unit(infantry[0]);
    unit->terrain_defense = 4;
    unit->hit_points      = 100;
    state.random          = Random{7};
    Random expected_random{7};
    const int damage = expected_random.uniform(15);

    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
    EXPECT_LT(damage, 15);
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points,      100 - damage);
    EXPECT_EQ(state.find_unit(infantry[0])->terrain_defense, (damage > 0) ? 3 : 4);
    EXPECT_TRUE(state.random == expected_random);
}

TEST_F(Movement, terrain_defense_does_not_go_below_zero)
{
    set_terrain(north_of_city(), peak);
    Unit* unit = state.find_unit(infantry[0]);
    unit->terrain_defense = 0;
    unit->hit_points      = 100;
    state.random          = Random{7};
    Random expected_random{7};
    ASSERT_GT(expected_random.uniform(19), 0);

    EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->terrain_defense, 0);
}

TEST_F(Movement, damage_to_zero_hit_points_destroys_the_unit_and_its_cargo)
{
    set_terrain(north_of_city(), peak);
    bool destroyed = false;
    for (uint64_t seed = 1; seed < 100 && !destroyed; ++seed) {
        Random probe{seed};
        if (probe.uniform(15) == 0) {
            continue;
        }
        make_game(2);
        set_terrain(north_of_city(), peak);
        const unit_id_t cargo = add(0, infantry_unit_type, get_city_location(0));
        state.find_unit(cargo)->carrier = infantry[0];
        Unit* unit = state.find_unit(infantry[0]);
        unit->terrain_defense = 4;
        unit->hit_points      = 1;
        state.random         = Random{seed};
        EXPECT_EQ(move(infantry[0], north_of_city()), Command_result::ok);
        EXPECT_EQ(state.find_unit(infantry[0]), nullptr);
        EXPECT_EQ(state.find_unit(cargo),       nullptr);
        destroyed = true;
    }
    EXPECT_TRUE(destroyed);
}

} // namespace hextiles::test
