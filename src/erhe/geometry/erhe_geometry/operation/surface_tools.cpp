#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <span>

namespace erhe::geometry::operation::surface {

namespace {

constexpr double c_normal_solve_slack = 1.0e-6; // below it normals are one direction
constexpr double c_miter_round_off    = 1.0e-9; // a length this much over the limit is the limit, rounded

} // anonymous namespace

auto get_next_corner(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> GEO::index_t
{
    return ((corner + 1) == mesh.facets.corners_end(facet)) ? mesh.facets.corners_begin(facet) : (corner + 1);
}

auto get_previous_corner(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> GEO::index_t
{
    return ((corner == mesh.facets.corners_begin(facet)) ? mesh.facets.corners_end(facet) : corner) - 1;
}

void group_facets_at_vertex(
    const Geometry&               source,
    const GEO::index_t            vertex,
    const std::set<GEO::index_t>& facets,
    const Extrude_sharing         sharing,
    Group_of_facet&               out_groups
)
{
    out_groups.clear();
    for (const GEO::index_t corner : source.get_vertex_corners(vertex)) {
        if (const GEO::index_t facet = source.get_corner_facet(corner); facets.contains(facet)) {
            out_groups.emplace(facet, facet);
        }
    }
    if (sharing == Extrude_sharing::none) {
        return;
    }
    const auto join = [&out_groups](const GEO::index_t lhs, const GEO::index_t rhs) {
        const GEO::index_t lower  = std::min(out_groups.at(lhs), out_groups.at(rhs));
        const GEO::index_t higher = std::max(out_groups.at(lhs), out_groups.at(rhs));
        for (auto& [facet, group] : out_groups) {
            group = (group == higher) ? lower : group;
        }
    };
    if (sharing == Extrude_sharing::vertex) {
        for (const auto& [facet, group] : out_groups) {
            join(out_groups.begin()->first, facet);
        }
        return;
    }
    for (const GEO::index_t edge : source.get_vertex_edges(vertex)) {
        std::optional<GEO::index_t> first;
        for (const GEO::index_t facet : source.get_edge_facets(edge)) {
            if (!out_groups.contains(facet)) {
                continue;
            }
            if (first.has_value()) {
                join(first.value(), facet);
            } else {
                first = facet;
            }
        }
    }
}

auto get_position(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

auto get_unit_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    const GEO::index_t first  = mesh.facets.corners_begin(facet);
    const glm::dvec3   origin = get_position(mesh, mesh.facet_corners.vertex(first));
    glm::dvec3         sum{0.0};
    for (GEO::index_t corner = first + 1, end = mesh.facets.corners_end(facet); (corner + 1) < end; ++corner) {
        sum += glm::cross(get_position(mesh, mesh.facet_corners.vertex(corner)) - origin, get_position(mesh, mesh.facet_corners.vertex(corner + 1)) - origin);
    }
    const double length = glm::length(sum);
    return (length > 0.0) ? (sum / length) : glm::dvec3{0.0};
}

auto get_corner_angle(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> double
{
    const glm::dvec3 p      = get_position(mesh, mesh.facet_corners.vertex(corner));
    const glm::dvec3 before = get_position(mesh, mesh.facet_corners.vertex(get_previous_corner(mesh, facet, corner))) - p;
    const glm::dvec3 after  = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - p;
    return std::atan2(glm::length(glm::cross(before, after)), glm::dot(before, after));
}

auto get_offset_direction(const std::span<const Weighted_normal> normals, const double max_miter) -> Offset_direction
{
    glm::dvec3 sum{0.0};
    double     weight_sum = 0.0;
    for (const Weighted_normal& entry : normals) {
        sum        += entry.weight * entry.normal;
        weight_sum += entry.weight;
    }
    const double length = glm::length(sum);
    if (!(length > (c_normal_solve_slack * weight_sum))) {
        return {};
    }
    // The mean direction, long enough on average; then the least change that meets the planes.
    const glm::dvec3 mean  = sum / length;
    glm::dvec3       guess = mean * std::min(weight_sum / length, max_miter);
    glm::dmat3       matrix{c_normal_solve_slack};
    glm::dvec3       rest{0.0};
    for (const Weighted_normal& entry : normals) {
        const double share = entry.weight / weight_sum;
        matrix += share * glm::outerProduct(entry.normal, entry.normal);
        rest   += (share * (1.0 - glm::dot(entry.normal, guess))) * entry.normal;
    }
    const glm::dvec3 direction        = guess + (glm::inverse(matrix) * rest);
    const double     direction_length = glm::length(direction);
    if (direction_length > (max_miter + c_miter_round_off)) {
        return Offset_direction{.direction = direction * (max_miter / direction_length), .is_limited = true};
    }
    return Offset_direction{.direction = direction};
}

auto get_texture_outward(const GEO::Mesh& mesh, const Attribute_present<GEO::vec2f>& texcoords, const GEO::index_t facet, const GEO::vec2f& edge) -> std::optional<GEO::vec2f>
{
    float              doubled_area = 0.0f;
    const GEO::index_t first        = mesh.facets.corners_begin(facet);
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        if (!texcoords.has(corner)) {
            return {};
        }
    }
    const GEO::vec2f origin = texcoords.get(first);
    for (GEO::index_t corner = first + 1, end = mesh.facets.corners_end(facet); (corner + 1) < end; ++corner) {
        const GEO::vec2f p = texcoords.get(corner)     - origin;
        const GEO::vec2f q = texcoords.get(corner + 1) - origin;
        doubled_area += (p.x * q.y) - (p.y * q.x);
    }
    return (doubled_area < 0.0f) ? GEO::vec2f{-edge.y, edge.x} : GEO::vec2f{edge.y, -edge.x};
}

auto finish_surface(
    Geometry&                         geometry,
    const std::set<GEO::index_t>&     removed_facets,
    const std::span<const Sharp_edge> sharp_edges
) -> std::vector<GEO::index_t>
{
    GEO::Mesh& mesh = geometry.get_mesh();
    mesh.edges.clear(); // their vertex pairs are about to be renumbered
    if (!removed_facets.empty()) {
        GEO::vector<GEO::index_t> to_delete(mesh.facets.nb(), 0);
        for (const GEO::index_t facet : removed_facets) {
            to_delete[facet] = 1;
        }
        mesh.facets.delete_elements(to_delete, false);
    }

    const GEO::index_t        vertex_count = mesh.vertices.nb();
    GEO::vector<GEO::index_t> is_unused(vertex_count, 1);
    for (const GEO::index_t corner : mesh.facet_corners) {
        is_unused[mesh.facet_corners.vertex(corner)] = 0;
    }
    std::vector<GEO::index_t> new_index(vertex_count, GEO::NO_INDEX);
    GEO::index_t              next = 0;
    for (GEO::index_t vertex = 0; vertex < vertex_count; ++vertex) {
        if (is_unused[vertex] == 0) {
            new_index[vertex] = next++; // delete_elements() keeps the order
        }
    }
    if (next < vertex_count) {
        mesh.vertices.delete_elements(is_unused, false);
    }

    geometry.process({.flags = Geometry_operation::structural_post_process_flags});
    for (const Sharp_edge& edge : sharp_edges) {
        if ((new_index[edge.a] != GEO::NO_INDEX) && (new_index[edge.b] != GEO::NO_INDEX)) {
            geometry.set_edge_sharpness(new_index[edge.a], new_index[edge.b], edge.sharpness);
        }
    }
    return new_index;
}

} // namespace erhe::geometry::operation::surface
