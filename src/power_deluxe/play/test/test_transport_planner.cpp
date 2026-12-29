#include "transport_fixture.hpp"

#include "route_planner.hpp"

#include <chrono>

namespace power_deluxe::test {

class Transport_planner_test : public Transport_fixture
{
};

TEST_F(Transport_planner_test, each_closed_way_has_its_reason)
{
    const unit_id_t infantry_unit = add(0, infantry_unit_type, {4, 8});
    EXPECT_STREQ(c_str(planner.plan(Transport_request{}, Transport_way::by_ship).obstacle), c_str(Transport_obstacle::no_units));
    expect_obstacle(Transport_way::by_parachute, infantry_unit, target, Transport_obstacle::no_parachute);
    expect_obstacle(Transport_way::by_air,       infantry_unit, target, Transport_obstacle::no_city_there);
    expect_obstacle(Transport_way::by_ship,      infantry_unit, target, Transport_obstacle::no_carrier); // the city has no port, so it makes no ship
    expect_obstacle(Transport_way::by_ship,      infantry_unit, {8, 8}, Transport_obstacle::target_terrain);

    state.players[0].technology = 10;
    expect_obstacle(Transport_way::by_ship, infantry_unit, target, Transport_obstacle::no_carrier);
    state.players[0].technology = 70;

    const unit_id_t panzer = add(0, panzer_type, {5, 8});
    expect_obstacle(Transport_way::by_air, panzer, target, Transport_obstacle::not_cargo); // more than a helicopter takes

    // Nobody knows the water between
    const unit_id_t ship = add(0, ship_type, {7, 8});
    expect_obstacle(Transport_way::by_ship, infantry_unit, target, Transport_obstacle::none);
    state.map.for_each_tile(
        [this](const Tile_coordinate position) -> void {
            if (((position.x >= 8) && (position.x <= 9)) || (position.x >= 17)) {
                state.known_terrain[0].known[static_cast<std::size_t>(position.x + (position.y * state.map.width()))] = false;
            }
        }
    );
    memory = Enemy_memory{};
    units.assign(1, *state.find_unit(infantry_unit));
    carriers.assign(1, Transport_carrier{.unit = ship, .type = ship_type});
    look(); // reveals nothing
    request = Transport_request{.units = units, .target = target, .carriers = carriers};
    EXPECT_STREQ(c_str(planner.plan(request, Transport_way::by_ship).obstacle), c_str(Transport_obstacle::no_connection));
    request.target = {9, 8};
    EXPECT_STREQ(c_str(planner.plan(request, Transport_way::by_ship).obstacle), c_str(Transport_obstacle::target_unknown));
    learn_all();

    load(ship, infantry_unit);
    units.assign(1, *state.find_unit(infantry_unit));
    carriers.clear();
    look();
    request = Transport_request{.units = units, .target = target, .carriers = carriers};
    EXPECT_STREQ(c_str(planner.plan(request, Transport_way::by_ship).obstacle), c_str(Transport_obstacle::aboard_another));
}

TEST_F(Transport_planner_test, no_place_here_or_there)
{
    // The island of the target has a rim that nobody on land can enter
    for (const coordinate_t x : {coordinate_t{11}, coordinate_t{15}}) {
        for (coordinate_t y = 0; y < state.map.height(); ++y) {
            set_terrain({x, y}, 47);
        }
    }
    learn_all();
    const unit_id_t unit = add(0, parachute_type, {4, 8});
    static_cast<void>(add(0, ship_type, {8, 8}));
    expect_obstacle(Transport_way::by_ship,      unit, target, Transport_obstacle::no_shore_there);
    expect_obstacle(Transport_way::by_parachute, unit, target, Transport_obstacle::none);
    for (coordinate_t y = 0; y < state.map.height(); ++y) {
        set_terrain({5, y}, 47);
        set_terrain({1, y}, 47);
    }
    learn_all();
    expect_obstacle(Transport_way::by_ship, unit, target, Transport_obstacle::no_shore_here);
    static_cast<void>(add(0, aircraft_type, home_city));
    state.remove_unit(state.units[1].id); // the city
    expect_obstacle(Transport_way::by_parachute, unit, target, Transport_obstacle::no_city_here);
}

TEST_F(Transport_planner_test, the_fuel_of_an_aircraft_at_the_edge)
{
    make_islands(50, 16, [](const Tile_coordinate position) -> bool { return (position.x < 10) || ((position.x > 20) && (position.x < 35)); });
    static_cast<void>(add_city(0, home_city));
    const unit_id_t unit     = add(0, parachute_type, home_city);
    const unit_id_t aircraft = add(0, aircraft_type, home_city); // 34 fuel
    // Dropped one hex before the target at 18 the aircraft needs 17 out and 17 back
    Transport_plan way = plan({unit}, {21, 8}, Transport_way::by_parachute);
    EXPECT_EQ(way.obstacle, Transport_obstacle::none);
    EXPECT_EQ(state.map.distance(home_city, way.unload_hex), 17);
    EXPECT_TRUE(way.can_return);
    Transport_run result;
    ASSERT_NO_FATAL_FAILURE(run(aircraft, {unit}, {21, 8}, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    ASSERT_NE(state.find_unit(aircraft), nullptr);
    EXPECT_EQ(state.find_unit(aircraft)->location, home_city);

    // To a city
    state.remove_unit(unit);
    const unit_id_t walker = add(0, infantry_unit_type, home_city);
    static_cast<void>(add_city(0, {24, 8}));
    EXPECT_EQ(plan({walker}, {25, 8}, Transport_way::by_air).obstacle, Transport_obstacle::none); // it fuels there
    state.remove_unit(state.units.back().id);
    EXPECT_EQ(plan({walker}, {25, 8}, Transport_way::by_air).obstacle, Transport_obstacle::not_enough_fuel); // nobody owns it: 21 out and 21 back
}

TEST_F(Transport_planner_test, the_faster_one_of_two_ways_is_the_best)
{
    const unit_id_t unit = add(0, parachute_type, {5, 8});
    static_cast<void>(add(0, ship_type, {7, 8}));
    static_cast<void>(add(0, aircraft_type, home_city));
    Transport_plans plans = plan_all({unit}, target);
    ASSERT_EQ(plans[0].obstacle, Transport_obstacle::none);
    ASSERT_EQ(plans[2].obstacle, Transport_obstacle::none);
    const Transport_plan* best = find_best(plans);
    ASSERT_NE(best, nullptr);
    EXPECT_LE(best->turns, plans[0].turns);
    EXPECT_LE(best->turns, plans[2].turns);

    // Without its own ship nearby the parachute is faster than a new ship from a port far away
    static_cast<void>(add_city(0, {6, 1}));
    for (const Unit& other : std::vector<Unit>{state.units}) {
        if (other.type == ship_type) {
            state.remove_unit(other.id);
        }
    }
    plans = plan_all({unit}, target);
    ASSERT_EQ(plans[0].obstacle, Transport_obstacle::none);
    EXPECT_EQ(plans[0].carrier.unit, no_unit_id);
    EXPECT_EQ(plans[0].carrier.city, (Tile_coordinate{6, 1}));
    EXPECT_GT(plans[0].carrier.turns, 0);
    EXPECT_GT(plans[0].turns, plans[0].carrier.turns);
    ASSERT_NE(find_best(plans), nullptr);
    EXPECT_EQ(find_best(plans)->way, Transport_way::by_parachute);
}

TEST_F(Transport_planner_test, a_dangerous_way_is_closed_and_tells_its_values)
{
    const unit_id_t unit = add(0, infantry_unit_type, {5, 8});
    static_cast<void>(add(0, ship_type, {7, 8}));
    Transport_plan way = plan({unit}, target, Transport_way::by_ship);
    EXPECT_EQ(way.obstacle, Transport_obstacle::none);
    EXPECT_EQ(way.risk, 0.0);
    static_cast<void>(add(1, cruiser_type, {9, 8}));
    static_cast<void>(add(1, cruiser_type, {17, 8}));
    look();
    way = plan({unit}, target, Transport_way::by_ship, 0.3);
    EXPECT_EQ(way.obstacle, Transport_obstacle::too_dangerous);
    EXPECT_GT(way.risk, 0.3);
    EXPECT_GT(way.turns, 0);
    way = plan({unit}, target, Transport_way::by_ship, 1.0);
    EXPECT_EQ(way.obstacle, Transport_obstacle::none);
    EXPECT_GT(way.risk, 0.3);
}

// Deep water costs a ship hit points
TEST_F(Transport_planner_test, the_terrain_is_a_risk_for_the_ship)
{
    const unit_id_t unit = add(0, infantry_unit_type, {6, 8});
    state.map.for_each_tile(
        [this](const Tile_coordinate position) -> void {
            if ((position.x >= 8) && (position.x <= 9)) {
                set_terrain(position, 1);
            } else if (position.x >= 16) {
                set_terrain(position, 47);
            }
        }
    );
    learn_all();
    static_cast<void>(add(0, ship_type, {7, 8}));
    const Transport_plan way = plan({unit}, target, Transport_way::by_ship, 1.0);
    EXPECT_EQ(way.obstacle, Transport_obstacle::none);
    EXPECT_GT(way.carrier_damage, 8);
    EXPECT_LT(way.risk, 0.5);
    EXPECT_EQ(way.unit_damage, 0);
}

TEST_F(Transport_planner_test, units_that_are_not_made_yet_have_a_plan)
{
    const Unit possible = make_possible_unit(get_tiles(), 0, artillery_type, home_city);
    static_cast<void>(add(0, ship_type, {7, 8}));
    units.assign({possible, possible, possible});
    look();
    planner.find_carriers(units, carriers);
    request = Transport_request{.units = units, .target = target, .carriers = carriers};
    const Transport_plan way = planner.plan(request, Transport_way::by_ship);
    EXPECT_EQ(way.obstacle, Transport_obstacle::none);
    EXPECT_EQ(way.units_per_trip, 3);
    EXPECT_EQ(way.trip_count, 1);
}

// Run with --gtest_also_run_disabled_tests --gtest_filter=*planning_time*
TEST_F(Transport_planner_test, DISABLED_planning_time_on_the_shipped_map)
{
    Map              map;
    File_read_stream file{std::string{POWER_DELUXE_TEST_RESOURCE_DIR} + "/map_new"};
    std::string      error;
    ASSERT_TRUE(map.read(get_tiles(), file, error)) << error;
    Game_parameters                parameters{.seed = 7};
    const std::vector<std::string> names{"A", "B"};
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    state.players[0].technology = 60;
    learn_all();
    std::vector<Tile_coordinate> targets;
    Tile_coordinate              start;
    for (const Unit& unit : state.units) {
        if ((unit.player == 0) && is_city(get_tiles(), unit)) {
            start = unit.location;
        }
    }
    map.for_each_tile([this, &targets](const Tile_coordinate position) -> void {
        if (get_terrain_type_at(get_tiles(), state.map, position).city_size > 0) {
            targets.push_back(position);
        }
    });
    const unit_id_t first  = add(0, infantry_unit_type, start);
    const unit_id_t second = add(0, infantry_unit_type, start);
    static_cast<void>(add(0, ship_type, start));
    static_cast<void>(add(0, aircraft_type, start));
    std::vector<Transport_plans> plans;
    for (const char* const pass : {"first", "second"}) {
        int  open_count = 0;
        look();
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        for (const Tile_coordinate goal : targets) {
            const Transport_plans result = plan_all({first, second}, goal);
            open_count += (find_best(result) != nullptr) ? 1 : 0;
        }
        const double time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        GTEST_LOG_(INFO) << pass << " pass: " << targets.size() << " targets, " << carriers.size() << " carriers, " << open_count << " open, " << time
                         << " ms, " << (time / static_cast<double>(targets.size())) << " ms for each target with 3 ways";
    }
    std::array<int, 16> counts{};
    for (const Tile_coordinate goal : targets) {
        for (const Transport_plan& way : plan_all({first, second}, goal)) {
            ++counts[static_cast<std::size_t>(way.obstacle)];
        }
    }
    for (std::size_t i = 0; i < counts.size(); ++i) {
        GTEST_LOG_(INFO) << counts[i] << " x " << c_str(static_cast<Transport_obstacle>(i));
    }
}

} // namespace power_deluxe::test
