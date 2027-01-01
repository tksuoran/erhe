#include "geometry_graph/preview_highlight.hpp"

#include "config/generated/mesh_component_style.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_math/aabb.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::Selection_edge;

namespace {

constexpr float c_bar_share = 0.008f; // half the thickness of a bar, of half the diagonal of the mesh

} // anonymous namespace

auto get_outline_edges(const Geometry& geometry, const std::span<const GEO::index_t> facets) -> std::vector<Selection_edge>
{
    const GEO::Mesh&              mesh = geometry.get_mesh();
    std::map<Selection_edge, int> use_counts;
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t a = mesh.facet_corners.vertex(corner);
            const GEO::index_t b = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(facet, corner));
            ++use_counts[Selection_edge{std::min(a, b), std::max(a, b)}];
        }
    }
    std::vector<Selection_edge> edges;
    for (const auto& [edge, use_count] : use_counts) {
        if (use_count == 1) {
            edges.push_back(edge);
        }
    }
    return edges;
}

auto make_tinted_geometry(const Geometry& render_geometry, const std::span<const GEO::index_t> facets) -> std::shared_ptr<Geometry>
{
    const glm::vec3                 tint{Mesh_component_style{}.face_color};
    const std::shared_ptr<Geometry> tinted = std::make_shared<Geometry>(render_geometry.get_name());
    tinted->copy_with_transform(render_geometry, GEO::create_scaling_matrix(1.0f));
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : tinted->get_mesh().facets.corners(facet)) {
            tinted->get_attributes().corner_color_0.set(corner, GEO::vec4f{tint.x, tint.y, tint.z, 1.0f});
        }
    }
    return tinted;
}

auto make_edge_bars(const Geometry& geometry, const std::span<const Selection_edge> edges) -> std::shared_ptr<Geometry>
{
    const auto get_position = [&geometry](const GEO::index_t vertex) -> glm::vec3 {
        const GEO::vec3f p = erhe::geometry::get_pointf(geometry.get_mesh().vertices, vertex);
        return glm::vec3{p.x, p.y, p.z};
    };
    const float                                  half_width = c_bar_share * 0.5f * glm::length(geometry.get_aabb().diagonal());
    std::vector<std::pair<glm::vec3, glm::vec3>> lines;
    for (const Selection_edge& edge : edges) {
        const std::pair<glm::vec3, glm::vec3> line{get_position(edge.first), get_position(edge.second)};
        if (glm::length(line.second - line.first) > 0.0f) {
            lines.push_back(line);
        }
    }
    if (lines.empty()) {
        return {};
    }

    std::shared_ptr<Geometry> bars = std::make_shared<Geometry>("edge_bars");
    GEO::Mesh&                mesh = bars->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(8 * lines.size()));
    mesh.facets.create_quads(static_cast<GEO::index_t>(6 * lines.size()));
    // Of the vertices 0 to 3 around the start of a line, 4 to 7 around its end.
    constexpr std::array<std::array<GEO::index_t, 4>, 6> sides{{{0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {3, 2, 1, 0}, {4, 5, 6, 7}}};
    for (std::size_t i = 0, end = lines.size(); i < end; ++i) {
        const auto& [start, stop]  = lines[i];
        const glm::vec3    axis    = glm::normalize(stop - start);
        const glm::vec3    other   = (std::abs(axis.y) < 0.9f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec3    u       = half_width * glm::normalize(glm::cross(axis, other));
        const glm::vec3    v       = half_width * glm::normalize(glm::cross(axis, u));
        const GEO::index_t vertex  = static_cast<GEO::index_t>(8 * i);
        const std::array<glm::vec3, 4> around{u + v, v - u, -u - v, u - v};
        for (GEO::index_t k = 0; k < 4; ++k) {
            const glm::vec3 p = start + around[k];
            const glm::vec3 q = stop  + around[k];
            erhe::geometry::set_pointf(mesh.vertices, vertex + k,     GEO::vec3f{p.x, p.y, p.z});
            erhe::geometry::set_pointf(mesh.vertices, vertex + 4 + k, GEO::vec3f{q.x, q.y, q.z});
        }
        for (GEO::index_t side = 0; side < 6; ++side) {
            for (GEO::index_t k = 0; k < 4; ++k) {
                mesh.facets.set_vertex(static_cast<GEO::index_t>(6 * i) + side, k, vertex + sides[side][k]);
            }
        }
    }
    return bars;
}

} // namespace editor
