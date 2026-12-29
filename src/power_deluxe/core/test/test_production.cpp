#include "game_fixture.hpp"

#include "rule_helpers.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t fighter_type   = 10; // tech level 38
constexpr unit_t anti_tank_type = 4;  // tech level 22
constexpr unit_t panzer_type    = 7;
constexpr unit_t t_boat_type    = 17;
constexpr unit_t missile_type   = 28; // production time 0
constexpr unit_t city_4_type    = 32;

}

class Production : public Game_fixture
{
protected:
    // The next turn of player 0 starts
    void next_turn()
    {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    }

    [[nodiscard]] auto production(const unit_t type, const int player = 0) -> Command_result
    {
        return send(player, Set_production_command{.city = cities[player], .type = type});
    }

    [[nodiscard]] auto count_type(const unit_t type) const -> int
    {
        int count = 0;
        for (const Unit& unit : state.units) {
            count += ((unit.player == 0) && (unit.type == type)) ? 1 : 0;
        }
        return count;
    }
};

TEST_F(Production, choose_a_unit_type_or_none)
{
    EXPECT_EQ(production(infantry_unit_type), Command_result::ok);
    EXPECT_EQ(state.find_unit(cities[0])->production, infantry_unit_type);
    EXPECT_EQ(production(Unit_none), Command_result::ok);
    EXPECT_EQ(state.find_unit(cities[0])->production, Unit_none);
}

TEST_F(Production, the_type_needs_a_production_time_and_is_no_city)
{
    EXPECT_EQ(production(missile_type), Command_result::production_not_allowed); // time 0
    EXPECT_EQ(production(city_4_type),  Command_result::production_not_allowed);
    EXPECT_EQ(production(-1),           Command_result::bad_unit_type);
    EXPECT_EQ(production(static_cast<unit_t>(get_tiles().get_unit_type_count())), Command_result::bad_unit_type);
}

TEST_F(Production, the_tech_level_is_compared_to_technology_times_factor_over_ten)
{
    // Technology 33 and factor 10 give 33: tech level 22 is allowed, 38 is not
    EXPECT_EQ(production(anti_tank_type), Command_result::ok);
    EXPECT_EQ(production(fighter_type),   Command_result::technology_too_low);

    state.players[0].technology = 38;
    EXPECT_EQ(production(fighter_type), Command_result::ok);

    // 33 * 11 / 10 = 36 (truncated), 33 * 12 / 10 = 39
    state.players[0].technology            = 33;
    state.parameters.technology_factor     = 11;
    EXPECT_EQ(production(fighter_type), Command_result::technology_too_low);
    state.parameters.technology_factor     = 12;
    EXPECT_EQ(production(fighter_type), Command_result::ok);
}

// Rule R6
TEST_F(Production, a_type_that_can_not_move_out_of_the_city_is_refused)
{
    const Tile_coordinate location = state.find_unit(cities[0])->location;
    EXPECT_EQ(production(t_boat_type), Command_result::product_can_not_leave);
    EXPECT_EQ(state.find_unit(cities[0])->production, Unit_none);

    set_terrain(state.map.neighbor(location, direction_south), 1); // water
    EXPECT_EQ(production(t_boat_type),        Command_result::ok);
    EXPECT_EQ(production(infantry_unit_type), Command_result::ok);
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor(location, direction), 1);
    }
    EXPECT_EQ(production(infantry_unit_type), Command_result::product_can_not_leave);
    state.players[0].technology = 38;
    EXPECT_EQ(production(fighter_type), Command_result::ok);
}

// Rule R6
TEST_F(Production, a_change_of_the_product_keeps_half_of_the_progress_for_the_same_way_to_move)
{
    Unit& city = *state.find_unit(cities[0]);
    state.players[0].technology = 38;
    set_terrain(state.map.neighbor(city.location, direction_south), 1); // water
    const auto change = [this, &city](const unit_t from, const unit_t to, const int progress) -> int {
        city.production          = from;
        city.production_progress = progress;
        EXPECT_EQ(production(to), Command_result::ok);
        return city.production_progress;
    };
    EXPECT_EQ(change(infantry_unit_type, infantry_unit_type, 5), 5); // no change
    EXPECT_EQ(change(infantry_unit_type, anti_tank_type,     4), 2);
    EXPECT_EQ(change(infantry_unit_type, panzer_type,        5), 2); // light and heavy ground; rounded down
    EXPECT_EQ(change(infantry_unit_type, fighter_type,       5), 0);
    EXPECT_EQ(change(fighter_type,       t_boat_type,        5), 0);
    EXPECT_EQ(change(infantry_unit_type, Unit_none,          5), 0);
    EXPECT_EQ(change(Unit_none,          infantry_unit_type, 5), 0);
}

TEST_F(Production, only_the_own_city_can_be_set)
{
    EXPECT_EQ(send(0, Set_production_command{.city = infantry[0],      .type = infantry_unit_type}), Command_result::not_a_city);
    EXPECT_EQ(send(0, Set_production_command{.city = cities[1],        .type = infantry_unit_type}), Command_result::not_own_unit);
    EXPECT_EQ(send(0, Set_production_command{.city = 12345,            .type = infantry_unit_type}), Command_result::no_such_unit);
    EXPECT_EQ(send(1, Set_production_command{.city = cities[1],        .type = infantry_unit_type}), Command_result::not_current_player);
}

TEST_F(Production, a_producing_city_adds_one_to_its_progress_each_turn)
{
    state.find_unit(cities[0])->production = fighter_type;
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 1);
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 2);

    state.find_unit(cities[0])->production = Unit_none;
    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 2);
}

TEST_F(Production, the_product_appears_when_the_progress_reaches_the_time)
{
    // Infantry time 6, city size 4: S = 16. 6 * 10 / 16 = 3, 3 * 10 / 10 = 3 turns
    state.find_unit(cities[0])->production = infantry_unit_type;
    next_turn();
    next_turn();
    EXPECT_EQ(count_type(infantry_unit_type), 1);
    next_turn();
    ASSERT_EQ(count_type(infantry_unit_type), 2);

    const Unit& product = state.units.back();
    EXPECT_EQ(product.type, infantry_unit_type);
    EXPECT_EQ(product.player, 0);
    EXPECT_TRUE(product.location == get_city_location(0));
    EXPECT_EQ(product.hit_points,      5);
    EXPECT_EQ(product.experience,      10);
    EXPECT_EQ(product.terrain_defense, 14);
    EXPECT_EQ(product.move_points,     30);
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 0);

    next_turn();
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 1);
}

TEST_F(Production, the_time_is_divided_before_the_production_factor)
{
    // 6 * 10 / 16 = 3, then 3 * 15 / 10 = 4. Multiplying first would give 90 / 16 = 5.
    state.parameters.production_factor     = 15;
    state.find_unit(cities[0])->production = infantry_unit_type;
    for (int i = 0; i < 3; ++i) {
        next_turn();
    }
    EXPECT_EQ(count_type(infantry_unit_type), 1);
    next_turn();
    EXPECT_EQ(count_type(infantry_unit_type), 2);
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 0);
}

TEST_F(Production, a_smaller_city_is_slower)
{
    // Size 2: S = 12, 60 / 12 = 5 turns
    state.find_unit(cities[0])->type = get_tiles().get_city_unit_type(2);
    state.find_unit(cities[0])->production = infantry_unit_type;
    for (int i = 0; i < 4; ++i) {
        next_turn();
    }
    EXPECT_EQ(count_type(infantry_unit_type), 1);
    next_turn();
    EXPECT_EQ(count_type(infantry_unit_type), 2);
}

// Rule R24
TEST_F(Production, fields_near_the_city_make_it_faster)
{
    constexpr terrain_t broken_field = 38;
    const Tile_coordinate city  = get_city_location(0);
    const Unit&           unit  = *state.find_unit(cities[0]);
    const int             time  = get_tiles().get_unit_type(panzer_type).production_time;
    const auto get_time = [this, &unit]() -> int { return get_production_time(get_tiles(), state.map, unit, panzer_type, 10); };
    EXPECT_EQ(count_city_fields(get_tiles(), state.map, city), 0);
    EXPECT_EQ(get_time(), (time * 10) / 16); // size 4

    set_terrain(state.map.neighbor(city, direction_north), Terrain_field);
    set_terrain(state.map.neighbor(city, direction_south), Terrain_field);
    set_terrain(state.map.neighbor(city, direction_north_east), broken_field);
    const Tile_coordinate second_ring = state.map.neighbor(state.map.neighbor(city, direction_north), direction_north);
    set_terrain(second_ring, Terrain_field);
    set_terrain(state.map.neighbor(second_ring, direction_north), Terrain_field); // too far
    EXPECT_EQ(count_city_fields(get_tiles(), state.map, city), 3);
    EXPECT_EQ(get_time(), (time * 10) / 19);

    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor(city, direction), Terrain_field);
    }
    EXPECT_EQ(count_city_fields(get_tiles(), state.map, city), max_city_field_count);
    EXPECT_EQ(get_time(), (time * 10) / 21);
    EXPECT_EQ(get_production_time(get_tiles(), unit.type, panzer_type, 10, max_city_field_count), get_time());

    // The product appears by that time
    state.find_unit(cities[0])->production = panzer_type;
    for (int turn = 1; turn < get_time(); ++turn) {
        next_turn();
    }
    EXPECT_EQ(count_type(panzer_type), 0);
    next_turn();
    EXPECT_EQ(count_type(panzer_type), 1);
}

TEST_F(Production, a_full_stack_makes_the_product_wait)
{
    for (int i = 0; i < (own_city_stack_limit - 2); ++i) { // the city, infantry[0] and these fill it
        add(0, infantry_unit_type, get_city_location(0));
    }
    state.find_unit(cities[0])->production = infantry_unit_type;
    const int infantry_count = count_type(infantry_unit_type);
    for (int i = 0; i < 4; ++i) {
        next_turn();
    }
    EXPECT_EQ(count_type(infantry_unit_type), infantry_count);
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 4); // keeps counting

    state.remove_unit(infantry[0]);
    next_turn();
    EXPECT_EQ(count_type(infantry_unit_type), infantry_count); // one removed, one made
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 2); // 5 - 3
}

TEST_F(Production, a_full_unit_list_makes_the_product_wait)
{
    const Tile_coordinate far_away{10, 10};
    while (state.get_unit_count(0) < max_unit_count) {
        add(0, infantry_unit_type, far_away);
    }
    state.find_unit(cities[0])->production = infantry_unit_type;
    for (int i = 0; i < 3; ++i) {
        next_turn();
    }
    EXPECT_EQ(state.get_unit_count(0), max_unit_count);
    EXPECT_EQ(state.find_unit(cities[0])->production_progress, 3);
}

} // namespace power_deluxe::test
