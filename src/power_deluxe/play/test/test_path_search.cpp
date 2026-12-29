#include "game_fixture.hpp"

#include "path_search.hpp"
#include "route_planner.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace power_deluxe::test {

// The fixture has plain terrain, which player 0 knows everywhere here
class Path_search_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        unit = add(0, infantry_unit_type, start);
        learn_all();
    }

    void learn_all()
    {
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    [[nodiscard]] auto search(const Tile_coordinate target) -> Path_result
    {
        return find_path(get_tiles(), state, *state.find_unit(unit), target, Path_mode::fewest_move_points, path);
    }

    void expect_connected(const Tile_coordinate target)
    {
        Tile_coordinate previous = start;
        for (const Tile_coordinate position : path) {
            EXPECT_EQ(state.map.distance(previous, position), 1);
            previous = position;
        }
        EXPECT_EQ(previous, target);
    }

    static constexpr terrain_t mountain_peak = 47; // infantry can not enter it

    const Tile_coordinate        start{10, 10};
    unit_id_t                    unit{no_unit_id};
    std::vector<Tile_coordinate> path;
};

TEST_F(Path_search_test, plain_terrain_gives_the_shortest_way)
{
    const Tile_coordinate target{13, 12};
    ASSERT_EQ(search(target), Path_result::ok);
    EXPECT_EQ(static_cast<int>(path.size()), state.map.distance(start, target));
    expect_connected(target);
}

TEST_F(Path_search_test, goes_over_the_edge_of_the_map)
{
    const Tile_coordinate target{10, 0};
    ASSERT_EQ(search(target), Path_result::ok);
    EXPECT_EQ(path.size(), 6u); // the map is 16 high
    expect_connected(target);
}

TEST_F(Path_search_test, goes_around_terrain_and_units)
{
    const Tile_coordinate target{10, 7};
    set_terrain({10, 9}, mountain_peak);
    learn_all();
    static_cast<void>(add(0, infantry_unit_type, {10, 8}));
    learn_all();
    ASSERT_EQ(search(target), Path_result::ok);
    EXPECT_GT(path.size(), 3u);
    for (const Tile_coordinate position : path) {
        EXPECT_NE(position, Tile_coordinate(10, 9));
        EXPECT_NE(position, Tile_coordinate(10, 8));
    }
    expect_connected(target);
}

TEST_F(Path_search_test, prefers_a_road_over_a_short_way_through_a_swamp)
{
    constexpr terrain_t swamp = 8;
    constexpr terrain_t road  = 20;
    for (coordinate_t y = 6; y <= 9; ++y) {
        set_terrain({10, y}, swamp);
        set_terrain({11, y}, road);
    }
    set_terrain({11, 10}, road);
    learn_all();
    ASSERT_EQ(search({10, 5}), Path_result::ok);
    for (const Tile_coordinate position : path) {
        EXPECT_NE(get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(position)), swamp);
    }
}

// Infantry has 5 hit points and terrain defense 14
TEST_F(Path_search_test, the_mode_decides_about_a_way_around_damage)
{
    constexpr terrain_t     peak  = 28; // threat 19: 0 to 4 hit points
    constexpr terrain_t     swamp = 8;  // threat 25: 0 to 10
    const Tile_coordinate   target{10, 6};
    const Tile_coordinate   middle{10, 8};
    const Unit&             infantry_unit = *state.find_unit(unit);
    const auto              has_middle    = [this, middle]() -> bool { return std::find(path.begin(), path.end(), middle) != path.end(); };
    set_terrain(middle, peak);
    learn_all();
    ASSERT_EQ(find_path(get_tiles(), state, infantry_unit, target, Path_mode::fewest_move_points, path), Path_result::ok);
    EXPECT_TRUE(has_middle());
    EXPECT_EQ(get_way_damage(get_tiles(), state, infantry_unit, path).max_damage, 4);
    ASSERT_EQ(find_path(get_tiles(), state, infantry_unit, target, Path_mode::avoid_terrain_damage, path), Path_result::ok);
    EXPECT_FALSE(has_middle());
    expect_connected(target);
    EXPECT_EQ(get_way_damage(get_tiles(), state, infantry_unit, path).max_damage, 0);

    // Around the whole ring there is no way: the peak is taken, and never the swamp beside it
    state.map.hex_circle(target, 1, 1, [this](const Tile_coordinate position) -> void { set_terrain(position, swamp); });
    set_terrain({10, 5}, peak); // behind the target
    learn_all();
    ASSERT_EQ(find_path(get_tiles(), state, infantry_unit, target, Path_mode::avoid_terrain_damage, path), Path_result::ok);
    EXPECT_EQ(path[path.size() - 2], (Tile_coordinate{10, 5}));
    EXPECT_FALSE(get_way_damage(get_tiles(), state, infantry_unit, path).stop_hex.has_value());

    // Only a deadly step leads there: the hexes before it are the nearest ones
    set_terrain({10, 5}, swamp);
    learn_all();
    ASSERT_EQ(find_path(get_tiles(), state, infantry_unit, target, Path_mode::avoid_terrain_damage, path), Path_result::ok);
    EXPECT_EQ(get_way_damage(get_tiles(), state, infantry_unit, path).stop_hex, path[path.size() - 2]);
    EXPECT_EQ(state.map.distance(find_nearest_reachable(get_tiles(), state, infantry_unit, target, Path_mode::avoid_terrain_damage), target), 2);
    EXPECT_EQ(find_nearest_reachable(get_tiles(), state, infantry_unit, target, Path_mode::fewest_move_points), target);
}

// Each damage lowers the terrain defense, and the unit stops before a step that is deadly then
TEST_F(Path_search_test, the_damage_of_a_way_adds_up)
{
    constexpr terrain_t tundra = 25; // threat 16
    constexpr terrain_t peak   = 28;
    set_terrain({10, 9}, tundra);
    set_terrain({10, 8}, tundra);
    learn_all();
    const std::vector<Tile_coordinate> way{{10, 9}, {10, 8}, {10, 7}};
    Way_damage                         damage = get_way_damage(get_tiles(), state, *state.find_unit(unit), way);
    EXPECT_EQ(damage.max_damage, 3); // 1 + 2
    EXPECT_FALSE(damage.stop_hex.has_value());
    set_terrain({10, 7}, peak);
    damage = get_way_damage(get_tiles(), state, *state.find_unit(unit), way);
    EXPECT_EQ(damage.max_damage, 4); // never all
    EXPECT_EQ(damage.stop_hex, (Tile_coordinate{10, 7}));
}

// Low infantry has 20 move points: it can not enter a forest (30), but it comes up on plain and can go on from there
TEST_F(Path_search_test, a_low_unit_goes_where_its_mode_lets_it)
{
    constexpr terrain_t   forest = 41;
    const Tile_coordinate origin = state.find_unit(unit)->location;
    const Tile_coordinate target = state.map.neighbor(state.map.neighbor(state.map.neighbor(origin, direction_south), direction_south), direction_south);
    set_terrain(origin, forest);
    state.map.hex_circle(target, 1, 1, [this](const Tile_coordinate position) -> void { set_terrain(position, forest); });
    learn_all();
    state.find_unit(unit)->mode        = Unit_mode::low;
    state.find_unit(unit)->move_points = 20;
    ASSERT_EQ(search(target), Path_result::ok);
    EXPECT_EQ(path.size(), 3u);
    EXPECT_EQ(count_turns(get_tiles(), state, *state.find_unit(unit), path), 3); // plain with 20; forest with 30; plain

    state.map.hex_circle(start, 1, 1, [this](const Tile_coordinate position) -> void { set_terrain(position, forest); });
    learn_all();
    EXPECT_EQ(search(target), Path_result::no_way);
    const std::optional<No_way_cause> cause = find_no_way_cause(get_tiles(), state, *state.find_unit(unit), target, Path_mode::fewest_move_points);
    ASSERT_TRUE(cause.has_value());
    EXPECT_EQ(cause.value().obstacle, Way_obstacle::low_mode);
    state.find_unit(unit)->mode = Unit_mode::normal;
    EXPECT_EQ(search(target), Path_result::ok);
}

// Water around the target with one gap, in which units stand
TEST_F(Path_search_test, finds_what_is_in_the_way)
{
    const Tile_coordinate target{14, 10};
    const Tile_coordinate gap = state.map.neighbor(target, direction_north);
    const auto            find_cause = [this, target]() -> std::optional<No_way_cause> {
        return find_no_way_cause(get_tiles(), state, *state.find_unit(unit), target, Path_mode::fewest_move_points);
    };
    state.map.hex_circle(target, 1, 1, [this](const Tile_coordinate position) -> void { set_terrain(position, 1); });
    set_terrain(gap, Terrain_default);
    learn_all();
    EXPECT_FALSE(find_cause().has_value());

    const unit_id_t other = add(0, infantry_unit_type, gap);
    ASSERT_EQ(search(target), Path_result::no_way);
    EXPECT_EQ(find_cause().value().obstacle, Way_obstacle::own_unit);
    EXPECT_EQ(find_cause().value().unit,     other);
    EXPECT_EQ(find_cause().value().hex,      gap);

    const std::vector<unit_id_t> pass_units{other};
    ASSERT_EQ(find_path_toward(get_tiles(), state, *state.find_unit(unit), target, Path_mode::fewest_move_points, path, pass_units), Path_result::ok);
    expect_connected(target);
    const Tile_coordinate beside_gap = find_nearest_reachable(get_tiles(), state, *state.find_unit(unit), gap, Path_mode::fewest_move_points, {}, pass_units);
    EXPECT_EQ(state.map.distance(beside_gap, gap), 1); // no unit can stay in the gap

    // Own units are preferred to an enemy
    const Tile_coordinate second_gap = state.map.neighbor(target, direction_south);
    set_terrain(second_gap, Terrain_default);
    learn_all();
    const unit_id_t enemy = add(1, infantry_unit_type, second_gap);
    EXPECT_EQ(find_cause().value().unit, other);
    set_terrain(gap, 1);
    learn_all();
    EXPECT_EQ(find_cause().value().obstacle, Way_obstacle::enemy_unit);
    EXPECT_EQ(find_cause().value().unit,     enemy);
    set_terrain(second_gap, 1);
    learn_all();
    EXPECT_EQ(find_cause().value().obstacle, Way_obstacle::terrain);
    set_terrain(target, 1);
    learn_all();
    EXPECT_EQ(find_cause().value().obstacle, Way_obstacle::target_terrain);
    EXPECT_EQ(state.map.distance(find_cause().value().hex, target), 2);
}

TEST_F(Path_search_test, tells_why_there_is_no_way)
{
    EXPECT_EQ(search(start), Path_result::already_there);

    static_cast<void>(add(1, infantry_unit_type, {10, 8}));
    EXPECT_EQ(search({10, 8}), Path_result::enemy_in_target);
    EXPECT_TRUE(path.empty());

    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor({14, 10}, direction), mountain_peak);
    }
    learn_all();
    EXPECT_EQ(search({14, 10}), Path_result::no_way);

    state.known_terrain[0].reset(state.map.width(), state.map.height());
    EXPECT_EQ(search({13, 12}), Path_result::target_not_known);
}

} // namespace power_deluxe::test
