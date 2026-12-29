#pragma once

#include "game_rules.hpp"

namespace power_deluxe {

class Rule_context;
class Tiles;
class Unit;
struct Unit_type;

[[nodiscard]] auto get_cargo_size(const Tiles& tiles, const Unit& unit) -> int; // of Unit_type::cargo_space

// Rule R26: an aircraft that loads only in cities sets down outside cities only units with parachutes
[[nodiscard]] auto unloads_anywhere(const Unit_type& carrier_type) -> bool;

// Rule R11
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Load_command& command) -> Command_result;
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Unload_command& command) -> Command_result;

} // namespace power_deluxe
