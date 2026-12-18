#pragma once

#include "coordinate.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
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

// The terrain of an explored hex lets the unit in, with all its move points
[[nodiscard]] auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// The explored hex nearest to the target that the unit can reach and stay in, by the rules of find_path(); its own location when none is nearer
[[nodiscard]] auto find_nearest_reachable(
    const Tiles&      tiles,
    const Game_state& state, // of a Known_state
    const Unit&       unit,
    Tile_coordinate   target
) -> Tile_coordinate;

// All the ways of one unit, by the rules of find_path()
class Reach_map
{
public:
    void update(const Tiles& tiles, const Game_state& state, const Unit& unit); // state is of a Known_state

    // Move points of the way; empty without a way. A hex that another own unit blocks has one, but nothing behind it counts.
    [[nodiscard]] auto get_move_cost(Tile_coordinate position) const -> std::optional<int>;

    // Clears and fills out_path as find_path() does; only for a hex that has a way
    void get_path(Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const;

private:
    std::size_t              m_width{0};
    std::size_t              m_start{0};
    std::vector<uint64_t>    m_costs;
    std::vector<std::size_t> m_previous;
};

} // namespace hextiles
