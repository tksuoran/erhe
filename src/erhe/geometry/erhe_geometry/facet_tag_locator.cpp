#include "erhe_geometry/facet_tag_locator.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh_fill_holes.h>

#include <algorithm>
#include <limits>

namespace erhe::geometry {

namespace {

[[nodiscard]] auto make_triangles(const GEO::Mesh& source, GEO::Mesh& out) -> GEO::Mesh&
{
    out.copy(source, true);
    out.vertices.set_double_precision();
    if (!out.facets.are_simplices()) {
        connect_facets(out);
        GEO::tessellate_facets(out, 3); // keeps the facet attributes
    }
    return out;
}

constexpr const char* c_vertex_number = "facet_tags_vertex_number"; // a vertex attribute

[[nodiscard]] auto make_ordered(const GEO::index_t a, const GEO::index_t b, const GEO::index_t c) -> std::array<GEO::index_t, 3>
{
    std::array<GEO::index_t, 3> triangle{a, b, c};
    std::ranges::rotate(triangle, std::ranges::min_element(triangle));
    return triangle;
}

// The area of the part of a triangle that lies inside of another one, both counter-clockwise in the plane.
[[nodiscard]] auto get_shared_area(const std::array<GEO::vec2, 3>& triangle, const std::array<GEO::vec2, 3>& clip) -> double
{
    const auto cross = [](const GEO::vec2& a, const GEO::vec2& b) -> double { return (a.x * b.y) - (a.y * b.x); };
    std::array<GEO::vec2, 9> polygon{triangle[0], triangle[1], triangle[2]};
    std::array<GEO::vec2, 9> clipped;
    std::size_t              count = 3;
    for (std::size_t side = 0; side < 3; ++side) {
        const GEO::vec2& a             = clip[side];
        const GEO::vec2  along         = clip[(side + 1) % 3] - a;
        std::size_t      clipped_count = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const GEO::vec2& p  = polygon[i];
            const GEO::vec2& q  = polygon[(i + 1) % count];
            const double     dp = cross(along, p - a);
            const double     dq = cross(along, q - a);
            if (dp >= 0.0) {
                clipped[clipped_count++] = p;
            }
            if ((dp > 0.0 && dq < 0.0) || (dp < 0.0 && dq > 0.0)) {
                clipped[clipped_count++] = p + ((dp / (dp - dq)) * (q - p));
            }
        }
        polygon = clipped;
        count   = clipped_count;
    }
    double area = 0.0;
    for (std::size_t i = 1; (i + 1) < count; ++i) {
        area += 0.5 * cross(polygon[i] - polygon[0], polygon[i + 1] - polygon[0]);
    }
    return area;
}

} // anonymous namespace

Facet_tag_locator::Facet_tag_locator(const GEO::Mesh& source)
{
    if (get_facet_tags(source).empty()) {
        return;
    }
    const std::lock_guard<std::recursive_mutex> geogram_guard{geogram_lock()};
    m_tree.initialize(make_triangles(source, m_triangles), GEO::AABB_INPLACE); // the facets are moved with their attributes
}

auto Facet_tag_locator::find(const GEO::vec3& point) const -> uint64_t
{
    const std::span<const uint64_t> tags = get_facet_tags(m_triangles);
    return tags.empty() ? 0 : tags[m_tree.nearest_facet(point)];
}

auto get_facet_middle(const GEO::Mesh& mesh, const GEO::index_t facet) -> GEO::vec3
{
    GEO::vec3 sum{0.0, 0.0, 0.0};
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
        if (mesh.vertices.single_precision()) {
            const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
            sum += GEO::vec3{p.x, p.y, p.z};
        } else {
            sum += mesh.vertices.point(vertex);
        }
    }
    return (1.0 / static_cast<double>(mesh.facets.nb_vertices(facet))) * sum;
}

void assign_nearest_facet_tags(const GEO::Mesh& source, GEO::Mesh& destination)
{
    if (get_facet_tags(source).empty() || (destination.facets.nb() == 0)) {
        return;
    }
    const Facet_tag_locator   locator{source};
    const std::span<uint64_t> tags = edit_facet_tags(destination);
    for (const GEO::index_t facet : destination.facets) {
        tags[facet] = locator.find(get_facet_middle(destination, facet));
    }
}

void Coplanar_tag_carry::capture(GEO::Mesh& mesh)
{
    m_points.clear();
    m_triangles.clear();
    m_edges.clear();
    const std::span<const uint64_t> tags = get_facet_tags(mesh);
    if (tags.empty()) {
        return;
    }
    for (const GEO::index_t facet : mesh.facets) {
        ERHE_VERIFY(mesh.facets.nb_vertices(facet) == 3);
        m_triangles.emplace_back(make_ordered(mesh.facets.vertex(facet, 0), mesh.facets.vertex(facet, 1), mesh.facets.vertex(facet, 2)), tags[facet]);
    }
    GEO::Attribute<GEO::index_t> numbers{mesh.vertices.attributes(), c_vertex_number}; // the simplification drops vertices
    for (const GEO::index_t vertex : mesh.vertices) {
        numbers[vertex] = vertex;
        m_points.push_back(mesh.vertices.point(vertex));
    }
    std::ranges::sort(m_triangles);
    for (std::size_t i = 0, end = m_triangles.size(); i < end; ++i) {
        const Triangle& triangle = m_triangles[i].first;
        for (std::size_t corner = 0; corner < 3; ++corner) {
            m_edges.push_back(Edge{.key = {triangle[corner], triangle[(corner + 1) % 3]}, .triangle = i});
        }
    }
    std::ranges::sort(m_edges, {}, [](const Edge& edge) { return std::pair{edge.key, edge.triangle}; });
    m_visited.assign(m_triangles.size(), 0);
    m_target = 0;
}

void Coplanar_tag_carry::restore(GEO::Mesh& mesh)
{
    if (m_triangles.empty()) {
        return;
    }
    GEO::Attribute<GEO::index_t> numbers{mesh.vertices.attributes(), c_vertex_number};
    const std::span<uint64_t>    tags = edit_facet_tags(mesh);
    for (const GEO::index_t facet : mesh.facets) {
        const Triangle triangle = make_ordered(numbers[mesh.facets.vertex(facet, 0)], numbers[mesh.facets.vertex(facet, 1)], numbers[mesh.facets.vertex(facet, 2)]);
        const auto     same     = std::ranges::lower_bound(m_triangles, triangle, {}, &std::pair<Triangle, uint64_t>::first);
        tags[facet] = ((same != m_triangles.end()) && (same->first == triangle)) ? same->second : gather(triangle);
    }
    numbers.destroy();
}

// From the old triangles at the corners of the new one over shared edges, as far as they lie in it.
auto Coplanar_tag_carry::gather(const Triangle& target) -> uint64_t
{
    constexpr double c_least_cosine = 1.0 - 1.0e-6;  // of one plane
    constexpr double c_least_share  = 1.0e-9;        // of the area of the smaller triangle; less is rounding
    const auto at = [this](const Triangle& triangle, const std::size_t corner) -> const GEO::vec3& { return m_points[triangle[corner]]; };
    const auto get_normal = [&at](const Triangle& triangle) -> GEO::vec3 {
        return GEO::cross(at(triangle, 1) - at(triangle, 0), at(triangle, 2) - at(triangle, 0)); // twice the area long
    };
    const GEO::vec3 normal      = get_normal(target);
    const double    double_area = GEO::length(normal);
    if (!(double_area > 0.0)) {
        return 0;
    }
    const GEO::vec3 n      = (1.0 / double_area) * normal;
    const GEO::vec3 origin = at(target, 0);
    const GEO::vec3 u      = GEO::normalize(at(target, 1) - origin);
    const GEO::vec3 v      = GEO::cross(n, u);
    const auto flatten = [&](const Triangle& triangle) -> std::array<GEO::vec2, 3> {
        std::array<GEO::vec2, 3> points;
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const GEO::vec3 d = at(triangle, corner) - origin;
            points[corner] = GEO::vec2{GEO::dot(d, u), GEO::dot(d, v)};
        }
        return points;
    };
    const std::array<GEO::vec2, 3> flat_target = flatten(target);

    uint64_t tags = 0;
    ++m_target;
    m_stack.clear();
    const auto visit = [&](const std::size_t i) {
        if (m_visited[i] == m_target) {
            return;
        }
        m_visited[i] = m_target;
        const Triangle& triangle   = m_triangles[i].first;
        const GEO::vec3 old_normal = get_normal(triangle);
        const double    old_double = GEO::length(old_normal);
        if (!(GEO::dot(old_normal, n) > (c_least_cosine * old_double))) {
            return;
        }
        if (get_shared_area(flatten(triangle), flat_target) > (c_least_share * 0.5 * std::min(double_area, old_double))) {
            tags |= m_triangles[i].second;
            m_stack.push_back(i);
        }
    };
    const auto edge_vertex = [](const Edge& edge) -> GEO::index_t { return edge.key.first; };
    for (const GEO::index_t vertex : target) {
        for (const Edge& edge : std::ranges::equal_range(m_edges, vertex, {}, edge_vertex)) {
            visit(edge.triangle);
        }
    }
    while (!m_stack.empty()) {
        const Triangle triangle = m_triangles[m_stack.back()].first;
        m_stack.pop_back();
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const std::pair<GEO::index_t, GEO::index_t> across{triangle[(corner + 1) % 3], triangle[corner]};
            for (const Edge& edge : std::ranges::equal_range(m_edges, across, {}, &Edge::key)) {
                visit(edge.triangle);
            }
        }
    }
    return tags;
}

} // namespace erhe::geometry
