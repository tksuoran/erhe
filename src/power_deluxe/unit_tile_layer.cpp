#include "unit_tile_layer.hpp"

#include "erhe_verify/verify.hpp"

namespace power_deluxe {

void Unit_tile_layer::reset(const int width, const int height, const unit_tile_t unit_tile)
{
    m_width  = width;
    m_height = height;
    m_unit_tiles.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), unit_tile);
    m_opacities .assign(m_unit_tiles.size(), Unit_opacity::full);
}

auto Unit_tile_layer::get_opacity(const Tile_coordinate position) const -> Unit_opacity
{
    return m_opacities[get_index(position)];
}

auto Unit_tile_layer::get_unit_tile(const Tile_coordinate position) const -> unit_tile_t
{
    return m_unit_tiles[get_index(position)];
}

void Unit_tile_layer::set_unit_tile(const Tile_coordinate position, const unit_tile_t unit_tile, const Unit_opacity opacity)
{
    const std::size_t index = get_index(position);
    m_unit_tiles[index] = unit_tile;
    m_opacities [index] = opacity;
}

auto Unit_tile_layer::get_index(const Tile_coordinate position) const -> std::size_t
{
    ERHE_VERIFY((position.x >= 0) && (position.x < m_width));
    ERHE_VERIFY((position.y >= 0) && (position.y < m_height));
    return
        static_cast<std::size_t>(position.x) +
        (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_width));
}

} // namespace power_deluxe
