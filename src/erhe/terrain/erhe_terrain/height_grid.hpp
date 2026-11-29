#pragma once

#include "erhe_terrain/sample_rectangle.hpp"

#include <cstdint>
#include <vector>

namespace erhe::terrain {

class Terrain_data;

// Heights at the grid points of a rectangle and the quads the chunk mesh draws (doc/erhe/terrain.md "Isotropic map").
class Height_grid
{
public:
    Sample_rectangle          samples; // the terrain's bounding rectangle of regions; empty for a plain grid
    int                       cells_x{0};
    int                       cells_z{0};
    double                    spacing{1.0}; // metres between neighbour grid points
    std::vector<double>       heights;      // (cells_x + 1) * (cells_z + 1) in metres, row major with z as the row
    std::vector<std::uint8_t> drawn;        // cells_x * cells_z, 1 where the quad is drawn, else 0
};

// At least one cell per side, a positive finite spacing, matching sizes, finite heights, drawn values 0 or 1.
[[nodiscard]] auto is_valid_height_grid(const Height_grid& grid) -> bool;

// Over get_allocated_bounds(): a quad is drawn when its four samples are allocated; other heights are 0.
// The terrain holds at least one region (ERHE_VERIFY).
void make_height_grid(const Terrain_data& terrain, Height_grid& out);

}
