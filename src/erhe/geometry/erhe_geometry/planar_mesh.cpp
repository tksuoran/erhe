#include "erhe_geometry/planar_mesh.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_builder.hpp"

#include <geogram/delaunay/CDT_2d.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>

namespace erhe::geometry {

namespace {

// The sine of the least turn of a corner that joining two pieces may leave: a flatter one is next to none in float.
constexpr double least_piece_turn = 1.0e-4;

// Left at b on the way from a to c, by more than least_piece_turn and this far from the line through a and c.
[[nodiscard]] auto is_piece_corner(const Region_point& a, const Region_point& b, const Region_point& c, const double least_height) -> bool
{
    const int64_t x0      = b.x - a.x;
    const int64_t y0      = b.y - a.y;
    const int64_t x1      = c.x - b.x;
    const int64_t y1      = c.y - b.y;
    const double  cross   = (Int128::product(x0, y1) - Int128::product(y0, x1)).to_double();
    const double  length0 = std::sqrt((Int128::product(x0, x0) + Int128::product(y0, y0)).to_double());
    const double  length1 = std::sqrt((Int128::product(x1, x1) + Int128::product(y1, y1)).to_double());
    const int64_t x2      = c.x - a.x;
    const int64_t y2      = c.y - a.y;
    const double  length2 = std::sqrt((Int128::product(x2, x2) + Int128::product(y2, y2)).to_double());
    return (cross > (least_piece_turn * length0 * length1)) && (cross > (least_height * length2));
}

} // anonymous namespace

auto triangulate_planar(const std::span<const Region_point> points, const std::span<const Planar_edge> edges, std::vector<Region_triangle>& out_triangles) -> bool
{
    if (points.empty() || edges.empty()) {
        return false;
    }
    Region_point min = points.front();
    Region_point max = min;
    for (const Region_point& point : points) {
        min = Region_point{.x = std::min(min.x, point.x), .y = std::min(min.y, point.y)};
        max = Region_point{.x = std::max(max.x, point.x), .y = std::max(max.y, point.y)};
    }

    std::vector<double> coordinates; // exact in double
    for (const Region_point& point : points) {
        coordinates.push_back(static_cast<double>(point.x - min.x));
        coordinates.push_back(static_cast<double>(point.y - min.y));
    }
    const double         margin_x       = static_cast<double>((max.x - min.x) + 1);
    const double         margin_y       = static_cast<double>((max.y - min.y) + 1);
    const GEO::index_t   position_count = static_cast<GEO::index_t>(points.size());
    constexpr uint32_t   corner_count   = 4; // of the enclosing rectangle, which are the first vertices
    std::vector<Region_triangle> triangles;
    {
        const std::lock_guard<std::recursive_mutex> lock{geogram_lock()}; // for the global random state of Geogram
        GEO::CDT2d triangulation;
        triangulation.create_enclosing_rectangle(-margin_x, -margin_y, 2.0 * margin_x, 2.0 * margin_y);
        triangulation.insert(position_count, coordinates.data());
        for (const Planar_edge& edge : edges) {
            triangulation.insert_constraint(edge.first + corner_count, edge.second + corner_count);
        }
        if (triangulation.nv() != (position_count + corner_count)) {
            return false; // constraints crossed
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
                    std::binary_search(edges.begin(), edges.end(), Planar_edge{a - corner_count, b - corner_count})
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
                    return false;
                }
                out_triangle[i] = vertex - corner_count;
            }
            std::rotate(out_triangle.begin(), std::min_element(out_triangle.begin(), out_triangle.end()), out_triangle.end());
            triangles.push_back(out_triangle);
        }
    }

    // The order of Geogram's triangles depends on its random state, the set does not.
    std::sort(triangles.begin(), triangles.end());
    out_triangles = std::move(triangles);
    return true;
}

Planar_half_edges::Planar_half_edges(const std::span<const Region_triangle> triangles)
{
    const uint32_t count = static_cast<uint32_t>(3 * triangles.size());
    origin  .resize(count);
    next    .resize(count);
    previous.resize(count);
    twin    .assign(count, none);
    is_gone .assign(count, false);
    m_by_ends.reserve(count);
    for (uint32_t h = 0; h < count; ++h) {
        const uint32_t i = h % 3;
        origin  [h] = triangles[h / 3][i];
        next    [h] = (h - i) + ((i + 1) % 3);
        previous[h] = (h - i) + ((i + 2) % 3);
        m_by_ends.push_back({{origin[h], triangles[h / 3][(i + 1) % 3]}, h});
    }
    std::sort(m_by_ends.begin(), m_by_ends.end());
    for (uint32_t h = 0; h < count; ++h) {
        twin[h] = find(origin[next[h]], origin[h]);
    }
}

auto Planar_half_edges::find(const uint32_t from, const uint32_t to) const -> uint32_t
{
    const Planar_edge ends{from, to};
    const auto        found = std::lower_bound(m_by_ends.begin(), m_by_ends.end(), ends, [](const auto& entry, const Planar_edge& key) { return entry.first < key; });
    return ((found != m_by_ends.end()) && (found->first == ends)) ? found->second : none;
}

void Planar_half_edges::join_convex(const std::span<const Region_point> points, const double least_corner_height)
{
    // Each inner edge is between two different pieces.
    class Inner_edge
    {
    public:
        Int128   length2;
        uint32_t half_edge;
    };
    std::vector<Inner_edge> inner_edges;
    for (const auto& [ends, h] : m_by_ends) {
        if ((twin[h] != none) && (ends.first < ends.second)) {
            const int64_t x = points[ends.second].x - points[ends.first].x;
            const int64_t y = points[ends.second].y - points[ends.first].y;
            inner_edges.push_back(Inner_edge{.length2 = Int128::product(x, x) + Int128::product(y, y), .half_edge = h});
        }
    }
    std::stable_sort(inner_edges.begin(), inner_edges.end(), [](const Inner_edge& lhs, const Inner_edge& rhs) { return rhs.length2 < lhs.length2; });
    const auto stays_convex_at_origin = [&](const uint32_t h, const uint32_t t) -> bool {
        return is_piece_corner(points[origin[previous[h]]], points[origin[h]], points[origin[next[next[t]]]], least_corner_height);
    };
    for (const Inner_edge& edge : inner_edges) {
        const uint32_t h = edge.half_edge;
        const uint32_t t = twin[h];
        if (!stays_convex_at_origin(h, t) || !stays_convex_at_origin(t, h)) {
            continue;
        }
        next[previous[h]] = next[t];
        previous[next[t]] = previous[h];
        next[previous[t]] = next[h];
        previous[next[h]] = previous[t];
        is_gone[h] = true;
        is_gone[t] = true;
    }
}

} // namespace erhe::geometry
