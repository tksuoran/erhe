#pragma once

#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>

#include <span>

namespace erhe::terrain {

// Region unit displacements of the allocated samples from one value per sample of get_allocated_bounds() in sample
// spacings, row major with j as the row (solve_area_transport()); the sizes must match (ERHE_VERIFY).
[[nodiscard]] auto make_texture_displacements(
    const Terrain_data&         terrain,
    std::span<const glm::dvec2> grid_displacements,
    const Texture_map_record&   record
) -> Texture_displacements;

// A current record of a map of `method` from measure_texture_map() of the map and of the planar map.
[[nodiscard]] auto make_texture_map_record(
    Texture_map_method         method,
    const Texture_map_quality& quality,
    const Texture_map_quality& planar_quality
) -> Texture_map_record;

}
