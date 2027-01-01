#pragma once

#include "erhe_geometry/region_2d.hpp"

#include <array>
#include <cstdint>
#include <vector>

// doc/erhe/region_2d.md "Triangulation"

namespace erhe::geometry {

// Counter-clockwise indices into Region_2d::get_points(); a point that several loops have goes by its first index.
using Region_triangle = std::array<uint32_t, 3>;

// Takes geogram_lock(). On another status than ok the output is untouched.
[[nodiscard]] auto region_triangulate(const Region_2d& region, std::vector<Region_triangle>& out_triangles) -> Region_status;

} // namespace erhe::geometry
