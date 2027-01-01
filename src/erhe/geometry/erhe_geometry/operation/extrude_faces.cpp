#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace erhe::geometry::operation {

namespace {

constexpr double c_max_miter          = 10.0;   // times the distance, as the clamp of inset_faces()
constexpr double c_normal_solve_slack = 1.0e-6; // below it normals are one direction

[[nodiscard]] auto get_next_corner(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> GEO::index_t
{
    return ((corner + 1) == mesh.facets.corners_end(facet)) ? mesh.facets.corners_begin(facet) : (corner + 1);
}

[[nodiscard]] auto get_previous_corner(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> GEO::index_t
{
    return ((corner == mesh.facets.corners_begin(facet)) ? mesh.facets.corners_end(facet) : corner) - 1;
}

// The edge has no second facet of the set.
[[nodiscard]] auto is_region_boundary(const Geometry& source, const GEO::index_t edge, const std::set<GEO::index_t>& facets) -> bool
{
    if (edge == GEO::NO_EDGE) {
        return true;
    }
    const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
    return std::ranges::count_if(edge_facets, [&facets](const GEO::index_t facet) { return facets.contains(facet); }) < 2;
}

using Group_of_facet = std::map<GEO::index_t, GEO::index_t>;

// The facets of the set at the vertex, each with the lowest facet of those it shares a copy of the vertex with.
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

[[nodiscard]] auto get_position(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

// Of length 1; 0 for a facet without area.
[[nodiscard]] auto get_unit_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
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

[[nodiscard]] auto get_corner_angle(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t corner) -> double
{
    const glm::dvec3 p      = get_position(mesh, mesh.facet_corners.vertex(corner));
    const glm::dvec3 before = get_position(mesh, mesh.facet_corners.vertex(get_previous_corner(mesh, facet, corner))) - p;
    const glm::dvec3 after  = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - p;
    return std::atan2(glm::length(glm::cross(before, after)), glm::dot(before, after));
}

class Weighted_normal
{
public:
    glm::dvec3 normal{0.0};
    double     weight{0.0};
};

// Where a vertex goes when the plane of each facet moves by 1: exact where such a point is, else the best fit; 0 without one.
[[nodiscard]] auto get_offset_direction(const std::span<const Weighted_normal> normals) -> glm::dvec3
{
    glm::dvec3 sum{0.0};
    double     weight_sum = 0.0;
    for (const Weighted_normal& entry : normals) {
        sum        += entry.weight * entry.normal;
        weight_sum += entry.weight;
    }
    const double length = glm::length(sum);
    if (!(length > (c_normal_solve_slack * weight_sum))) {
        return glm::dvec3{0.0};
    }
    // The mean direction, long enough on average; then the least change that meets the planes.
    const glm::dvec3 mean  = sum / length;
    glm::dvec3       guess = mean * std::min(weight_sum / length, c_max_miter);
    glm::dmat3       matrix{c_normal_solve_slack};
    glm::dvec3       rest{0.0};
    for (const Weighted_normal& entry : normals) {
        const double share = entry.weight / weight_sum;
        matrix += share * glm::outerProduct(entry.normal, entry.normal);
        rest   += (share * (1.0 - glm::dot(entry.normal, guess))) * entry.normal;
    }
    const glm::dvec3 direction        = guess + (glm::inverse(matrix) * rest);
    const double     direction_length = glm::length(direction);
    return (direction_length > c_max_miter) ? (direction * (c_max_miter / direction_length)) : direction;
}

// The side of (a, b) where the facet is not, in texture space; of the length of (a, b).
[[nodiscard]] auto get_texture_outward(const GEO::Mesh& mesh, const Attribute_present<GEO::vec2f>& texcoords, const GEO::index_t facet, const GEO::vec2f& edge) -> std::optional<GEO::vec2f>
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

// A wall with the attributes of the edge it stands on, as if the facet were folded over that edge.
void fill_wall_attributes(const Geometry& source, Geometry& destination, const Extrude_wall& wall)
{
    GEO::Mesh&         mesh         = destination.get_mesh();
    const GEO::index_t first        = mesh.facets.corners_begin(wall.facet);
    const GEO::index_t corner_of[4] = {wall.corner_a, wall.corner_b, wall.corner_b, wall.corner_a};
    mesh.facets.attributes().copy_item(wall.facet, wall.detached_facet);
    for (GEO::index_t i = 0; i < 4; ++i) {
        mesh.facet_corners.attributes().copy_item(first + i, corner_of[i]);
    }

    Mesh_attributes& attributes = destination.get_attributes();
    const glm::dvec3 normal     = get_unit_normal(mesh, wall.facet);
    attributes.facet_normal   .unset(wall.facet);
    attributes.facet_tangent  .unset(wall.facet);
    attributes.facet_bitangent.unset(wall.facet);
    for (GEO::index_t i = 0; i < 4; ++i) {
        attributes.corner_tangent  .unset(first + i);
        attributes.corner_bitangent.unset(first + i);
        attributes.corner_normal   .unset(first + i);
        if (normal != glm::dvec3{0.0}) {
            attributes.corner_normal.set(first + i, GEO::vec3f{static_cast<float>(normal.x), static_cast<float>(normal.y), static_cast<float>(normal.z)});
        }
    }

    const Attribute_present<GEO::vec2f>& source_texcoords = source.get_attributes().corner_texcoord_0;
    if (!source_texcoords.has(wall.corner_a) || !source_texcoords.has(wall.corner_b)) {
        return;
    }
    const GEO::vec2f                edge    = source_texcoords.get(wall.corner_b) - source_texcoords.get(wall.corner_a);
    const std::optional<GEO::vec2f> outward = get_texture_outward(source.get_mesh(), source_texcoords, wall.detached_facet, edge);
    const glm::dvec3                top_a   = get_position(mesh, mesh.facet_corners.vertex(first + 3));
    const glm::dvec3                top_b   = get_position(mesh, mesh.facet_corners.vertex(first + 2));
    const double                    length  = glm::length(top_b - top_a);
    if (!outward.has_value() || !(length > 0.0)) {
        return;
    }
    const glm::dvec3 along = (top_b - top_a) / length;
    for (const auto& [i, top, base] : {std::tuple{GEO::index_t{0}, top_a, source_texcoords.get(wall.corner_a)}, std::tuple{GEO::index_t{1}, top_b, source_texcoords.get(wall.corner_b)}}) {
        const glm::dvec3 down        = get_position(mesh, mesh.facet_corners.vertex(first + i)) - top;
        const double     along_share = glm::dot(down, along);
        const double     down_share  = glm::length(down - (along_share * along));
        attributes.corner_texcoord_0.set(first + i, base + (static_cast<float>(along_share / length) * edge) + (static_cast<float>(down_share / length) * outward.value()));
    }
}

} // anonymous namespace

auto detach_facets_with_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    const Extrude_sharing         sharing
) -> Detached_facets
{
    const GEO::Mesh&       source_mesh = source.get_mesh();
    GEO::Mesh&             mesh        = io_geometry.get_mesh();
    Detached_facets        result;
    std::set<GEO::index_t> boundary_vertices;
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner_a : source_mesh.facets.corners(facet)) {
            const GEO::index_t corner_b = get_next_corner(source_mesh, facet, corner_a);
            const GEO::index_t a        = source_mesh.facet_corners.vertex(corner_a);
            const GEO::index_t b        = source_mesh.facet_corners.vertex(corner_b);
            if ((sharing == Extrude_sharing::none) || is_region_boundary(source, source.get_edge(a, b), facets)) {
                result.walls.push_back(Extrude_wall{.detached_facet = facet, .corner_a = corner_a, .corner_b = corner_b});
                boundary_vertices.insert(a);
                boundary_vertices.insert(b);
            }
        }
    }

    std::map<std::pair<GEO::index_t, GEO::index_t>, GEO::index_t> copy_of; // by vertex and facet
    Group_of_facet                                                groups;
    const GEO::index_t                                            first_copy = source_mesh.vertices.nb();
    for (const GEO::index_t vertex : boundary_vertices) {
        group_facets_at_vertex(source, vertex, facets, sharing, groups);
        for (const auto& [facet, group] : groups) { // the lowest facet of a group comes first
            if (facet == group) {
                copy_of.emplace(std::pair{vertex, facet}, first_copy + static_cast<GEO::index_t>(result.origins.size()));
                result.origins.push_back(vertex);
            } else {
                copy_of.emplace(std::pair{vertex, facet}, copy_of.at({vertex, group}));
            }
        }
    }
    if (!result.origins.empty()) {
        mesh.vertices.create_vertices(static_cast<GEO::index_t>(result.origins.size())); // at once: one by one is quadratic
    }
    for (std::size_t i = 0, end = result.origins.size(); i < end; ++i) {
        const GEO::index_t copy = first_copy + static_cast<GEO::index_t>(i);
        set_pointf(mesh.vertices, copy, get_pointf(mesh.vertices, result.origins[i]));
        result.moved_vertices.push_back(copy);
    }

    std::set<GEO::index_t> inner_vertices;
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if (const auto i = copy_of.find({vertex, facet}); i != copy_of.end()) {
                mesh.facet_corners.set_vertex(corner, i->second);
            } else {
                inner_vertices.insert(vertex);
            }
        }
    }
    result.moved_vertices.insert(result.moved_vertices.end(), inner_vertices.begin(), inner_vertices.end());
    result.origins       .insert(result.origins       .end(), inner_vertices.begin(), inner_vertices.end());

    for (Extrude_wall& wall : result.walls) {
        wall.facet = mesh.facets.create_polygon(4);
        mesh.facets.set_vertex(wall.facet, 0, source_mesh.facet_corners.vertex(wall.corner_a));
        mesh.facets.set_vertex(wall.facet, 1, source_mesh.facet_corners.vertex(wall.corner_b));
        mesh.facets.set_vertex(wall.facet, 2, mesh.facet_corners.vertex(wall.corner_b));
        mesh.facets.set_vertex(wall.facet, 3, mesh.facet_corners.vertex(wall.corner_a));
    }
    return result;
}

void extrude_faces(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& selected_facets,
    const Extrude_faces_options&  options,
    Extrude_faces_result* const   result
)
{
    const GEO::Mesh&   source_mesh        = source.get_mesh();
    GEO::Mesh&         mesh               = destination.get_mesh();
    const GEO::index_t source_facet_count = source_mesh.facets.nb();
    destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    const Detached_facets detached = detach_facets_with_walls(
        source, destination, selected_facets, (options.mode == Extrude_mode::individual) ? Extrude_sharing::none : Extrude_sharing::fan
    );

    // By vertex of the destination; the facets have not moved yet.
    std::map<GEO::index_t, std::vector<Weighted_normal>> normals;
    if (options.mode != Extrude_mode::vector) {
        for (const GEO::index_t facet : selected_facets) {
            const glm::dvec3 normal = get_unit_normal(mesh, facet);
            if (normal == glm::dvec3{0.0}) {
                continue;
            }
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                normals[mesh.facet_corners.vertex(corner)].push_back(Weighted_normal{.normal = normal, .weight = get_corner_angle(mesh, facet, corner)});
            }
        }
    }
    std::size_t      unmoved_vertex_count = 0;
    const glm::dvec3 given_direction{options.direction.x, options.direction.y, options.direction.z};
    for (std::size_t i = 0, end = detached.moved_vertices.size(); i < end; ++i) {
        const GEO::index_t vertex    = detached.moved_vertices[i];
        const glm::dvec3   position  = get_position(mesh, vertex);
        const glm::dvec3   direction = (options.mode == Extrude_mode::vector) ? given_direction : get_offset_direction(normals[vertex]);
        if (direction == glm::dvec3{0.0}) {
            ++unmoved_vertex_count;
        }
        if (vertex != detached.origins[i]) {
            mesh.vertices.attributes().copy_item(vertex, detached.origins[i]);
        }
        const glm::dvec3 moved = position + (static_cast<double>(options.distance) * direction);
        set_pointf(mesh.vertices, vertex, GEO::vec3f{static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)});
    }

    for (const Extrude_wall& wall : detached.walls) {
        fill_wall_attributes(source, destination, wall);
    }
    if (source.has_facet_tags()) {
        std::ranges::fill(edit_facet_tags(mesh).subspan(source_facet_count), uint64_t{0});
        static_cast<void>(destination.add_facet_tag({.first = source_facet_count, .end = mesh.facets.nb()}, c_tag_side));
    }

    destination.process({.flags = Geometry_operation::structural_post_process_flags});

    // The edges that moved have new vertices; those that stay keep their sharpness.
    for (const GEO::index_t facet : selected_facets) {
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const GEO::index_t next = get_next_corner(source_mesh, facet, corner);
            const GEO::index_t edge = source.get_edge(source_mesh.facet_corners.vertex(corner), source_mesh.facet_corners.vertex(next));
            if (edge == GEO::NO_EDGE) {
                continue;
            }
            if (const std::optional<float> sharpness = source.get_attributes().edge_sharpness.try_get(edge); sharpness.has_value()) {
                destination.set_edge_sharpness(mesh.facet_corners.vertex(corner), mesh.facet_corners.vertex(next), sharpness.value());
            }
        }
    }

    if (result != nullptr) {
        result->unmoved_vertex_count = unmoved_vertex_count;
        result->wall_facets.resize(mesh.facets.nb() - source_facet_count);
        std::iota(result->wall_facets.begin(), result->wall_facets.end(), source_facet_count);
    }
}

} // namespace erhe::geometry::operation
