#include "erhe_geometry/region_triangulate.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_builder.hpp"

#include <geogram/delaunay/CDT_2d.h>

#include <algorithm>
#include <cstddef>
#include <mutex>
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
    Region_point          min = points[order.front()];
    Region_point          max = min;
    for (const uint32_t i : order) {
        if (point_of_position.empty() || (points[point_of_position.back()] != points[i])) {
            point_of_position.push_back(i);
        }
        position_of_point[i] = static_cast<uint32_t>(point_of_position.size() - 1);
        min = Region_point{.x = std::min(min.x, points[i].x), .y = std::min(min.y, points[i].y)};
        max = Region_point{.x = std::max(max.x, points[i].x), .y = std::max(max.y, points[i].y)};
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

    std::vector<double> coordinates; // exact in double
    for (const uint32_t i : point_of_position) {
        coordinates.push_back(static_cast<double>(points[i].x - min.x));
        coordinates.push_back(static_cast<double>(points[i].y - min.y));
    }
    const double         margin_x       = static_cast<double>((max.x - min.x) + 1);
    const double         margin_y       = static_cast<double>((max.y - min.y) + 1);
    const GEO::index_t   position_count = static_cast<GEO::index_t>(point_of_position.size());
    constexpr uint32_t   corner_count   = 4; // of the enclosing rectangle, which are the first vertices
    std::vector<Region_triangle> triangles;
    {
        const std::lock_guard<std::recursive_mutex> lock{geogram_lock()}; // for the global random state of Geogram
        GEO::CDT2d triangulation;
        triangulation.create_enclosing_rectangle(-margin_x, -margin_y, 2.0 * margin_x, 2.0 * margin_y);
        triangulation.insert(position_count, coordinates.data());
        for (const std::pair<uint32_t, uint32_t>& edge : edges) {
            triangulation.insert_constraint(edge.first + corner_count, edge.second + corner_count);
        }
        if (triangulation.nv() != (position_count + corner_count)) {
            return Region_status::triangulation_failed; // constraints crossed
        }

        std::vector<bool>         is_inside(triangulation.nT(), false);
        std::vector<GEO::index_t> pending;
        const auto add_inside = [&](const GEO::index_t triangle) {
            if (!is_inside[triangle]) {
                is_inside[triangle] = true;
                pending.push_back(triangle);
            }
        };
        for (GEO::index_t triangle = 0; triangle < triangulation.nT(); ++triangle) {
            for (GEO::index_t i = 0; i < 3; ++i) {
                const GEO::index_t a = triangulation.Tv(triangle, i);
                const GEO::index_t b = triangulation.Tv(triangle, (i + 1) % 3);
                if (
                    (a >= corner_count) && (b >= corner_count) &&
                    std::binary_search(edges.begin(), edges.end(), std::pair<uint32_t, uint32_t>{a - corner_count, b - corner_count})
                ) {
                    add_inside(triangle);
                }
            }
        }
        while (!pending.empty()) {
            const GEO::index_t triangle = pending.back();
            pending.pop_back();
            for (GEO::index_t i = 0; i < 3; ++i) { // edge i is opposite to vertex i
                const GEO::index_t adjacent = triangulation.Tadj(triangle, i);
                if ((adjacent != GEO::NO_INDEX) && (triangulation.Tedge_cnstr_first(triangle, i) == GEO::NO_INDEX)) {
                    add_inside(adjacent);
                }
            }
        }
        for (GEO::index_t triangle = 0; triangle < triangulation.nT(); ++triangle) {
            if (!is_inside[triangle]) {
                continue;
            }
            Region_triangle out_triangle;
            for (GEO::index_t i = 0; i < 3; ++i) {
                const GEO::index_t vertex = triangulation.Tv(triangle, i);
                if (vertex < corner_count) {
                    return Region_status::triangulation_failed;
                }
                out_triangle[i] = point_of_position[vertex - corner_count];
            }
            std::rotate(out_triangle.begin(), std::min_element(out_triangle.begin(), out_triangle.end()), out_triangle.end());
            triangles.push_back(out_triangle);
        }
    }

    // The order of Geogram's triangles depends on its random state, the set does not.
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

} // namespace erhe::geometry
