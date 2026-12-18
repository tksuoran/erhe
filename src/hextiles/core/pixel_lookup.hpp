#pragma once

#include "coordinate.hpp"
#include "tile_shape.hpp"

#include <array>
#include <bitset>

namespace hextiles {

// Which texels of a tile image belong to the hex, row by row
using Tile_mask = std::bitset<Tile_shape::full_size>;

class Pixel_lookup
{
public:
    explicit Pixel_lookup(const Tile_mask& mask_bits);

    auto lut_xy       (Pixel_coordinate pixel_coordinate) const -> Pixel_coordinate;
    auto lut_value    (Pixel_coordinate pixel_coordinate) const -> Tile_coordinate;
    auto pixel_to_tile(Pixel_coordinate pixel_coordinate) const -> Tile_coordinate;

private:
    static const int lut_width  = Tile_shape::interleave_width * 2;
    static const int lut_height = Tile_shape::height;
    static const int lut_size   = lut_width * lut_height;

    using lut_t = std::array<Tile_coordinate, lut_size>;

    lut_t m_lut;
};

} // namespace hextiles
