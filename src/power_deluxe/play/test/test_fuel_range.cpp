#include "fuel_range.hpp"
#include "game_fixture.hpp"
#include "random.hpp"
#include "rule_helpers.hpp"

#include <algorithm>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t    fighter      = 10;
constexpr unit_t    at_fighter   = 12;
constexpr unit_t    torpedo_boat = 16;
constexpr unit_t    ship_carrier = 19;
constexpr unit_t    settler      = 1;
constexpr terrain_t low_water    = 5;

}

class Fuel_range_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        range.set_tiles(get_shared_tiles());
        learn_all();
    }

    void learn_all()
    {
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    void flood()
    {
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                if (find_city_unit(get_tiles(), state, position) == nullptr) {
                    set_terrain(position, low_water);
                }
            }
        );
    }

    auto add_with_fuel(const unit_t type, const Tile_coordinate position, const int fuel) -> unit_id_t
    {
        const unit_id_t id = add(0, type, position);
        state.find_unit(id)->fuel = fuel;
        return id;
    }

    void update(const unit_id_t unit)
    {
        range.update(state, *state.find_unit(unit));
    }

    [[nodiscard]] auto count(const Fuel_zone zone) const -> int
    {
        int result = 0;
        state.map.for_each_tile([this, zone, &result](const Tile_coordinate position) -> void { result += (range.get_zone(position) == zone) ? 1 : 0; });
        return result;
    }

    // Each edge of an area once, and nothing else
    void expect_edges()
    {
        std::size_t reach_count  = 0;
        std::size_t return_count = 0;
        state.map.for_each_tile(
            [&](const Tile_coordinate position) -> void {
                for (direction_t side = direction_first; side <= direction_last; ++side) {
                    const Fuel_zone zone  = range.get_zone(position);
                    const Fuel_zone other = range.get_zone(state.map.neighbor(position, side));
                    reach_count  += ((zone != Fuel_zone::out_of_reach) && (other == Fuel_zone::out_of_reach)) ? 1u : 0u;
                    return_count += ((zone == Fuel_zone::way_back)     && (other != Fuel_zone::way_back))     ? 1u : 0u;
                }
            }
        );
        EXPECT_EQ(range.get_reach_edges ().size(), reach_count);
        EXPECT_EQ(range.get_return_edges().size(), return_count);
    }

    Fuel_range range;
};

// Nothing is in the way of the aircraft
TEST_F(Fuel_range_test, an_aircraft_reaches_one_hex_less_than_its_fuel)
{
    const Tile_coordinate city = get_city_location(0);
    const Tile_coordinate start{static_cast<coordinate_t>(city.x + 3), city.y};
    const unit_id_t       aircraft = add_with_fuel(fighter, start, 6);
    update(aircraft);
    EXPECT_EQ(range.get_unit(), aircraft);
    const int way_home = state.map.distance(start, city);
    int       reach    = 0;
    state.map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            // The way through the city is one step shorter
            const int steps = std::min(state.map.distance(start, position), way_home - 1 + state.map.distance(city, position));
            if (is_city_terrain(get_tiles(), state.map, position) || (steps > 7)) {
                return;
            }
            const Fuel_zone zone = range.get_zone(position);
            EXPECT_EQ(zone != Fuel_zone::out_of_reach, steps < 6) << position.x << ", " << position.y; // the last fuel is the loss of it
            if (zone == Fuel_zone::way_back) {
                EXPECT_LE(steps + state.map.distance(position, city), 6);
            } else if (zone == Fuel_zone::reach) {
                EXPECT_GT(steps + state.map.distance(position, city), 6);
            }
            reach += steps < 6 ? 1 : 0;
        }
    );
    EXPECT_EQ(way_home, 3);
    EXPECT_EQ(range.get_zone(city), Fuel_zone::way_back);
    EXPECT_GE(range.get_reach_count(), reach - 1);
    EXPECT_EQ(range.get_return_count() + 1, count(Fuel_zone::way_back));
    expect_edges();
}

TEST_F(Fuel_range_test, fuel_at_the_edge)
{
    const Tile_coordinate city = get_city_location(0);
    const Tile_coordinate start{static_cast<coordinate_t>(city.x + 3), city.y};
    const unit_id_t       aircraft = add_with_fuel(fighter, start, 3);
    update(aircraft);
    EXPECT_EQ(range.get_zone(start), Fuel_zone::way_back); // the step into the city is free, one is left
    EXPECT_EQ(range.get_zone(city),  Fuel_zone::way_back);
    EXPECT_GT(range.get_return_count(), 0);
    state.find_unit(aircraft)->fuel = 2;
    update(aircraft);
    EXPECT_EQ(range.get_zone(start), Fuel_zone::reach);
    EXPECT_EQ(range.get_zone(city),  Fuel_zone::out_of_reach);
    EXPECT_EQ(range.get_return_count(), 0);
    EXPECT_TRUE(range.get_return_edges().empty());
    EXPECT_EQ(range.get_reach_count(), 6);
    state.find_unit(aircraft)->fuel = 1; // lost with the next step
    update(aircraft);
    EXPECT_EQ(range.get_reach_count(), 0);

    // A ship stays where its fuel ends
    flood();
    learn_all();
    const Tile_coordinate sea{static_cast<coordinate_t>(city.x + 5), city.y};
    const unit_id_t       boat = add_with_fuel(torpedo_boat, sea, 1);
    update(boat);
    EXPECT_EQ(range.get_reach_count(), 6);
    state.find_unit(boat)->fuel = 0;
    update(boat);
    EXPECT_EQ(range.get_reach_count(), 0);
    EXPECT_EQ(range.get_zone(sea), Fuel_zone::reach);
}

// The same hexes as when each way is followed by the rules
TEST_F(Fuel_range_test, the_areas_are_what_the_ways_of_the_planner_give)
{
    Random random{29};
    for (int game = 0; game < 40; ++game) {
        const bool is_ship = (game % 2) == 0;
        state.map.for_each_tile(
            [this, &random, is_ship](const Tile_coordinate position) -> void {
                if (find_city_unit(get_tiles(), state, position) == nullptr) {
                    set_terrain(position, (is_ship && (random.uniform(3) != 0)) ? low_water : terrain_t{Terrain_default});
                }
            }
        );
        learn_all();
        const Tile_coordinate start{static_cast<coordinate_t>(random.uniform(20)), static_cast<coordinate_t>(random.uniform(16))};
        const unit_id_t       id   = add_with_fuel(is_ship ? torpedo_boat : fighter, start, 1 + random.uniform(12));
        Unit&                 unit = *state.find_unit(id);
        unit.move_points = 1000; // no turn begins on the way, in which it could take fuel
        update(id);
        Route_planner planner{get_tiles()};
        planner.start(state, unit, Path_mode::least_fuel, Refuel_place::own_city);
        std::vector<Tile_coordinate> path;
        state.map.for_each_tile(
            [&](const Tile_coordinate position) -> void {
                const Fuel_zone zone = range.get_zone(position);
                if (!planner.get_weight(position).has_value()) {
                    EXPECT_EQ(zone, Fuel_zone::out_of_reach);
                    return;
                }
                planner.get_path(position, path);
                const Way_progress       progress   = follow_way(get_tiles(), state, unit, path);
                const std::optional<int> steps      = planner.get_steps_back(position);
                const bool               can_return = !progress.dry_hex.has_value() && steps.has_value() && (steps.value() <= progress.fuel);
                const Fuel_zone          expected   = progress.dry_hex.has_value() ? Fuel_zone::out_of_reach : (can_return ? Fuel_zone::way_back : Fuel_zone::reach);
                EXPECT_EQ(static_cast<int>(zone), static_cast<int>(expected)) << "game " << game << " at " << position.x << ", " << position.y;
            }
        );
        expect_edges();
        state.remove_unit(id);
    }
}

TEST_F(Fuel_range_test, an_own_carrier_with_room_brings_it_back)
{
    flood();
    learn_all();
    const Tile_coordinate ship_hex{14, 8};
    const Tile_coordinate start   {14, 5};
    const unit_id_t       ship     = add(0, ship_carrier, ship_hex);
    const unit_id_t       aircraft = add_with_fuel(at_fighter, start, 4);
    update(aircraft);
    EXPECT_EQ(range.get_zone(start),   Fuel_zone::way_back);
    EXPECT_EQ(range.get_zone({14, 6}), Fuel_zone::way_back);
    EXPECT_EQ(range.get_zone({14, 4}), Fuel_zone::reach);
    state.find_unit(ship)->cargo_used = get_tiles().get_unit_type(ship_carrier).cargo_space;
    update(aircraft);
    EXPECT_EQ(range.get_zone(start), Fuel_zone::reach);
    EXPECT_EQ(range.get_return_count(), 0);

    // The place that it leaves is free for it
    Unit& cargo = *state.find_unit(aircraft);
    cargo.carrier  = ship;
    cargo.location = ship_hex;
    update(aircraft);
    EXPECT_EQ(range.get_zone({14, 7}), Fuel_zone::way_back);
    EXPECT_EQ(range.get_zone({14, 5}), Fuel_zone::reach);
}

TEST_F(Fuel_range_test, a_ship_goes_around_land_and_only_over_known_terrain)
{
    flood();
    const Tile_coordinate start{10, 8};
    for (coordinate_t y = 4; y <= 12; ++y) {
        set_terrain({12, y}, Terrain_default); // a wall
    }
    learn_all();
    const unit_id_t boat = add_with_fuel(torpedo_boat, start, 6);
    update(boat);
    EXPECT_EQ(range.get_zone({11, 8}), Fuel_zone::reach);
    EXPECT_EQ(range.get_zone({12, 8}), Fuel_zone::out_of_reach);
    EXPECT_EQ(range.get_zone({13, 8}), Fuel_zone::out_of_reach); // 3 hexes away, and more than 6 around the wall
    state.find_unit(boat)->fuel = 12;
    update(boat);
    EXPECT_EQ(range.get_zone({13, 8}), Fuel_zone::reach);

    state.known_terrain[0].known.assign(state.known_terrain[0].known.size(), false);
    for (coordinate_t x = 8; x <= 10; ++x) {
        state.known_terrain[0].learn({x, 8}, state.map.get_terrain_tile({x, 8}));
    }
    update(boat);
    EXPECT_EQ(range.get_reach_count(), 2);
    EXPECT_EQ(range.get_zone({11, 8}), Fuel_zone::out_of_reach);
    expect_edges();
}

TEST_F(Fuel_range_test, a_unit_without_a_tank_has_none)
{
    const unit_id_t aircraft = add_with_fuel(fighter, {14, 5}, 8);
    update(aircraft);
    const unit_id_t walker = add(0, settler, {10, 5});
    update(walker);
    EXPECT_EQ(range.get_unit(), no_unit_id);
    EXPECT_EQ(range.get_zone({14, 5}), Fuel_zone::out_of_reach);
    EXPECT_TRUE(range.get_reach_edges().empty() && range.get_return_edges().empty());
}

} // namespace power_deluxe::test
