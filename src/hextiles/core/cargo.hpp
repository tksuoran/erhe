#pragma once

#include "game_rules.hpp"

namespace hextiles {

class Rule_context;
class Tiles;
class Unit;

[[nodiscard]] auto get_cargo_size(const Tiles& tiles, const Unit& unit) -> int; // of Unit_type::cargo_space

// Rule R11
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Load_command& command) -> Command_result;
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Unload_command& command) -> Command_result;

} // namespace hextiles
