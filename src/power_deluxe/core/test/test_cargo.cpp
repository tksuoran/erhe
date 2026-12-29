#include "game_fixture.hpp"

#include "cargo.hpp"
#include "rule_helpers.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t    fighter_type       = 10; // air is cargo of no unit here
constexpr unit_t    air_transport_type = 14; // light ground, space 10, 3 loadings
constexpr unit_t    helichop_type      = 15; // heavy ground, space 5, 3 loadings; advanced air itself
constexpr unit_t    carrier_type       = 19; // advanced air, space 99, 6 loadings
constexpr unit_t    transport_type     = 21; // light and heavy ground, space 99, 6 loadings
constexpr unit_t    light_aa_type      = 23; // heavy ground, hit points 10: size 2
constexpr unit_t    artillery_type     = 25; // heavy ground, hit points 15: size 3
constexpr terrain_t deep_water         = 4;  // allows heavy sea, cost 20, threat 10

}

class Cargo : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        city    = get_city_location(0);
        outside = state.map.neighbor(city, direction_north);
        state.turn = 5;
    }

    [[nodiscard]] auto send_load(const unit_id_t carrier, const unit_id_t unit) -> Command_result
    {
        return send(0, Load_command{.carrier = carrier, .unit = unit});
    }

    [[nodiscard]] auto send_unload(const unit_id_t unit, const Tile_coordinate target) -> Command_result
    {
        return send(0, Unload_command{.unit = unit, .target = target});
    }

    Tile_coordinate city;
    Tile_coordinate outside;
};

TEST_F(Cargo, load_from_the_hex_and_from_a_neighbor_hex)
{
    const unit_id_t transport = add(0, transport_type,     city);
    const unit_id_t neighbor  = add(0, infantry_unit_type, outside);
    EXPECT_EQ(send_load(transport, infantry[0]), Command_result::ok);
    EXPECT_EQ(send_load(transport, neighbor),    Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->carrier, transport);
    EXPECT_EQ(state.find_unit(neighbor)->carrier,    transport);
    EXPECT_TRUE(state.find_unit(neighbor)->location == city);
    EXPECT_EQ(state.find_unit(neighbor)->move_points,    30); // loading costs no move points
    EXPECT_EQ(state.find_unit(transport)->cargo_used,    2);  // 5 / 4 each
    EXPECT_EQ(state.find_unit(transport)->loading_count, 2);
}

TEST_F(Cargo, load_refusals)
{
    const unit_id_t transport = add(0, transport_type,     city);
    const unit_id_t fighter   = add(0, fighter_type,       city);
    const unit_id_t distant   = add(0, infantry_unit_type, state.map.neighbor(outside, direction_north));
    EXPECT_EQ(send_load(no_unit_id,  infantry[0]), Command_result::no_such_unit);
    EXPECT_EQ(send_load(transport,   no_unit_id),  Command_result::no_such_unit);
    EXPECT_EQ(send_load(transport,   infantry[1]), Command_result::not_own_unit);
    EXPECT_EQ(send_load(cities[1],   infantry[0]), Command_result::not_own_unit);
    EXPECT_EQ(send_load(transport,   fighter),     Command_result::not_cargo_of_carrier);
    EXPECT_EQ(send_load(transport,   transport),   Command_result::not_cargo_of_carrier);
    EXPECT_EQ(send_load(transport,   cities[0]),   Command_result::not_cargo_of_carrier);
    EXPECT_EQ(send_load(infantry[0], transport),   Command_result::not_cargo_of_carrier);
    EXPECT_EQ(send_load(transport,   distant),     Command_result::target_not_neighbor);
    load(transport, infantry[0]);
    EXPECT_EQ(send_load(transport,   infantry[0]), Command_result::unit_is_carried);
}

TEST_F(Cargo, the_space_can_be_filled_exactly)
{
    const unit_id_t helichop  = add(0, helichop_type,  city); // space 5
    const unit_id_t light_aa  = add(0, light_aa_type,  city);
    const unit_id_t another   = add(0, light_aa_type,  city);
    const unit_id_t artillery = add(0, artillery_type, city);
    EXPECT_EQ(send_load(helichop, light_aa), Command_result::ok); // 2
    EXPECT_EQ(send_load(helichop, another),  Command_result::ok); // 4
    EXPECT_EQ(send_load(helichop, artillery), Command_result::no_cargo_space); // 7
    EXPECT_EQ(send_unload(another, outside), Command_result::ok); // 2
    state.find_unit(helichop)->loading_count = 0;
    EXPECT_EQ(send_load(helichop, artillery), Command_result::ok); // 5
    EXPECT_EQ(state.find_unit(helichop)->cargo_used, 5);
}

TEST_F(Cargo, loads_and_unloads_share_the_limit_of_the_turn)
{
    const unit_id_t transport = add(0, air_transport_type, city); // 3 in a turn
    const unit_id_t second    = add(0, infantry_unit_type, city);
    const unit_id_t third     = add(0, infantry_unit_type, city);
    EXPECT_EQ(send_load(transport, infantry[0]),   Command_result::ok);
    EXPECT_EQ(send_load(transport, second),        Command_result::ok);
    EXPECT_EQ(send_unload(infantry[0], outside),   Command_result::ok);
    EXPECT_EQ(send_load(transport, third),         Command_result::loading_limit_reached);
    EXPECT_EQ(send_unload(second, outside),        Command_result::loading_limit_reached);
}

TEST_F(Cargo, the_city_load_flag_needs_a_city)
{
    const unit_id_t transport = add(0, air_transport_type, outside);
    EXPECT_EQ(send_load(transport, infantry[0]), Command_result::carrier_not_in_city);

    Tiles tiles = get_tiles();
    tiles.get_unit_type(air_transport_type).flags &= ~(1u << Unit_flags::bit_city_load);
    EXPECT_EQ(execute(tiles, state, 0, Load_command{.carrier = transport, .unit = infantry[0]}, events), Command_result::ok);
}

TEST_F(Cargo, unloading_is_a_move_of_the_carried_unit)
{
    const unit_id_t transport = add(0, transport_type, city);
    load(transport, infantry[0]);
    EXPECT_EQ(send_unload(infantry[0], outside), Command_result::ok);
    const Unit& unit = *state.find_unit(infantry[0]);
    EXPECT_EQ(unit.carrier, no_unit_id);
    EXPECT_TRUE(unit.location == outside);
    EXPECT_TRUE(unit.moved);
    EXPECT_EQ(unit.move_points, 15); // 30 - 15
    EXPECT_EQ(state.find_unit(transport)->cargo_used,    0);
    EXPECT_EQ(state.find_unit(transport)->loading_count, 1);
    EXPECT_EQ(send_unload(infantry[0], city), Command_result::unit_not_carried);
}

TEST_F(Cargo, unloading_follows_the_rules_of_a_move)
{
    const unit_id_t       transport = add(0, transport_type, city);
    const Tile_coordinate south     = state.map.neighbor(city, direction_south);
    load(transport, infantry[0]);
    EXPECT_EQ(send_unload(infantry[0], city),                                             Command_result::target_not_neighbor);
    EXPECT_EQ(send_unload(infantry[0], state.map.neighbor(outside, direction_north)),     Command_result::target_not_neighbor);
    set_terrain(outside, deep_water);
    EXPECT_EQ(send_unload(infantry[0], outside), Command_result::terrain_not_passable);
    const unit_id_t other = add(0, infantry_unit_type, south);
    EXPECT_EQ(send_unload(infantry[0], south),   Command_result::battle_type_taken);
    state.find_unit(other)->player = 1;
    EXPECT_EQ(send_unload(infantry[0], south),   Command_result::target_has_enemy); // no attack
    state.remove_unit(other);
    state.find_unit(infantry[0])->move_points = 14;
    EXPECT_EQ(send_unload(infantry[0], south),   Command_result::not_enough_move_points);
}

TEST_F(Cargo, an_aircraft_unloads_others_only_in_a_city)
{
    const unit_id_t transport = add(0, air_transport_type, outside);
    load(transport, infantry[0]);
    const Tile_coordinate target = state.map.neighbor(outside, direction_north);
    EXPECT_EQ(send_unload(infantry[0], target), Command_result::carrier_not_in_city);
    set_terrain(outside, find_city_terrain(1));
    EXPECT_EQ(send_unload(infantry[0], target), Command_result::ok);
}

// Rule R26
TEST_F(Cargo, an_aircraft_that_loads_anywhere_unloads_anywhere)
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(helichop_type).flags &= ~(1u << Unit_flags::bit_city_load);
    EXPECT_FALSE(unloads_anywhere(get_tiles().get_unit_type(helichop_type)));
    EXPECT_FALSE(unloads_anywhere(get_tiles().get_unit_type(air_transport_type)));
    EXPECT_TRUE (unloads_anywhere(get_tiles().get_unit_type(transport_type)));
    EXPECT_TRUE (unloads_anywhere(tiles.get_unit_type(helichop_type)));

    const Tile_coordinate target     = state.map.neighbor(outside, direction_north);
    const unit_id_t       helicopter = add(0, helichop_type, outside);
    const unit_id_t       gun        = add(0, artillery_type, target);
    EXPECT_EQ(send_load(helicopter, gun), Command_result::carrier_not_in_city);
    EXPECT_EQ(execute(tiles, state, 0, Load_command{.carrier = helicopter, .unit = gun}, events), Command_result::ok);
    EXPECT_EQ(state.find_unit(gun)->carrier, helicopter);
    EXPECT_EQ(send_unload(gun, target), Command_result::carrier_not_in_city);
    EXPECT_EQ(execute(tiles, state, 0, Unload_command{.unit = gun, .target = target}, events), Command_result::ok);
    EXPECT_EQ(state.find_unit(gun)->carrier, no_unit_id);
    EXPECT_TRUE(state.find_unit(gun)->location == target);
}

TEST_F(Cargo, an_aircraft_drops_parachuted_units_anywhere)
{
    constexpr unit_t parachute_type = 3;
    const unit_id_t transport = add(0, air_transport_type, outside);
    const unit_id_t soldier   = add(0, parachute_type,     city);
    load(transport, soldier);
    EXPECT_EQ(send_unload(soldier, state.map.neighbor(outside, direction_north)), Command_result::ok);
    EXPECT_EQ(state.find_unit(soldier)->carrier, no_unit_id);
}

TEST_F(Cargo, a_ship_unloads_anywhere)
{
    const Tile_coordinate water = outside;
    const Tile_coordinate coast = state.map.neighbor(water, direction_north);
    set_terrain(water, 5);
    const unit_id_t transport = add(0, transport_type, water);
    load(transport, infantry[0]);
    EXPECT_EQ(send_unload(infantry[0], coast), Command_result::ok);
}

TEST_F(Cargo, a_ship_at_sea_loads_from_the_shore_and_unloads_in_a_later_turn)
{
    const Tile_coordinate shore = state.map.neighbor(outside, direction_north);
    set_terrain(outside, 5);
    const unit_id_t transport = add(0, transport_type,     outside);
    const unit_id_t soldier   = add(0, infantry_unit_type, shore);
    EXPECT_EQ(send_load(transport, soldier), Command_result::ok);
    EXPECT_EQ(state.find_unit(soldier)->carrier, transport);
    EXPECT_TRUE(state.find_unit(soldier)->location == outside);

    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send_unload(soldier, shore), Command_result::ok);
    EXPECT_EQ(state.find_unit(soldier)->carrier, no_unit_id);
    EXPECT_TRUE(state.find_unit(soldier)->location == shore);
}

TEST_F(Cargo, cargo_moves_with_its_carrier_also_when_nested)
{
    set_terrain(outside, deep_water);
    const unit_id_t ship     = add(0, carrier_type,  city);
    const unit_id_t helichop = add(0, helichop_type, city);
    const unit_id_t light_aa = add(0, light_aa_type, city);
    EXPECT_EQ(send_load(helichop, light_aa), Command_result::ok);
    EXPECT_EQ(send_load(ship,     helichop), Command_result::ok);
    EXPECT_EQ(send(0, Move_command{.unit = ship, .target = outside}), Command_result::ok);
    EXPECT_TRUE(state.find_unit(helichop)->location == outside);
    EXPECT_TRUE(state.find_unit(light_aa)->location == outside);

    // Only the outer carrier can act
    EXPECT_EQ(send_unload(light_aa, city), Command_result::unit_is_carried);

    // Everything is destroyed with it
    state.find_unit(ship)->hit_points = 1;
    state.find_unit(ship)->experience = 0;
    const unit_id_t enemy = add(1, fighter_type, state.map.neighbor(outside, direction_north));
    state.current_player = 1;
    EXPECT_EQ(send(1, Move_command{.unit = enemy, .target = outside}), Command_result::ok);
    EXPECT_EQ(state.find_unit(ship),     nullptr);
    EXPECT_EQ(state.find_unit(helichop), nullptr);
    EXPECT_EQ(state.find_unit(light_aa), nullptr);
    EXPECT_EQ(count_events(Event_type::unit_destroyed), 3);
}

TEST_F(Cargo, a_unit_loaded_out_of_a_fallen_city_leaves_it)
{
    const unit_id_t transport = add(0, air_transport_type, outside);
    set_terrain(outside, find_city_terrain(1));
    state.find_unit(cities[0])->hit_points = 0;
    EXPECT_EQ(send_load(transport, infantry[0]), Command_result::ok);
    EXPECT_EQ(state.find_unit(cities[0]), nullptr);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, cities[0]).cause, Event_cause::city_undefended);
}

TEST_F(Cargo, a_capturing_carrier_sets_its_cargo_down)
{
    set_terrain(outside, find_city_terrain(2));
    const unit_id_t transport = add(0, transport_type, outside);
    const unit_id_t second    = add(0, infantry_unit_type, city);
    load(transport, infantry[0]);
    load(transport, second);
    EXPECT_EQ(send(0, Capture_command{.unit = transport}), Command_result::ok);
    EXPECT_TRUE(is_city(get_tiles(), *state.find_unit(transport)));
    EXPECT_EQ(state.find_unit(transport)->cargo_used, 0);
    for (const unit_id_t id : {infantry[0], second}) {
        EXPECT_EQ(state.find_unit(id)->carrier, no_unit_id);
        EXPECT_TRUE(state.find_unit(id)->location == outside);
    }
    const Game_event event = find_event(Event_type::city_captured, transport);
    EXPECT_EQ(event.unit_type, get_tiles().get_city_unit_type(2));
    EXPECT_TRUE(event.location == outside);
}

TEST_F(Cargo, a_city_must_hold_the_cargo_of_the_capturing_carrier)
{
    set_terrain(outside, find_city_terrain(2));
    const unit_id_t transport = add(0, transport_type, outside);
    for (int i = 0; i < (own_city_stack_limit - 1); ++i) {
        load(transport, add(0, infantry_unit_type, outside));
    }
    load(transport, infantry[0]); // with the city one more than it holds
    EXPECT_EQ(send(0, Capture_command{.unit = transport}), Command_result::stack_full);
    EXPECT_EQ(send_unload(infantry[0], state.map.neighbor(outside, direction_north)), Command_result::ok);
    EXPECT_EQ(send(0, Capture_command{.unit = transport}), Command_result::ok);
}

} // namespace power_deluxe::test
