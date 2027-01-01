#include "erhe_geometry/operation/slice.hpp"
#include "erhe_geometry/operation/edit_mesh_operation.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace erhe::geometry::operation {

namespace {

// A vertex this near a plane, in extents of the mesh along the axis, is on it: no edge of no length is made.
constexpr double c_on_plane = 1.0e-5;

constexpr const char* c_source_facet_attribute = "slice_source_facet"; // until the operation ends

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3 { return glm::dvec3{v.x, v.y, v.z}; }

class Slice : public Edit_mesh_operation
{
public:
    Slice(const Geometry& source, Geometry& destination, const Mesh_axis axis)
        : Edit_mesh_operation{source, destination}
        , m_axis             {static_cast<int>(axis)}
    {
    }

    void build(std::span<const double> positions, Slice_result* result);

private:
    void write_emitted_facets() override;
    void cut(double position);
    void cut_facet(GEO::index_t facet, double position);
    [[nodiscard]] auto get_side(const GEO::index_t vertex, const double position) const -> int
    {
        const double height = static_cast<double>(m_edit_mesh.get_position(vertex)[m_axis]) - position;
        return (std::abs(height) <= m_tolerance) ? 0 : ((height > 0.0) ? 1 : -1);
    }

    int                                                m_axis     {0};
    double                                             m_tolerance{0.0};
    std::vector<std::pair<double, GEO::index_t>>       m_on_plane; // place along the cut, vertex
    std::vector<glm::dvec2>                            m_outline;
    std::vector<std::pair<GEO::index_t, GEO::index_t>> m_cuts;
    std::vector<GEO::index_t>                          m_pieces;
};

void Slice::write_emitted_facets()
{
    GEO::Attribute<GEO::index_t> source_facets{destination_mesh.facets.attributes(), c_source_facet_attribute};
    GEO::index_t                 next = 0;
    for (GEO::index_t facet = 0, end = m_edit_mesh.get_facet_slot_count(); facet < end; ++facet) {
        if (m_edit_mesh.is_facet_alive(facet)) {
            source_facets[next++] = m_edit_mesh.get_facet(facet).source_facet;
        }
    }
}

// The facet is split where the plane runs inside of it.
void Slice::cut_facet(const GEO::index_t facet, const double position)
{
    const std::span<const Edit_corner> corners = m_edit_mesh.get_facet_corners(facet);
    bool has_below = false;
    bool has_above = false;
    for (const Edit_corner& corner : corners) {
        const int side = get_side(corner.vertex, position);
        has_below = has_below || (side < 0);
        has_above = has_above || (side > 0);
    }
    if (!has_below || !has_above) {
        return;
    }

    glm::dvec3 normal{0.0};
    for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
        const glm::dvec3 a = to_dvec3(m_edit_mesh.get_position(corners[i].vertex));
        const glm::dvec3 b = to_dvec3(m_edit_mesh.get_position(corners[(i + 1) % end].vertex));
        normal += glm::cross(a, b);
    }
    glm::dvec3 axis{0.0};
    axis[m_axis] = 1.0;
    const glm::dvec3 along = glm::cross(normal, axis);
    const glm::dvec3 size  = glm::abs(normal);
    const int        drop  = (size.x > size.y) ? ((size.x > size.z) ? 0 : 2) : ((size.y > size.z) ? 1 : 2);
    const auto flat = [drop](const glm::dvec3& p) { return glm::dvec2{p[(drop + 1) % 3], p[(drop + 2) % 3]}; };

    m_on_plane.clear();
    m_outline .clear();
    for (const Edit_corner& corner : corners) {
        const glm::dvec3 p = to_dvec3(m_edit_mesh.get_position(corner.vertex));
        m_outline.push_back(flat(p));
        if (get_side(corner.vertex, position) == 0) {
            m_on_plane.emplace_back(glm::dot(p, along), corner.vertex);
        }
    }
    std::sort(m_on_plane.begin(), m_on_plane.end());

    m_cuts.clear();
    for (std::size_t i = 0; (i + 1) < m_on_plane.size(); ++i) {
        const GEO::index_t a = m_on_plane[i    ].second;
        const GEO::index_t b = m_on_plane[i + 1].second;
        if ((a == b) || m_edit_mesh.are_adjacent_in_facet(facet, a, b)) {
            continue;
        }
        // Even-odd: a facet that is not convex has gaps between its parts on the line.
        const glm::dvec2 middle = 0.5 * (flat(to_dvec3(m_edit_mesh.get_position(a))) + flat(to_dvec3(m_edit_mesh.get_position(b))));
        bool is_inside = false;
        for (std::size_t k = 0, end = m_outline.size(), previous = end - 1; k < end; previous = k++) {
            const glm::dvec2& p = m_outline[previous];
            const glm::dvec2& q = m_outline[k];
            if (((p.y > middle.y) != (q.y > middle.y)) && (middle.x < (p.x + ((q.x - p.x) * ((middle.y - p.y) / (q.y - p.y)))))) {
                is_inside = !is_inside;
            }
        }
        if (is_inside) {
            m_cuts.emplace_back(a, b);
        }
    }
    if (!m_cuts.empty()) {
        static_cast<void>(m_edit_mesh.split_facet_edgenet(facet, m_cuts, m_pieces));
    }
}

void Slice::cut(const double position)
{
    for (GEO::index_t edge = 0, end = m_edit_mesh.get_edge_slot_count(); edge < end; ++edge) {
        if (!m_edit_mesh.is_edge_alive(edge)) {
            continue;
        }
        const GEO::index_t a = m_edit_mesh.get_edge(edge).vertices[0];
        const GEO::index_t b = m_edit_mesh.get_edge(edge).vertices[1];
        if ((get_side(a, position) * get_side(b, position)) >= 0) {
            continue;
        }
        const double from = m_edit_mesh.get_position(a)[m_axis];
        const double to   = m_edit_mesh.get_position(b)[m_axis];
        const GEO::index_t vertex = m_edit_mesh.split_edge(edge, static_cast<float>((position - from) / (to - from)));
        GEO::vec3f p = m_edit_mesh.get_position(vertex);
        p[m_axis] = static_cast<float>(position);
        m_edit_mesh.set_position(vertex, p);
    }
    for (GEO::index_t facet = 0, end = m_edit_mesh.get_facet_slot_count(); facet < end; ++facet) {
        if (m_edit_mesh.is_facet_alive(facet)) {
            cut_facet(facet, position);
        }
    }
}

void Slice::build(const std::span<const double> positions, Slice_result* const result)
{
    double low  = 0.0;
    double high = 0.0;
    for (const GEO::index_t vertex : source_mesh.vertices) {
        const double height = get_pointf(source_mesh.vertices, vertex)[m_axis];
        low  = (vertex == 0) ? height : std::min(low,  height);
        high = (vertex == 0) ? height : std::max(high, height);
    }
    m_tolerance = c_on_plane * (high - low);
    for (const double position : positions) {
        if ((position > (low + m_tolerance)) && (position < (high - m_tolerance))) {
            cut(position);
        }
    }
    emit();

    if (destination_mesh.facets.attributes().is_defined(c_source_facet_attribute)) {
        if (result != nullptr) {
            GEO::Attribute<GEO::index_t> source_facets{destination_mesh.facets.attributes(), c_source_facet_attribute};
            result->source_facets.assign(destination_mesh.facets.nb(), GEO::NO_INDEX);
            for (const GEO::index_t facet : destination_mesh.facets) {
                result->source_facets[facet] = source_facets[facet];
            }
        }
        destination_mesh.facets.attributes().delete_attribute_store(c_source_facet_attribute);
    }
}

} // anonymous namespace

void slice(
    const Geometry&               source,
    Geometry&                     destination,
    const Mesh_axis               axis,
    const std::span<const double> positions,
    Slice_result* const           result
)
{
    Slice operation{source, destination, axis};
    operation.build(positions, result);
}

} // namespace erhe::geometry::operation
