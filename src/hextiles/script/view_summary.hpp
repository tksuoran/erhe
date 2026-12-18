#pragma once

#include <nlohmann/json_fwd.hpp>

namespace hextiles {

class Game;
class Oracle_explorer;
class Tiles;

// What the player of this computer sees of the session and the game, for a script that plays
[[nodiscard]] auto make_view_summary(const Tiles& tiles, Game& game) -> nlohmann::json;

// What the oracle window shows: the matrix without its filters, and the pair
[[nodiscard]] auto make_oracle_summary(const Tiles& tiles, const Oracle_explorer& explorer) -> nlohmann::json;

} // namespace hextiles
