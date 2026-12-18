#include "game_fixture.hpp"

#include "path_search.hpp"

#include <vector>

namespace hextiles::test {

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
        return find_path(get_tiles(), state, *state.find_unit(unit), target, path);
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

} // namespace hextiles::test
