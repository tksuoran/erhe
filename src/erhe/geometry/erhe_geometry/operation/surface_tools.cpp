#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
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

auto is_directed_in_facet(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t a, const GEO::index_t b) -> bool
{
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        if ((mesh.facet_corners.vertex(corner) == a) && (mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner)) == b)) {
            return true;
        }
    }
    return false;
}

Flat_faces::Flat_faces(const Geometry& source, const std::set<GEO::index_t>& facets)
    : m_is_inside_face(source.get_mesh().edges.nb(), 0)
    , m_face          (source.get_mesh().facets.nb(), GEO::NO_INDEX)
    , m_normal        (source.get_mesh().facets.nb(), glm::dvec3{0.0})
{
    const GEO::Mesh&        mesh = source.get_mesh();
    std::vector<glm::dvec3> flat_normals(mesh.facets.nb(), glm::dvec3{0.0}); // as the selection rules see them
    for (const GEO::index_t facet : facets) {
        double squared_edge_lengths = 0.0;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const glm::dvec3 along = get_position(mesh, mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner))) - get_position(mesh, mesh.facet_corners.vertex(corner));
            squared_edge_lengths += glm::dot(along, along);
        }
        m_face[facet]       = facet;
        m_normal[facet]     = get_vector_area(mesh, facet);
        flat_normals[facet] = get_facet_normal_or_zero(m_normal[facet], squared_edge_lengths);
    }
    const auto find = [this](GEO::index_t facet) -> GEO::index_t {
        while (m_face[facet] != facet) {
            m_face[facet] = m_face[m_face[facet]];
            facet         = m_face[facet];
        }
        return facet;
    };
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t a    = mesh.facet_corners.vertex(corner);
            const GEO::index_t b    = mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner));
            const GEO::index_t edge = source.get_edge(a, b);
            if ((edge == GEO::NO_EDGE) || (m_is_inside_face[edge] != 0)) {
                continue;
            }
            const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
            if ((edge_facets.size() != 2) || (edge_facets[0] == edge_facets[1])) {
                continue;
            }
            const GEO::index_t other = (edge_facets[0] == facet) ? edge_facets[1] : edge_facets[0];
            if (
                (m_face[other] == GEO::NO_INDEX) || // not of the set
                !is_directed_in_facet(mesh, other, b, a) ||
                (flat_normals[facet] == glm::dvec3{0.0}) ||
                (flat_normals[other] == glm::dvec3{0.0}) ||
                !is_flat_edge_angle(get_angle_degrees(flat_normals[facet], flat_normals[other])) ||
                source.get_attributes().edge_sharpness.has(edge)
            ) {
                continue;
            }
            m_is_inside_face[edge] = 1;
            const GEO::index_t lower  = std::min(find(facet), find(other));
            const GEO::index_t higher = std::max(find(facet), find(other));
            m_face[higher] = lower;
        }
    }
    // The normal of a face is that of its summed vector areas; a face of one facet has get_unit_normal() of it.
    for (const GEO::index_t facet : facets) {
        const GEO::index_t face = find(facet);
        m_face[facet] = face;
        if (face != facet) {
            m_normal[face] += m_normal[facet];
        }
    }
    // A sharpness with one face on both its sides divides none: the edge is inside that face.
    for (const GEO::index_t facet : facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t a    = mesh.facet_corners.vertex(corner);
            const GEO::index_t b    = mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner));
            const GEO::index_t edge = source.get_edge(a, b);
            if ((edge == GEO::NO_EDGE) || (m_is_inside_face[edge] != 0)) {
                continue;
            }
            const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
            if ((edge_facets.size() != 2) || (edge_facets[0] == edge_facets[1])) {
                continue;
            }
            const GEO::index_t other = (edge_facets[0] == facet) ? edge_facets[1] : edge_facets[0];
            if (
                (m_face[other] == m_face[facet]) &&
                is_directed_in_facet(mesh, other, b, a) &&
                (flat_normals[facet] != glm::dvec3{0.0}) &&
                (flat_normals[other] != glm::dvec3{0.0}) &&
                is_flat_edge_angle(get_angle_degrees(flat_normals[facet], flat_normals[other]))
            ) {
                m_is_inside_face[edge] = 1;
            }
        }
    }
    for (const GEO::index_t facet : facets) {
        if (m_face[facet] == facet) {
            const double length = glm::length(m_normal[facet]);
            m_normal[facet] = (length > 0.0) ? (m_normal[facet] / length) : glm::dvec3{0.0};
        }
    }
}

auto Flat_faces::is_inside_face(const GEO::index_t edge) const -> bool
{
    return (edge != GEO::NO_EDGE) && (m_is_inside_face[edge] != 0);
}

auto Flat_faces::get_normal(const GEO::index_t facet) const -> glm::dvec3
{
    return m_normal[m_face[facet]];
}

void group_facets_at_vertex(
    const Geometry&               source,
    const GEO::index_t            vertex,
    const std::set<GEO::index_t>& facets,
    const Extrude_sharing         sharing,
    Group_of_facet&               out_groups,
    const Flat_faces* const       flat_faces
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
        if ((sharing == Extrude_sharing::face) && !flat_faces->is_inside_face(edge)) {
            continue;
        }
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

auto get_vector_area(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    const GEO::index_t first  = mesh.facets.corners_begin(facet);
    const glm::dvec3   origin = get_position(mesh, mesh.facet_corners.vertex(first));
    glm::dvec3         sum{0.0};
    for (GEO::index_t corner = first + 1, end = mesh.facets.corners_end(facet); (corner + 1) < end; ++corner) {
        sum += glm::cross(get_position(mesh, mesh.facet_corners.vertex(corner)) - origin, get_position(mesh, mesh.facet_corners.vertex(corner + 1)) - origin);
    }
    return sum;
}

auto get_unit_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::dvec3
{
    const glm::dvec3 sum    = get_vector_area(mesh, facet);
    const double     length = glm::length(sum);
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

void triangulate_facet(const GEO::Mesh& mesh, const GEO::index_t facet, std::vector<glm::dvec2>& points, std::vector<GEO::index_t>& ring, std::vector<GEO::index_t>& out_corners, const double least_turn_sine)
{
    const GEO::index_t count = mesh.facets.nb_corners(facet);
    const GEO::index_t first = mesh.facets.corners_begin(facet);
    if (count == 3) {
        for (GEO::index_t i = 0; i < 3; ++i) {
            out_corners.push_back(first + i);
        }
        return;
    }
    glm::dvec3 normal{0.0};
    for (GEO::index_t i = 0; i < count; ++i) {
        normal += glm::cross(get_position(mesh, mesh.facet_corners.vertex(first + i)), get_position(mesh, mesh.facet_corners.vertex(first + ((i + 1) % count))));
    }
    const glm::dvec3 size = glm::abs(normal);
    const int        drop = (size.x > size.y) ? ((size.x > size.z) ? 0 : 2) : ((size.y > size.z) ? 1 : 2);
    const double     flip = (normal[drop] < 0.0) ? -1.0 : 1.0;
    points.clear();
    ring  .clear();
    for (GEO::index_t i = 0; i < count; ++i) {
        const glm::dvec3 p = get_position(mesh, mesh.facet_corners.vertex(first + i));
        points.emplace_back(p[(drop + 1) % 3], flip * p[(drop + 2) % 3]);
        ring.push_back(i);
    }
    const auto cross = [](const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) { return ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x)); };
    while (ring.size() > 3) {
        std::size_t ear      = 0; // a facet without an ear is not simple; any corner then
        bool        is_found = false;
        for (const double least_sine : {least_turn_sine, 0.0}) {
            for (std::size_t i = 0, n = ring.size(); !is_found && (i < n); ++i) {
                const glm::dvec2& a = points[ring[(i + n - 1) % n]];
                const glm::dvec2& b = points[ring[i]];
                const glm::dvec2& c = points[ring[(i + 1) % n]];
                if (!(cross(a, b, c) > (least_sine * glm::length(b - a) * glm::length(c - b)))) {
                    continue;
                }
                // A point on an edge of the ear, within the turn that counts as none, is in it.
                const auto is_left = [&cross, least_sine](const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& p) {
                    return cross(from, to, p) >= -(least_sine * glm::length(to - from) * glm::length(p - from));
                };
                const bool is_free = std::ranges::none_of(ring, [&](const GEO::index_t k) {
                    const glm::dvec2& p = points[k];
                    return (p != a) && (p != b) && (p != c) && is_left(a, b, p) && is_left(b, c, p) && is_left(c, a, p);
                });
                if (is_free) {
                    ear      = i;
                    is_found = true;
                }
            }
        }
        const std::size_t n = ring.size();
        out_corners.push_back(first + ring[(ear + n - 1) % n]);
        out_corners.push_back(first + ring[ear]);
        out_corners.push_back(first + ring[(ear + 1) % n]);
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    for (const GEO::index_t i : ring) {
        out_corners.push_back(first + i);
    }
}

void carry_attributes(const GEO::AttributesManager& from, GEO::AttributesManager& to, const std::span<const GEO::index_t> origins, const Carried_attributes which)
{
    GEO::vector<std::string> names;
    from.list_attribute_names(names);
    for (const std::string& name : names) {
        const GEO::AttributeStore* const source_store = from.find_attribute_store(name);
        GEO::AttributeStore*             store        = to.find_attribute_store(name);
        if (store != nullptr) {
            const bool is_alike = (store->element_size() == source_store->element_size()) && (store->dimension() == source_store->dimension());
            if ((which == Carried_attributes::unknown) || !is_alike) {
                continue;
            }
        } else {
            store = source_store->clone();
            store->clear();
            to.bind_attribute_store(name, store);
        }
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

} // namespace erhe::geometry::operation::surface
