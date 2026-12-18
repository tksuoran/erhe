#pragma once

#include "coordinate.hpp"

#include <vector>

namespace hextiles {

class Game_state;
class Tiles;
class Unit;

enum class Path_result : unsigned int {
    ok = 0,
    already_there,
    target_not_known,
    enemy_in_target,
    no_way
};

[[nodiscard]] auto c_str(Path_result result) -> const char*;

// The way that takes the fewest move points over terrain the player of the unit knows, around other units and never
// through an enemy. Clears and fills out_path with the hexes after the location of the unit, the target last.
[[nodiscard]] auto find_path(
    const Tiles&                  tiles,
    const Game_state&             state, // of a Known_state
    const Unit&                   unit,
    Tile_coordinate               target,
    std::vector<Tile_coordinate>& out_path
) -> Path_result;

} // namespace hextiles
