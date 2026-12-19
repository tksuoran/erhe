#pragma once

#include "coordinate.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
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
    target_taken, // by an own unit, and no free hex is nearer; not of find_path()
    no_way
};

[[nodiscard]] auto c_str(Path_result result) -> const char*;

enum class Path_mode : unsigned int {
    fewest_move_points = 0, // humans and bots
    avoid_terrain_damage    // agents: around terrain that takes hit points, when that way is not much longer
};

// The best way by the mode over terrain the player of the unit knows, around other units and never through an enemy.
// Clears and fills out_path with the hexes after the location of the unit, the target last.
// avoid_terrain_damage has a deadly step (is_deadly_step()) only when every way has one.
[[nodiscard]] auto find_path(
    const Tiles&                  tiles,
    const Game_state&             state, // of a Known_state
    const Unit&                   unit,
    Tile_coordinate               target,
    Path_mode                     mode,
    std::vector<Tile_coordinate>& out_path
) -> Path_result;

// The same, and an enemy in the target is no reason to refuse: the way then leads to a hex that the unit can not enter
[[nodiscard]] auto find_path_toward(
    const Tiles&                  tiles,
    const Game_state&             state, // of a Known_state
    const Unit&                   unit,
    Tile_coordinate               target,
    Path_mode                     mode,
    std::vector<Tile_coordinate>& out_path
) -> Path_result;

// An enemy is there, an own unit of the same battle type, or the own city there is full
[[nodiscard]] auto is_taken(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// The terrain can take all hit points that the unit has
[[nodiscard]] auto is_deadly_step(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// What the terrain of a way can do to a unit that stops before each step that is deadly then
class Way_damage
{
public:
    int                            max_damage{0};
    std::optional<Tile_coordinate> stop_hex; // the first one that the unit may have to stop before
};

[[nodiscard]] auto get_way_damage(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::vector<Tile_coordinate>& path) -> Way_damage;

// The terrain of an explored hex lets the unit in, with all its move points
[[nodiscard]] auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// The explored hex nearest to the target that the unit can reach and stay in, by the rules of find_path(); its own location when none is nearer.
// avoid_terrain_damage leaves out the hexes that only a deadly step reaches; left_out names more.
[[nodiscard]] auto find_nearest_reachable(
    const Tiles&                     tiles,
    const Game_state&                state, // of a Known_state
    const Unit&                      unit,
    Tile_coordinate                  target,
    Path_mode                        mode,
    std::span<const Tile_coordinate> left_out = {}
) -> Tile_coordinate;

// All the ways of one unit, by the rules of find_path()
class Reach_map
{
public:
    void update(const Tiles& tiles, const Game_state& state, const Unit& unit, Path_mode mode); // state is of a Known_state

    // To compare ways: the move points, and by the mode more for the damage. 0 is the location of the unit, empty is no way.
    // A hex that another own unit blocks has a weight, but nothing behind it counts.
    [[nodiscard]] auto get_weight(Tile_coordinate position) const -> std::optional<uint64_t>;

    // Clears and fills out_path as find_path() does; only for a hex that has a way
    void get_path(Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const;

private:
    std::size_t              m_width{0};
    std::size_t              m_start{0};
    std::vector<uint64_t>    m_costs;
    std::vector<std::size_t> m_previous;
};

} // namespace hextiles
