#pragma once

#include "erhe_geometry/region_triangulate.hpp"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// Internal to erhe::geometry: triangles and convex pieces of outlines in a plane (doc/erhe/region_2d.md "Triangulation").

namespace erhe::geometry {

using Planar_edge = std::pair<uint32_t, uint32_t>; // from, to: the inside is on its left

// Sorted counter-clockwise triangles of what the edges enclose. No two points are equal, and edges is sorted; a point without an
// edge is used where it is inside. Takes geogram_lock(). False, with the output untouched: edges cross.
[[nodiscard]] auto triangulate_planar(std::span<const Region_point> points, std::span<const Planar_edge> edges, std::vector<Region_triangle>& out_triangles) -> bool;

// Half edge 3 t + i goes from corner i of triangle t to the next one.
class Planar_half_edges
{
public:
    static constexpr uint32_t none = UINT32_MAX;

    explicit Planar_half_edges(std::span<const Region_triangle> triangles);

    [[nodiscard]] auto find(uint32_t from, uint32_t to) const -> uint32_t; // of the triangles; none: no triangle has it

    // Takes inner edges away, the longest first, where the corners at both ends stay convex and least_corner_height units high.
    void join_convex(std::span<const Region_point> points, double least_corner_height);

    std::vector<uint32_t> origin;
    std::vector<uint32_t> next;
    std::vector<uint32_t> previous;
    std::vector<uint32_t> twin;    // none at the outline
    std::vector<bool>     is_gone;

private:
    std::vector<std::pair<Planar_edge, uint32_t>> m_by_ends;
};

} // namespace erhe::geometry
