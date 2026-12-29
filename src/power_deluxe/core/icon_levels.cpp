#include "icon_levels.hpp"

#include "tile_shape.hpp"

#include "erhe_verify/verify.hpp"

namespace power_deluxe {

static_assert((icon_top_zoom >> (icon_level_count - 1)) == 1);

auto get_icon_level_zoom(const int level) -> int
{
    ERHE_VERIFY((level >= 0) && (level < icon_level_count));
    return icon_top_zoom >> level;
}

auto get_icon_level_size(const int level) -> glm::ivec2
{
    return get_icon_level_zoom(level) * glm::ivec2{Tile_shape::full_width, Tile_shape::height};
}

auto get_icon_layer_byte_count(const int level) -> std::size_t
{
    const glm::ivec2 size = get_icon_level_size(level);
    return 4 * static_cast<std::size_t>(size.x) * static_cast<std::size_t>(size.y);
}

auto get_icon_byte_offset(const int layer_count, const int level, const int layer) -> std::size_t
{
    std::size_t offset = static_cast<std::size_t>(layer) * get_icon_layer_byte_count(level);
    for (int i = 0; i < level; ++i) {
        offset += static_cast<std::size_t>(layer_count) * get_icon_layer_byte_count(i);
    }
    return offset;
}

auto get_icon_byte_count(const int layer_count) -> std::size_t
{
    constexpr int last_level = icon_level_count - 1;
    return get_icon_byte_offset(layer_count, last_level, layer_count);
}

auto choose_icon_level(const float pixels_per_tile_texel) -> int
{
    int level = icon_level_count - 1;
    while ((level > 0) && (static_cast<float>(get_icon_level_zoom(level)) < pixels_per_tile_texel)) {
        --level;
    }
    return level;
}

} // namespace power_deluxe
