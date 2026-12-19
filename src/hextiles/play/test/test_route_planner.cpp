#include "game_fixture.hpp"
#include "random.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace hextiles::test {

namespace {

constexpr unit_t    settler        = 1;
constexpr unit_t    heavy_panzer   = 8;
constexpr unit_t    fighter        = 10;
constexpr unit_t    at_fighter     = 12;
constexpr unit_t    torpedo_boat   = 16;
constexpr unit_t    ship_carrier   = 19;
constexpr terrain_t low_water      = 5; // threat 5
constexpr terrain_t forest         = 41;

}

class Route_planner_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1; // one round for each turn
        learn_all();
    }

    void learn_all()
    {
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    void next_round()
    {
        ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, events), Command_result::ok);
        ASSERT_EQ(execute(get_tiles(), state, 1, End_round_command{}, events), Command_result::ok);
    }

    // Moves the unit as far as it goes in each round
    void play_way(const unit_id_t unit, const std::vector<Tile_coordinate>& path, int& out_rounds)
    {
        for (const Tile_coordinate position : path) {
            Command_result result = execute(get_tiles(), state, 0, Move_command{.unit = unit, .target = position}, events);
            if (result == Command_result::not_enough_move_points) {
                ++out_rounds;
                next_round();
                if (state.find_unit(unit) == nullptr) {
                    return;
                }
                result = execute(get_tiles(), state, 0, Move_command{.unit = unit, .target = position}, events);
            }
            if ((result != Command_result::ok) || (state.find_unit(unit) == nullptr)) {
                return;
            }
        }
    }

    void start(const unit_id_t unit, const Refuel_place place = Refuel_place::own_city)
    {
        planner.start(state, *state.find_unit(unit), Path_mode::avoid_terrain_damage, place);
    }

    Route_planner planner{get_tiles()};
    Route         route;
};

TEST_F(Route_planner_test, the_estimate_is_what_a_played_out_way_gives)
{
    Random                    random{17};
    const std::vector<unit_t> types{settler, heavy_panzer, fighter, torpedo_boat};
    int                       lost_count = 0;
    for (int game = 0; game < 120; ++game) {
        const unit_t type    = types[static_cast<std::size_t>(game) % types.size()];
        const bool   is_ship = type == torpedo_boat;
        state.map.for_each_tile(
            [this, &random, is_ship](const Tile_coordinate position) -> void {
                if (find_city_unit(get_tiles(), state, position) == nullptr) {
                    constexpr terrain_t land[] = {Terrain_default, 20, 24, forest, 39}; // plain, road, plain, forest, field
                    set_terrain(position, is_ship ? ((random.uniform(4) == 0) ? terrain_t{4} : low_water) : land[random.uniform(5)]);
                }
            }
        );
        learn_all();
        const Tile_coordinate from{static_cast<coordinate_t>(4 + random.uniform(8)), static_cast<coordinate_t>(random.uniform(16))};
        const Tile_coordinate target{static_cast<coordinate_t>(random.uniform(20)), static_cast<coordinate_t>(random.uniform(16))};
        const unit_id_t       id    = add(0, type, from);
        Unit&                 unit  = *state.find_unit(id);
        unit.move_points = random.uniform(unit.move_points + 1);
        unit.moved       = random.uniform(2) == 0;
        unit.fuel        = std::min(unit.fuel, 4 + random.uniform(20));
        start(id);
        planner.find_route(target, route);
        if (route.result == Path_result::ok) {
            int rounds = 1;
            play_way(id, route.path, rounds);
            const Unit* const played = state.find_unit(id);
            EXPECT_EQ(rounds, route.progress.rounds) << "game " << game;
            if (route.progress.dry_hex.has_value()) {
                ++lost_count;
                EXPECT_EQ(played == nullptr, !is_ship) << "game " << game;
                EXPECT_TRUE((played == nullptr) || (played->location == route.progress.dry_hex.value())) << "game " << game;
            } else {
                ASSERT_NE(played, nullptr) << "game " << game;
                EXPECT_EQ(played->location, target) << "game " << game;
                EXPECT_EQ(played->fuel, route.progress.fuel) << "game " << game;
                EXPECT_EQ(route.damage.max_damage, 0);
            }
        }
        if (state.find_unit(id) != nullptr) {
            state.remove_unit(id);
        }
    }
    EXPECT_GT(lost_count, 5);
}

// What find_route() says about coming back is tried out with each amount of fuel
TEST_F(Route_planner_test, an_aircraft_comes_back_with_the_fuel_that_the_route_says)
{
    const Tile_coordinate city = get_city_location(0);
    const Tile_coordinate target{city.x, static_cast<coordinate_t>(city.y + 5)};
    const Game_state      first = state;
    int                   can_count = 0;
    for (int fuel = 4; fuel <= 16; ++fuel) {
        state = first;
        const unit_id_t id = add(0, fighter, city);
        state.find_unit(id)->fuel = fuel;
        start(id);
        planner.find_route(target, route);
        ASSERT_EQ(route.result, Path_result::ok);
        ASSERT_TRUE(route.way_back.has_value());
        EXPECT_EQ(route.way_back.value().steps, 5);
        EXPECT_EQ(route.can_return, fuel >= 10) << fuel;
        EXPECT_EQ(route.return_hex.has_value(), !route.can_return && (fuel >= 2)) << fuel;
        can_count += route.can_return ? 1 : 0;
        std::vector<Tile_coordinate> path = route.path;
        if (!route.can_return && route.return_hex.has_value()) {
            path.erase(std::find(path.begin(), path.end(), route.return_hex.value()) + 1, path.end());
            EXPECT_EQ(static_cast<int>(path.size()), fuel / 2) << fuel;
        }
        int rounds = 1;
        play_way(id, path, rounds);
        if (state.find_unit(id) == nullptr) {
            EXPECT_FALSE(route.can_return) << fuel;
            continue;
        }
        start(id);
        ASSERT_TRUE(planner.find_path_to_city(path));
        play_way(id, path, rounds);
        EXPECT_TRUE((state.find_unit(id) != nullptr) && (state.find_unit(id)->location == city)) << fuel;
    }
    EXPECT_EQ(can_count, 7);
}

TEST_F(Route_planner_test, a_carrier_with_room_is_a_place_to_come_back_to)
{
    const Tile_coordinate ship_hex{14, 8};
    const unit_id_t       ship     = add(0, ship_carrier, ship_hex);
    const unit_id_t       aircraft = add(0, at_fighter, {14, 5});
    start(aircraft, Refuel_place::own_city_or_carrier);
    std::optional<Way_back> way = planner.find_way_back({14, 5});
    ASSERT_TRUE(way.has_value());
    EXPECT_EQ(way.value().carrier, ship);
    EXPECT_EQ(way.value().place, ship_hex);
    EXPECT_EQ(way.value().steps, 3);
    start(aircraft);
    EXPECT_EQ(planner.find_way_back({14, 5}).value().carrier, no_unit_id);
    state.find_unit(ship)->cargo_used = get_tiles().get_unit_type(ship_carrier).cargo_space;
    start(aircraft, Refuel_place::own_city_or_carrier);
    EXPECT_EQ(planner.find_way_back({14, 5}).value().place, get_city_location(0));

    // It carries advanced aircraft only
    state.find_unit(ship)->cargo_used = 0;
    const unit_id_t simple = add(0, fighter, {14, 4});
    start(simple, Refuel_place::own_city_or_carrier);
    EXPECT_EQ(planner.find_way_back({14, 4}).value().carrier, no_unit_id);
}

// The way back goes around what the unit can not pass
TEST_F(Route_planner_test, a_ship_finds_its_way_back_by_water)
{
    for (coordinate_t x = 0; x < state.map.width(); ++x) {
        for (coordinate_t y = 0; y < state.map.height(); ++y) {
            if (find_city_unit(get_tiles(), state, {x, y}) == nullptr) {
                set_terrain({x, y}, low_water);
            }
        }
    }
    const Tile_coordinate city = get_city_location(0);
    const unit_id_t       boat = add(0, torpedo_boat, {static_cast<coordinate_t>(city.x + 3), city.y});
    learn_all();
    start(boat);
    const Tile_coordinate location = state.find_unit(boat)->location;
    EXPECT_EQ(planner.find_way_back(location).value().steps, 3);
    state.map.hex_circle(city, 1, 1, [this](const Tile_coordinate position) -> void { set_terrain(position, Terrain_default); });
    learn_all();
    start(boat);
    EXPECT_FALSE(planner.find_way_back(location).has_value());
    const Tile_coordinate open = state.map.neighbor(city, direction_north);
    set_terrain(open, low_water);
    learn_all();
    start(boat);
    const std::optional<Way_back> way = planner.find_way_back(location);
    ASSERT_TRUE(way.has_value());
    EXPECT_GT(way.value().steps, 3);
}

// Without the fuel for the best way home it takes the shortest one to a city, never one to a carrier
TEST_F(Route_planner_test, a_path_to_a_city_does_not_end_at_a_carrier)
{
    const Tile_coordinate city = get_city_location(0);
    const Tile_coordinate start_hex{static_cast<coordinate_t>(city.x + 8), city.y};
    const Tile_coordinate ship_hex {static_cast<coordinate_t>(city.x + 9), city.y};
    static_cast<void>(add(0, ship_carrier, ship_hex));
    const unit_id_t aircraft = add(0, at_fighter, start_hex);
    state.find_unit(aircraft)->fuel = 3; // less than to the city
    std::vector<Tile_coordinate> path;
    for (const Refuel_place place : {Refuel_place::own_city, Refuel_place::own_city_or_carrier}) {
        start(aircraft, place);
        ASSERT_TRUE(planner.find_path_to_city(path));
        ASSERT_FALSE(path.empty());
        EXPECT_EQ(path.back(), city);
    }
    EXPECT_EQ(planner.find_way_back(start_hex).value().place, ship_hex); // that one can be a carrier
}

} // namespace hextiles::test
