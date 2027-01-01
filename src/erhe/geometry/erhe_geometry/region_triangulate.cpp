#include "erhe_geometry/region_triangulate.hpp"

#include "erhe_geometry/planar_mesh.hpp"
#include "erhe_geometry/region_builder.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace erhe::geometry {

auto region_triangulate(const Region_2d& region, std::vector<Region_triangle>& out_triangles) -> Region_status
{
    if (region.is_empty()) {
        out_triangles.clear();
        return Region_status::ok;
    }

    // Each position once: its first index
    const std::span<const Region_point> points = region.get_points();
    std::vector<uint32_t>               order(points.size());
    for (std::size_t i = 0, end = points.size(); i < end; ++i) {
        order[i] = static_cast<uint32_t>(i);
    }
    std::sort(order.begin(), order.end(), [&points](const uint32_t lhs, const uint32_t rhs) {
        return (points[lhs] != points[rhs]) ? (points[lhs] < points[rhs]) : (lhs < rhs);
    });
    std::vector<uint32_t> position_of_point(points.size());
    std::vector<uint32_t> point_of_position;
    for (const uint32_t i : order) {
        if (point_of_position.empty() || (points[point_of_position.back()] != points[i])) {
            point_of_position.push_back(i);
        }
        position_of_point[i] = static_cast<uint32_t>(point_of_position.size() - 1);
    }

    std::vector<std::pair<uint32_t, uint32_t>> edges; // the inside is on the left
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            edges.emplace_back(
                position_of_point[loop.first_point + i],
                position_of_point[loop.first_point + ((i + 1) % loop.point_count)]
            );
        }
    }
    std::sort(edges.begin(), edges.end());

    std::vector<Region_point> positions;
    for (const uint32_t i : point_of_position) {
        positions.push_back(points[i]);
    }
    std::vector<Region_triangle> triangles;
    if (!triangulate_planar(positions, edges, triangles)) {
        return Region_status::triangulation_failed;
    }
    for (Region_triangle& triangle : triangles) {
        for (uint32_t& corner : triangle) {
            corner = point_of_position[corner];
        }
        std::rotate(triangle.begin(), std::min_element(triangle.begin(), triangle.end()), triangle.end());
    }
    std::sort(triangles.begin(), triangles.end());
    Int128 twice_area;
    for (const Region_triangle& triangle : triangles) {
        const Region_point corners[3] = { points[triangle[0]], points[triangle[1]], points[triangle[2]] };
        const Int128       area       = region_twice_area(corners);
        if (area.sign() <= 0) {
            return Region_status::triangulation_failed;
        }
        twice_area += area;
    }
    if (twice_area != region_twice_area(region)) {
        return Region_status::triangulation_failed;
    }
    out_triangles = std::move(triangles);
    return Region_status::ok;
}

auto region_convex_pieces(const Region_2d& region, Region_pieces& out_pieces, const double least_corner_height) -> Region_status
{
    std::vector<Region_triangle> triangles;
    const Region_status          status = region_triangulate(region, triangles);
    if (status != Region_status::ok) {
        return status;
    }
    const std::span<const Region_point> points = region.get_points();
    std::vector<uint32_t>               first_index;
    region_shared_points(region, first_index);

    Planar_half_edges            half_edges{triangles};
    const std::vector<uint32_t>& next            = half_edges.next;
    const std::vector<uint32_t>& previous        = half_edges.previous;
    const std::vector<uint32_t>& twin            = half_edges.twin;
    std::vector<bool>&           is_gone         = half_edges.is_gone;
    const uint32_t               half_edge_count = static_cast<uint32_t>(next.size());
    constexpr uint32_t           no_half_edge    = Planar_half_edges::none;

    // The triangles from the edge that leaves a point around to an edge that arrives are one corner of the inside.
    std::vector<uint32_t> corner(half_edge_count, no_half_edge);
    std::vector<uint32_t> next_edge(points.size(), no_half_edge); // the edge that leaves the corner where an edge arrives
    std::vector<uint32_t> edge_of_half_edge(half_edge_count, no_half_edge);
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const uint32_t point = loop.first_point + i;
            const uint32_t h     = half_edges.find(first_index[point], first_index[loop.first_point + ((i + 1) % loop.point_count)]);
            if (h == no_half_edge) {
                return Region_status::triangulation_failed;
            }
            edge_of_half_edge[h] = point;
        }
    }
    uint32_t corner_count = 0;
    for (uint32_t leaving = 0; leaving < half_edge_count; ++leaving) {
        const uint32_t point = edge_of_half_edge[leaving];
        if (point == no_half_edge) {
            continue;
        }
        uint32_t arriving = no_half_edge;
        for (uint32_t h = leaving; (h != no_half_edge) && (corner[h] == no_half_edge); h = twin[arriving]) {
            corner[h] = point;
            ++corner_count;
            arriving = previous[h];
        }
        if ((arriving == no_half_edge) || (edge_of_half_edge[arriving] == no_half_edge)) {
            return Region_status::triangulation_failed;
        }
        next_edge[edge_of_half_edge[arriving]] = point;
    }
    if (corner_count != half_edge_count) {
        return Region_status::triangulation_failed;
    }

    half_edges.join_convex(points, least_corner_height);

    Region_pieces result;
    for (uint32_t h = 0; h < half_edge_count; ++h) {
        if (is_gone[h]) {
            continue;
        }
        std::vector<uint32_t>& piece = result.pieces.emplace_back();
        for (uint32_t i = h; !is_gone[i]; i = next[i]) {
            piece.push_back(corner[i]);
            is_gone[i] = true;
        }
        std::rotate(piece.begin(), std::min_element(piece.begin(), piece.end()), piece.end());
    }
    std::sort(result.pieces.begin(), result.pieces.end());

    std::vector<bool> is_done(points.size(), false);
    for (uint32_t start = 0; start < points.size(); ++start) {
        if (is_done[start]) {
            continue;
        }
        std::vector<uint32_t>& outline = result.outlines.emplace_back();
        for (uint32_t point = start; !is_done[point]; point = next_edge[point]) {
            outline.push_back(point);
            is_done[point] = true;
        }
    }
    out_pieces = std::move(result);
    return Region_status::ok;
}

} // namespace erhe::geometry
