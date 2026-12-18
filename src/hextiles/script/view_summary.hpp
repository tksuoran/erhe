#pragma once

#include <nlohmann/json_fwd.hpp>

namespace hextiles {

class Game;
class Tiles;

// What the player of this computer sees of the session and the game, for a script that plays
[[nodiscard]] auto make_view_summary(const Tiles& tiles, Game& game) -> nlohmann::json;

} // namespace hextiles
