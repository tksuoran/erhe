#pragma once

#include "game_rules.hpp"

namespace hextiles {

class Rule_context;

// Rule R11
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Load_command& command) -> Command_result;
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Unload_command& command) -> Command_result;

} // namespace hextiles
