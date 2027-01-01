#include "erhe_geometry/operation/mirror.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geogram_input.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <cmath>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_position;
using surface::Sharp_edge;

namespace {

[[nodiscard]] auto check_input(const Geometry& source, const Mirror_options& options) -> std::string
{
    const double length = static_cast<double>(GEO::length(options.normal));
    if (!std::isfinite(length) || !(length > 0.0)) {
        return "The normal of the plane is not a direction";
    }
    if (!std::isfinite(options.point.x) || !std::isfinite(options.point.y) || !std::isfinite(options.point.z)) {
        return "The point of the plane is not finite";
    }
    if (!std::isfinite(options.weld_distance) || (options.weld_distance < 0.0f)) {
        return fmt::format("The weld distance is {}; it takes 0 or more", options.weld_distance);
    }
    if (find_non_finite_vertex(source.get_mesh()) != GEO::NO_INDEX) {
        return "The mesh has a point that is not finite";
    }
    return {};
}

[[nodiscard]] auto to_float(const glm::dvec3& v) -> GEO::vec3f
{
    return GEO::vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] auto reflect_direction(const GEO::vec3f& v, const glm::dvec3& normal) -> GEO::vec3f
{
    const glm::dvec3 d{v.x, v.y, v.z};
    return to_float(d - ((2.0 * glm::dot(d, normal)) * normal));
}

} // anonymous namespace

void mirror(const Geometry& source, Geometry& destination, const Mirror_options& options, Mirror_result* const result)
{
    Mirror_result report;
    report.refusal = check_input(source, options);
    if (!report.refusal.empty()) {
        if (result != nullptr) {
            *result = std::move(report);
        }
        return;
    }
    const GEO::Mesh&   source_mesh         = source.get_mesh();
    const GEO::index_t source_facet_count  = source_mesh.facets.nb();
    const GEO::index_t source_vertex_count = source_mesh.vertices.nb();
    const bool         keep                = options.original == Mirror_original::kept;
    const glm::dvec3   point {options.point.x, options.point.y, options.point.z};
    const glm::dvec3   normal = glm::normalize(glm::dvec3{options.normal.x, options.normal.y, options.normal.z});

    std::vector<double> height(source_vertex_count, 0.0);
    std::vector<bool>   is_welded(source_vertex_count, false);
    bool                has_front = false;
    bool                has_back  = false;
    for (GEO::index_t vertex = 0; vertex < source_vertex_count; ++vertex) {
        height[vertex]    = glm::dot(get_position(source_mesh, vertex) - point, normal);
        is_welded[vertex] = keep && (std::abs(height[vertex]) <= static_cast<double>(options.weld_distance));
    }
    for (const GEO::index_t corner : source_mesh.facet_corners) {
        const GEO::index_t vertex = source_mesh.facet_corners.vertex(corner);
        has_front = has_front || (!is_welded[vertex] && (height[vertex] > 0.0));
        has_back  = has_back  || (!is_welded[vertex] && (height[vertex] < 0.0));
    }
    report.halves_overlap = keep && has_front && has_back;

    std::set<GEO::index_t> removed_facets;
    for (const GEO::index_t facet : source_mesh.facets) {
        bool in_plane = keep;
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            in_plane = in_plane && is_welded[source_mesh.facet_corners.vertex(corner)];
        }
        if (in_plane) {
            removed_facets.insert(facet);
        }
    }
    report.removed_plane_facet_count = removed_facets.size();

    destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    GEO::Mesh&                mesh = destination.get_mesh();
    std::vector<GEO::index_t> copy_of(source_vertex_count, GEO::NO_INDEX);
    GEO::index_t              copy_count = 0;
    for (GEO::index_t vertex = 0; vertex < source_vertex_count; ++vertex) {
        copy_of[vertex] = is_welded[vertex] ? vertex : (source_vertex_count + copy_count++);
    }
    if (copy_count > 0) {
        mesh.vertices.create_vertices(copy_count); // at once: one by one is quadratic
    }
    Mesh_attributes& attributes = destination.get_attributes();
    for (GEO::index_t vertex = 0; vertex < source_vertex_count; ++vertex) {
        const glm::dvec3 position = get_position(source_mesh, vertex);
        if (is_welded[vertex]) {
            set_pointf(mesh.vertices, vertex, to_float(position - (height[vertex] * normal)));
            attributes.vertex_normal.unset(vertex); // it is of one side
            continue;
        }
        const GEO::index_t copy = copy_of[vertex];
        mesh.vertices.attributes().copy_item(copy, vertex);
        set_pointf(mesh.vertices, copy, to_float(position - ((2.0 * height[vertex]) * normal)));
        if (const std::optional<GEO::vec3f> n = source.get_attributes().vertex_normal.try_get(vertex); n.has_value()) {
            attributes.vertex_normal.set(copy, reflect_direction(n.value(), normal));
        }
    }

    for (const GEO::index_t facet : source_mesh.facets) {
        if (removed_facets.contains(facet)) {
            continue;
        }
        const GEO::index_t corner_count = source_mesh.facets.nb_corners(facet);
        const GEO::index_t first        = source_mesh.facets.corners_begin(facet);
        const GEO::index_t mirrored     = mesh.facets.create_polygon(corner_count);
        report.mirrored_facets.push_back(mirrored);
        mesh.facets.attributes().copy_item(mirrored, facet);
        attributes.facet_normal   .unset(mirrored);
        attributes.facet_tangent  .unset(mirrored);
        attributes.facet_bitangent.unset(mirrored);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t source_corner = first + (corner_count - 1 - i); // reversed: a reflection turns the facet
            const GEO::index_t corner        = mesh.facets.corner(mirrored, i);
            mesh.facets.set_vertex(mirrored, i, copy_of[source_mesh.facet_corners.vertex(source_corner)]);
            mesh.facet_corners.attributes().copy_item(corner, source_corner);
            if (const std::optional<GEO::vec3f> n = source.get_attributes().corner_normal.try_get(source_corner); n.has_value()) {
                attributes.corner_normal.set(corner, reflect_direction(n.value(), normal));
            }
            attributes.corner_tangent  .unset(corner);
            attributes.corner_bitangent.unset(corner);
        }
    }
    if (tags_new_facets(source)) {
        static_cast<void>(destination.add_facet_tag(report.mirrored_facets, c_tag_mirrored));
    }

    std::vector<Sharp_edge> sharp_edges;
    if (source.has_edge_connectivity()) {
        for (const GEO::index_t edge : source_mesh.edges) {
            const std::optional<float> sharpness = source.get_attributes().edge_sharpness.try_get(edge);
            if (!sharpness.has_value()) {
                continue;
            }
            const GEO::index_t a = source_mesh.edges.vertex(edge, 0);
            const GEO::index_t b = source_mesh.edges.vertex(edge, 1);
            sharp_edges.push_back(Sharp_edge{.a = a,          .b = b,          .sharpness = sharpness.value()});
            sharp_edges.push_back(Sharp_edge{.a = copy_of[a], .b = copy_of[b], .sharpness = sharpness.value()});
        }
    }

    if (!keep) {
        for (GEO::index_t facet = 0; facet < source_facet_count; ++facet) {
            removed_facets.insert(facet);
        }
    }
    static_cast<void>(surface::finish_surface(destination, removed_facets, sharp_edges));
    for (GEO::index_t& facet : report.mirrored_facets) {
        facet -= static_cast<GEO::index_t>(removed_facets.size());
    }
    for (const GEO::index_t edge : mesh.edges) {
        report.non_manifold_edge_count += (destination.get_edge_facets(edge).size() > 2) ? 1 : 0;
    }
    if (result != nullptr) {
        *result = std::move(report);
    }
}

} // namespace erhe::geometry::operation
