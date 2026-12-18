#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <vector>

namespace hextiles {

// The unit tile Map_window draws on each hex, on top of the terrain of a map of the same size
class Unit_tile_layer
{
public:
    void reset(int width, int height, unit_tile_t unit_tile);

    [[nodiscard]] auto get_unit_tile(Tile_coordinate position) const -> unit_tile_t;
    void set_unit_tile(Tile_coordinate position, unit_tile_t unit_tile);

private:
    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;

    int                      m_width {0};
    int                      m_height{0};
    std::vector<unit_tile_t> m_unit_tiles;
};

} // namespace hextiles
