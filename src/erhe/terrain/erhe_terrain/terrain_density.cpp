#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

#include <cstddef>

namespace erhe::terrain {

void make_terrain_density(const Terrain_data& terrain, Terrain_density& out)
{
    Height_grid grid;
    make_height_grid(terrain, grid);
    make_terrain_density(grid, out);
}

void make_terrain_density(const Height_grid& grid, Terrain_density& out)
{
    ERHE_VERIFY(is_valid_height_grid(grid));
    out.samples = grid.samples;
    out.cells_x = grid.cells_x;
    out.cells_z = grid.cells_z;
    const std::size_t width   = static_cast<std::size_t>(grid.cells_x) + 1;
    const double      inverse = 1.0 / grid.spacing;
    out.densities.resize(static_cast<std::size_t>(out.cells_x) * static_cast<std::size_t>(out.cells_z));
    for (int j = 0; j < out.cells_z; ++j) {
        for (int i = 0; i < out.cells_x; ++i) {
            const std::size_t cell = (static_cast<std::size_t>(j) * static_cast<std::size_t>(out.cells_x)) + static_cast<std::size_t>(i);
            const std::size_t n00  = (static_cast<std::size_t>(j) * width) + static_cast<std::size_t>(i);
            const std::size_t n10  = n00 + 1;
            const std::size_t n01  = n00 + width;
            const std::size_t n11  = n01 + 1;
            double density = 1.0;
            if (grid.drawn[cell] != 0) {
                // In units of the sample spacing: the triangles (00, 01, 11) and (00, 11, 10) over a unit cell.
                const double     h00 = grid.heights[n00] * inverse;
                const glm::dvec3 e01{0.0, (grid.heights[n01] * inverse) - h00, 1.0};
                const glm::dvec3 e11{1.0, (grid.heights[n11] * inverse) - h00, 1.0};
                const glm::dvec3 e10{1.0, (grid.heights[n10] * inverse) - h00, 0.0};
                density = 0.5 * (glm::length(glm::cross(e01, e11)) + glm::length(glm::cross(e11, e10)));
            }
            out.densities[cell] = density;
        }
    }
}

}
