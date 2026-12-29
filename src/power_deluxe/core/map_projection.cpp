#include "map_projection.hpp"

#include "pixel_lookup.hpp"
#include "tile_shape.hpp"

#include <algorithm>
#include <cmath>

namespace power_deluxe {

namespace {

[[nodiscard]] auto divide_down(const int numerator, const int denominator) -> int
{
    const int quotient = numerator / denominator;
    return ((numerator % denominator) < 0) ? (quotient - 1) : quotient;
}

}

auto get_texel_sample(const float texel, const float zoom) -> Texel_sample
{
    const float boundary = std::floor(texel + 0.5f); // the only one the pixel can reach: it is at most one texel wide
    const float weight   = std::clamp(((texel - boundary) * zoom) + 0.5f, 0.0f, 1.0f);
    return Texel_sample{
        .first_texel   = static_cast<int>(boundary) - 1,
        .second_weight = weight
    };
}

auto get_terrain_level(const std::span<const int> scales, const float zoom) -> int
{
    int level = 1;
    for (const int scale : scales) {
        if (static_cast<float>(scale) <= zoom) {
            level = scale;
        }
    }
    return level;
}

auto get_texel_coverage(const float texel, const float zoom, const float size) -> float
{
    return
        std::clamp((texel * zoom) + 0.5f, 0.0f, 1.0f) *
        std::clamp(((size - texel) * zoom) + 0.5f, 0.0f, 1.0f);
}

auto get_wheel_zoom(const float zoom, const float scale) -> float
{
    const float new_zoom = std::max(zoom * scale, Map_projection::min_zoom);
    if (new_zoom > zoom) {
        const float last_passed = std::floor(new_zoom);
        return (last_passed > zoom) ? last_passed : new_zoom;
    }
    const float last_passed = std::ceil(new_zoom);
    return (last_passed < zoom) ? last_passed : new_zoom;
}

auto get_key_zoom(const float zoom, const float scale) -> float
{
    return std::max(std::round(zoom * scale), Map_projection::min_zoom);
}

auto get_touch_first_zoom(const float pixels_per_dp) -> float
{
    constexpr float texel_dp = 4.0f; // a hex is 56 x 48 dp
    return std::max(std::round(texel_dp * pixels_per_dp), Map_projection::min_zoom);
}

auto get_max_zoom(const int window_height) -> float
{
    constexpr int least_hex_count = 6;
    return std::max(static_cast<float>(window_height) / static_cast<float>(least_hex_count * Tile_shape::height), Map_projection::min_zoom);
}

auto get_double_tap_zoom(const float zoom, const float first_zoom, const float max_zoom) -> float
{
    const float largest_zoom = std::min(2.0f * first_zoom, max_zoom);
    return (zoom >= largest_zoom) ? first_zoom : std::min(std::floor(zoom) + 1.0f, largest_zoom);
}

// The texels in view are fewer than window / zoom + max_extra_texels on each axis, and the level is at most the zoom
auto Map_projection::get_level_texture_size(const glm::ivec2 window_size, const int top_scale) -> glm::ivec2
{
    return window_size + (max_extra_texels * top_scale);
}

void Map_projection::set_window_size(const glm::ivec2 size)
{
    m_window_size = size;
}

void Map_projection::set_zoom(const float zoom)
{
    const float new_zoom = std::max(zoom, min_zoom);
    m_pixel_offset *= (new_zoom / m_zoom);
    m_zoom          = new_zoom;
}

void Map_projection::zoom_at(const float zoom, const glm::vec2 window_position)
{
    zoom_between(zoom, window_position, window_position);
}

void Map_projection::zoom_between(const float zoom, const glm::vec2 from, const glm::vec2 to)
{
    const glm::vec2 texel = ((from - get_window_center()) + m_pixel_offset) / m_zoom;
    m_zoom         = std::max(zoom, min_zoom);
    m_pixel_offset = (texel * m_zoom) - (to - get_window_center());
    scroll(glm::vec2{0.0f, 0.0f});
}

void Map_projection::scroll(const glm::vec2 window_delta)
{
    const glm::vec2 period = m_zoom * glm::vec2{2 * Tile_shape::interleave_width, Tile_shape::height};
    m_pixel_offset += window_delta;
    while (m_pixel_offset.x < 0.0f) {
        m_pixel_offset.x += period.x;
        m_center_tile.x  -= 2;
    }
    while (m_pixel_offset.y < 0.0f) {
        m_pixel_offset.y += period.y;
        --m_center_tile.y;
    }
    while (m_pixel_offset.x >= period.x) {
        m_pixel_offset.x -= period.x;
        m_center_tile.x  += 2;
    }
    while (m_pixel_offset.y >= period.y) {
        m_pixel_offset.y -= period.y;
        ++m_center_tile.y;
    }
}

void Map_projection::scroll_to(const Tile_coordinate center_tile)
{
    const bool is_odd_column = center_tile.is_odd();
    m_center_tile  = is_odd_column ? Tile_coordinate{static_cast<coordinate_t>(center_tile.x - 1), center_tile.y} : center_tile;
    m_pixel_offset = glm::vec2{0.0f, 0.0f};
    if (is_odd_column) {
        scroll(m_zoom * glm::vec2{Tile_shape::interleave_width, Tile_shape::odd_y_offset});
    }
}

auto Map_projection::get_zoom() const -> float
{
    return m_zoom;
}

auto Map_projection::get_center_tile() const -> Tile_coordinate
{
    return m_center_tile;
}

auto Map_projection::get_window_size() const -> glm::ivec2
{
    return m_window_size;
}

// On a pixel corner, as get_shown_offset() needs it
auto Map_projection::get_window_center() const -> glm::vec2
{
    return glm::vec2{m_window_size.x / 2, (m_window_size.y + 1) / 2};
}

auto Map_projection::get_shown_offset() const -> glm::vec2
{
    return (m_zoom == std::floor(m_zoom)) ? glm::round(m_pixel_offset) : m_pixel_offset;
}

auto Map_projection::window_to_texel(const glm::vec2 window_position) const -> glm::vec2
{
    return ((window_position - get_window_center()) + get_shown_offset()) / m_zoom;
}

auto Map_projection::texel_to_window(const glm::vec2 texel) const -> glm::vec2
{
    return ((texel * m_zoom) - get_shown_offset()) + get_window_center();
}

auto Map_projection::get_tile_corner(const Tile_coordinate relative_tile) -> glm::ivec2
{
    return glm::ivec2{
        (relative_tile.x * Tile_shape::interleave_width) - Tile_shape::center_x,
        (relative_tile.y * Tile_shape::height) - Tile_shape::center_y + (relative_tile.is_odd() ? Tile_shape::odd_y_offset : 0)
    };
}

auto Map_projection::pixel_to_tile(const Pixel_lookup& pixel_lookup, const Pixel_coordinate pixel) const -> Tile_coordinate
{
    const glm::vec2 texel = glm::floor(window_to_texel(glm::vec2{pixel.x, pixel.y} + 0.5f));
    return m_center_tile + pixel_lookup.pixel_to_tile(Pixel_coordinate{static_cast<pixel_t>(texel.x), static_cast<pixel_t>(texel.y)});
}

auto Map_projection::get_texels_in_view() const -> Texel_rectangle
{
    const glm::ivec2 first{glm::floor(window_to_texel(glm::vec2{0.0f, 0.0f}))};
    const glm::ivec2 end  {glm::ceil (window_to_texel(glm::vec2{m_window_size}))};
    return Texel_rectangle{.position = first - 1, .size = (end - first) + 2};
}

auto Map_projection::get_tiles_in_view() const -> Tile_range
{
    const Texel_rectangle texels = get_texels_in_view();
    const glm::ivec2      first  = texels.position;
    const glm::ivec2      last   = texels.position + texels.size - 1;
    const glm::ivec2      margin = glm::ivec2{Tile_shape::full_width, Tile_shape::height} - 1;
    const glm::ivec2      even   = get_tile_corner(Tile_coordinate{0, 0});

    // The images of the odd columns are higher up by half a tile
    return Tile_range{
        .first = Tile_coordinate{
            static_cast<coordinate_t>(divide_down(first.x - margin.x - even.x + Tile_shape::interleave_width - 1, Tile_shape::interleave_width)),
            static_cast<coordinate_t>(divide_down(first.y - margin.y - even.y + Tile_shape::height - 1, Tile_shape::height))
        },
        .last = Tile_coordinate{
            static_cast<coordinate_t>(divide_down(last.x - even.x, Tile_shape::interleave_width)),
            static_cast<coordinate_t>(divide_down(last.y - even.y - Tile_shape::odd_y_offset, Tile_shape::height))
        }
    };
}

} // namespace power_deluxe
