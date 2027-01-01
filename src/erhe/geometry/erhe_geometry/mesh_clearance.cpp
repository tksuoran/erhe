#include "erhe_geometry/mesh_clearance.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>
#include <geogram/numerics/predicates.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace erhe::geometry {

namespace {

constexpr uint32_t c_leaf_size = 4;
// A box bound and a triangle distance round apart by a few units of the last place: cull only clearly farther boxes.
constexpr double c_cull_margin = 1.0 + 1.0e-9;

[[nodiscard]] auto orient_3d(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c, const glm::dvec3& d) -> int
{
    return static_cast<int>(GEO::PCK::orient_3d(&a.x, &b.x, &c.x, &d.x));
}

[[nodiscard]] auto orient_2d(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) -> int
{
    return static_cast<int>(GEO::PCK::orient_2d(&a.x, &b.x, &c.x));
}

[[nodiscard]] auto drop_axis(const glm::dvec3& p, const int axis) -> glm::dvec2
{
    return (axis == 0) ? glm::dvec2{p.y, p.z} : (axis == 1) ? glm::dvec2{p.z, p.x} : glm::dvec2{p.x, p.y};
}

[[nodiscard]] auto is_without_area(const Clearance_triangle& t) -> bool
{
    for (int axis = 0; axis < 3; ++axis) {
        if (orient_2d(drop_axis(t[0], axis), drop_axis(t[1], axis), drop_axis(t[2], axis)) != 0) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto is_mixed(const int u, const int v, const int w) -> bool
{
    return ((u > 0) || (v > 0) || (w > 0)) && ((u < 0) || (v < 0) || (w < 0));
}

// Whether the segment meets the triangle, which has area, at a point. A segment in its plane is left to the other tests.
[[nodiscard]] auto find_segment_hit(const glm::dvec3& p, const glm::dvec3& q, const Clearance_triangle& t, glm::dvec3& out_point) -> bool
{
    const int side_p = orient_3d(t[0], t[1], t[2], p);
    const int side_q = orient_3d(t[0], t[1], t[2], q);
    if (side_p == side_q) { // both on one side, or both in the plane
        return false;
    }
    if (is_mixed(orient_3d(p, q, t[0], t[1]), orient_3d(p, q, t[1], t[2]), orient_3d(p, q, t[2], t[0]))) {
        return false;
    }
    if (side_p == 0) {
        out_point = p;
    } else if (side_q == 0) {
        out_point = q;
    } else {
        const glm::dvec3 normal = glm::cross(t[1] - t[0], t[2] - t[0]);
        const double     from_p = glm::dot(normal, p - t[0]);
        const double     from_q = glm::dot(normal, q - t[0]);
        out_point = p + ((from_p / (from_p - from_q)) * (q - p));
    }
    return true;
}

// Two triangles with area in one plane.
[[nodiscard]] auto find_coplanar_hit(const Clearance_triangle& a, const Clearance_triangle& b, glm::dvec3& out_point) -> bool
{
    const glm::dvec3 normal = glm::abs(glm::cross(a[1] - a[0], a[2] - a[0]));
    const int        axis   = (normal.x >= normal.y) ? ((normal.x >= normal.z) ? 0 : 2) : ((normal.y >= normal.z) ? 1 : 2);
    const auto is_inside = [axis](const glm::dvec3& p, const Clearance_triangle& t) -> bool {
        const glm::dvec2 point = drop_axis(p, axis);
        const glm::dvec2 t0    = drop_axis(t[0], axis);
        const glm::dvec2 t1    = drop_axis(t[1], axis);
        const glm::dvec2 t2    = drop_axis(t[2], axis);
        return !is_mixed(orient_2d(t0, t1, point), orient_2d(t1, t2, point), orient_2d(t2, t0, point));
    };
    for (int i = 0; i < 3; ++i) {
        if (is_inside(a[i], b)) {
            out_point = a[i];
            return true;
        }
        if (is_inside(b[i], a)) {
            out_point = b[i];
            return true;
        }
    }
    // No vertex is inside the other: the triangles meet only where two edges cross.
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const glm::dvec2 p0 = drop_axis(a[i],           axis);
            const glm::dvec2 p1 = drop_axis(a[(i + 1) % 3], axis);
            const glm::dvec2 q0 = drop_axis(b[j],           axis);
            const glm::dvec2 q1 = drop_axis(b[(j + 1) % 3], axis);
            const int s0 = orient_2d(q0, q1, p0);
            const int s1 = orient_2d(q0, q1, p1);
            if (((s0 * s1) < 0) && ((orient_2d(p0, p1, q0) * orient_2d(p0, p1, q1)) < 0)) {
                const glm::dvec2 q_direction = q1 - q0;
                const auto       height      = [&q0, &q_direction](const glm::dvec2& p) -> double {
                    return (q_direction.x * (p.y - q0.y)) - (q_direction.y * (p.x - q0.x));
                };
                const double from_p0 = height(p0);
                const double from_p1 = height(p1);
                out_point = a[i] + ((from_p0 / (from_p0 - from_p1)) * (a[(i + 1) % 3] - a[i]));
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] auto find_common_point(const Clearance_triangle& a, const Clearance_triangle& b, glm::dvec3& out_point) -> bool
{
    const bool a_has_area = !is_without_area(a);
    const bool b_has_area = !is_without_area(b);
    if (
        a_has_area && b_has_area &&
        (orient_3d(a[0], a[1], a[2], b[0]) == 0) &&
        (orient_3d(a[0], a[1], a[2], b[1]) == 0) &&
        (orient_3d(a[0], a[1], a[2], b[2]) == 0)
    ) {
        return find_coplanar_hit(a, b, out_point);
    }
    for (int i = 0; i < 3; ++i) {
        if (b_has_area && find_segment_hit(a[i], a[(i + 1) % 3], b, out_point)) {
            return true;
        }
        if (a_has_area && find_segment_hit(b[i], b[(i + 1) % 3], a, out_point)) {
            return true;
        }
    }
    return false;
}

// The closest point of a triangle with area (Ericson, Real-Time Collision Detection 5.1.5).
[[nodiscard]] auto closest_point_on_triangle(const glm::dvec3& p, const Clearance_triangle& t) -> glm::dvec3
{
    const glm::dvec3 ab = t[1] - t[0];
    const glm::dvec3 ac = t[2] - t[0];
    const glm::dvec3 ap = p - t[0];
    const double     d1 = glm::dot(ab, ap);
    const double     d2 = glm::dot(ac, ap);
    if ((d1 <= 0.0) && (d2 <= 0.0)) {
        return t[0];
    }
    const glm::dvec3 bp = p - t[1];
    const double     d3 = glm::dot(ab, bp);
    const double     d4 = glm::dot(ac, bp);
    if ((d3 >= 0.0) && (d4 <= d3)) {
        return t[1];
    }
    const double vc = (d1 * d4) - (d3 * d2);
    if ((vc <= 0.0) && (d1 >= 0.0) && (d3 <= 0.0)) {
        return t[0] + ((d1 / (d1 - d3)) * ab);
    }
    const glm::dvec3 cp = p - t[2];
    const double     d5 = glm::dot(ab, cp);
    const double     d6 = glm::dot(ac, cp);
    if ((d6 >= 0.0) && (d5 <= d6)) {
        return t[2];
    }
    const double vb = (d5 * d2) - (d1 * d6);
    if ((vb <= 0.0) && (d2 >= 0.0) && (d6 <= 0.0)) {
        return t[0] + ((d2 / (d2 - d6)) * ac);
    }
    const double va = (d3 * d6) - (d5 * d4);
    if ((va <= 0.0) && ((d4 - d3) >= 0.0) && ((d5 - d6) >= 0.0)) {
        return t[1] + (((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (t[2] - t[1]));
    }
    const double denominator = 1.0 / (va + vb + vc);
    return t[0] + ((vb * denominator) * ab) + ((vc * denominator) * ac);
}

// The closest points of two segments (Ericson 5.1.9); a segment may be a point.
void closest_points_of_segments(
    const glm::dvec3& p0, const glm::dvec3& p1, const glm::dvec3& q0, const glm::dvec3& q1,
    glm::dvec3& out_p, glm::dvec3& out_q
)
{
    const glm::dvec3 d1 = p1 - p0;
    const glm::dvec3 d2 = q1 - q0;
    const glm::dvec3 r  = p0 - q0;
    const double     a  = glm::dot(d1, d1);
    const double     e  = glm::dot(d2, d2);
    const double     f  = glm::dot(d2, r);
    double s = 0.0;
    double t = 0.0;
    if (a == 0.0) {
        t = (e == 0.0) ? 0.0 : std::clamp(f / e, 0.0, 1.0);
    } else {
        const double c = glm::dot(d1, r);
        if (e == 0.0) {
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            const double b           = glm::dot(d1, d2);
            const double denominator = (a * e) - (b * b); // 0: parallel
            s = (denominator > 0.0) ? std::clamp(((b * f) - (c * e)) / denominator, 0.0, 1.0) : 0.0;
            t = ((b * s) + f) / e;
            if (t < 0.0) {
                t = 0.0;
                s = std::clamp(-c / a, 0.0, 1.0);
            } else if (t > 1.0) {
                t = 1.0;
                s = std::clamp((b - c) / a, 0.0, 1.0);
            }
        }
    }
    out_p = p0 + (s * d1);
    out_q = q0 + (t * d2);
}

[[nodiscard]] auto is_less(const glm::dvec3& a, const glm::dvec3& b) -> bool
{
    return (a.x != b.x) ? (a.x < b.x) : (a.y != b.y) ? (a.y < b.y) : (a.z < b.z);
}

[[nodiscard]] auto squared_box_distance(const glm::dvec3& min_a, const glm::dvec3& max_a, const glm::dvec3& min_b, const glm::dvec3& max_b) -> double
{
    const glm::dvec3 gap = glm::max(glm::max(min_a - max_b, min_b - max_a), glm::dvec3{0.0});
    return glm::dot(gap, gap);
}

[[nodiscard]] auto get_position(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

[[nodiscard]] auto find_root(std::vector<uint32_t>& parents, uint32_t i) -> uint32_t
{
    while (parents[i] != i) {
        parents[i] = parents[parents[i]];
        i = parents[i];
    }
    return i;
}

auto build_node(Mesh_clearance_scratch::Side& side, const uint32_t first, const uint32_t count) -> uint32_t
{
    Mesh_clearance_scratch::Node node{
        .min   = side.triangles[first].min,
        .max   = side.triangles[first].max,
        .first = first,
        .count = count,
        .left  = 0,
        .right = 0
    };
    for (uint32_t i = first + 1; i < (first + count); ++i) {
        node.min = glm::min(node.min, side.triangles[i].min);
        node.max = glm::max(node.max, side.triangles[i].max);
    }
    const uint32_t index = static_cast<uint32_t>(side.nodes.size());
    side.nodes.push_back(node);
    if (count <= c_leaf_size) {
        return index;
    }
    const glm::dvec3 size = node.max - node.min;
    const int        axis = (size.x >= size.y) ? ((size.x >= size.z) ? 0 : 2) : ((size.y >= size.z) ? 1 : 2);
    const uint32_t   half = count / 2;
    std::nth_element(
        side.triangles.begin() + first,
        side.triangles.begin() + first + half,
        side.triangles.begin() + first + count,
        [axis](const Mesh_clearance_scratch::Triangle& a, const Mesh_clearance_scratch::Triangle& b) -> bool {
            const double center_a = a.min[axis] + a.max[axis];
            const double center_b = b.min[axis] + b.max[axis];
            return (center_a != center_b) ? (center_a < center_b) : (a.index < b.index);
        }
    );
    const uint32_t left  = build_node(side, first, half);
    const uint32_t right = build_node(side, first + half, count - half);
    side.nodes[index].count = 0;
    side.nodes[index].left  = left;
    side.nodes[index].right = right;
    return index;
}

// The facets as triangle fans from their first corner, and the tree over them.
void build_side(const GEO::Mesh& mesh, Mesh_clearance_scratch::Side& side)
{
    side.triangles.clear();
    side.nodes.clear();
    side.vertex_parents.clear();
    for (GEO::index_t vertex = 0, end = mesh.vertices.nb(); vertex < end; ++vertex) {
        side.vertex_parents.push_back(vertex);
    }
    const auto join = [&side](const uint32_t a, const uint32_t b) {
        const uint32_t root_a = find_root(side.vertex_parents, a);
        const uint32_t root_b = find_root(side.vertex_parents, b);
        side.vertex_parents[std::max(root_a, root_b)] = std::min(root_a, root_b);
    };
    for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
        const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
            const GEO::index_t v0 = mesh.facets.vertex(facet, 0);
            const GEO::index_t v1 = mesh.facets.vertex(facet, i);
            const GEO::index_t v2 = mesh.facets.vertex(facet, i + 1);
            const Clearance_triangle points{get_position(mesh, v0), get_position(mesh, v1), get_position(mesh, v2)};
            side.triangles.push_back(
                Mesh_clearance_scratch::Triangle{
                    .points = points,
                    .min    = glm::min(glm::min(points[0], points[1]), points[2]),
                    .max    = glm::max(glm::max(points[0], points[1]), points[2]),
                    .index  = static_cast<uint32_t>(side.triangles.size())
                }
            );
            join(v0, v1);
            join(v0, v2);
        }
    }
    side.component_roots.clear();
    for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
        if (mesh.facets.nb_vertices(facet) >= 3) {
            side.component_roots.push_back(find_root(side.vertex_parents, mesh.facets.vertex(facet, 0)));
        }
    }
    std::sort(side.component_roots.begin(), side.component_roots.end());
    side.component_roots.erase(std::unique(side.component_roots.begin(), side.component_roots.end()), side.component_roots.end());
    if (!side.triangles.empty()) {
        build_node(side, 0, static_cast<uint32_t>(side.triangles.size()));
    }
}

// Whether a point off the surface is inside the closed mesh: the signed crossings of a ray towards +x. A ray through an
// edge or a vertex is taken as moved by (0, e, e * e) with an infinitely small e, so each crossing is counted once.
[[nodiscard]] auto is_inside(const glm::dvec3& point, const Mesh_clearance_scratch::Side& side, std::vector<uint32_t>& stack) -> bool
{
    const glm::dvec2 point_yz{point.y, point.z};
    const auto edge_side = [&point_yz](const glm::dvec3& a, const glm::dvec3& b) -> int {
        const glm::dvec2 a_yz{a.y, a.z};
        const glm::dvec2 b_yz{b.y, b.z};
        const int orientation = orient_2d(a_yz, b_yz, point_yz);
        if (orientation != 0) {
            return orientation;
        }
        if (a.z != b.z) {
            return (a.z > b.z) ? 1 : -1;
        }
        return (a.y == b.y) ? 0 : ((b.y > a.y) ? 1 : -1);
    };
    int winding = 0;
    stack.clear();
    stack.push_back(0);
    while (!stack.empty()) {
        const Mesh_clearance_scratch::Node& node = side.nodes[stack.back()];
        stack.pop_back();
        if (
            (point.y < node.min.y) || (point.y > node.max.y) ||
            (point.z < node.min.z) || (point.z > node.max.z) ||
            (point.x > node.max.x)
        ) {
            continue;
        }
        if (node.count == 0) {
            stack.push_back(node.left);
            stack.push_back(node.right);
            continue;
        }
        for (uint32_t i = node.first; i < (node.first + node.count); ++i) {
            const Clearance_triangle& t = side.triangles[i].points;
            const int s0 = edge_side(t[0], t[1]);
            const int s1 = edge_side(t[1], t[2]);
            const int s2 = edge_side(t[2], t[0]);
            if ((s0 == 0) || (s1 != s0) || (s2 != s0)) {
                continue;
            }
            if (orient_3d(t[0], t[1], t[2], point) == -s0) { // the crossing is ahead
                winding += s0;
            }
        }
    }
    return winding != 0;
}

// Sets a point of a component of the inner mesh that the closed outer mesh holds; the surfaces do not meet.
[[nodiscard]] auto find_contained_component(
    const GEO::Mesh&                    inner_mesh,
    const Mesh_clearance_scratch::Side& inner,
    const Mesh_clearance_scratch::Side& outer,
    std::vector<uint32_t>&              stack,
    glm::dvec3&                         out_point
) -> bool
{
    for (const uint32_t root : inner.component_roots) {
        const glm::dvec3 point = get_position(inner_mesh, root);
        if (is_inside(point, outer, stack)) {
            out_point = point;
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto compute_triangle_clearance(
    const Clearance_triangle& a,
    const Clearance_triangle& b,
    glm::dvec3&               out_point_a,
    glm::dvec3&               out_point_b
) -> double
{
    glm::dvec3 common{0.0};
    if (find_common_point(a, b, common)) {
        out_point_a = common;
        out_point_b = common;
        return 0.0;
    }
    double best = std::numeric_limits<double>::max();
    const auto take = [&best, &out_point_a, &out_point_b](const glm::dvec3& on_a, const glm::dvec3& on_b) {
        const glm::dvec3 d       = on_a - on_b;
        const double     squared = glm::dot(d, d);
        if (squared < best) {
            best        = squared;
            out_point_a = on_a;
            out_point_b = on_b;
        }
    };
    // Disjoint triangles are closest at a vertex and a face, or at two edges.
    const bool a_has_area = !is_without_area(a);
    const bool b_has_area = !is_without_area(b);
    for (int i = 0; i < 3; ++i) {
        if (b_has_area) {
            take(a[i], closest_point_on_triangle(a[i], b));
        }
        if (a_has_area) {
            take(closest_point_on_triangle(b[i], a), b[i]);
        }
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const glm::dvec3& p0 = a[i];
            const glm::dvec3& p1 = a[(i + 1) % 3];
            const glm::dvec3& q0 = b[j];
            const glm::dvec3& q1 = b[(j + 1) % 3];
            glm::dvec3 on_p{0.0};
            glm::dvec3 on_q{0.0};
            // In one order of the two edges, so that swapped triangles give the same bits.
            if (is_less(q0, p0) || ((q0 == p0) && is_less(q1, p1))) {
                closest_points_of_segments(q0, q1, p0, p1, on_q, on_p);
            } else {
                closest_points_of_segments(p0, p1, q0, q1, on_p, on_q);
            }
            take(on_p, on_q);
        }
    }
    return std::sqrt(best);
}

auto compute_mesh_clearance(
    const Geometry&         a,
    const Geometry&         b,
    Mesh_clearance_scratch& scratch,
    Mesh_clearance&         out_clearance
) -> bool
{
    out_clearance = Mesh_clearance{};
    const GEO::Mesh& mesh_a = a.get_mesh();
    const GEO::Mesh& mesh_b = b.get_mesh();
    check_geogram_input(mesh_a, "the first mesh");
    check_geogram_input(mesh_b, "the second mesh");
    build_side(mesh_a, scratch.a);
    build_side(mesh_b, scratch.b);
    if (scratch.a.triangles.empty() || scratch.b.triangles.empty()) {
        return false;
    }

    double     best      = std::numeric_limits<double>::max();
    double     squared   = std::numeric_limits<double>::max(); // best * best, with the margin
    bool       is_common = false;
    glm::dvec3 point_a{0.0};
    glm::dvec3 point_b{0.0};
    const auto bound_of = [&scratch](const uint32_t i, const uint32_t j) -> Mesh_clearance_scratch::Node_pair {
        const Mesh_clearance_scratch::Node& node_a = scratch.a.nodes[i];
        const Mesh_clearance_scratch::Node& node_b = scratch.b.nodes[j];
        return {.a = i, .b = j, .squared_bound = squared_box_distance(node_a.min, node_a.max, node_b.min, node_b.max)};
    };
    scratch.pairs.clear();
    scratch.pairs.push_back(bound_of(0, 0));
    while (!scratch.pairs.empty() && !is_common) {
        const Mesh_clearance_scratch::Node_pair pair = scratch.pairs.back();
        scratch.pairs.pop_back();
        if (pair.squared_bound > squared) {
            continue;
        }
        const Mesh_clearance_scratch::Node& node_a = scratch.a.nodes[pair.a];
        const Mesh_clearance_scratch::Node& node_b = scratch.b.nodes[pair.b];
        if ((node_a.count > 0) && (node_b.count > 0)) {
            for (uint32_t i = node_a.first; (i < (node_a.first + node_a.count)) && !is_common; ++i) {
                const Mesh_clearance_scratch::Triangle& triangle_a = scratch.a.triangles[i];
                for (uint32_t j = node_b.first; (j < (node_b.first + node_b.count)) && !is_common; ++j) {
                    const Mesh_clearance_scratch::Triangle& triangle_b = scratch.b.triangles[j];
                    if (squared_box_distance(triangle_a.min, triangle_a.max, triangle_b.min, triangle_b.max) > squared) {
                        continue;
                    }
                    glm::dvec3   on_a{0.0};
                    glm::dvec3   on_b{0.0};
                    const double distance = compute_triangle_clearance(triangle_a.points, triangle_b.points, on_a, on_b);
                    if (distance < best) {
                        best      = distance;
                        squared   = best * best * c_cull_margin;
                        point_a   = on_a;
                        point_b   = on_b;
                        is_common = (distance == 0.0);
                    }
                }
            }
            continue;
        }
        const glm::dvec3 size_a  = node_a.max - node_a.min;
        const glm::dvec3 size_b  = node_b.max - node_b.min;
        const bool       split_a = (node_b.count > 0) || ((node_a.count == 0) && (glm::dot(size_a, size_a) >= glm::dot(size_b, size_b)));
        Mesh_clearance_scratch::Node_pair first  = split_a ? bound_of(node_a.left,  pair.b) : bound_of(pair.a, node_b.left);
        Mesh_clearance_scratch::Node_pair second = split_a ? bound_of(node_a.right, pair.b) : bound_of(pair.a, node_b.right);
        if (second.squared_bound < first.squared_bound) {
            std::swap(first, second);
        }
        scratch.pairs.push_back(second);
        scratch.pairs.push_back(first); // the nearer is taken first
    }

    if (!is_common) {
        compute_mesh_report(b, scratch.report_scratch, scratch.report);
        is_common = scratch.report.closed && find_contained_component(mesh_a, scratch.a, scratch.b, scratch.ray_nodes, point_a);
        if (!is_common) {
            compute_mesh_report(a, scratch.report_scratch, scratch.report);
            is_common = scratch.report.closed && find_contained_component(mesh_b, scratch.b, scratch.a, scratch.ray_nodes, point_a);
        }
        if (is_common) {
            best    = 0.0;
            point_b = point_a;
        }
    }
    out_clearance = Mesh_clearance{.distance = best, .overlap = is_common, .point_a = point_a, .point_b = point_b};
    return true;
}

} // namespace erhe::geometry
