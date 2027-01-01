#include "erhe_geometry/operation/flat_edges.hpp"
#include "erhe_geometry/edit_mesh.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/basic/geometry.h>

#include <cstddef>
#include <span>

namespace erhe::geometry::operation {

namespace {

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

} // anonymous namespace

Flat_edges::Flat_edges(const Edit_mesh& edit_mesh)
    : m_edit_mesh{edit_mesh}
{
}

auto Flat_edges::is_directed_in_facet(const GEO::index_t facet, const GEO::index_t a, const GEO::index_t b) const -> bool
{
    const std::span<const Edit_corner> corners = m_edit_mesh.get_facet_corners(facet);
    const std::size_t                  n       = corners.size();
    for (std::size_t i = 0; i < n; ++i) {
        if ((corners[i].vertex == a) && (corners[(i + 1) % n].vertex == b)) {
            return true;
        }
    }
    return false;
}

auto Flat_edges::is_between_two_facets(const GEO::index_t edge) const -> bool
{
    const Edit_edge& edit_edge = m_edit_mesh.get_edge(edge);
    if ((edit_edge.facets.size() != 2) || (edit_edge.facets[0] == edit_edge.facets[1])) {
        return false;
    }
    const GEO::index_t a = edit_edge.vertices[0];
    const GEO::index_t b = edit_edge.vertices[1];
    return (is_directed_in_facet(edit_edge.facets[0], a, b) != is_directed_in_facet(edit_edge.facets[1], a, b));
}

auto Flat_edges::get_facet_area(const GEO::index_t facet) -> const Facet_area&
{
    const std::map<GEO::index_t, Facet_area>::const_iterator found = m_facet_areas.find(facet);
    if (found != m_facet_areas.end()) {
        return found->second;
    }
    const std::span<const Edit_corner> corners = m_edit_mesh.get_facet_corners(facet);
    const std::size_t                  n       = corners.size();
    const glm::dvec3                   origin  = to_dvec3(m_edit_mesh.get_position(corners.front().vertex));
    Facet_area                         area{};
    double                             squared_edge_lengths = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec3 along = to_dvec3(m_edit_mesh.get_position(corners[(i + 1) % n].vertex)) - to_dvec3(m_edit_mesh.get_position(corners[i].vertex));
        squared_edge_lengths += glm::dot(along, along);
    }
    for (std::size_t i = 1; (i + 1) < n; ++i) {
        area.vector_area += glm::cross(
            to_dvec3(m_edit_mesh.get_position(corners[i].vertex)) - origin,
            to_dvec3(m_edit_mesh.get_position(corners[i + 1].vertex)) - origin
        );
    }
    area.normal = get_facet_normal_or_zero(area.vector_area, squared_edge_lengths);
    return m_facet_areas.emplace(facet, area).first->second;
}

auto Flat_edges::is_flat(const GEO::index_t edge) -> bool
{
    if ((edge == GEO::NO_INDEX) || !is_between_two_facets(edge)) {
        return false;
    }
    const Edit_edge& edit_edge = m_edit_mesh.get_edge(edge);
    const glm::dvec3 normal_a  = get_facet_area(edit_edge.facets[0]).normal;
    const glm::dvec3 normal_b  = get_facet_area(edit_edge.facets[1]).normal;
    if ((normal_a == glm::dvec3{0.0}) || (normal_b == glm::dvec3{0.0})) {
        return false;
    }
    return is_flat_edge_angle(get_angle_degrees(normal_a, normal_b));
}

auto Flat_edges::is_inside_face(const GEO::index_t edge) -> bool
{
    return is_flat(edge) && !m_edit_mesh.get_edge_sharpness(edge).has_value();
}

} // namespace erhe::geometry::operation
