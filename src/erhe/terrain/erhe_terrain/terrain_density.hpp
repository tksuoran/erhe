#pragma once

#include "erhe_terrain/sample_rectangle.hpp"

#include <vector>

namespace erhe::terrain {

class Terrain_data;
class Height_grid;

// The surface area per plan area of each quad over the bounding rectangle of a terrain's regions.
class Terrain_density
{
public:
    Sample_rectangle    samples;   // the bounding rectangle of the regions; its samples are the grid points
    int                 cells_x{0};
    int                 cells_z{0};
    std::vector<double> densities; // cells_x * cells_z, row major with z as the row
};

// A drawn quad gets the area of its two triangles over its plan area; any other quad 1 (flat).
// The terrain holds at least one region (ERHE_VERIFY).
void make_terrain_density(const Terrain_data& terrain, Terrain_density& out);
// The same of a make_height_grid() snapshot, bit for bit.
void make_terrain_density(const Height_grid& grid, Terrain_density& out);

}
