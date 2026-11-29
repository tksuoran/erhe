#include "erhe_terrain/terrain_texture_map.hpp"

#include "erhe_verify/verify.hpp"

#include <cstddef>

namespace erhe::terrain {

auto make_texture_displacements(
    const Terrain_data&               terrain,
    const std::span<const glm::dvec2> grid_displacements,
    const Texture_map_record&         record
) -> Texture_displacements
{
    ERHE_VERIFY(terrain.get_region_count() > 0);
    const Sample_rectangle bounds = terrain.get_allocated_bounds();
    const std::size_t      width  = static_cast<std::size_t>(bounds.width());
    ERHE_VERIFY(grid_displacements.size() == (width * static_cast<std::size_t>(bounds.height())));
    const int    size       = terrain.get_region_size();
    const double to_regions = 1.0 / static_cast<double>(size);
    Texture_displacements result{};
    result.record = record;
    for (const Region_map::value_type& entry : terrain.get_regions()) {
        std::vector<glm::vec2>& values = result.regions[entry.first];
        values.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
        const glm::ivec2 first = terrain.get_region_sample_rectangle(entry.first).min - bounds.min;
        for (int j = 0; j < size; ++j) {
            const std::size_t grid_row = static_cast<std::size_t>(first.y + j) * width;
            for (int i = 0; i < size; ++i) {
                const glm::dvec2 grid = grid_displacements[grid_row + static_cast<std::size_t>(first.x + i)];
                values[(static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i)] = glm::vec2{grid * to_regions};
            }
        }
    }
    return result;
}

namespace {

[[nodiscard]] auto to_figures(const Texture_map_quality& quality) -> Texture_map_figures
{
    return Texture_map_figures{
        .max_abs_log = quality.max_abs_log_area,
        .rms_log     = quality.rms_log_area,
        .anisotropy  = Texture_map_anisotropy{
            .max_log      = quality.max_log_anisotropy,
            .rms_log      = quality.rms_log_anisotropy,
            .flat_max_log = quality.flat_max_log_anisotropy,
            .flat_rms_log = quality.flat_rms_log_anisotropy
        }
    };
}

}

auto make_texture_map_record(
    const Texture_map_method   method,
    const Texture_map_quality& quality,
    const Texture_map_quality& planar_quality
) -> Texture_map_record
{
    const Texture_map_figures figures = to_figures(quality);
    return Texture_map_record{
        .freshness   = Texture_map_freshness::current,
        .method      = method,
        .max_abs_log = figures.max_abs_log,
        .rms_log     = figures.rms_log,
        .anisotropy  = figures.anisotropy,
        .planar      = to_figures(planar_quality)
    };
}

}
