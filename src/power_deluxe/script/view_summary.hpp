#pragma once

#include <nlohmann/json_fwd.hpp>

namespace erhe::commands { class Commands; }

struct ImGuiContext;

namespace power_deluxe {

class Game;
class Manual;
class Map_window;
class Oracle_explorer;
class Tile_renderer;
class Tiles;
class Touch_ui;

// What the player of this computer sees of the session and the game, for a script that plays
[[nodiscard]] auto make_view_summary(Game& game) -> nlohmann::json;

// Where the map window is, what part of the map it shows, and the hex under the pointer
[[nodiscard]] auto make_map_window_summary(const Map_window& map_window, const Tile_renderer& tile_renderer) -> nlohmann::json;

// The keys of each command that has some, for the key table of the manual
[[nodiscard]] auto make_key_summary(const erhe::commands::Commands& commands) -> nlohmann::json;

[[nodiscard]] auto make_manual_summary(const Manual& manual) -> nlohmann::json;

// The regions in dp, the page on top, the tab of the panel and the windows with content that is cut off at the right; null on the desktop
[[nodiscard]] auto make_touch_summary(const Touch_ui& touch_ui, Game& game, const ImGuiContext& imgui_context) -> nlohmann::json;

// What the oracle window shows: the matrix without its filters, and the pair
[[nodiscard]] auto make_oracle_summary(const Tiles& tiles, const Oracle_explorer& explorer) -> nlohmann::json;

} // namespace power_deluxe
