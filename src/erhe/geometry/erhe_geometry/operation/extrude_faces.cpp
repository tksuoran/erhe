#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/selection_rule.hpp"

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

using surface::get_corner_angle;
using surface::get_next_corner;
using surface::get_position;
using surface::get_texture_outward;
using surface::get_unit_normal;
using surface::Flat_faces;
using surface::Group_of_facet;
using surface::Weighted_normal;

namespace {

constexpr double c_max_miter = 1000.0; // times the distance: an edge of 0.12 degrees still reaches its planes

// A direction leaves the normal of its facet by less through round-off and the slack of the solve alone.
constexpr double c_in_plane_slack = 1.0e-6;

// The edge has no second facet of the set.
[[nodiscard]] auto is_region_boundary(const Geometry& source, const GEO::index_t edge, const std::set<GEO::index_t>& facets) -> bool
{
    if (edge == GEO::NO_EDGE) {
        return true;
    }
    const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
    return std::ranges::count_if(edge_facets, [&facets](const GEO::index_t facet) { return facets.contains(facet); }) < 2;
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
    // Measured against the source edge: the moved one can be longer, shorter or used up.
    const GEO::Mesh&                source_mesh = source.get_mesh();
    const GEO::vec2f                edge        = source_texcoords.get(wall.corner_b) - source_texcoords.get(wall.corner_a);
    const std::optional<GEO::vec2f> outward     = get_texture_outward(source_mesh, source_texcoords, wall.detached_facet, edge);
    const glm::dvec3                source_edge = get_position(source_mesh, source_mesh.facet_corners.vertex(wall.corner_b)) - get_position(source_mesh, source_mesh.facet_corners.vertex(wall.corner_a));
    const double                    length      = glm::length(source_edge);
    if (!outward.has_value() || !(length > 0.0)) {
        return;
    }
    const glm::dvec3 along = source_edge / length;
    for (const GEO::index_t i : {GEO::index_t{0}, GEO::index_t{1}}) {
        const GEO::index_t top         = first + 3 - i;
        const glm::dvec3   down        = get_position(mesh, mesh.facet_corners.vertex(first + i)) - get_position(mesh, mesh.facet_corners.vertex(top));
        const double       along_share = glm::dot(down, along);
        const double       down_share  = glm::length(down - (along_share * along));
        if (const std::optional<GEO::vec2f> base = attributes.corner_texcoord_0.try_get(top); base.has_value()) {
            attributes.corner_texcoord_0.set(first + i, base.value() + (static_cast<float>(along_share / length) * edge) + (static_cast<float>(down_share / length) * outward.value()));
        }
    }
}

enum class Value_range : unsigned int {
    open,    // as texture coordinates
    of_facet // as colours: within what the corners of the facet hold
};

// One corner attribute of a facet whose corners moved in its plane: the value of the corner plus what weights[i][j] take
// of corner j of the source.
template <typename T>
void move_corner_values(
    const Attribute_present<T>&                  source,
    Attribute_present<T>&                        destination,
    const GEO::index_t                           first_corner,
    const std::span<const std::vector<double>>   weights,
    const Value_range                            range
)
{
    const GEO::index_t corner_count = static_cast<GEO::index_t>(weights.size());
    for (GEO::index_t j = 0; j < corner_count; ++j) {
        if (!source.has(first_corner + j)) {
            return;
        }
    }
    constexpr GEO::index_t dimension = static_cast<GEO::index_t>(sizeof(T) / sizeof(float));
    for (GEO::index_t i = 0; i < corner_count; ++i) {
        if (weights[i].empty()) {
            continue;
        }
        T value = source.get(first_corner + i);
        for (GEO::index_t k = 0; k < dimension; ++k) {
            double component = value[k];
            double low       = component;
            double high      = component;
            for (GEO::index_t j = 0; j < corner_count; ++j) {
                const double of_corner = source.get(first_corner + j)[k];
                component += weights[i][j] * of_corner;
                low        = std::min(low, of_corner);
                high       = std::max(high, of_corner);
            }
            value[k] = static_cast<float>((range == Value_range::of_facet) ? std::clamp(component, low, high) : component);
        }
        destination.set(first_corner + i, value);
    }
}

// A facet of a region over a fold grows or shrinks in its plane. Its corners take the values their new places have: the
// value of the corner and the gradient of the facet (doc/erhe/geometry.md "Extruding facets").
class Facet_reshaper
{
public:
    void reshape(const Geometry& source, Geometry& destination, const GEO::index_t facet, const std::span<const glm::dvec3> directions, const double distance)
    {
        const GEO::Mesh&   source_mesh  = source.get_mesh();
        const GEO::Mesh&   mesh         = destination.get_mesh();
        const GEO::index_t first_corner = source_mesh.facets.corners_begin(facet);
        const GEO::index_t corner_count = source_mesh.facets.nb_vertices(facet);
        double             squared_edge_lengths = 0.0;
        glm::dvec3         centre{0.0};
        m_positions.clear();
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            m_positions.push_back(get_position(source_mesh, source_mesh.facet_corners.vertex(first_corner + i)));
            centre += m_positions.back() / static_cast<double>(corner_count);
        }
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const glm::dvec3 along = m_positions[(i + 1) % corner_count] - m_positions[i];
            squared_edge_lengths += glm::dot(along, along);
        }
        // A facet without area, by the rule of the selections, has no gradient.
        const glm::dvec3 normal = get_facet_normal_or_zero(surface::get_vector_area(source_mesh, facet), squared_edge_lengths);
        if (normal == glm::dvec3{0.0}) {
            return;
        }
        bool is_moved = false;
        m_moves.clear();
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const glm::dvec3 direction = directions[mesh.facet_corners.vertex(first_corner + i)];
            const glm::dvec3 in_plane  = direction - (glm::dot(direction, normal) * normal);
            m_moves.push_back((glm::length(in_plane) > c_in_plane_slack) ? (distance * in_plane) : glm::dvec3{0.0});
            is_moved = is_moved || (m_moves.back() != glm::dvec3{0.0});
        }
        if (!is_moved) {
            return;
        }
        const glm::dvec3 axis_u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
        const glm::dvec3 axis_v = glm::cross(normal, axis_u);
        m_places.clear();
        glm::dmat2 spread{0.0};
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const glm::dvec3 offset = m_positions[i] - centre;
            m_places.push_back(glm::dvec2{glm::dot(offset, axis_u), glm::dot(offset, axis_v)});
            spread += glm::outerProduct(m_places.back(), m_places.back());
        }
        if (!(glm::determinant(spread) > 0.0)) {
            return;
        }
        const glm::dmat2 inverse = glm::inverse(spread);
        if (m_weights.size() < corner_count) {
            m_weights.resize(corner_count);
        }
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            m_weights[i].clear();
            if (m_moves[i] == glm::dvec3{0.0}) {
                continue;
            }
            const glm::dvec2 slope = inverse * glm::dvec2{glm::dot(m_moves[i], axis_u), glm::dot(m_moves[i], axis_v)};
            for (GEO::index_t j = 0; j < corner_count; ++j) {
                m_weights[i].push_back(glm::dot(m_places[j], slope));
            }
        }
        const std::span<const std::vector<double>> weights{m_weights.data(), corner_count};
        const Mesh_attributes&                     from = source.get_attributes();
        Mesh_attributes&                           to   = destination.get_attributes();
        move_corner_values(from.corner_texcoord_0,    to.corner_texcoord_0,    first_corner, weights, Value_range::open);
        move_corner_values(from.corner_texcoord_1,    to.corner_texcoord_1,    first_corner, weights, Value_range::open);
        move_corner_values(from.corner_texcoord_2,    to.corner_texcoord_2,    first_corner, weights, Value_range::open);
        move_corner_values(from.corner_color_0,       to.corner_color_0,       first_corner, weights, Value_range::of_facet);
        move_corner_values(from.corner_color_1,       to.corner_color_1,       first_corner, weights, Value_range::of_facet);
        move_corner_values(from.corner_aniso_control, to.corner_aniso_control, first_corner, weights, Value_range::of_facet);
    }

private:
    std::vector<glm::dvec3>          m_positions; // by corner, of the source
    std::vector<glm::dvec3>          m_moves;     // by corner, in the plane of the facet; 0 for a corner that keeps its values
    std::vector<glm::dvec2>          m_places;    // by corner, from the centre
    std::vector<std::vector<double>> m_weights;   // by moved corner, of every corner
};

[[nodiscard]] auto detach(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    const Extrude_sharing         sharing,
    const Flat_faces* const       flat_faces // of facets, for Extrude_sharing::face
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
            const GEO::index_t edge     = source.get_edge(a, b);
            const bool         is_inside = (sharing == Extrude_sharing::face) ? flat_faces->is_inside_face(edge) : ((sharing != Extrude_sharing::none) && !is_region_boundary(source, edge, facets));
            if (!is_inside) {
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
        surface::group_facets_at_vertex(source, vertex, facets, sharing, groups, flat_faces);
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

} // anonymous namespace

auto detach_facets_with_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    const Extrude_sharing         sharing
) -> Detached_facets
{
    if (sharing == Extrude_sharing::face) {
        const Flat_faces flat_faces{source, facets};
        return detach(source, io_geometry, facets, sharing, &flat_faces);
    }
    return detach(source, io_geometry, facets, sharing, nullptr);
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
    const glm::dvec3   given_direction{options.direction.x, options.direction.y, options.direction.z};
    destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));

    // A facet along the direction would slide in its own plane: it stays.
    std::set<GEO::index_t> moved_facets;
    if (options.mode == Extrude_mode::vector) {
        for (const GEO::index_t facet : selected_facets) {
            const glm::dvec3 normal = get_unit_normal(source_mesh, facet);
            if ((normal == glm::dvec3{0.0}) || (std::abs(get_angle_degrees(normal, given_direction) - 90.0) > selection_angle_slack_degrees)) {
                moved_facets.insert(facet);
            }
        }
    }
    const std::set<GEO::index_t>&   facets = (options.mode == Extrude_mode::vector) ? moved_facets : selected_facets;
    const std::optional<Flat_faces> flat_faces = (options.mode == Extrude_mode::individual) ? std::optional<Flat_faces>{std::in_place, source, facets} : std::nullopt;
    const Detached_facets           detached   = detach(
        source, destination, facets, flat_faces.has_value() ? Extrude_sharing::face : Extrude_sharing::fan, flat_faces.has_value() ? &flat_faces.value() : nullptr
    );

    // By vertex of the destination; the facets have not moved yet.
    std::map<GEO::index_t, std::vector<Weighted_normal>> normals;
    if (options.mode != Extrude_mode::vector) {
        for (const GEO::index_t facet : facets) {
            const glm::dvec3 normal = flat_faces.has_value() ? flat_faces.value().get_normal(facet) : get_unit_normal(mesh, facet);
            if (normal == glm::dvec3{0.0}) {
                continue;
            }
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                std::vector<Weighted_normal>& at_vertex = normals[mesh.facet_corners.vertex(corner)];
                if (!flat_faces.has_value() || at_vertex.empty()) { // a face is one plane
                    at_vertex.push_back(Weighted_normal{.normal = normal, .weight = get_corner_angle(mesh, facet, corner)});
                }
            }
        }
    }
    std::size_t             unmoved_vertex_count = 0;
    std::size_t             limited_vertex_count = 0;
    std::vector<glm::dvec3> directions(mesh.vertices.nb(), glm::dvec3{0.0}); // by vertex of the destination
    for (std::size_t i = 0, end = detached.moved_vertices.size(); i < end; ++i) {
        const GEO::index_t              vertex   = detached.moved_vertices[i];
        const glm::dvec3                position = get_position(mesh, vertex);
        const surface::Offset_direction offset   = (options.mode == Extrude_mode::vector) ? surface::Offset_direction{.direction = given_direction} : surface::get_offset_direction(normals[vertex], c_max_miter);
        const glm::dvec3                direction = offset.direction;
        if (direction == glm::dvec3{0.0}) {
            ++unmoved_vertex_count;
        }
        if (offset.is_limited) {
            ++limited_vertex_count;
        }
        if (vertex != detached.origins[i]) {
            mesh.vertices.attributes().copy_item(vertex, detached.origins[i]);
        }
        directions[vertex] = direction;
        const glm::dvec3 moved = position + (static_cast<double>(options.distance) * direction);
        set_pointf(mesh.vertices, vertex, GEO::vec3f{static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)});
    }

    // Only a region has facets whose corners move apart; the walls then take the values of the moved corners.
    if (options.mode == Extrude_mode::region) {
        Facet_reshaper reshaper;
        for (const GEO::index_t facet : facets) {
            reshaper.reshape(source, destination, facet, directions, static_cast<double>(options.distance));
        }
    }
    for (const Extrude_wall& wall : detached.walls) {
        fill_wall_attributes(source, destination, wall);
    }
    if (tags_new_facets(source)) {
        std::ranges::fill(edit_facet_tags(mesh).subspan(source_facet_count), uint64_t{0});
        static_cast<void>(destination.add_facet_tag({.first = source_facet_count, .end = mesh.facets.nb()}, c_tag_side));
    }

    destination.process({.flags = Geometry_operation::structural_post_process_flags});

    // The edges that moved have new vertices; those that stay keep their sharpness.
    for (const GEO::index_t facet : facets) {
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
        result->limited_vertex_count = limited_vertex_count;
        result->along_facet_count    = selected_facets.size() - facets.size();
        result->wall_facets.resize(mesh.facets.nb() - source_facet_count);
        std::iota(result->wall_facets.begin(), result->wall_facets.end(), source_facet_count);
    }
}

} // namespace erhe::geometry::operation
