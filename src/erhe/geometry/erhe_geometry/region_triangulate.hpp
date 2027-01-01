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

// A region in convex polygons, and its border as a solid needs it: a corner of the inside has one number, that of the point whose
// edge leaves it. Where loops touch, the position has several corners, and an outline goes from one loop to the other.
class Region_pieces
{
public:
    [[nodiscard]] auto operator==(const Region_pieces& other) const -> bool = default;

    std::vector<std::vector<uint32_t>> pieces;   // strictly convex, counter-clockwise, covering the region once
    std::vector<std::vector<uint32_t>> outlines; // each point once; the edge after a point is the edge of its number
};

// Two triangles are one piece only where each corner this leaves is farther than least_corner_height units from the line through its
// neighbors: a few steps of float at the place where the pieces go. Takes geogram_lock(). On another status than ok the output is untouched.
[[nodiscard]] auto region_convex_pieces(const Region_2d& region, Region_pieces& out_pieces, double least_corner_height = 0.0) -> Region_status;

} // namespace erhe::geometry
