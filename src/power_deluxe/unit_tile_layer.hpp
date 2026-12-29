#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <vector>

namespace power_deluxe {

// Hidden units (rule R16, Unit_mode::low) are drawn at half opacity
enum class Unit_opacity : unsigned char {
    full = 0,
    half
};

// The unit tile Map_window draws on each hex, on top of the terrain of a map of the same size
class Unit_tile_layer
{
public:
    void reset(int width, int height, unit_tile_t unit_tile);

    [[nodiscard]] auto get_unit_tile(Tile_coordinate position) const -> unit_tile_t;
    [[nodiscard]] auto get_opacity  (Tile_coordinate position) const -> Unit_opacity;
    void set_unit_tile(Tile_coordinate position, unit_tile_t unit_tile, Unit_opacity opacity = Unit_opacity::full);

private:
    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;

    int                      m_width {0};
    int                      m_height{0};
    std::vector<unit_tile_t>  m_unit_tiles;
    std::vector<Unit_opacity> m_opacities;
};

} // namespace power_deluxe
