#include "erhe_geometry/region_triangulate.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_builder.hpp"

#include <geogram/delaunay/CDT_2d.h>

#include <algorithm>
#include <cmath>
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

namespace {

constexpr uint32_t no_half_edge = UINT32_MAX;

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

    // Half edge 3 t + i goes from corner i of triangle t to the next one.
    const uint32_t        half_edge_count = static_cast<uint32_t>(3 * triangles.size());
    std::vector<uint32_t> origin  (half_edge_count); // first indices
    std::vector<uint32_t> next    (half_edge_count);
    std::vector<uint32_t> previous(half_edge_count);
    std::vector<uint32_t> twin    (half_edge_count, no_half_edge);
    std::vector<std::pair<std::pair<uint32_t, uint32_t>, uint32_t>> by_ends;
    by_ends.reserve(half_edge_count);
    for (uint32_t h = 0; h < half_edge_count; ++h) {
        const uint32_t i = h % 3;
        origin  [h] = triangles[h / 3][i];
        next    [h] = (h - i) + ((i + 1) % 3);
        previous[h] = (h - i) + ((i + 2) % 3);
        by_ends.push_back({{origin[h], triangles[h / 3][(i + 1) % 3]}, h});
    }
    std::sort(by_ends.begin(), by_ends.end());
    const auto find_half_edge = [&by_ends](const uint32_t from, const uint32_t to) -> uint32_t {
        const std::pair<uint32_t, uint32_t> ends{from, to};
        const auto found = std::lower_bound(by_ends.begin(), by_ends.end(), ends, [](const auto& entry, const std::pair<uint32_t, uint32_t>& key) { return entry.first < key; });
        return ((found != by_ends.end()) && (found->first == ends)) ? found->second : no_half_edge;
    };
    for (uint32_t h = 0; h < half_edge_count; ++h) {
        twin[h] = find_half_edge(origin[next[h]], origin[h]);
    }

    // The triangles from the edge that leaves a point around to an edge that arrives are one corner of the inside.
    std::vector<uint32_t> corner(half_edge_count, no_half_edge);
    std::vector<uint32_t> next_edge(points.size(), no_half_edge); // the edge that leaves the corner where an edge arrives
    std::vector<uint32_t> edge_of_half_edge(half_edge_count, no_half_edge);
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const uint32_t point = loop.first_point + i;
            const uint32_t h     = find_half_edge(first_index[point], first_index[loop.first_point + ((i + 1) % loop.point_count)]);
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

    // Inner edges go, the longest first, where both ends stay convex corners. Each is between two different pieces.
    class Inner_edge
    {
    public:
        Int128   length2;
        uint32_t half_edge;
    };
    std::vector<Inner_edge> inner_edges;
    for (const auto& [ends, h] : by_ends) {
        if ((twin[h] != no_half_edge) && (ends.first < ends.second)) {
            const int64_t x = points[ends.second].x - points[ends.first].x;
            const int64_t y = points[ends.second].y - points[ends.first].y;
            inner_edges.push_back(Inner_edge{.length2 = Int128::product(x, x) + Int128::product(y, y), .half_edge = h});
        }
    }
    std::stable_sort(inner_edges.begin(), inner_edges.end(), [](const Inner_edge& lhs, const Inner_edge& rhs) { return rhs.length2 < lhs.length2; });
    std::vector<bool> is_gone(half_edge_count, false);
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
