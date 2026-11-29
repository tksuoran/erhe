#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <cmath>
#include <cstddef>

namespace erhe::terrain {

auto is_valid_height_grid(const Height_grid& grid) -> bool
{
    if ((grid.cells_x < 1) || (grid.cells_z < 1) || !std::isfinite(grid.spacing) || !(grid.spacing > 0.0)) {
        return false;
    }
    const std::size_t nodes = static_cast<std::size_t>(grid.cells_x + 1) * static_cast<std::size_t>(grid.cells_z + 1);
    const std::size_t cells = static_cast<std::size_t>(grid.cells_x) * static_cast<std::size_t>(grid.cells_z);
    if ((grid.heights.size() != nodes) || (grid.drawn.size() != cells)) {
        return false;
    }
    for (const double height : grid.heights) {
        if (!std::isfinite(height)) {
            return false;
        }
    }
    for (const std::uint8_t drawn : grid.drawn) {
        if (drawn > 1) {
            return false;
        }
    }
    return true;
}

void make_height_grid(const Terrain_data& terrain, Height_grid& out)
{
    ERHE_VERIFY(terrain.get_region_count() > 0);
    out.samples = terrain.get_allocated_bounds();
    out.cells_x = out.samples.width()  - 1;
    out.cells_z = out.samples.height() - 1;
    out.spacing = static_cast<double>(terrain.get_sample_spacing());
    std::vector<float>        heights;
    std::vector<std::uint8_t> valid;
    terrain.gather_heights(out.samples, heights, valid);

    out.heights.resize(heights.size());
    for (std::size_t n = 0; n < heights.size(); ++n) {
        out.heights[n] = (valid[n] != 0) ? static_cast<double>(heights[n]) : 0.0;
    }
    const std::size_t width = static_cast<std::size_t>(out.samples.width());
    out.drawn.resize(static_cast<std::size_t>(out.cells_x) * static_cast<std::size_t>(out.cells_z));
    for (int j = 0; j < out.cells_z; ++j) {
        for (int i = 0; i < out.cells_x; ++i) {
            const std::size_t n00 = (static_cast<std::size_t>(j) * width) + static_cast<std::size_t>(i);
            const std::size_t n01 = n00 + width;
            const bool        all = (valid[n00] != 0) && (valid[n00 + 1] != 0) && (valid[n01] != 0) && (valid[n01 + 1] != 0);
            out.drawn[(static_cast<std::size_t>(j) * static_cast<std::size_t>(out.cells_x)) + static_cast<std::size_t>(i)] = all ? 1 : 0;
        }
    }
}

}
