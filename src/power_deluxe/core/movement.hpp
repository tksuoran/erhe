#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"

namespace power_deluxe {

class Game_state;
class Rule_context;
class Tiles;
class Unit;

// Rule R7: may the unit go from its location to the target. target_has_enemy is returned only when the rest allows an attack.
[[nodiscard]] auto check_enter_hex(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target) -> Command_result;

[[nodiscard]] auto get_move_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target) -> int;

// What the threat of the hex is above the terrain defense of the unit; 0 for aircraft. Entering takes 0 to this less 1 hit points.
[[nodiscard]] auto get_terrain_excess(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target) -> int;

// The most hit points that entering the hex can take
[[nodiscard]] auto get_max_terrain_damage(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target) -> int;

// Cargo follows
void set_location(Game_state& state, Unit& unit, Tile_coordinate location);

// The effects of rule R7, which can destroy the unit
void enter_hex(Rule_context& context, unit_id_t id, Tile_coordinate target);

// A move or an attack
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Move_command& command) -> Command_result;

} // namespace power_deluxe
