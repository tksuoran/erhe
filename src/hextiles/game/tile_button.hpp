#pragma once

#include "touch_ui.hpp"
#include "types.hpp"

#include <optional>

namespace hextiles {

class Tile_renderer;

// What a button with a terrain tile tells about itself by the light of the tile
enum class Tile_look : unsigned int {
    possible = 0,
    blocked,
    blocked_enemy,
    attack,
    tinted, // the fill shows through the terrain
    filled // pressed, armed, or an attack that waits
};

// A hexagon with the terrain in it, dimmed over the fill; only the fill without a tile. A city lies over the terrain, brighter.
void draw_tile_hexagon(Tile_renderer& tile_renderer, const Touch_place& place, const std::optional<terrain_tile_t>& terrain_tile, Tile_look look, const Button_colors& colors, float border_dp, const std::optional<unit_tile_t>& city_tile = std::nullopt);

// As fitted_text() and draw_arrow(), with an edge of the other brightness, which keeps them readable on every terrain
void tile_text (const Touch_place& place, float font_size_dp, const ImVec4& color, const char* text);
void tile_arrow(ImVec2 center, float length, float turn_degrees, const ImVec4& color);

} // namespace hextiles
