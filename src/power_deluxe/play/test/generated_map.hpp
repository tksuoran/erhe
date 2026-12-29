#pragma once

#include "game_state.hpp"
#include "map.hpp"

#include <cstdint>

namespace power_deluxe::test {

// A map of its own for each seed, for comparisons that must not depend on one terrain (doc/power_deluxe.md "Bot"):
// one to three land masses joined by land, lakes, a coast around the land, sometimes a river with bridges, patches of
// forest, mountain, rough land and swamp; 36 x 28 to 56 x 42 hexes.
[[nodiscard]] auto make_generated_map(uint64_t seed) -> Map;

// Cities in proportion to the land of the map, 3 to start with for each player
[[nodiscard]] auto make_generated_parameters(uint64_t seed, const Map& map) -> Game_parameters;

} // namespace power_deluxe::test
