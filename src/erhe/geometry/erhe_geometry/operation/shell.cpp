#include "erhe_geometry/operation/shell.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/mesh_report.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_corner_angle;
using surface::get_next_corner;
using surface::get_position;
using surface::get_unit_normal;
using surface::Sharp_edge;
using surface::Weighted_normal;

namespace {

// The vertex of the destination at each corner of the surface, and where it goes.
class Fan
{
public:
    GEO::index_t source_vertex{GEO::NO_INDEX};
    GEO::index_t outer        {GEO::NO_INDEX};
    GEO::index_t inner        {GEO::NO_INDEX};
};

class Rim_edge
{
public:
    GEO::index_t facet   {GEO::NO_INDEX}; // of the source
    GEO::index_t corner_a{GEO::NO_INDEX};
    GEO::index_t corner_b{GEO::NO_INDEX};
};

[[nodiscard]] auto check_input(const Geometry& source, const Shell_options& options) -> std::string
{
    if (!std::isfinite(options.thickness) || !(options.thickness > 0.0f)) {
        return fmt::format("The thickness is {}; it takes more than 0", options.thickness);
    }
    if (!std::isfinite(options.miter_limit) || !(options.miter_limit >= 1.0f)) {
        return fmt::format("The miter limit is {}; it takes 1 or more", options.miter_limit);
    }
    if (find_non_finite_vertex(source.get_mesh()) != GEO::NO_INDEX) {
        return "The mesh has a point that is not finite";
    }
    Mesh_report_scratch scratch;
    Mesh_report         report;
    compute_mesh_report(source, scratch, report);
    if (report.non_manifold_edge_count > 0) {
        return fmt::format("The mesh has {} edges of more than two faces", report.non_manifold_edge_count);
    }
    if (report.inconsistent_edge_count > 0) {
        return fmt::format("The mesh has {} edges whose two faces look to opposite sides", report.inconsistent_edge_count);
    }
    return {};
}

void set_normal(Geometry& geometry, const GEO::index_t corner, const glm::dvec3& normal)
{
    if (normal != glm::dvec3{0.0}) {
        geometry.get_attributes().corner_normal.set(corner, GEO::vec3f{static_cast<float>(normal.x), static_cast<float>(normal.y), static_cast<float>(normal.z)});
    }
}

void unset_facet_frame(Geometry& geometry, const GEO::index_t facet)
{
    Mesh_attributes& attributes = geometry.get_attributes();
    attributes.facet_normal   .unset(facet);
    attributes.facet_tangent  .unset(facet);
    attributes.facet_bitangent.unset(facet);
    for (const GEO::index_t corner : geometry.get_mesh().facets.corners(facet)) {
        attributes.corner_tangent  .unset(corner);
        attributes.corner_bitangent.unset(corner);
    }
}

// The texture of the facet unfolded over the edge, the rim as wide in it as in space.
void set_rim_texcoords(const Geometry& source, Geometry& destination, const Rim_edge& rim, const GEO::index_t rim_facet)
{
    const Attribute_present<GEO::vec2f>& texcoords = source.get_attributes().corner_texcoord_0;
    if (!texcoords.has(rim.corner_a) || !texcoords.has(rim.corner_b)) {
        return;
    }
    const GEO::vec2f                uv_a    = texcoords.get(rim.corner_a);
    const GEO::vec2f                uv_b    = texcoords.get(rim.corner_b);
    const std::optional<GEO::vec2f> outward = surface::get_texture_outward(source.get_mesh(), texcoords, rim.facet, uv_b - uv_a);
    GEO::Mesh&                      mesh    = destination.get_mesh();
    const GEO::index_t              first   = mesh.facets.corners_begin(rim_facet); // b, a, a inner, b inner
    const double                    length  = glm::length(get_position(mesh, mesh.facet_corners.vertex(first)) - get_position(mesh, mesh.facet_corners.vertex(first + 1)));
    if (!outward.has_value() || !(length > 0.0)) {
        return;
    }
    const double     width  = glm::length(get_position(mesh, mesh.facet_corners.vertex(first + 2)) - get_position(mesh, mesh.facet_corners.vertex(first + 1)));
    const GEO::vec2f across = static_cast<float>(width / length) * outward.value();
    Attribute_present<GEO::vec2f>& rim_texcoords = destination.get_attributes().corner_texcoord_0;
    rim_texcoords.set(first,     uv_b);
    rim_texcoords.set(first + 1, uv_a);
    rim_texcoords.set(first + 2, uv_a + across);
    rim_texcoords.set(first + 3, uv_b + across);
}

} // anonymous namespace

void shell(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& open_facets,
    const Shell_options&          options,
    Shell_result* const           result
)
{
    Shell_result report;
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
    std::set<GEO::index_t> surface_facets;
    for (const GEO::index_t facet : source_mesh.facets) {
        if (!open_facets.contains(facet)) {
            surface_facets.insert(facet);
        }
    }

    // A vertex of the source gets one copy per fan of the surface, so that faces that touch there alone stay apart.
    std::vector<Fan>                                      fans;
    std::map<std::pair<GEO::index_t, GEO::index_t>, std::size_t> fan_of; // by vertex and facet
    surface::Group_of_facet                               groups;
    GEO::index_t                                          extra_outer_count = 0;
    for (GEO::index_t vertex = 0; vertex < source_vertex_count; ++vertex) {
        surface::group_facets_at_vertex(source, vertex, surface_facets, Extrude_sharing::fan, groups);
        bool first_fan = true;
        for (const auto& [facet, group] : groups) { // the lowest facet of a group comes first
            if (facet == group) {
                fan_of.emplace(std::pair{vertex, facet}, fans.size());
                fans.push_back(Fan{.source_vertex = vertex, .outer = first_fan ? vertex : (source_vertex_count + extra_outer_count++)});
                first_fan = false;
            } else {
                fan_of.emplace(std::pair{vertex, facet}, fan_of.at({vertex, group}));
            }
        }
    }
    for (std::size_t i = 0, end = fans.size(); i < end; ++i) {
        fans[i].inner = source_vertex_count + extra_outer_count + static_cast<GEO::index_t>(i);
    }

    destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    GEO::Mesh& mesh = destination.get_mesh();
    const GEO::index_t new_vertex_count = extra_outer_count + static_cast<GEO::index_t>(fans.size());
    if (new_vertex_count > 0) {
        mesh.vertices.create_vertices(new_vertex_count); // at once: one by one is quadratic
    }

    // The moves, from the planes of the faces of each fan.
    std::vector<std::vector<Weighted_normal>> normals(fans.size());
    for (const GEO::index_t facet : surface_facets) {
        const glm::dvec3 normal = get_unit_normal(source_mesh, facet);
        if (normal == glm::dvec3{0.0}) {
            continue;
        }
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const std::size_t fan = fan_of.at({source_mesh.facet_corners.vertex(corner), facet});
            normals[fan].push_back(Weighted_normal{.normal = normal, .weight = get_corner_angle(source_mesh, facet, corner)});
        }
    }
    const double thickness    = static_cast<double>(options.thickness);
    const double outward_move = (options.side == Shell_side::outward) ? thickness : (options.side == Shell_side::both) ? (0.5 * thickness) : 0.0;
    const double inward_move  = thickness - outward_move;
    for (std::size_t i = 0, end = fans.size(); i < end; ++i) {
        const Fan&       fan       = fans[i];
        const glm::dvec3 position  = get_position(source_mesh, fan.source_vertex);
        const surface::Offset_direction offset    = surface::get_offset_direction(normals[i], static_cast<double>(options.miter_limit));
        const glm::dvec3                direction = offset.direction;
        if (direction == glm::dvec3{0.0}) {
            ++report.unmoved_vertex_count;
        } else if (offset.is_limited) {
            ++report.limited_vertex_count;
        }
        for (const auto& [vertex, move] : {std::pair{fan.outer, outward_move}, std::pair{fan.inner, -inward_move}}) {
            if (vertex != fan.source_vertex) {
                mesh.vertices.attributes().copy_item(vertex, fan.source_vertex);
            }
            const glm::dvec3 moved = position + (move * direction);
            set_pointf(mesh.vertices, vertex, GEO::vec3f{static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)});
        }
        destination.get_attributes().vertex_normal.unset(fan.inner);
    }

    // The inner surface: the facets reversed. The outer one: the facets of the source on the outer copies.
    std::vector<Rim_edge> rim_edges;
    for (const GEO::index_t facet : surface_facets) {
        const GEO::index_t corner_count = source_mesh.facets.nb_corners(facet);
        const GEO::index_t first        = source_mesh.facets.corners_begin(facet);
        const GEO::index_t inner_facet  = mesh.facets.create_polygon(corner_count);
        report.inner_facets.push_back(inner_facet);
        mesh.facets.attributes().copy_item(inner_facet, facet);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t source_corner = first + (corner_count - 1 - i);
            const GEO::index_t corner        = mesh.facets.corner(inner_facet, i);
            const std::size_t  fan           = fan_of.at({source_mesh.facet_corners.vertex(source_corner), facet});
            mesh.facets.set_vertex(inner_facet, i, fans[fan].inner);
            mesh.facet_corners.attributes().copy_item(corner, source_corner);
            if (const std::optional<GEO::vec3f> normal = source.get_attributes().corner_normal.try_get(source_corner); normal.has_value()) {
                destination.get_attributes().corner_normal.set(corner, -normal.value());
            }
        }
        unset_facet_frame(destination, inner_facet);
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const GEO::index_t next = get_next_corner(source_mesh, facet, corner);
            const GEO::index_t edge = source.get_edge(source_mesh.facet_corners.vertex(corner), source_mesh.facet_corners.vertex(next));
            const bool is_open_side = (edge == GEO::NO_EDGE) || (std::ranges::count_if(
                source.get_edge_facets(edge), [&surface_facets](const GEO::index_t other) { return surface_facets.contains(other); }
            ) < 2);
            if (is_open_side) {
                rim_edges.push_back(Rim_edge{.facet = facet, .corner_a = corner, .corner_b = next});
            }
        }
    }
    for (const GEO::index_t facet : surface_facets) {
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const std::size_t fan = fan_of.at({source_mesh.facet_corners.vertex(corner), facet});
            mesh.facet_corners.set_vertex(corner, fans[fan].outer);
        }
    }

    for (const Rim_edge& rim : rim_edges) {
        const GEO::index_t vertex_a = source_mesh.facet_corners.vertex(rim.corner_a);
        const GEO::index_t vertex_b = source_mesh.facet_corners.vertex(rim.corner_b);
        const Fan&         a        = fans[fan_of.at({vertex_a, rim.facet})];
        const Fan&         b        = fans[fan_of.at({vertex_b, rim.facet})];
        const GEO::index_t facet    = mesh.facets.create_polygon(4);
        report.rim_facets.push_back(facet);
        mesh.facets.set_vertex(facet, 0, b.outer);
        mesh.facets.set_vertex(facet, 1, a.outer);
        mesh.facets.set_vertex(facet, 2, a.inner);
        mesh.facets.set_vertex(facet, 3, b.inner);
        mesh.facets.attributes().copy_item(facet, rim.facet);
        const GEO::index_t first = mesh.facets.corners_begin(facet);
        const GEO::index_t from[4] = {rim.corner_b, rim.corner_a, rim.corner_a, rim.corner_b};
        for (GEO::index_t i = 0; i < 4; ++i) {
            mesh.facet_corners.attributes().copy_item(first + i, from[i]);
            destination.get_attributes().corner_normal.unset(first + i);
        }
        unset_facet_frame(destination, facet);
        const glm::dvec3 normal = get_unit_normal(mesh, facet);
        for (GEO::index_t i = 0; i < 4; ++i) {
            set_normal(destination, first + i, normal);
        }
        set_rim_texcoords(source, destination, rim, facet);
    }

    // The surfaces cross where an edge of a moved one points against the edge it comes from.
    for (const GEO::index_t edge : source_mesh.edges) {
        const GEO::index_t vertex_a = source_mesh.edges.vertex(edge, 0);
        const GEO::index_t vertex_b = source_mesh.edges.vertex(edge, 1);
        const glm::dvec3   along    = get_position(source_mesh, vertex_b) - get_position(source_mesh, vertex_a);
        if (along == glm::dvec3{0.0}) {
            continue;
        }
        bool is_turned = false;
        for (const GEO::index_t facet : source.get_edge_facets(edge)) {
            if (!surface_facets.contains(facet)) {
                continue;
            }
            const Fan& a = fans[fan_of.at({vertex_a, facet})];
            const Fan& b = fans[fan_of.at({vertex_b, facet})];
            is_turned = is_turned ||
                (glm::dot(get_position(mesh, b.outer) - get_position(mesh, a.outer), along) <= 0.0) ||
                (glm::dot(get_position(mesh, b.inner) - get_position(mesh, a.inner), along) <= 0.0);
        }
        report.turned_edge_count += is_turned ? 1 : 0;
    }

    if (tags_new_facets(source)) {
        static_cast<void>(destination.add_facet_tag(report.inner_facets, c_tag_inner));
        std::span<uint64_t> tags = edit_facet_tags(mesh);
        for (const GEO::index_t facet : report.rim_facets) {
            tags[facet] = 0;
        }
        static_cast<void>(destination.add_facet_tag(report.rim_facets, c_tag_rim));
    }

    std::vector<Sharp_edge> sharp_edges;
    for (const GEO::index_t edge : source_mesh.edges) {
        const std::optional<float> sharpness = source.get_attributes().edge_sharpness.try_get(edge);
        if (!sharpness.has_value()) {
            continue;
        }
        const GEO::index_t vertex_a = source_mesh.edges.vertex(edge, 0);
        const GEO::index_t vertex_b = source_mesh.edges.vertex(edge, 1);
        for (const GEO::index_t facet : source.get_edge_facets(edge)) {
            if (!surface_facets.contains(facet)) {
                continue;
            }
            const Fan& a = fans[fan_of.at({vertex_a, facet})];
            const Fan& b = fans[fan_of.at({vertex_b, facet})];
            sharp_edges.push_back(Sharp_edge{.a = a.outer, .b = b.outer, .sharpness = sharpness.value()});
            sharp_edges.push_back(Sharp_edge{.a = a.inner, .b = b.inner, .sharpness = sharpness.value()});
        }
    }

    static_cast<void>(surface::finish_surface(destination, open_facets, sharp_edges));

    // The facets after the deleted ones have moved down.
    const GEO::index_t removed_count = static_cast<GEO::index_t>(std::ranges::count_if(open_facets, [source_facet_count](const GEO::index_t facet) { return facet < source_facet_count; }));
    for (GEO::index_t& facet : report.inner_facets) {
        facet -= removed_count;
    }
    for (GEO::index_t& facet : report.rim_facets) {
        facet -= removed_count;
    }
    if (result != nullptr) {
        *result = std::move(report);
    }
}

} // namespace erhe::geometry::operation
