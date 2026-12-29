#pragma once

#include "coordinate.hpp"

#include <glm/glm.hpp>

#include <span>

namespace power_deluxe {

class Pixel_lookup;

// How one window pixel sees the texels of the map along one axis (doc/power_deluxe.md "Drawing the map")
class Texel_sample
{
public:
    int   first_texel  {0};
    float second_weight{0.0f}; // of the texel after the first one; the first one has the rest
};

// For the center of a pixel at a place in texels; res/power_deluxe/shaders/zoom.frag does the same
[[nodiscard]] auto get_texel_sample(float texel, float zoom) -> Texel_sample;

// The level that the map is drawn at: the largest of the scales (ascending, from 1) that is at most the zoom
[[nodiscard]] auto get_terrain_level(std::span<const int> scales, float zoom) -> int;

// The share of the pixel that is inside an image of the given size in texels
[[nodiscard]] auto get_texel_coverage(float texel, float zoom, float size) -> float;

// A step of the wheel. One that passes whole zooms ends at the last of them, exactly, and the next one goes on from there.
[[nodiscard]] auto get_wheel_zoom(float zoom, float scale) -> float;

// A step of a key: the whole zoom nearest to the scaled one
[[nodiscard]] auto get_key_zoom(float zoom, float scale) -> float;

// The first zoom of the map under fingers, whole: 4 pixels per texel for each pixel of a dp
[[nodiscard]] auto get_touch_first_zoom(float pixels_per_dp) -> float;

// The largest zoom of the map in a window of the height: 6 hexes on top of each other fill it
[[nodiscard]] auto get_max_zoom(int window_height) -> float;

// A double tap: the next whole zoom, and from twice the first zoom, or max_zoom when that is less, back to the first one
[[nodiscard]] auto get_double_tap_zoom(float zoom, float first_zoom, float max_zoom) -> float;

class Texel_rectangle
{
public:
    glm::ivec2 position{0, 0};
    glm::ivec2 size    {0, 0};
};

// Both corners are included
class Tile_range
{
public:
    Tile_coordinate first;
    Tile_coordinate last;
};

// The one mapping between the pixels of the map window and the texels of the map. Pixels count from the top left of the
// window, texels from the middle of the center tile; y goes down in both. Tiles are relative to the center tile here.
class Map_projection
{
public:
    static constexpr float min_zoom = 1.0f;

    // How much larger than the window the part of the map in view can be, in texels, at any zoom
    static constexpr int max_extra_texels = 4;

    // The size of a texture that holds the texels in view at any level up to the top scale, with level pixels for each texel
    [[nodiscard]] static auto get_level_texture_size(glm::ivec2 window_size, int top_scale) -> glm::ivec2;

    void set_window_size(glm::ivec2 size);
    void set_zoom       (float zoom);
    void zoom_at        (float zoom, glm::vec2 window_position); // what is at the position stays there
    void zoom_between   (float zoom, glm::vec2 from, glm::vec2 to); // what is at from goes to to, as under two fingers
    void scroll         (glm::vec2 window_delta);
    void scroll_to      (Tile_coordinate center_tile);

    [[nodiscard]] auto get_zoom         () const -> float;
    [[nodiscard]] auto get_center_tile  () const -> Tile_coordinate;
    [[nodiscard]] auto get_window_size  () const -> glm::ivec2;
    [[nodiscard]] auto get_window_center() const -> glm::vec2;

    [[nodiscard]] auto window_to_texel(glm::vec2 window_position) const -> glm::vec2;
    [[nodiscard]] auto texel_to_window(glm::vec2 texel) const -> glm::vec2;

    [[nodiscard]] static auto get_tile_corner(Tile_coordinate relative_tile) -> glm::ivec2; // the top left texel of its image

    // The tile at the center of a pixel; neither wrapped nor relative
    [[nodiscard]] auto pixel_to_tile(const Pixel_lookup& pixel_lookup, Pixel_coordinate pixel) const -> Tile_coordinate;

    [[nodiscard]] auto get_texels_in_view() const -> Texel_rectangle; // with a margin of a texel
    [[nodiscard]] auto get_tiles_in_view () const -> Tile_range;      // all that have a texel there

private:
    [[nodiscard]] auto get_shown_offset() const -> glm::vec2; // whole at a whole zoom, so that texels have whole pixels

    glm::ivec2      m_window_size {0, 0};
    float           m_zoom        {1.0f};
    glm::vec2       m_pixel_offset{0.0f, 0.0f}; // of the center of the window from the middle of the center tile; exact, so that zooming does not drift
    Tile_coordinate m_center_tile {0, 0};       // its column is even: Pixel_lookup counts the columns from it
};

} // namespace power_deluxe
