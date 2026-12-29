#include "game_fixture.hpp"

#include "erhe_file/file.hpp"

#include <algorithm>
#include <filesystem>
#include <queue>
#include <set>
#include <vector>

namespace power_deluxe::test {

namespace {

// Steps from the start to every hex, by walking from neighbor to neighbor
auto walk_distances(const Map& map, const Tile_coordinate start) -> std::vector<int>
{
    std::vector<int> distances(static_cast<std::size_t>(map.width() * map.height()), -1);
    const auto at = [&map, &distances](const Tile_coordinate position) -> int& {
        return distances[static_cast<std::size_t>(position.x + (position.y * map.width()))];
    };
    std::queue<Tile_coordinate> open;
    open.push(start);
    at(start) = 0;
    while (!open.empty()) {
        const Tile_coordinate position = open.front();
        open.pop();
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate neighbor = map.neighbor(position, direction);
            if (at(neighbor) == -1) {
                at(neighbor) = at(position) + 1;
                open.push(neighbor);
            }
        }
    }
    return distances;
}

void expect_distance_is_walk_distance(const int width, const int height)
{
    const Map map = make_map(width, height, Terrain_default);
    map.for_each_tile(
        [&map](const Tile_coordinate from) -> void {
            const std::vector<int> distances = walk_distances(map, from);
            map.for_each_tile(
                [&map, &distances, from](const Tile_coordinate to) -> void {
                    EXPECT_EQ(map.distance(from, to), distances[static_cast<std::size_t>(to.x + (to.y * map.width()))])
                        << "from " << from.x << ", " << from.y << " to " << to.x << ", " << to.y;
                }
            );
        }
    );
}

}

TEST(Map, wrap)
{
    const Map map = make_map(12, 10, Terrain_default);
    EXPECT_TRUE(map.wrap(Tile_coordinate{ 12,  10}) == Tile_coordinate( 0, 0));
    EXPECT_TRUE(map.wrap(Tile_coordinate{ -1,  -1}) == Tile_coordinate(11, 9));
    EXPECT_TRUE(map.wrap(Tile_coordinate{-25,  35}) == Tile_coordinate(11, 5));
    EXPECT_TRUE(map.wrap(Tile_coordinate{  3,   4}) == Tile_coordinate( 3, 4));
    EXPECT_TRUE (map.contains(Tile_coordinate{11, 9}));
    EXPECT_FALSE(map.contains(Tile_coordinate{12, 9}));
    EXPECT_FALSE(map.contains(Tile_coordinate{11, 10}));
    EXPECT_FALSE(map.contains(Tile_coordinate{-1, 0}));
}

TEST(Map, neighbors_are_mutual)
{
    const Map map = make_map(12, 10, Terrain_default);
    map.for_each_tile(
        [&map](const Tile_coordinate position) -> void {
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const direction_t opposite = (direction + 3) % direction_count;
                EXPECT_TRUE(map.neighbor(map.neighbor(position, direction), opposite) == position);
            }
        }
    );
}

TEST(Map, distance_is_walk_distance)
{
    expect_distance_is_walk_distance(12, 10);
    expect_distance_is_walk_distance( 8, 14);
    expect_distance_is_walk_distance(14,  7);
}

TEST(Map, hex_circle)
{
    const Map map = make_map(20, 16, Terrain_default);
    for (const Tile_coordinate center : { Tile_coordinate{0, 0}, Tile_coordinate{7, 15} }) {
        for (int r0 = 0; r0 <= 2; ++r0) {
            std::set<Tile_coordinate> visited;
            int                       visit_count{0};
            map.hex_circle(
                center, r0, 3,
                [&visited, &visit_count](const Tile_coordinate position) -> void {
                    visited.insert(position);
                    ++visit_count;
                }
            );
            EXPECT_EQ(visit_count, static_cast<int>(visited.size()));
            map.for_each_tile(
                [&map, &visited, center, r0](const Tile_coordinate position) -> void {
                    const int distance = map.distance(center, position);
                    EXPECT_EQ(visited.contains(position), (distance >= r0) && (distance <= 3));
                }
            );
        }
    }
}

TEST(Map, the_written_bytes_are_read_back)
{
    Map map = make_map(12, 10, Terrain_default);
    map.set_terrain_tile(Tile_coordinate{3, 4}, static_cast<terrain_tile_t>(7));
    Write_stream stream;
    map.write(stream);
    const std::filesystem::path path = std::filesystem::path{testing::TempDir()} / "power_deluxe_map_written.bin";
    ASSERT_TRUE(erhe::file::write_file_via_temp(path, stream.get_bytes()));
    Map         read_map;
    std::string error;
    {
        File_read_stream read_stream{path};
        EXPECT_TRUE(read_map.read(get_tiles(), read_stream, error)) << error;
    }
    EXPECT_TRUE(read_map == map);
    std::filesystem::remove(path);
}

TEST(Map, a_file_that_is_no_map_is_refused_and_the_map_stays)
{
    const std::filesystem::path path = std::filesystem::path{testing::TempDir()} / "power_deluxe_map_refused.bin";
    const Map                   old  = make_map(6, 4, Terrain_default);
    const auto find_error = [&path, &old](const std::string& bytes) -> std::string {
        EXPECT_TRUE(erhe::file::write_file_via_temp(path, bytes));
        Map              map = old;
        std::string      error;
        File_read_stream stream{path};
        const bool       is_read = map.read(get_tiles(), stream, error);
        EXPECT_EQ(is_read, error.empty());
        EXPECT_EQ(map == old, !error.empty());
        return error;
    };
    const auto make_bytes = [](const std::vector<uint16_t>& values) -> std::string {
        Write_stream stream;
        for (const uint16_t value : values) {
            stream.op(value);
        }
        return stream.get_bytes();
    };
    EXPECT_EQ(find_error(make_bytes({1, 2, 5, 0, 6, 0})), "");
    EXPECT_NE(find_error(make_bytes({1, 2, 5, 0, 6})).find("too short"), std::string::npos);
    EXPECT_NE(find_error(make_bytes({1})).find("too short"), std::string::npos);
    EXPECT_NE(find_error(make_bytes({1, 2, 5, 0, 6, 0, 0})).find("longer"), std::string::npos);
    EXPECT_NE(find_error(make_bytes({0, 2})).find("0 x 2"), std::string::npos);
    EXPECT_NE(find_error(make_bytes({161, 160})).find("161 x 160"), std::string::npos);
    EXPECT_NE(find_error(make_bytes({1, 1, 60000, 0})).find("60000"), std::string::npos);
    std::filesystem::remove(path);

    Map              map = old;
    std::string      error;
    File_read_stream missing{path};
    EXPECT_FALSE(map.read(get_tiles(), missing, error));
    EXPECT_NE(error.find("cannot be opened"), std::string::npos) << error;
    EXPECT_TRUE(map == old);
}

} // namespace power_deluxe::test
