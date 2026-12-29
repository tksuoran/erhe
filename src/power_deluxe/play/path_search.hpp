#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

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
    fewest_move_points = 0, // humans
    avoid_terrain_damage,   // agents and bots: around terrain that takes hit points, when that way is not much longer
    fewest_steps,           // what a way back costs in fuel
    least_fuel              // the same, but a step into an own city costs none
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
    std::vector<Tile_coordinate>& out_path,
    std::span<const unit_id_t>    pass_units = {} // as for find_path_toward()
) -> Path_result;

// The same, and an enemy in the target is no reason to refuse: the way then leads to a hex that the unit can not enter.
// It can also lead through the hexes of own units in pass_units, which are expected to leave them.
[[nodiscard]] auto find_path_toward(
    const Tiles&                  tiles,
    const Game_state&             state, // of a Known_state
    const Unit&                   unit,
    Tile_coordinate               target,
    Path_mode                     mode,
    std::vector<Tile_coordinate>& out_path,
    std::span<const unit_id_t>    pass_units = {}
) -> Path_result;

// An enemy is there, an own unit of the same battle type, or the own city there is full
[[nodiscard]] auto is_taken(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// Who takes it, with the lowest id; nullptr when it is not taken
[[nodiscard]] auto find_unit_in_the_way(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> const Unit*;

enum class Way_obstacle : unsigned int {
    target_terrain = 0, // the unit can not enter the target itself
    own_unit,
    enemy_unit,
    unexplored,         // explored hexes do not connect, unexplored ones could
    low_mode,           // hidden, the unit has too few move points for the terrain
    terrain             // whatever is unexplored
};

// Why there is no way, as far as the player knows
class No_way_cause
{
public:
    Way_obstacle    obstacle{Way_obstacle::terrain};
    unit_id_t       unit{no_unit_id}; // the first one in the way
    Tile_coordinate hex;              // of that unit; the first unexplored one; for target_terrain the nearest one that the unit can reach
};

// For an explored target that find_path() has no way to, or one that is not explored when units keep the unit from coming nearer.
// The way that is looked at has the fewest enemies in it, and then the fewest own units. Empty when nothing is in the way.
[[nodiscard]] auto find_no_way_cause(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target, Path_mode mode) -> std::optional<No_way_cause>;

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

// The terrain of an explored hex lets the unit in, with all its move points in normal mode
[[nodiscard]] auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool;

// The explored hex nearest to the target that the unit can reach and stay in, by the rules of find_path(); its own location when none is nearer.
// avoid_terrain_damage leaves out the hexes that only a deadly step reaches; left_out names more.
[[nodiscard]] auto find_nearest_reachable(
    const Tiles&                     tiles,
    const Game_state&                state, // of a Known_state
    const Unit&                      unit,
    Tile_coordinate                  target,
    Path_mode                        mode,
    std::span<const Tile_coordinate> left_out   = {},
    std::span<const unit_id_t>       pass_units = {} // as for find_path_toward()
) -> Tile_coordinate;

// What a search found from one start or several. A hex is one node, or two for a unit that starts in low mode: the second one is reached in low mode.
class Ways
{
public:
    void reset(std::size_t new_hex_count, std::size_t new_width, std::size_t start_hex, Unit_mode start_mode); // the start alone is reached
    void add_start(std::size_t start_hex);
    void collect_path(std::size_t target_hex, std::vector<Tile_coordinate>& out_path) const; // the hexes after the start, the target last

    [[nodiscard]] auto get_mode      (std::size_t node) const -> Unit_mode;
    [[nodiscard]] auto get_node      (std::size_t hex_index, Unit_mode mode) const -> std::size_t;
    [[nodiscard]] auto find_best_node(std::size_t hex_index) const -> std::size_t;
    [[nodiscard]] auto get_cost      (std::size_t hex_index) const -> uint64_t;
    [[nodiscard]] auto is_start      (std::size_t node) const -> bool;

    std::size_t              hex_count{0};
    std::size_t              width    {0};
    std::vector<std::size_t> starts;       // nodes
    std::vector<uint64_t>    costs;        // of each node
    std::vector<std::size_t> previous;     // the node before each node, itself for a start
};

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
    Ways m_ways;
};

// The fewest steps from any hex to the nearest of some places, for the fuel of the unit. Each step but the one into the place is to
// a hex that the unit can enter in normal mode and that nobody blocks.
class Return_map
{
public:
    void update(const Tiles& tiles, const Game_state& state, const Unit& unit, std::span<const Tile_coordinate> places); // state is of a Known_state

    [[nodiscard]] auto get_step_count(Tile_coordinate position) const -> std::optional<int>; // 0 in a place, empty when there is no way

    // Clears and fills out_path with the hexes after the position, the place last; only for a hex that has a way
    void get_path(Tile_coordinate position, std::vector<Tile_coordinate>& out_path) const;

private:
    Ways m_ways; // from the places to all hexes
};

} // namespace power_deluxe
