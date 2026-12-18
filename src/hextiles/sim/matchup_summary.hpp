#pragma once

#include <string>

namespace hextiles {

class Matchups;
class Tiles;

// Target T1 of doc/plans/hextiles_balance.md for single fights, how far the fights agree with the oracle, and the types
[[nodiscard]] auto make_matchup_summary(const Tiles& tiles, const Matchups& matchups) -> std::string;

} // namespace hextiles
