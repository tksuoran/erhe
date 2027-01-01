#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/operation/edit_mesh_operation.hpp"
#include "erhe_geometry/operation/extrude_reach.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>

namespace erhe::geometry::operation {

using surface::get_corner_angle;
using surface::get_next_corner;
using surface::get_position;
using surface::get_texture_outward;
using surface::get_unit_normal;
using surface::is_directed_in_facet;
using surface::Flat_faces;
using surface::Group_of_facet;
using surface::Weighted_normal;

namespace {

constexpr double c_max_miter          = 1000.0; // times the distance: an edge of 0.12 degrees still reaches its planes
constexpr double c_wall_area_rounding = 4.0;    // times epsilon, place and perimeter: above what the rounding of the places adds to a vector area

// The edge has no second facet of the set.
[[nodiscard]] auto is_region_boundary(const Geometry& source, const GEO::index_t edge, const std::set<GEO::index_t>& facets) -> bool
{
    if (edge == GEO::NO_EDGE) {
        return true;
    }
    const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
    return std::ranges::count_if(edge_facets, [&facets](const GEO::index_t facet) { return facets.contains(facet); }) < 2;
}

// The normal of a wall from its places; none where its area is what the rounding of float places can make.
[[nodiscard]] auto get_wall_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    const glm::dvec3 vector_area = surface::get_vector_area(mesh, facet);
    const double     length      = glm::length(vector_area);
    double           perimeter   = 0.0;
    double           place_size  = 0.0;
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const glm::dvec3 place = get_position(mesh, mesh.facet_corners.vertex(corner));
        perimeter += glm::length(get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - place);
        place_size = std::max(place_size, glm::length(place));
    }
    const double rounding = c_wall_area_rounding * static_cast<double>(std::numeric_limits<float>::epsilon()) * place_size * perimeter;
    return (length > rounding) ? (vector_area / length) : glm::dvec3{0.0};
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
    const glm::dvec3 normal     = get_wall_normal(mesh, wall.facet);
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

void fill_walls(const Geometry& source, Geometry& destination, const std::span<const Extrude_wall> walls)
{
    GEO::Mesh&         mesh               = destination.get_mesh();
    const GEO::index_t source_facet_count = source.get_mesh().facets.nb();
    for (const Extrude_wall& wall : walls) {
        fill_wall_attributes(source, destination, wall);
    }
    if (tags_new_facets(source)) {
        std::ranges::fill(edit_facet_tags(mesh).subspan(source_facet_count), uint64_t{0});
        static_cast<void>(destination.add_facet_tag({.first = source_facet_count, .end = mesh.facets.nb()}, c_tag_side));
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

// The least amount of distance at which a moved facet degenerates, and where (doc/erhe/geometry.md "Extrude limit").
class Extrude_room
{
public:
    Limit_event  event;
    GEO::index_t facet   {GEO::NO_INDEX}; // of the source
    GEO::index_t corner_a{GEO::NO_INDEX}; // of the source: the edge of Limit_event_kind::edge
    GEO::index_t corner_b{GEO::NO_INDEX};
};

// directions are by vertex of the destination, whose corners are those of the source; sign is that of the distance.
[[nodiscard]] auto get_room(
    const Geometry&                   source,
    const GEO::Mesh&                  mesh,
    const std::set<GEO::index_t>&     facets,
    const std::span<const glm::dvec3> directions,
    const double                      sign,
    const Flat_faces*                 flat_faces // of facets, or null: made here when a facet needs it
) -> Extrude_room
{
    const GEO::Mesh&          source_mesh = source.get_mesh();
    Extrude_room              room;
    std::optional<Flat_faces> own_flat_faces;
    std::vector<glm::dvec3>   positions;
    std::vector<Limit_point>  points;
    for (const GEO::index_t facet : facets) {
        const GEO::index_t first_corner = source_mesh.facets.corners_begin(facet);
        const GEO::index_t corner_count = source_mesh.facets.nb_vertices(facet);
        const glm::dvec3   first        = directions[mesh.facet_corners.vertex(first_corner)];
        bool               is_alike     = true;
        for (GEO::index_t i = 1; is_alike && (i < corner_count); ++i) {
            is_alike = (directions[mesh.facet_corners.vertex(first_corner + i)] == first);
        }
        if (is_alike) {
            continue; // one direction: the facet keeps its shape, as every facet of individual and vector
        }
        double             squared_edge_lengths = 0.0;
        double             place_size           = 0.0;
        double             least_edge           = std::numeric_limits<double>::max();
        positions.clear();
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            positions.push_back(get_position(source_mesh, source_mesh.facet_corners.vertex(first_corner + i)));
            place_size = std::max(place_size, glm::length(positions.back()));
        }
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const glm::dvec3 along = positions[(i + 1) % corner_count] - positions[i];
            squared_edge_lengths += glm::dot(along, along);
            least_edge            = std::min(least_edge, glm::length(along));
        }
        // Directions come from float places: off by the share of c_limit_rounding that the place is of the least edge.
        const double rounding = (least_edge > 0.0) ? ((c_limit_rounding * place_size) / least_edge) : 0.0;
        is_alike = true;
        for (GEO::index_t i = 1; is_alike && (i < corner_count); ++i) {
            is_alike = !(glm::length(directions[mesh.facet_corners.vertex(first_corner + i)] - first) > rounding);
        }
        if (is_alike) {
            continue;
        }
        // A facet without area, by the rule of the selections, has no plane to degenerate in.
        const glm::dvec3 normal = get_facet_normal_or_zero(surface::get_vector_area(source_mesh, facet), squared_edge_lengths);
        if ((corner_count < 3) || (normal == glm::dvec3{0.0})) {
            continue;
        }
        const glm::dvec3 axis_u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
        const glm::dvec3 axis_v = glm::cross(normal, axis_u);
        is_alike = true;
        points.clear();
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const glm::dvec3 direction = sign * directions[mesh.facet_corners.vertex(first_corner + i)];
            points.push_back(Limit_point{
                .origin    = glm::dvec2{glm::dot(positions[i], axis_u), glm::dot(positions[i], axis_v)},
                .direction = glm::dvec2{glm::dot(direction,    axis_u), glm::dot(direction,    axis_v)}
            });
            // A corner within the rounding of an earlier one moves as that one does.
            for (GEO::index_t j = 0; j < i; ++j) {
                if (!(glm::length(points[i].direction - points[j].direction) > rounding)) {
                    points[i].direction = points[j].direction;
                    break;
                }
            }
            is_alike = is_alike && (points[i].direction == points[0].direction);
        }
        if (is_alike) {
            continue;
        }
        if ((flat_faces == nullptr) && !own_flat_faces.has_value()) {
            own_flat_faces.emplace(source, facets);
        }
        const Flat_faces& faces = (flat_faces != nullptr) ? *flat_faces : own_flat_faces.value();
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t next = first_corner + ((i + 1) % corner_count);
            points[i].is_edge = !faces.is_inside_face(source.get_edge(source_mesh.facet_corners.vertex(first_corner + i), source_mesh.facet_corners.vertex(next)));
        }
        Limit_event event{.amount = room.event.amount, .kind = room.event.kind};
        get_polygon_limit(points, event);
        // Not where the rounding of the directions has moved a corner by a tenth of the least edge: that tells nothing.
        if (event.is_new && !((event.amount * rounding) > (0.1 * least_edge))) {
            room.event    = event;
            room.facet    = facet;
            room.corner_a = first_corner + static_cast<GEO::index_t>(event.edge);
            room.corner_b = first_corner + static_cast<GEO::index_t>((event.edge + 1) % corner_count);
        }
    }
    return room;
}

// Whether the wall from `vertex` between its edge and its upright goes through a facet at the vertex that stays, other
// than the one beside it: the two are flat corners with one tip (doc/erhe/geometry.md "Extrude limit", turned walls).
[[nodiscard]] auto is_wall_through_facet_at_end(
    const Geometry&               source,
    const std::set<GEO::index_t>& facets,
    const GEO::index_t            vertex,
    const GEO::index_t            beside,
    const glm::dvec3&             edge,     // from the vertex along the edge of the wall, of length 1
    const glm::dvec3&             direction // of the vertex
) -> bool
{
    const GEO::Mesh& mesh  = source.get_mesh();
    const glm::dvec3 at    = get_position(mesh, vertex);
    const glm::dvec3 to    = glm::normalize(direction);
    const glm::dvec3 cross = glm::cross(edge, to);
    const double     slack = glm::radians(selection_angle_slack_degrees);
    const double     sweep = std::atan2(glm::length(cross), glm::dot(edge, to));
    if (!(sweep > (2.0 * slack))) {
        return false;
    }
    const glm::dvec3 axis = glm::normalize(cross);
    for (const GEO::index_t corner : source.get_vertex_corners(vertex)) {
        const GEO::index_t other = source.get_corner_facet(corner);
        if ((other == beside) || facets.contains(other)) {
            continue;
        }
        const glm::dvec3 normal = get_unit_normal(mesh, other);
        const glm::dvec3 line   = glm::cross(axis, normal);
        if ((normal == glm::dvec3{0.0}) || !(glm::length(line) > c_in_plane_slack)) {
            continue; // no plane, or that of the wall
        }
        const glm::dvec3    next   = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, other, corner)));
        const Corner_inside inside = get_corner_inside(get_position(mesh, mesh.facet_corners.vertex(surface::get_previous_corner(mesh, other, corner))), at, next, normal);
        if (inside.direction == glm::dvec3{0.0}) {
            continue;
        }
        const glm::dvec3 first = glm::normalize(next - at);
        for (const glm::dvec3& along : {glm::normalize(line), -glm::normalize(line)}) {
            // Inside the wall by more than the slack of a flat edge, and in the corner of the facet or on its edges.
            const double swept = std::atan2(glm::dot(glm::cross(edge, along), axis), glm::dot(edge, along));
            const double raw   = std::atan2(glm::dot(glm::cross(first, along), normal), glm::dot(first, along));
            const double turn  = (raw < 0.0) ? (raw + (2.0 * std::numbers::pi)) : raw;
            if ((swept > slack) && (swept < (sweep - slack)) && ((turn < (inside.angle + slack)) || (turn > ((2.0 * std::numbers::pi) - slack)))) {
                return true;
            }
        }
    }
    return false;
}

// The walls that no distance of the sign makes right: they lie on the face beside them or go through it, and where that
// face moves too, on its wall or through it; or they go through another face that stays, at one of their ends
// (doc/erhe/geometry.md "Extrude limit").
[[nodiscard]] auto count_turned_walls(
    const Geometry&                     source,
    const GEO::Mesh&                    mesh,
    const std::set<GEO::index_t>&       facets,
    const std::span<const Extrude_wall> walls,
    const std::span<const glm::dvec3>   directions,
    const double                        sign
) -> std::size_t
{
    const GEO::Mesh& source_mesh = source.get_mesh();
    std::size_t      count       = 0;
    for (const Extrude_wall& wall : walls) {
        const GEO::index_t a    = source_mesh.facet_corners.vertex(wall.corner_a);
        const GEO::index_t b    = source_mesh.facet_corners.vertex(wall.corner_b);
        const GEO::index_t edge = source.get_edge(a, b);
        if (edge == GEO::NO_EDGE) {
            continue;
        }
        const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
        if (edge_facets.size() != 2) {
            continue; // a boundary has no face beside it
        }
        const GEO::index_t beside = (edge_facets[0] == wall.detached_facet) ? edge_facets[1] : edge_facets[0];
        // The corners of the face beside at b and a, which it has in this order.
        GEO::index_t beside_b = GEO::NO_INDEX;
        GEO::index_t beside_a = GEO::NO_INDEX;
        for (const GEO::index_t corner : source_mesh.facets.corners(beside)) {
            const GEO::index_t next = get_next_corner(source_mesh, beside, corner);
            if ((source_mesh.facet_corners.vertex(corner) == b) && (source_mesh.facet_corners.vertex(next) == a)) {
                beside_b = corner;
                beside_a = next;
            }
        }
        const glm::dvec3 normal        = get_unit_normal(source_mesh, wall.detached_facet);
        const glm::dvec3 beside_normal = get_unit_normal(source_mesh, beside);
        const glm::dvec3 along         = get_position(source_mesh, b) - get_position(source_mesh, a);
        if ((beside == wall.detached_facet) || (beside_b == GEO::NO_INDEX) || (normal == glm::dvec3{0.0}) || (beside_normal == glm::dvec3{0.0}) || !(glm::length(along) > 0.0)) {
            continue;
        }
        // Around the edge, from the face beside (0) through the solid to the moved face (its inner angle).
        const glm::dvec3 tangent   = glm::normalize(along);
        const glm::dvec3 into_side = glm::cross(tangent, beside_normal);
        const auto get_angle = [&into_side, &beside_normal](const glm::dvec3& v) -> double {
            const double angle = glm::degrees(std::atan2(-glm::dot(v, beside_normal), glm::dot(v, into_side)));
            return (angle < 0.0) ? (angle + 360.0) : angle;
        };
        const double inner_angle = get_angle(glm::cross(normal, tangent));
        bool         is_turned   = false;
        const bool   has_wall_beside = facets.contains(beside);
        const std::array<std::array<GEO::index_t, 2>, 2> ends{{{wall.corner_a, beside_a}, {wall.corner_b, beside_b}}};
        for (const std::array<GEO::index_t, 2>& end : ends) {
            const glm::dvec3 direction = sign * directions[mesh.facet_corners.vertex(end[0])];
            const glm::dvec3 across    = direction - (glm::dot(direction, tangent) * tangent);
            const bool       is_out    = (glm::dot(direction, normal) > 0.0);
            if (!(glm::length(across) > c_in_plane_slack)) {
                continue; // no direction, or along the edge
            }
            is_turned = is_turned || is_wall_through_facet_at_end(
                source, facets, source_mesh.facet_corners.vertex(end[0]), beside, (end[0] == wall.corner_a) ? tangent : -tangent, direction
            );
            // Out, the wall lies beyond the moved face and short of the face beside; in, between the two. A face
            // beside that moves too is there no more: its own wall stands for it.
            double       bound  = is_out ? 360.0 : 0.0;
            if (has_wall_beside) {
                const glm::dvec3 beside_direction = sign * directions[mesh.facet_corners.vertex(end[1])];
                const glm::dvec3 beside_across    = beside_direction - (glm::dot(beside_direction, tangent) * tangent);
                if (glm::length(beside_across) > c_in_plane_slack) {
                    bound = get_angle(beside_across);
                }
            }
            const double angle = get_angle(across);
            is_turned = is_turned || (is_out
                ? !((angle > inner_angle) && (angle < (bound - selection_angle_slack_degrees)))
                : !((angle > (bound + selection_angle_slack_degrees)) && (angle < inner_angle)));
        }
        if (is_turned) {
            ++count;
        }
    }
    return count;
}

// Every attribute of `to` that `from` has and the operations do not know: element i takes that of origins[i] of `from`.
void carry_other_attributes(const GEO::AttributesManager& from, GEO::AttributesManager& to, const std::span<const GEO::index_t> origins)
{
    GEO::vector<std::string> names;
    from.list_attribute_names(names);
    for (const std::string& name : names) {
        if (to.is_defined(name)) {
            continue;
        }
        const GEO::AttributeStore* const source_store = from.find_attribute_store(name);
        GEO::AttributeStore* const       store        = source_store->clone();
        store->clear();
        to.bind_attribute_store(name, store);
        const std::size_t      item_size   = source_store->element_size() * source_store->dimension();
        const std::byte* const source_data = static_cast<const std::byte*>(source_store->data());
        std::byte* const       data        = static_cast<std::byte*>(store->data());
        for (std::size_t i = 0; i < origins.size(); ++i) {
            if (origins[i] != GEO::NO_INDEX) {
                std::memcpy(data + (i * item_size), source_data + (origins[i] * item_size), item_size);
            }
        }
    }
}

[[nodiscard]] auto get_heaviest(const std::span<const Edit_source> sources) -> GEO::index_t
{
    const auto i = std::ranges::max_element(sources, {}, &Edit_source::first);
    return (i != sources.end()) ? i->second : GEO::NO_INDEX;
}

// The extrusion of the limit with what met there welded, as bevel and inset weld (doc/erhe/geometry.md "Extrude limit").
class Extrude_weld : public Edit_mesh_operation
{
public:
    Extrude_weld(const Geometry& unwelded, Geometry& destination)
        : Edit_mesh_operation{unwelded, destination}
    {
    }

    // moved names vertices of unwelded; io_walls facets of it, and then of the destination. The origins name the facet
    // and the corner of unwelded that each of the destination comes from. False: the weld did not end.
    [[nodiscard]] auto build(
        const std::span<const Limit_vertex> moved,
        const double                        amount,
        std::vector<GEO::index_t>&          io_walls,
        std::vector<GEO::index_t>&          facet_origins,
        std::vector<GEO::index_t>&          corner_origins
    ) -> bool
    {
        std::vector<bool> had_facets(m_edit_mesh.get_vertex_slot_count(), false);
        for (GEO::index_t vertex = 0; vertex < m_edit_mesh.get_vertex_slot_count(); ++vertex) {
            had_facets[vertex] = !m_edit_mesh.get_vertex_facets(vertex).empty();
        }
        std::vector<Limit_piece> pieces;
        const bool is_done = weld_at_limit(m_edit_mesh, moved, amount, pieces);
        follow_weld(m_edit_mesh, pieces, io_walls);

        // A vertex whose facets are all used up goes with them.
        std::vector<GEO::index_t> used_up;
        for (GEO::index_t vertex = 0; vertex < had_facets.size(); ++vertex) {
            if (had_facets[vertex] && m_edit_mesh.is_vertex_alive(vertex) && m_edit_mesh.get_vertex_facets(vertex).empty()) {
                used_up.push_back(vertex);
            }
        }
        m_edit_mesh.delete_elements(used_up, Delete_context::vertices);

        // emit() writes the live vertices, facets and corners in slot order.
        std::vector<GEO::index_t> vertex_origins;
        std::vector<GEO::index_t> emitted_facet(m_edit_mesh.get_facet_slot_count(), GEO::NO_INDEX);
        for (GEO::index_t vertex = 0; vertex < m_edit_mesh.get_vertex_slot_count(); ++vertex) {
            if (m_edit_mesh.is_vertex_alive(vertex)) {
                vertex_origins.push_back(get_heaviest(m_edit_mesh.get_vertex(vertex).sources));
            }
        }
        for (GEO::index_t facet = 0; facet < m_edit_mesh.get_facet_slot_count(); ++facet) {
            if (!m_edit_mesh.is_facet_alive(facet)) {
                continue;
            }
            emitted_facet[facet] = static_cast<GEO::index_t>(facet_origins.size());
            facet_origins.push_back(m_edit_mesh.get_facet(facet).source_facet);
            for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
                corner_origins.push_back(get_heaviest(corner.sources));
            }
        }
        emit();
        carry_other_attributes(source_mesh.vertices     .attributes(), destination_mesh.vertices     .attributes(), vertex_origins);
        carry_other_attributes(source_mesh.facets       .attributes(), destination_mesh.facets       .attributes(), facet_origins);
        carry_other_attributes(source_mesh.facet_corners.attributes(), destination_mesh.facet_corners.attributes(), corner_origins);
        for (GEO::index_t& wall : io_walls) {
            wall = emitted_facet[wall];
        }
        return is_done;
    }
};

[[nodiscard]] auto get_normal_or_zero(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    double squared_edge_lengths = 0.0;
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const glm::dvec3 along = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - get_position(mesh, mesh.facet_corners.vertex(corner));
        squared_edge_lengths += glm::dot(along, along);
    }
    return get_facet_normal_or_zero(surface::get_vector_area(mesh, facet), squared_edge_lengths);
}

// Whether the weld left a mesh to go on with: what moved has area, is closed where the source is, has no edge of more
// than two facets that the source has none of, no two facets that lie on each other at an edge, and no two vertices at
// one place, which are surfaces that met and were not joined. origins name, by facet of welded, a facet of the source
// or, from its facet count on, a wall.
[[nodiscard]] auto is_sound_weld(const Geometry& source, const Geometry& welded, const std::span<const GEO::index_t> origins, const std::set<GEO::index_t>& facets) -> bool
{
    const GEO::Mesh& source_mesh = source.get_mesh();
    const GEO::Mesh& mesh        = welded.get_mesh();
    if (mesh.facets.nb() == 0) {
        return false;
    }
    bool is_open  = false;
    bool has_fins = false;
    for (GEO::index_t edge = 0, end = source_mesh.edges.nb(); edge < end; ++edge) {
        const std::size_t count = source.get_edge_facets(edge).size();
        is_open  = is_open  || (count < 2);
        has_fins = has_fins || (count > 2);
    }
    std::vector<bool>                            is_listed(mesh.vertices.nb(), false);
    std::vector<std::pair<double, GEO::index_t>> places; // along a line that no edge of a regular solid is square to
    double                                       place_size = 0.0;
    const glm::dvec3                             line{0.3717, 0.6015, 0.7074};
    for (const GEO::index_t facet : mesh.facets) {
        if ((origins[facet] < source_mesh.facets.nb()) && !facets.contains(origins[facet])) {
            continue; // it stays
        }
        const glm::dvec3 normal = get_normal_or_zero(mesh, facet);
        if (normal == glm::dvec3{0.0}) {
            return false;
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t a    = mesh.facet_corners.vertex(corner);
            if (!is_listed[a]) {
                const glm::dvec3 place = get_position(mesh, a);
                is_listed[a] = true;
                place_size   = std::max(place_size, glm::length(place));
                places.emplace_back(glm::dot(place, line), a);
            }
            const GEO::index_t b    = mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner));
            const GEO::index_t edge = welded.get_edge(a, b);
            if (edge == GEO::NO_EDGE) {
                return false;
            }
            const std::span<const GEO::index_t> edge_facets = welded.get_edge_facets(edge);
            if (((edge_facets.size() < 2) && !is_open) || ((edge_facets.size() > 2) && !has_fins)) {
                return false;
            }
            if ((edge_facets.size() != 2) || (edge_facets[0] == edge_facets[1])) {
                continue;
            }
            const GEO::index_t other        = (edge_facets[0] == facet) ? edge_facets[1] : edge_facets[0];
            const glm::dvec3   other_normal = get_normal_or_zero(mesh, other);
            if (is_directed_in_facet(mesh, other, b, a) && (other_normal != glm::dvec3{0.0}) && (get_angle_degrees(normal, other_normal) > (180.0 - selection_angle_slack_degrees))) {
                return false; // back to back
            }
        }
    }
    std::ranges::sort(places);
    const double met = c_weld_distance * place_size;
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = i + 1; (j < places.size()) && !((places[j].first - places[i].first) > met); ++j) {
            if (!(glm::length(get_position(mesh, places[j].second) - get_position(mesh, places[i].second)) > met)) {
                return false;
            }
        }
    }
    return true;
}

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

    // A vertex that facets not taken use too stays with them, also where no wall stands at it (two parts that touch there).
    std::vector<bool> is_looked_at(source_mesh.vertices.nb(), false);
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const GEO::index_t vertex = source_mesh.facet_corners.vertex(corner);
            if (is_looked_at[vertex]) {
                continue;
            }
            is_looked_at[vertex] = true;
            const std::span<const GEO::index_t> corners = source.get_vertex_corners(vertex);
            if (std::ranges::any_of(corners, [&source, &facets](const GEO::index_t other) { return !facets.contains(source.get_corner_facet(other)); })) {
                boundary_vertices.insert(vertex);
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
        mesh.vertices.attributes().copy_item(copy, result.origins[i]); // the place too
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

void finish_detached_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    const Detached_facets&        detached
)
{
    const GEO::Mesh& source_mesh = source.get_mesh();
    const GEO::Mesh& mesh        = io_geometry.get_mesh();
    fill_walls(source, io_geometry, detached.walls);
    io_geometry.process({.flags = Geometry_operation::structural_post_process_flags});

    // The edges that moved have new vertices; those that stay keep their sharpness.
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const GEO::index_t next = get_next_corner(source_mesh, facet, corner);
            const GEO::index_t edge = source.get_edge(source_mesh.facet_corners.vertex(corner), source_mesh.facet_corners.vertex(next));
            if (edge == GEO::NO_EDGE) {
                continue;
            }
            if (const std::optional<float> sharpness = source.get_attributes().edge_sharpness.try_get(edge); sharpness.has_value()) {
                io_geometry.set_edge_sharpness(mesh.facet_corners.vertex(corner), mesh.facet_corners.vertex(next), sharpness.value());
            }
        }
    }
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
        const surface::Offset_direction offset   = (options.mode == Extrude_mode::vector) ? surface::Offset_direction{.direction = given_direction} : surface::get_offset_direction(normals[vertex], c_max_miter);
        const glm::dvec3                direction = offset.direction;
        if (direction == glm::dvec3{0.0}) {
            ++unmoved_vertex_count;
        }
        if (offset.is_limited) {
            ++limited_vertex_count;
        }
        directions[vertex] = direction;
    }

    // The room, the reach and the turned walls follow from the directions and the sign of the distance alone.
    const double        sign       = (options.distance < 0.0f) ? -1.0 : 1.0;
    const bool          is_clamp   = (options.overlap == Extrude_overlap::clamp);
    const bool          is_asked   = (result != nullptr) || is_clamp;
    const Extrude_room  room       = is_asked ? get_room(source, mesh, facets, directions, sign, flat_faces.has_value() ? &flat_faces.value() : nullptr) : Extrude_room{};
    // Along its normals a face moves in below 0 alone; along one direction each face has its own side. No reach is
    // looked for beyond the room.
    const bool          is_inward  = (options.mode == Extrude_mode::vector) || (sign < 0.0);
    const Extrude_reach reach      = (is_asked && is_inward) ? get_extrude_reach(source, mesh, facets, detached, directions, sign, room.event.amount) : Extrude_reach{};
    // A reach within the snap of the room is the room: where moved facets are used up they also meet.
    const bool          is_reach   = (reach.facet != GEO::NO_INDEX) && (reach.amount < (room.event.amount * (1.0 - static_cast<double>(c_limit_snap))));
    const bool          has_limit  = is_reach || (room.event.kind != Limit_event_kind::none);
    const float         limit      = static_cast<float>(is_reach ? reach.amount : room.event.amount);
    const float         at_limit   = std::copysign(limit, options.distance);
    const float         at_stop    = std::copysign(limit * c_reach_stop, options.distance);
    const bool          is_over    = is_clamp && has_limit && (options.distance != 0.0f) && (std::abs(options.distance) > (limit * c_reach_stop));
    const bool          is_at_room = is_over && !is_reach && !(std::abs(options.distance) < (limit * (1.0f - c_limit_snap)));

    // The places of the moved vertices and what the facets hold there; the topology is that of every distance.
    Facet_reshaper reshaper;
    const auto place = [&](const float distance) {
        for (std::size_t i = 0, end = detached.moved_vertices.size(); i < end; ++i) {
            const GEO::index_t vertex = detached.moved_vertices[i];
            const glm::dvec3   moved  = get_position(source_mesh, detached.origins[i]) + (static_cast<double>(distance) * directions[vertex]);
            set_pointf(mesh.vertices, vertex, GEO::vec3f{static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)});
        }
        // Only a region has facets whose corners move apart; the walls then take the values of the moved corners.
        if (options.mode == Extrude_mode::region) {
            for (const GEO::index_t facet : facets) {
                reshaper.reshape(source, destination, facet, directions, static_cast<double>(distance));
            }
        }
    };
    float distance_used = is_over ? (is_reach ? at_stop : at_limit) : options.distance;
    place(distance_used);
    finish_detached_walls(source, destination, facets, detached);

    std::vector<GEO::index_t> wall_facets(mesh.facets.nb() - source_facet_count);
    std::iota(wall_facets.begin(), wall_facets.end(), source_facet_count);
    if (result != nullptr) {
        result->unmoved_vertex_count = unmoved_vertex_count;
        result->limited_vertex_count = limited_vertex_count;
        result->along_facet_count    = selected_facets.size() - facets.size();
        result->turned_wall_count    = count_turned_walls(source, mesh, facets, detached.walls, directions, sign);
        result->distance_limit       = has_limit ? limit : std::numeric_limits<float>::infinity();
        result->limit_cause          = !has_limit ? Limit_cause::none : (is_reach ? Limit_cause::reach : ((room.event.kind == Limit_event_kind::edge) ? Limit_cause::edge : Limit_cause::facet));
        result->limit_facet          = is_reach ? reach.facet : room.facet;
        result->limit_edge           = std::pair<GEO::index_t, GEO::index_t>{GEO::NO_INDEX, GEO::NO_INDEX};
        result->limit_edge_length    = 0.0f;
        if (result->limit_cause == Limit_cause::edge) {
            const GEO::index_t a = source_mesh.facet_corners.vertex(room.corner_a);
            const GEO::index_t b = source_mesh.facet_corners.vertex(room.corner_b);
            result->limit_edge        = std::pair<GEO::index_t, GEO::index_t>{std::min(a, b), std::max(a, b)};
            result->limit_edge_length = static_cast<float>(glm::length(get_position(source_mesh, b) - get_position(source_mesh, a)));
        }
    }

    // Beyond the room: the result of the room, welded, where that is a mesh to go on with; else just short of it.
    std::vector<GEO::index_t> facet_origins;  // of the welded result, in the destination before the weld
    std::vector<GEO::index_t> corner_origins;
    const GEO::index_t        source_corner_count = source_mesh.facet_corners.nb();
    if (is_over && !is_reach) {
        std::vector<Limit_vertex> moved;
        for (const GEO::index_t vertex : detached.moved_vertices) {
            moved.push_back(Limit_vertex{.vertex = vertex, .direction = sign * directions[vertex]});
        }
        Geometry                  welded{destination.get_name()};
        Extrude_weld              weld{destination, welded};
        std::vector<GEO::index_t> welded_walls = wall_facets;
        const bool                is_sound     = weld.build(moved, static_cast<double>(limit), welded_walls, facet_origins, corner_origins) && is_sound_weld(source, welded, facet_origins, facets);
        if (is_sound && is_at_room) {
            destination.copy_with_transform(welded, GEO::create_scaling_matrix(1.0f));
            wall_facets = std::move(welded_walls);
        } else {
            facet_origins .clear();
            corner_origins.clear();
            distance_used = is_sound ? options.distance : at_stop;
            place(distance_used);
            fill_walls(source, destination, detached.walls);
            destination.process({.flags = Geometry::process_flag_compute_facet_centroids}); // of the new places
        }
    }
    if (result != nullptr) {
        const bool is_welded = !facet_origins.empty();
        result->distance_used = distance_used;
        result->moved_vertices .clear();
        result->move_directions.clear();
        if (!is_welded) {
            result->moved_vertices = detached.moved_vertices;
            for (const GEO::index_t vertex : detached.moved_vertices) {
                result->move_directions.push_back(GEO::vec3{directions[vertex].x, directions[vertex].y, directions[vertex].z});
            }
        }
        result->wall_facets   = std::move(wall_facets);
        result->facet_sources .resize(mesh.facets.nb());
        result->corner_sources.resize(mesh.facet_corners.nb());
        for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
            const GEO::index_t origin = is_welded ? facet_origins[facet] : facet;
            result->facet_sources[facet] = (origin < source_facet_count) ? origin : ((origin != GEO::NO_INDEX) ? detached.walls[origin - source_facet_count].detached_facet : GEO::NO_INDEX);
        }
        for (GEO::index_t corner = 0, end = mesh.facet_corners.nb(); corner < end; ++corner) {
            const GEO::index_t origin = is_welded ? corner_origins[corner] : corner;
            result->corner_sources[corner] = (origin < source_corner_count) ? origin : GEO::NO_INDEX;
        }
    }
}

} // namespace erhe::geometry::operation
