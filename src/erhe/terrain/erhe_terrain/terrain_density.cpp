#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

#include <cstdint>

namespace erhe::terrain {

void make_terrain_density(const Terrain_data& terrain, Terrain_density& out)
{
    ERHE_VERIFY(terrain.get_region_count() > 0);
    out.samples = terrain.get_allocated_bounds();
    out.cells_x = out.samples.width()  - 1;
    out.cells_z = out.samples.height() - 1;
    std::vector<float>        heights;
    std::vector<std::uint8_t> valid;
    terrain.gather_heights(out.samples, heights, valid);

    const int    width   = out.samples.width();
    const double inverse = 1.0 / static_cast<double>(terrain.get_sample_spacing());
    out.densities.resize(static_cast<std::size_t>(out.cells_x) * static_cast<std::size_t>(out.cells_z));
    for (int j = 0; j < out.cells_z; ++j) {
        for (int i = 0; i < out.cells_x; ++i) {
            const std::size_t n00 = (static_cast<std::size_t>(j) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(i);
            const std::size_t n10 = n00 + 1;
            const std::size_t n01 = n00 + static_cast<std::size_t>(width);
            const std::size_t n11 = n01 + 1;
            double density = 1.0;
            if ((valid[n00] != 0) && (valid[n10] != 0) && (valid[n01] != 0) && (valid[n11] != 0)) {
                // In units of the sample spacing: the triangles (00, 01, 11) and (00, 11, 10) over a unit cell.
                const double     h00 = static_cast<double>(heights[n00]) * inverse;
                const glm::dvec3 e01{0.0, (static_cast<double>(heights[n01]) * inverse) - h00, 1.0};
                const glm::dvec3 e11{1.0, (static_cast<double>(heights[n11]) * inverse) - h00, 1.0};
                const glm::dvec3 e10{1.0, (static_cast<double>(heights[n10]) * inverse) - h00, 0.0};
                density = 0.5 * (glm::length(glm::cross(e01, e11)) + glm::length(glm::cross(e11, e10)));
            }
            out.densities[(static_cast<std::size_t>(j) * static_cast<std::size_t>(out.cells_x)) + static_cast<std::size_t>(i)] = density;
        }
    }
}

}
