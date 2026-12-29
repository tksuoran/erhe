#pragma once

#include <glm/glm.hpp>

#include <cstddef>

namespace power_deluxe {

// The array texture of the icons of the map (doc/power_deluxe.md "Icons of the map"): each level is drawn for a zoom of its own
constexpr int icon_level_count = 5;
constexpr int icon_top_zoom    = 16; // of level 0; each further level has half of the one before

[[nodiscard]] auto get_icon_level_zoom(int level) -> int;
[[nodiscard]] auto get_icon_level_size(int level) -> glm::ivec2; // of one layer, in pixels

// The bytes of all layers of level 0 come first, then those of level 1
[[nodiscard]] auto get_icon_layer_byte_count(int level) -> std::size_t;
[[nodiscard]] auto get_icon_byte_offset     (int layer_count, int level, int layer) -> std::size_t;
[[nodiscard]] auto get_icon_byte_count      (int layer_count) -> std::size_t; // of all levels

// The smallest level that has at least one texel for each pixel, or the largest one there is
[[nodiscard]] auto choose_icon_level(float pixels_per_tile_texel) -> int;

} // namespace power_deluxe
