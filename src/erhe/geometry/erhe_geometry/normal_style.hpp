#pragma once

namespace erhe::geometry {

// Which stored normal a corner shows (doc/erhe/geometry.md "Corner frames").
enum class Normal_style : unsigned int {
    none            = 0,
    corner_normals  = 1,
    polygon_normals = 2,
    point_normals   = 3
};

} // namespace erhe::geometry
