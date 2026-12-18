#pragma once

#include <nlohmann/json_fwd.hpp>

namespace hextiles {

class Game;
class Map_window;
class Oracle_explorer;
class Tiles;

// What the player of this computer sees of the session and the game, for a script that plays
[[nodiscard]] auto make_view_summary(const Tiles& tiles, Game& game) -> nlohmann::json;

// Where the map window is, what part of the map it shows, and the hex under the pointer
[[nodiscard]] auto make_map_window_summary(const Map_window& map_window) -> nlohmann::json;

// What the oracle window shows: the matrix without its filters, and the pair
[[nodiscard]] auto make_oracle_summary(const Tiles& tiles, const Oracle_explorer& explorer) -> nlohmann::json;

} // namespace hextiles
