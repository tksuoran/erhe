#pragma once

#include <string>

namespace power_deluxe {

class Agent_names;
class Player_view;
class Tiles;

// The text of get_rules: the rules R4 - R15 of doc/plans/power_deluxe_mvp.md with the parameters of the game, how to play with
// the tools, and the tables of the unit and terrain types. It is made from the view and the types only.
[[nodiscard]] auto make_rules_text(const Tiles& tiles, const Agent_names& names, const Player_view& view) -> std::string;

} // namespace power_deluxe
