#include "game_fixture.hpp"
#include "generated_map.hpp"

#include "game_setup.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <gtest/gtest.h>

#include <deque>
#include <set>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

// Infantry can walk from one hex to the other
[[nodiscard]] auto is_walkable(const Map& map, const Tile_coordinate from, const Tile_coordinate to) -> bool
{
    const uint32_t              infantry_bits = get_tiles().get_unit_type(infantry_unit_type).move_type_bits;
    std::set<Tile_coordinate>   reached{from};
    std::deque<Tile_coordinate> open{from};
    while (!open.empty()) {
        const Tile_coordinate position = open.front();
        open.pop_front();
        if (position == to) {
            return true;
        }
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate next = map.neighbor(position, direction);
            if (map.contains(next) && ((get_terrain_type_at(get_tiles(), map, next).move_type_allow_mask & infantry_bits) != 0u) && reached.insert(next).second) {
                open.push_back(next);
            }
        }
    }
    return false;
}

}

TEST(Generated_map, each_seed_makes_a_game_whose_players_can_walk_to_each_other)
{
    const std::vector<std::string> names{"A", "B"};
    std::set<int>                  sizes;
    for (uint64_t map_seed = 0; map_seed < 40; ++map_seed) {
        const Map             map        = make_generated_map(map_seed);
        const Game_parameters parameters = make_generated_parameters(1 + map_seed, map);
        Game_state            state;
        ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok) << "map seed " << map_seed;
        std::vector<Tile_coordinate> starts(2);
        for (const Unit& unit : state.units) {
            if ((unit.player >= 0) && is_city(get_tiles(), unit)) {
                starts[static_cast<std::size_t>(unit.player)] = unit.location;
            }
        }
        EXPECT_TRUE(is_walkable(map, starts[0], starts[1])) << "map seed " << map_seed;
        sizes.insert(map.width() * map.height());
    }
    EXPECT_GT(sizes.size(), 20u); // the maps differ
}

TEST(Generated_map, the_same_seed_makes_the_same_map)
{
    const Map first  = make_generated_map(7);
    const Map second = make_generated_map(7);
    ASSERT_EQ(first.width(), second.width());
    ASSERT_EQ(first.height(), second.height());
    first.for_each_tile([&first, &second](const Tile_coordinate position) -> void { EXPECT_EQ(first.get_terrain_tile(position), second.get_terrain_tile(position)); });
}

} // namespace power_deluxe::test
