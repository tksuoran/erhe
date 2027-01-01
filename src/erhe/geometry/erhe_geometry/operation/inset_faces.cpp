#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/operation/edit_mesh_operation.hpp"
#include "erhe_geometry/operation/flat_edges.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

namespace {

// Even offset, edge rail and shell factors are reciprocals of cosines; a
// cosine below this (a degenerate corner) is clamped to it.
constexpr float c_min_cosine = 0.001f;

// A rail is taken where its dot product with the tangent of every outline edge of its fan is at least this, the sine of
// their angle: the rim of each edge keeps a tenth of the thickness at the vertex.
constexpr float c_rail_least_sine = 0.1f;

// Flush with a mesh boundary edge is exact where the dot product of that edge with the tangent is at least this.
constexpr float c_flush_least_cosine = 0.1f;

// A rim whose normal has a cosine below minus this with the normal of its face is turned over: a wall is not.
constexpr double c_rim_turned = 1.0e-4;

// A depth moves the two ends of a rim apart along its tangent where the difference is over this share of the depth.
constexpr float c_rim_depth_slack = 1.0e-5f;

// An inset vertex whose direction has a larger sine than this with the plane of a facet of its fan bends that facet.
constexpr float c_bend_sine = 1.0e-3f;

// A depth direction is at distance 1 from the planes at its vertex within this.
constexpr double c_depth_distance_tolerance = 1.0e-6;

[[nodiscard]] auto safe_normalize(const GEO::vec3f& v, const GEO::vec3f& fallback) -> GEO::vec3f
{
    const float length = GEO::length(v);
    return (length > 1e-12f) ? (v / length) : fallback;
}

[[nodiscard]] auto same_position(const GEO::vec3f& a, const GEO::vec3f& b) -> bool
{
    return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

[[nodiscard]] auto reciprocal_cosine(const float cosine) -> float
{
    return 1.0f / std::max(cosine, c_min_cosine);
}

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

[[nodiscard]] auto to_vec3f(const glm::dvec3& v) -> GEO::vec3f
{
    return GEO::vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] auto is_one_plane(const glm::dvec3& normal_a, const glm::dvec3& normal_b) -> bool
{
    return is_flat_edge_angle(get_angle_degrees(normal_a, normal_b));
}

// Adds scale * src into dst, merging entries with the same source index.
void accumulate_sources(std::vector<Edit_source>& dst, const std::vector<Edit_source>& src, const float scale)
{
    if (scale == 0.0f) {
        return;
    }
    for (const Edit_source& entry : src) {
        const float weight = scale * entry.first;
        bool found = false;
        for (Edit_source& existing : dst) {
            if (existing.second == entry.second) {
                existing.first += weight;
                found = true;
                break;
            }
        }
        if (!found) {
            dst.emplace_back(weight, entry.second);
        }
    }
}

// A region (or individual) facet as it was before the inset.
class Facet_record
{
public:
    GEO::index_t                          facet{GEO::NO_INDEX};
    std::vector<GEO::index_t>             vertices;       // original corner vertices
    std::vector<GEO::index_t>             moved_vertices; // corner vertices after the inset
    std::vector<GEO::vec3f>               positions;      // original corner positions
    std::vector<std::vector<Edit_source>> corner_sources; // original corner provenance
    std::vector<std::optional<float>>     sharpness;      // of edge (vertices[i], vertices[i + 1])
    std::vector<std::uint8_t>             is_edge;        // that edge is of the outline or not flat; empty where no corner moves
    GEO::vec3f                            normal{0.0f, 0.0f, 1.0f};
};

// An edge of a region facet on the region boundary: (vertices[corner],
// vertices[corner + 1]) of the record.
class Boundary_edge
{
public:
    std::size_t  record{0};
    std::size_t  corner{0};
    GEO::index_t a{GEO::NO_INDEX};
    GEO::index_t b{GEO::NO_INDEX};
    GEO::vec3f   tangent{0.0f, 0.0f, 0.0f};
    float        length{0.0f};
};

// The facets of faces and the normals of the faces, made when asked for.
class Face_normals
{
public:
    std::vector<GEO::index_t>                          face;    // per scratch facet, where it is not the face vector of the operation
    std::vector<std::pair<GEO::index_t, GEO::index_t>> members; // (face, facet), sorted
    std::map<GEO::index_t, glm::dvec3>                 normals;
    bool                                               is_sorted{false};
};

// A facet that depth moves, at one of its vertices.
class Depth_use
{
public:
    GEO::index_t vertex{GEO::NO_INDEX};
    GEO::index_t face  {GEO::NO_INDEX}; // a facet of its face
    GEO::vec3f   normal{0.0f, 0.0f, 0.0f};
};

// A vertex of the inset facets: its position with thickness and depth 0, and
// its two directions.
class Inset_vertex
{
public:
    GEO::vec3f origin         {0.0f, 0.0f, 0.0f};
    GEO::vec3f direction      {0.0f, 0.0f, 0.0f};
    GEO::vec3f depth_direction{0.0f, 0.0f, 0.0f};
};

class Inset_faces : public Edit_mesh_operation
{
public:
    Inset_faces(
        const Geometry&               source,
        Geometry&                     destination,
        const std::set<GEO::index_t>& selected_facets,
        const Inset_faces_options&    options
    )
        : Edit_mesh_operation{source, destination}
        , m_options            {options}
        , m_thickness_used     {options.thickness}
        , m_flat_edges         {m_edit_mesh}
        , m_source_vertex_count{m_edit_mesh.get_vertex_slot_count()}
    {
        const GEO::index_t facet_count = m_edit_mesh.get_facet_slot_count();
        m_selected.assign(facet_count, 0);
        for (const GEO::index_t facet : selected_facets) {
            if ((facet < facet_count) && m_edit_mesh.is_facet_alive(facet)) {
                m_selected[facet] = 1;
            }
        }
    }

    void build(Inset_faces_result* result)
    {
        m_wants_limit = (result != nullptr) || (m_options.overlap == Inset_overlap::clamp);
        if (m_options.individual) {
            build_individual();
        } else {
            build_region();
        }

        // Scratch facet -> destination facet: emit() writes the live facets in
        // handle order.
        std::vector<GEO::index_t> facet_to_dst(m_edit_mesh.get_facet_slot_count(), GEO::NO_INDEX);
        {
            GEO::index_t next = 0;
            for (GEO::index_t facet = 0; facet < m_edit_mesh.get_facet_slot_count(); ++facet) {
                if (m_edit_mesh.is_facet_alive(facet)) {
                    facet_to_dst[facet] = next++;
                }
            }
        }

        emit();

        m_dst_rim_facets.clear();
        for (const GEO::index_t facet : m_rim_facets) {
            if (facet_to_dst[facet] != GEO::NO_INDEX) {
                m_dst_rim_facets.insert(facet_to_dst[facet]);
            }
        }
        if (result == nullptr) {
            return;
        }
        result->inset_vertices.clear();
        result->inset_directions.clear();
        result->depth_directions.clear();
        result->inset_facets.clear();
        result->rim_facets.clear();
        result->bent_vertices      = 0;
        result->bent_rail_vertices = 0;
        result->thickness_limit   = static_cast<float>(m_limit.amount);
        result->thickness_used    = m_thickness_used;
        result->limit_cause       = m_limit_cause;
        result->limit_edge        = m_limit_edge;
        result->limit_edge_length = m_limit_edge_length;
        result->limit_facet       = m_limit_facet;
        // m_inset_vertices is keyed by scratch vertex; emit() keeps the order.
        for (const std::pair<const GEO::index_t, Inset_vertex>& entry : m_inset_vertices) {
            const GEO::index_t dst_vertex = get_emitted_vertex(entry.first);
            if (dst_vertex == GEO::NO_INDEX) {
                continue;
            }
            result->inset_vertices  .push_back(dst_vertex);
            result->inset_directions.push_back(entry.second.direction);
            result->depth_directions.push_back(entry.second.depth_direction);
        }
        for (const GEO::index_t facet : m_moved_facets) {
            if (facet_to_dst[facet] != GEO::NO_INDEX) {
                result->inset_facets.push_back(facet_to_dst[facet]);
            }
        }
        result->turned_rims     = m_turned_rims;
        result->thickness_least = m_thickness_least;
        result->rim_facets.assign(m_dst_rim_facets.begin(), m_dst_rim_facets.end());
        result->bent_vertices      = m_bent_vertices;
        result->bent_rail_vertices = m_bent_rail_vertices;
        std::sort(result->inset_facets.begin(), result->inset_facets.end());
    }

    [[nodiscard]] auto is_at_limit() const -> bool
    {
        return m_is_at_limit;
    }

    // The general remap, without the rim facets (they carry their region
    // facet as source facet).
    void remap(const Geometry_component_selection& src, Geometry_component_selection& dst) const
    {
        remap_component_selection(src, dst);
        for (const GEO::index_t facet : m_dst_rim_facets) {
            dst.facets.erase(facet);
        }
    }

private:
    [[nodiscard]] auto make_record(const GEO::index_t facet) const -> Facet_record
    {
        Facet_record record{};
        record.facet = facet;
        for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
            record.vertices.push_back(corner.vertex);
            record.positions.push_back(m_edit_mesh.get_position(corner.vertex));
            record.corner_sources.push_back(corner.sources);
        }
        const std::size_t n = record.vertices.size();
        for (std::size_t i = 0; i < n; ++i) {
            const GEO::index_t edge = m_edit_mesh.find_edge(record.vertices[i], record.vertices[(i + 1) % n]);
            record.sharpness.push_back((edge != GEO::NO_INDEX) ? m_edit_mesh.get_edge_sharpness(edge) : std::optional<float>{});
        }
        record.moved_vertices = record.vertices;
        record.normal         = compute_newell_normal(record.positions);
        return record;
    }

    // Tangent of the record's edge (corner, corner + 1): in the facet plane,
    // perpendicular to the edge, pointing into the facet.
    [[nodiscard]] static auto edge_tangent(const Facet_record& record, const std::size_t corner) -> GEO::vec3f
    {
        const std::size_t n = record.positions.size();
        const GEO::vec3f  d = record.positions[(corner + 1) % n] - record.positions[corner];
        return safe_normalize(GEO::cross(record.normal, d), GEO::vec3f{0.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] static auto edge_length(const Facet_record& record, const std::size_t corner) -> float
    {
        const std::size_t n = record.positions.size();
        return GEO::length(record.positions[(corner + 1) % n] - record.positions[corner]);
    }

    void build_region()
    {
        const GEO::index_t facet_count = m_edit_mesh.get_facet_slot_count();
        m_region.assign(facet_count, 0);
        m_record_of_facet.assign(facet_count, s_no_record);
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (!m_edit_mesh.is_facet_alive(facet)) {
                continue;
            }
            const bool selected = (m_selected[facet] != 0);
            if (selected != m_options.outset) {
                m_region[facet] = 1;
            }
        }
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (m_region[facet] != 0) {
                m_record_of_facet[facet] = m_records.size();
                m_records.push_back(make_record(facet));
            }
        }

        // Depth moves the region; with outset the facets taken.
        if (m_options.outset) {
            join_faces(std::vector<GEO::index_t>(m_selected.begin(), m_selected.end()), m_face);
            join_faces(m_region, m_outline_faces.face);
        } else {
            join_faces(m_region, m_face);
        }
        find_boundary_edges(0);
        if (m_boundary.empty()) {
            m_records.clear(); // nothing moves
            return;
        }
        split_boundary_vertices(0);
        move_facets();
        add_region_vertices(0);
        if (m_options.outset) {
            add_taken_depth_uses();
        } else {
            add_record_depth_uses(0);
        }
        compute_depth_directions();
        place_and_finish();
    }

    // The boundary edges of the records from first_record on, which are those of the regions.
    void find_boundary_edges(const std::size_t first_record)
    {
        const bool with_mesh_boundary = m_options.individual || m_options.boundary;
        m_is_boundary_edge.assign(m_edit_mesh.get_edge_slot_count(), 0);
        for (std::size_t record_index = first_record; record_index < m_records.size(); ++record_index) {
            const Facet_record& record = m_records[record_index];
            const GEO::index_t  region = m_region[record.facet];
            const std::size_t   n      = record.vertices.size();
            for (std::size_t i = 0; i < n; ++i) {
                const GEO::index_t a    = record.vertices[i];
                const GEO::index_t b    = record.vertices[(i + 1) % n];
                const GEO::index_t edge = m_edit_mesh.find_edge(a, b);
                if (edge == GEO::NO_INDEX) {
                    continue;
                }
                const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
                bool outside = false;
                for (const GEO::index_t facet : edge_facets) {
                    if (m_region[facet] != region) {
                        outside = true;
                        break;
                    }
                }
                const bool mesh_boundary = (edge_facets.size() == 1);
                if (!outside && !(mesh_boundary && with_mesh_boundary)) {
                    continue;
                }
                m_is_boundary_edge[edge] = 1;
                m_boundary.push_back(Boundary_edge{
                    .record  = record_index,
                    .corner  = i,
                    .a       = a,
                    .b       = b,
                    .tangent = get_outline_tangent(record, i),
                    .length  = edge_length(record, i)
                });
            }
        }
    }

    // Splits the vertices of the boundary edges from first_boundary on into their fans.
    void split_boundary_vertices(const std::size_t first_boundary)
    {
        // The boundary edges at each vertex, in their order.
        const std::size_t vertex_count = m_edit_mesh.get_vertex_slot_count();
        m_vertex_boundary_begin.assign(vertex_count + 1, 0);
        for (std::size_t i = first_boundary; i < m_boundary.size(); ++i) {
            ++m_vertex_boundary_begin[m_boundary[i].a + 1];
            ++m_vertex_boundary_begin[m_boundary[i].b + 1];
        }
        for (std::size_t vertex = 0; vertex < vertex_count; ++vertex) {
            m_vertex_boundary_begin[vertex + 1] += m_vertex_boundary_begin[vertex];
        }
        m_vertex_boundary.assign(m_vertex_boundary_begin.back(), 0);
        std::vector<std::size_t> next{m_vertex_boundary_begin.begin(), m_vertex_boundary_begin.end() - 1};
        for (std::size_t i = first_boundary; i < m_boundary.size(); ++i) {
            m_vertex_boundary[next[m_boundary[i].a]++] = i;
            m_vertex_boundary[next[m_boundary[i].b]++] = i;
        }
        for (std::size_t vertex = 0; vertex < vertex_count; ++vertex) {
            if (m_vertex_boundary_begin[vertex] != m_vertex_boundary_begin[vertex + 1]) {
                split_vertex(static_cast<GEO::index_t>(vertex));
            }
        }
    }

    // Moves the facets onto their inset vertices.
    void move_facets()
    {
        for (Facet_record& record : m_records) {
            if (m_wants_limit && (record.moved_vertices != record.vertices)) {
                mark_limit_edges(record);
            }
        }
        for (Facet_record& record : m_records) {
            if (record.moved_vertices != record.vertices) {
                m_edit_mesh.set_facet_vertices(record.facet, record.moved_vertices);
            }
        }
    }

    // Which edges of a record that moves are edges for the limit; read before the facet leaves its edges.
    void mark_limit_edges(Facet_record& record)
    {
        const std::size_t n         = record.vertices.size();
        const bool        is_region = (m_region[record.facet] != 0);
        record.is_edge.assign(n, 1);
        for (std::size_t i = 0; is_region && (i < n); ++i) {
            const GEO::index_t edge = m_edit_mesh.find_edge(record.vertices[i], record.vertices[(i + 1) % n]);
            if ((edge != GEO::NO_INDEX) && (m_is_boundary_edge[edge] == 0) && m_flat_edges.is_flat(edge)) {
                record.is_edge[i] = 0;
            }
        }
    }

    // The least thickness at which a moved facet or a rim facet degenerates, and what sets it (doc/erhe/geometry.md "Inset limit").
    void compute_limit()
    {
        std::vector<Limit_point> points;
        glm::dvec3               axis_u{0.0};
        glm::dvec3               axis_v{0.0};
        const double             depth = static_cast<double>(m_options.depth);
        const auto set_plane = [&axis_u, &axis_v](const Facet_record& record) -> bool {
            const glm::dvec3 normal = to_dvec3(record.normal);
            if (!(glm::dot(normal, normal) > 0.0)) {
                return false;
            }
            axis_u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
            axis_v = glm::cross(normal, axis_u);
            return true;
        };
        const auto add_point = [&points, &axis_u, &axis_v](const glm::dvec3& origin, const glm::dvec3& direction, const bool is_edge) {
            points.push_back(Limit_point{
                .origin    = glm::dvec2{glm::dot(origin,    axis_u), glm::dot(origin,    axis_v)},
                .direction = glm::dvec2{glm::dot(direction, axis_u), glm::dot(direction, axis_v)},
                .is_edge   = is_edge
            });
        };
        // Lowers the limit to that of the points. The edge of an event is the outline edge of a rim, from rim_corner.
        const auto take = [this, &points](const Facet_record& record, const std::optional<std::size_t> rim_corner) {
            Limit_event event{.amount = m_limit.amount, .kind = m_limit.kind};
            get_polygon_limit(points, event);
            if (!event.is_new) {
                return;
            }
            const std::size_t corner_a = rim_corner.value_or(event.edge);
            const std::size_t corner_b = (corner_a + 1) % record.vertices.size();
            m_limit       = event;
            m_limit_facet = m_edit_mesh.get_facet(record.facet).source_facet;
            if (event.kind == Limit_event_kind::edge) {
                m_limit_cause       = Limit_cause::edge;
                m_limit_edge        = std::pair<GEO::index_t, GEO::index_t>{std::min(record.vertices[corner_a], record.vertices[corner_b]), std::max(record.vertices[corner_a], record.vertices[corner_b])};
                m_limit_edge_length = GEO::length(record.positions[corner_b] - record.positions[corner_a]);
            } else {
                m_limit_cause       = Limit_cause::facet;
                m_limit_edge        = std::pair<GEO::index_t, GEO::index_t>{GEO::NO_INDEX, GEO::NO_INDEX};
                m_limit_edge_length = 0.0f;
            }
        };
        // The moved facets, at the depth.
        for (const Facet_record& record : m_records) {
            const std::size_t n = record.is_edge.size();
            if ((n < 3) || !set_plane(record)) {
                continue;
            }
            points.clear();
            for (std::size_t i = 0; i < n; ++i) {
                const Inset_vertex& inset = m_inset_vertices.at(record.moved_vertices[i]);
                add_point(to_dvec3(inset.origin) + (depth * to_dvec3(inset.depth_direction)), to_dvec3(inset.direction), record.is_edge[i] != 0);
            }
            take(record, std::nullopt);
        }
        // The rim facets, in the plane of their face and without the depth.
        for (const Boundary_edge& edge : m_boundary) {
            const Facet_record& record = m_records[edge.record];
            const std::size_t   n      = record.vertices.size();
            const std::size_t   next   = (edge.corner + 1) % n;
            const bool          moved_a = (record.moved_vertices[edge.corner] != record.vertices[edge.corner]);
            const bool          moved_b = (record.moved_vertices[next]        != record.vertices[next]);
            if ((!moved_a && !moved_b) || !set_plane(record)) {
                continue;
            }
            points.clear();
            add_point(to_dvec3(record.positions[edge.corner]), glm::dvec3{0.0}, false);
            add_point(to_dvec3(record.positions[next]),        glm::dvec3{0.0}, false);
            if (moved_b) {
                const Inset_vertex& inset = m_inset_vertices.at(record.moved_vertices[next]);
                add_point(to_dvec3(inset.origin), to_dvec3(inset.direction), moved_a);
            }
            if (moved_a) {
                const Inset_vertex& inset = m_inset_vertices.at(record.moved_vertices[edge.corner]);
                add_point(to_dvec3(inset.origin), to_dvec3(inset.direction), false);
            }
            take(record, edge.corner);
        }
    }

    // With Inset_overlap::clamp a thickness at or above the limit becomes the limit.
    void clamp_thickness()
    {
        const bool  has_limit = (m_limit.kind != Limit_event_kind::none);
        const float limit     = static_cast<float>(m_limit.amount);
        if ((m_options.overlap != Inset_overlap::clamp) || !has_limit || !(m_options.thickness > 0.0f) || (m_options.thickness < (limit * (1.0f - c_limit_snap)))) {
            return;
        }
        m_thickness_used = limit;
        m_is_at_limit    = true;
    }

    // Welds the inset vertices that lie on another vertex or an edge of their facet, which drops the facets without area.
    void weld_met_vertices()
    {
        std::vector<Limit_vertex> new_vertices;
        for (const std::pair<const GEO::index_t, Inset_vertex>& entry : m_inset_vertices) {
            if (entry.first >= m_source_vertex_count) {
                new_vertices.push_back(Limit_vertex{.vertex = entry.first, .direction = to_dvec3(entry.second.direction)});
            }
        }
        std::vector<Limit_piece> pieces;
        if (!weld_at_limit(m_edit_mesh, new_vertices, static_cast<double>(m_thickness_used), pieces)) {
            log_operation->warn("inset_faces: the weld at the thickness {} did not end in {} passes", m_thickness_used, c_max_weld_passes);
        }
        // A piece of a rim is a rim of the same face; a piece of a moved facet is a moved facet.
        std::vector<std::size_t> record_of_rim(m_edit_mesh.get_facet_slot_count(), s_no_record);
        for (std::size_t i = 0; i < m_rim_facets.size(); ++i) {
            record_of_rim[m_rim_facets[i]] = m_rim_records[i];
        }
        for (const Limit_piece& piece : pieces) {
            const std::size_t record = record_of_rim[piece.cut_from];
            if (record != s_no_record) {
                record_of_rim[piece.facet] = record;
                m_rim_records.push_back(record);
                m_rim_facets.push_back(piece.facet);
            }
        }
        follow_weld(m_edit_mesh, pieces, m_moved_facets);
    }

    // Every vertex of the region facets (records from first_record on); the unsplit ones have no thickness direction.
    void add_region_vertices(const std::size_t first_record)
    {
        for (std::size_t record_index = first_record; record_index < m_records.size(); ++record_index) {
            for (const GEO::index_t vertex : m_records[record_index].moved_vertices) {
                if (!m_inset_vertices.contains(vertex)) {
                    m_inset_vertices.emplace(vertex, Inset_vertex{.origin = m_edit_mesh.get_position(vertex)});
                }
            }
        }
        for (const std::pair<const GEO::index_t, GEO::vec3f>& entry : m_split_directions) {
            m_inset_vertices[entry.first].direction = entry.second;
        }
    }

    // The fans of the region facets around vertex (see the header); every fan
    // with a boundary edge at the vertex gets an inset vertex and its
    // direction. A fan lies in one region.
    void split_vertex(const GEO::index_t vertex)
    {
        std::vector<GEO::index_t> facets;
        for (const GEO::index_t facet : m_edit_mesh.get_vertex_facets(vertex)) {
            if (m_region[facet] != 0) {
                facets.push_back(facet);
            }
        }
        if (facets.empty()) {
            return;
        }
        const auto local_index = [&facets](const GEO::index_t facet) -> std::size_t {
            return static_cast<std::size_t>(std::find(facets.begin(), facets.end(), facet) - facets.begin());
        };
        std::vector<std::size_t> parent(facets.size());
        std::iota(parent.begin(), parent.end(), std::size_t{0});
        const auto find_root = [&parent](std::size_t x) -> std::size_t {
            while (parent[x] != x) {
                parent[x] = parent[parent[x]];
                x = parent[x];
            }
            return x;
        };
        // Interior edges at the vertex: every facet in one region.
        const bool use_rails = m_options.edge_rail && !m_options.individual;
        const auto is_interior = [this](const GEO::index_t edge) -> bool {
            const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
            if (edge_facets.size() < 2) {
                return false;
            }
            const GEO::index_t region = m_region[edge_facets.front()];
            for (const GEO::index_t facet : edge_facets) {
                if (m_region[facet] != region) {
                    return false;
                }
            }
            return region != 0;
        };
        for (const GEO::index_t edge : m_edit_mesh.get_vertex_edges(vertex)) {
            if (!is_interior(edge)) {
                continue;
            }
            const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
            for (std::size_t i = 1; i < edge_facets.size(); ++i) {
                const std::size_t root_a = find_root(local_index(edge_facets[0]));
                const std::size_t root_b = find_root(local_index(edge_facets[i]));
                if (root_a != root_b) {
                    parent[root_a] = root_b;
                }
            }
        }

        std::vector<std::size_t> roots;
        for (std::size_t i = 0; i < facets.size(); ++i) {
            const std::size_t root = find_root(i);
            if (std::find(roots.begin(), roots.end(), root) == roots.end()) {
                roots.push_back(root);
            }
        }

        const GEO::vec3f vertex_position = m_edit_mesh.get_position(vertex);
        for (const std::size_t root : roots) {
            const auto in_fan = [&](const GEO::index_t facet) -> bool {
                const std::size_t i = local_index(facet);
                return (i < facets.size()) && (find_root(i) == root);
            };
            // The fan's boundary edges at the vertex.
            std::vector<const Boundary_edge*> fan_boundary;
            for (std::size_t i = m_vertex_boundary_begin[vertex]; i < m_vertex_boundary_begin[vertex + 1]; ++i) {
                const Boundary_edge& edge = m_boundary[m_vertex_boundary[i]];
                if (in_fan(m_records[edge.record].facet)) {
                    fan_boundary.push_back(&edge);
                }
            }
            if (fan_boundary.empty()) {
                continue; // the fan keeps the vertex
            }

            GEO::vec3f direction{0.0f, 0.0f, 0.0f};
            float      scale = 1.0f;
            const auto mean_cosine = [&fan_boundary](const GEO::vec3f& d) -> float {
                float sum = 0.0f;
                for (const Boundary_edge* edge : fan_boundary) {
                    sum += GEO::dot(d, edge->tangent);
                }
                return sum / static_cast<float>(fan_boundary.size());
            };
            // The one rail of the fan, a unit vector, where the rims of all its outline edges keep a width on it.
            const auto find_rail = [&]() -> std::optional<GEO::vec3f> {
                GEO::index_t rail_edge  = GEO::NO_INDEX;
                std::size_t  rail_count = 0;
                for (const GEO::index_t edge : m_edit_mesh.get_vertex_edges(vertex)) {
                    if (is_interior(edge) && in_fan(m_edit_mesh.get_edge(edge).facets.front()) && !m_flat_edges.is_inside_face(edge)) {
                        rail_edge = edge;
                        ++rail_count;
                    }
                }
                if (rail_count != 1) {
                    return std::nullopt;
                }
                const GEO::index_t other = m_edit_mesh.get_edge_other_vertex(rail_edge, vertex);
                const GEO::vec3f   along = safe_normalize(m_edit_mesh.get_position(other) - vertex_position, GEO::vec3f{0.0f, 0.0f, 0.0f});
                for (const Boundary_edge* edge : fan_boundary) {
                    if (GEO::dot(along, edge->tangent) < c_rail_least_sine) {
                        return std::nullopt;
                    }
                }
                return along;
            };
            bool is_over_fold = false;
            bool turns_back   = false;
            bool railed       = false;
            if (fan_boundary.size() == 1) {
                // Flush: along the fan's unsplit mesh boundary edge.
                const GEO::vec3f& tangent = fan_boundary.front()->tangent;
                direction = tangent;
                for (const GEO::index_t edge : m_edit_mesh.get_vertex_edges(vertex)) {
                    const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
                    if ((edge_facets.size() != 1) || !in_fan(edge_facets.front()) || (m_is_boundary_edge[edge] != 0)) {
                        continue;
                    }
                    const GEO::index_t other = m_edit_mesh.get_edge_other_vertex(edge, vertex);
                    direction = safe_normalize(m_edit_mesh.get_position(other) - vertex_position, tangent);
                    break;
                }
                const float cosine = GEO::dot(direction, tangent);
                if (cosine < c_flush_least_cosine) {
                    // The mesh boundary edge runs along the outline: less of the slide, none where the two are in line.
                    const float share = std::max(cosine, 0.0f) / (c_flush_least_cosine * c_flush_least_cosine);
                    direction = tangent + (share * (direction - (cosine * tangent)));
                    if (!m_options.even_offset) {
                        direction = safe_normalize(direction, tangent);
                    }
                } else if (m_options.even_offset) {
                    scale = reciprocal_cosine(cosine);
                }
                is_over_fold = true; // looked at below: the mesh boundary edge can lie in another plane
            } else {
                GEO::vec3f sum{0.0f, 0.0f, 0.0f};
                for (const Boundary_edge* edge : fan_boundary) {
                    sum += edge->tangent;
                }
                direction = safe_normalize(sum, fan_boundary.front()->tangent);
                {
                    const glm::dvec3 first_normal = to_dvec3(m_records[fan_boundary.front()->record].normal);
                    for (const Boundary_edge* edge : fan_boundary) {
                        is_over_fold = is_over_fold || !is_one_plane(first_normal, to_dvec3(m_records[edge->record].normal));
                    }
                }
                // The outline turns back over a fold: doc/erhe/geometry.md "Inset".
                const float tangent_cosine = GEO::dot(fan_boundary[0]->tangent, fan_boundary[1]->tangent);
                turns_back = is_over_fold && (fan_boundary.size() == 2) && (tangent_cosine < 0.0f);
                if (use_rails) {
                    const std::optional<GEO::vec3f> rail = find_rail();
                    if (rail.has_value()) {
                        direction = rail.value();
                        railed    = true;
                    }
                }
                if (turns_back && !railed) {
                    // Uneven offset keeps its ratio to even offset of a square corner.
                    direction = sum;
                    scale     = (m_options.even_offset ? 1.0f : std::sqrt(0.5f)) / (1.0f - tangent_cosine);
                } else if (m_options.even_offset || railed) {
                    scale = m_options.even_offset ? reciprocal_cosine(mean_cosine(direction)) : 1.0f;
                }
            }
            // Bent: a facet of the fan leaves its plane, or the rim is narrower than the thickness.
            if (is_over_fold && !railed) {
                bool bends = turns_back;
                for (std::size_t i = 0; (i < facets.size()) && !bends; ++i) {
                    bends = (find_root(i) == root) && (std::abs(GEO::dot(direction, m_records[m_record_of_facet[facets[i]]].normal)) > (c_bend_sine * GEO::length(direction)));
                }
                if (bends) {
                    ++m_bent_vertices;
                    if (!m_options.individual && !use_rails && (fan_boundary.size() > 1) && find_rail().has_value()) {
                        ++m_bent_rail_vertices;
                    }
                }
            }
            if (m_options.relative_offset) {
                float length_sum = 0.0f;
                for (const Boundary_edge* edge : fan_boundary) {
                    length_sum += edge->length;
                }
                scale *= length_sum / static_cast<float>(fan_boundary.size());
            }

            const std::vector<Edit_source> sources  = m_edit_mesh.get_vertex(vertex).sources;
            const GEO::index_t             inset    = m_edit_mesh.add_vertex(vertex_position, sources);
            m_split_directions.emplace(inset, direction * scale);
            for (std::size_t i = 0; i < facets.size(); ++i) {
                if (find_root(i) != root) {
                    continue;
                }
                Facet_record& record = m_records[m_record_of_facet[facets[i]]];
                for (std::size_t corner = 0; corner < record.vertices.size(); ++corner) {
                    if (record.vertices[corner] == vertex) {
                        record.moved_vertices[corner] = inset;
                    }
                }
            }
        }
    }

    // The facets of in_set joined across the edges inside a face: out_face gets a facet of the face of each, NO_INDEX outside the set.
    void join_faces(const std::vector<GEO::index_t>& in_set, std::vector<GEO::index_t>& out_face)
    {
        const GEO::index_t        facet_count = m_edit_mesh.get_facet_slot_count();
        std::vector<GEO::index_t> parent(facet_count);
        std::iota(parent.begin(), parent.end(), GEO::index_t{0});
        const auto find_root = [&parent](GEO::index_t x) -> GEO::index_t {
            while (parent[x] != x) {
                parent[x] = parent[parent[x]];
                x = parent[x];
            }
            return x;
        };
        for (GEO::index_t edge = 0, end = m_edit_mesh.get_edge_slot_count(); edge < end; ++edge) {
            if (!m_edit_mesh.is_edge_alive(edge)) {
                continue;
            }
            const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
            if ((edge_facets.size() != 2) || (in_set[edge_facets[0]] == 0) || (in_set[edge_facets[0]] != in_set[edge_facets[1]]) || !m_flat_edges.is_inside_face(edge)) {
                continue;
            }
            parent[find_root(edge_facets[0])] = find_root(edge_facets[1]);
        }
        out_face.assign(facet_count, GEO::NO_INDEX);
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (in_set[facet] != 0) {
                out_face[facet] = find_root(facet);
            }
        }
    }

    // The facets taken, joined across the edges inside a face: m_region gets the face of every facet in a face of several.
    void find_faces()
    {
        const GEO::index_t        facet_count = m_edit_mesh.get_facet_slot_count();
        std::vector<GEO::index_t> selected(m_selected.begin(), m_selected.end());
        join_faces(selected, m_face);
        std::vector<GEO::index_t> face_size(facet_count, 0);
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (m_face[facet] != GEO::NO_INDEX) {
                ++face_size[m_face[facet]];
            }
        }
        m_region.assign(facet_count, 0);
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if ((m_face[facet] != GEO::NO_INDEX) && (face_size[m_face[facet]] > 1)) {
                m_region[facet] = m_face[facet] + 1;
            }
        }
    }

    // Depth moves the records from first_record on; m_face holds their faces.
    void add_record_depth_uses(const std::size_t first_record)
    {
        for (std::size_t record_index = first_record; record_index < m_records.size(); ++record_index) {
            const Facet_record& record = m_records[record_index];
            for (const GEO::index_t vertex : record.moved_vertices) {
                m_depth_uses.push_back(Depth_use{.vertex = vertex, .face = m_face[record.facet], .normal = record.normal});
            }
        }
    }

    // Outset: depth moves the facets taken, whose vertices join the inset vertices.
    void add_taken_depth_uses()
    {
        const GEO::index_t      facet_count = m_edit_mesh.get_facet_slot_count();
        std::vector<GEO::vec3f> positions;
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (m_selected[facet] == 0) {
                continue;
            }
            positions.clear();
            for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
                positions.push_back(m_edit_mesh.get_position(corner.vertex));
            }
            const GEO::vec3f normal = compute_newell_normal(positions);
            for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
                m_inset_vertices.try_emplace(corner.vertex, Inset_vertex{.origin = m_edit_mesh.get_position(corner.vertex)});
                m_depth_uses.push_back(Depth_use{.vertex = corner.vertex, .face = m_face[facet], .normal = normal});
            }
        }
    }

    // The unit normal of a face from the summed vector areas of its facets (zero without area).
    [[nodiscard]] auto get_face_normal(const GEO::index_t face) -> glm::dvec3
    {
        return get_face_normal(m_face, m_faces, face, 1).value();
    }

    // The same for a face of `faces` with at least least_size facets.
    [[nodiscard]] auto get_face_normal(const std::vector<GEO::index_t>& face_of_facet, Face_normals& faces, const GEO::index_t face, const std::size_t least_size) -> std::optional<glm::dvec3>
    {
        if (!faces.is_sorted) {
            for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(face_of_facet.size()); facet < end; ++facet) {
                if (face_of_facet[facet] != GEO::NO_INDEX) {
                    faces.members.emplace_back(face_of_facet[facet], facet);
                }
            }
            std::sort(faces.members.begin(), faces.members.end());
            faces.is_sorted = true;
        }
        using Member = std::pair<GEO::index_t, GEO::index_t>;
        const std::vector<Member>::const_iterator begin = std::lower_bound(faces.members.begin(), faces.members.end(), Member{face, 0});
        if ((static_cast<std::size_t>(faces.members.end() - begin) < least_size) || (begin[least_size - 1].first != face)) {
            return std::nullopt;
        }
        const std::map<GEO::index_t, glm::dvec3>::const_iterator found = faces.normals.find(face);
        if (found != faces.normals.end()) {
            return found->second;
        }
        glm::dvec3 sum{0.0};
        for (std::vector<Member>::const_iterator i = begin; (i != faces.members.end()) && (i->first == face); ++i) {
            sum += m_flat_edges.get_facet_area(i->second).vector_area;
        }
        const double     length = glm::length(sum);
        const glm::dvec3 normal = (length > 0.0) ? (sum / length) : glm::dvec3{0.0};
        faces.normals.emplace(face, normal);
        return normal;
    }

    // The tangent of an outline edge: in the plane of its face where the face has several facets, whose own normals tell less.
    [[nodiscard]] auto get_outline_tangent(const Facet_record& record, const std::size_t corner) -> GEO::vec3f
    {
        const bool                       is_outset     = m_options.outset && !m_options.individual;
        const std::vector<GEO::index_t>& face_of_facet = is_outset ? m_outline_faces.face : m_face;
        Face_normals&                    faces         = is_outset ? m_outline_faces      : m_faces;
        const GEO::index_t               face          = face_of_facet[record.facet];
        const std::optional<glm::dvec3>  normal        = (face != GEO::NO_INDEX) ? get_face_normal(face_of_facet, faces, face, 2) : std::nullopt;
        if (!normal.has_value() || (normal.value() == glm::dvec3{0.0})) {
            return edge_tangent(record, corner);
        }
        const std::size_t n       = record.positions.size();
        const glm::dvec3  tangent = glm::cross(normal.value(), to_dvec3(record.positions[(corner + 1) % n]) - to_dvec3(record.positions[corner]));
        const double      length  = glm::length(tangent);
        return (length > 1e-12) ? to_vec3f(tangent / length) : GEO::vec3f{0.0f, 0.0f, 0.0f};
    }

    // The depth direction of every vertex of m_depth_uses: doc/erhe/geometry.md "Inset".
    void compute_depth_directions()
    {
        std::stable_sort(
            m_depth_uses.begin(), m_depth_uses.end(),
            [](const Depth_use& a, const Depth_use& b) -> bool { return a.vertex < b.vertex; }
        );
        std::vector<glm::dvec3> planes;
        std::vector<GEO::index_t> faces;
        for (std::size_t begin = 0, end = 0; begin < m_depth_uses.size(); begin = end) {
            const GEO::index_t vertex = m_depth_uses[begin].vertex;
            for (end = begin; (end < m_depth_uses.size()) && (m_depth_uses[end].vertex == vertex); ++end) {
            }
            const std::span<const Depth_use> uses{m_depth_uses.data() + begin, end - begin};
            Inset_vertex&                    inset = m_inset_vertices[vertex];

            // The normalized sum of the facet normals, scaled by the shell factor: right where the facets are symmetric.
            GEO::vec3f sum{0.0f, 0.0f, 0.0f};
            for (const Depth_use& use : uses) {
                sum += use.normal;
            }
            const GEO::vec3f direction  = safe_normalize(sum, GEO::vec3f{0.0f, 0.0f, 0.0f});
            float            cosine_sum = 0.0f;
            for (const Depth_use& use : uses) {
                cosine_sum += GEO::dot(direction, use.normal);
            }
            const GEO::vec3f by_facets = direction * reciprocal_cosine(cosine_sum / static_cast<float>(uses.size()));
            // A face of individual mode moves as one, along its own normal.
            bool is_exact = !m_options.individual;
            for (const Depth_use& use : uses) {
                if (!is_exact) {
                    break;
                }
                is_exact = std::abs(glm::dot(to_dvec3(by_facets), to_dvec3(use.normal)) - 1.0) <= c_depth_distance_tolerance;
            }
            if (is_exact) {
                inset.depth_direction = by_facets;
                continue;
            }

            // The planes of the faces at the vertex, each once.
            planes.clear();
            faces.clear();
            for (const Depth_use& use : uses) {
                if (std::find(faces.begin(), faces.end(), use.face) != faces.end()) {
                    continue;
                }
                faces.push_back(use.face);
                const glm::dvec3 normal = get_face_normal(use.face);
                if (normal == glm::dvec3{0.0}) {
                    continue;
                }
                const bool is_known = std::any_of(planes.begin(), planes.end(), [&normal](const glm::dvec3& plane) -> bool { return is_one_plane(plane, normal); });
                if (!is_known) {
                    planes.push_back(normal);
                }
            }
            const std::optional<glm::dvec3> point = find_point_at_unit_distance(planes);
            if (point.has_value()) {
                inset.depth_direction = to_vec3f(point.value());
            } else if (planes.size() == uses.size()) {
                inset.depth_direction = by_facets; // no face of several facets
            } else {
                inset.depth_direction = to_vec3f(get_scaled_sum(planes));
            }
        }
    }

    // The normalized sum of the normals, scaled by the shell factor.
    [[nodiscard]] static auto get_scaled_sum(const std::vector<glm::dvec3>& normals) -> glm::dvec3
    {
        glm::dvec3 sum{0.0};
        for (const glm::dvec3& normal : normals) {
            sum += normal;
        }
        const double length = glm::length(sum);
        if (!(length > 1.0e-12)) {
            return glm::dvec3{0.0};
        }
        const glm::dvec3 direction = sum / length;
        double           cosine    = 0.0;
        for (const glm::dvec3& normal : normals) {
            cosine += glm::dot(direction, normal);
        }
        cosine /= static_cast<double>(normals.size());
        return direction / std::max(cosine, static_cast<double>(c_min_cosine));
    }

    // The point at distance 1 in front of every plane through the origin that is nearest to it, when there is one.
    [[nodiscard]] static auto find_point_at_unit_distance(const std::vector<glm::dvec3>& normals) -> std::optional<glm::dvec3>
    {
        if (normals.empty()) {
            return glm::dvec3{0.0};
        }
        glm::dvec3 point{0.0};
        if (normals.size() < 3) {
            point = get_scaled_sum(normals);
        } else {
            // Least squares, which is the meet of the planes when they have one.
            glm::dmat3 a{0.0};
            glm::dvec3 b{0.0};
            for (const glm::dvec3& normal : normals) {
                a += glm::outerProduct(normal, normal);
                b += normal;
            }
            if (!(std::abs(glm::determinant(a)) > 1.0e-12)) {
                return std::nullopt;
            }
            point = glm::inverse(a) * b;
        }
        for (const glm::dvec3& normal : normals) {
            if (!(std::abs(glm::dot(point, normal) - 1.0) <= c_depth_distance_tolerance)) {
                return std::nullopt;
            }
        }
        return point;
    }

    void build_individual()
    {
        const GEO::index_t facet_count = m_edit_mesh.get_facet_slot_count();
        find_faces();
        m_record_of_facet.assign(facet_count, s_no_record);
        // Faces of one facet first.
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if ((m_selected[facet] != 0) && m_edit_mesh.is_facet_alive(facet) && (m_region[facet] == 0)) {
                m_records.push_back(make_record(facet));
            }
        }
        const std::size_t first_region_record = m_records.size();
        for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
            if (m_region[facet] != 0) {
                m_record_of_facet[facet] = m_records.size();
                m_records.push_back(make_record(facet));
            }
        }
        for (std::size_t record_index = 0; record_index < first_region_record; ++record_index) {
            Facet_record&     record = m_records[record_index];
            const std::size_t n      = record.vertices.size();
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t prev         = (i + n - 1) % n;
                const GEO::vec3f  tangent_prev = edge_tangent(record, prev);
                const GEO::vec3f  tangent_next = edge_tangent(record, i);
                const GEO::vec3f  direction    = safe_normalize(tangent_prev + tangent_next, tangent_next);
                float scale = 1.0f;
                if (m_options.even_offset) {
                    scale = reciprocal_cosine(0.5f * (GEO::dot(direction, tangent_prev) + GEO::dot(direction, tangent_next)));
                }
                if (m_options.relative_offset) {
                    scale *= 0.5f * (edge_length(record, prev) + edge_length(record, i));
                }
                const std::vector<Edit_source> sources = m_edit_mesh.get_vertex(record.vertices[i]).sources;
                const GEO::index_t             copy    = m_edit_mesh.add_vertex(record.positions[i], sources);
                record.moved_vertices[i] = copy;
                m_inset_vertices.emplace(
                    copy,
                    Inset_vertex{
                        .origin          = record.positions[i],
                        .direction       = direction * scale,
                        .depth_direction = record.normal
                    }
                );
            }
            for (std::size_t i = 0; i < n; ++i) {
                m_boundary.push_back(Boundary_edge{
                    .record = record_index,
                    .corner = i,
                    .a      = record.vertices[i],
                    .b      = record.vertices[(i + 1) % n]
                });
            }
        }
        // A face of several facets is inset as a region, before any facet moves.
        const std::size_t first_region_boundary = m_boundary.size();
        if (first_region_record < m_records.size()) {
            find_boundary_edges(first_region_record);
            split_boundary_vertices(first_region_boundary);
        }
        move_facets();
        if (first_region_record < m_records.size()) {
            add_region_vertices(first_region_record);
            add_record_depth_uses(first_region_record);
            compute_depth_directions();
        }
        place_and_finish();
    }

    // Places the inset vertices for the options' thickness and depth,
    // re-samples the moved facets' corners (interpolate), builds the rim
    // facets and carries the edge sharpness.
    void place_and_finish()
    {
        if (m_wants_limit) {
            compute_limit();
        }
        clamp_thickness();
        for (const std::pair<const GEO::index_t, Inset_vertex>& entry : m_inset_vertices) {
            const Inset_vertex& inset = entry.second;
            m_edit_mesh.set_position(
                entry.first,
                inset.origin + (m_thickness_used * inset.direction) + (m_options.depth * inset.depth_direction)
            );
        }

        if (m_options.interpolate) {
            std::vector<float>       weights;
            std::vector<Edit_source> sources;
            for (const Facet_record& record : m_records) {
                const std::size_t n = record.vertices.size();
                for (std::size_t i = 0; i < n; ++i) {
                    const GEO::vec3f position = m_edit_mesh.get_position(record.moved_vertices[i]);
                    if (same_position(position, record.positions[i])) {
                        continue;
                    }
                    // In the facet's pre-move plane.
                    const GEO::vec3f in_plane = position - (GEO::dot(position - record.positions[0], record.normal) * record.normal);
                    compute_mean_value_weights(record.positions, record.normal, in_plane, weights);
                    sources.clear();
                    for (std::size_t j = 0; j < n; ++j) {
                        accumulate_sources(sources, record.corner_sources[j], weights[j]);
                    }
                    m_edit_mesh.set_corner_sources(record.facet, static_cast<GEO::index_t>(i), sources);
                }
            }
        }

        // Rim facets: outer corners from the pre-move facet, inner corners
        // from the moved facet.
        std::vector<Edit_corner> corners;
        for (const Boundary_edge& edge : m_boundary) {
            const Facet_record&                record        = m_records[edge.record];
            const std::size_t                  n             = record.vertices.size();
            const std::size_t                  next          = (edge.corner + 1) % n;
            const std::span<const Edit_corner> moved_corners = m_edit_mesh.get_facet_corners(record.facet);
            corners.clear();
            corners.push_back(Edit_corner{.vertex = record.vertices[edge.corner], .sources = record.corner_sources[edge.corner]});
            corners.push_back(Edit_corner{.vertex = record.vertices[next],        .sources = record.corner_sources[next]});
            if (record.moved_vertices[next] != record.vertices[next]) {
                corners.push_back(moved_corners[next]);
            }
            if (record.moved_vertices[edge.corner] != record.vertices[edge.corner]) {
                corners.push_back(moved_corners[edge.corner]);
            }
            if (corners.size() < 3) {
                continue;
            }
            const GEO::index_t rim = m_edit_mesh.create_facet_from_corners(corners, m_edit_mesh.get_facet(record.facet).source_facet);
            if (rim == GEO::NO_INDEX) {
                log_operation->warn("inset_faces: rim facet of edge ({}, {}) was not created", edge.a, edge.b);
                continue;
            }
            m_edit_mesh.set_facet_tag(rim, c_tag_rim, Facet_tag_carry::from_sources);
            m_rim_facets.push_back(rim);
            m_rim_records.push_back(edge.record);
        }

        // Sharpness: each facet edge's to its moved copy, and back onto the
        // original edge when the rim recreated it.
        for (const Facet_record& record : m_records) {
            const std::size_t n = record.vertices.size();
            for (std::size_t i = 0; i < n; ++i) {
                if (!record.sharpness[i].has_value()) {
                    continue;
                }
                const GEO::index_t moved = m_edit_mesh.find_edge(record.moved_vertices[i], record.moved_vertices[(i + 1) % n]);
                if (moved != GEO::NO_INDEX) {
                    m_edit_mesh.set_edge_sharpness(moved, record.sharpness[i]);
                }
                const GEO::index_t original = m_edit_mesh.find_edge(record.vertices[i], record.vertices[(i + 1) % n]);
                if (original != GEO::NO_INDEX) {
                    m_edit_mesh.set_edge_sharpness(original, record.sharpness[i]);
                }
            }
        }
        for (const Facet_record& record : m_records) {
            m_moved_facets.push_back(record.facet);
        }
        if (m_wants_limit) {
            compute_least_thickness();
        }
        if (m_options.overlap == Inset_overlap::clamp) {
            weld_met_vertices();
        }
        count_turned_rims();
    }

    // The thickness above which every rim has a width at both ends, seen in its face (doc/erhe/geometry.md "Inset limit").
    void compute_least_thickness()
    {
        const float depth = m_options.depth;
        m_thickness_least = 0.0f;
        for (const Boundary_edge& edge : m_boundary) {
            const Facet_record& record  = m_records[edge.record];
            const std::size_t   n       = record.vertices.size();
            const GEO::vec3f    tangent = (GEO::length2(edge.tangent) > 0.0f) ? edge.tangent : edge_tangent(record, edge.corner);
            for (const std::size_t corner : {edge.corner, (edge.corner + 1) % n}) {
                if (record.moved_vertices[corner] == record.vertices[corner]) {
                    continue;
                }
                const Inset_vertex&                                          inset = m_inset_vertices.at(record.moved_vertices[corner]);
                const std::map<GEO::index_t, Inset_vertex>::const_iterator   kept  = m_inset_vertices.find(record.vertices[corner]);
                const GEO::vec3f kept_depth = (kept != m_inset_vertices.end()) ? kept->second.depth_direction : GEO::vec3f{0.0f, 0.0f, 0.0f};
                // The width of the rim at this end is thickness * gain + drop.
                const float gain = GEO::dot(inset.direction, tangent);
                const float drop = depth * GEO::dot(inset.depth_direction - kept_depth, tangent);
                if (!(drop < (-c_rim_depth_slack * std::abs(depth)))) {
                    continue;
                }
                m_thickness_least = (gain > c_min_cosine) ? std::max(m_thickness_least, -drop / gain) : std::numeric_limits<float>::infinity();
            }
        }
    }

    // The rims whose side faces away from the face they lie in.
    void count_turned_rims()
    {
        m_turned_rims = 0;
        for (std::size_t i = 0; i < m_rim_facets.size(); ++i) {
            if (!m_edit_mesh.is_facet_alive(m_rim_facets[i])) {
                continue;
            }
            glm::dvec3                         area{0.0};
            const std::span<const Edit_corner> corners = m_edit_mesh.get_facet_corners(m_rim_facets[i]);
            const glm::dvec3                   first   = to_dvec3(m_edit_mesh.get_position(corners[0].vertex));
            for (std::size_t c = 1; (c + 1) < corners.size(); ++c) {
                area += glm::cross(to_dvec3(m_edit_mesh.get_position(corners[c].vertex)) - first, to_dvec3(m_edit_mesh.get_position(corners[c + 1].vertex)) - first);
            }
            const double length = glm::length(area);
            if ((length > 0.0) && (glm::dot(area, to_dvec3(m_records[m_rim_records[i]].normal)) < (-c_rim_turned * length))) {
                ++m_turned_rims;
            }
        }
    }

    static constexpr std::size_t s_no_record = static_cast<std::size_t>(-1);

    Inset_faces_options                  m_options;
    float                                m_thickness_used{0.0f};
    bool                                 m_is_at_limit{false};
    bool                                 m_wants_limit{false};
    Limit_event                          m_limit;
    Limit_cause                          m_limit_cause{Limit_cause::none};
    std::pair<GEO::index_t, GEO::index_t> m_limit_edge{GEO::NO_INDEX, GEO::NO_INDEX};
    float                                m_limit_edge_length{0.0f};
    GEO::index_t                         m_limit_facet{GEO::NO_INDEX};
    std::vector<std::uint8_t>            m_selected;         // per scratch facet
    Flat_edges                           m_flat_edges;
    GEO::index_t                         m_source_vertex_count{0}; // scratch vertices from here on are inset vertices
    std::vector<GEO::index_t>            m_region;           // per scratch facet: its region (individual: its face of several facets), 0 for none
    std::vector<std::size_t>             m_record_of_facet;  // per scratch facet of a region
    std::vector<Facet_record>            m_records;          // the moved facets
    std::vector<Boundary_edge>           m_boundary;         // one rim facet each
    std::vector<std::uint8_t>            m_is_boundary_edge; // per scratch edge, of the regions
    std::vector<std::size_t>             m_vertex_boundary_begin; // per scratch vertex, into m_vertex_boundary
    std::vector<std::size_t>             m_vertex_boundary;  // indices of the boundary edges of the regions, by vertex
    std::map<GEO::index_t, GEO::vec3f>   m_split_directions; // region inset vertex -> scaled direction
    std::map<GEO::index_t, Inset_vertex> m_inset_vertices;   // keyed by scratch vertex
    std::vector<GEO::index_t>            m_rim_facets;       // scratch facets
    std::vector<std::size_t>             m_rim_records;      // per rim facet: the record of its face
    std::vector<GEO::index_t>            m_moved_facets;     // scratch facets: the records' and the pieces the weld cut off them
    std::size_t                          m_turned_rims{0};
    float                                m_thickness_least{0.0f};
    std::vector<GEO::index_t>            m_face;             // per scratch facet that depth moves: a facet of its face
    Face_normals                         m_faces;            // of m_face
    Face_normals                         m_outline_faces;    // outset: the faces of the region, for the tangents of its outline
    std::vector<Depth_use>               m_depth_uses;
    std::size_t                          m_bent_vertices{0};
    std::size_t                          m_bent_rail_vertices{0}; // of these, the ones that edge rail, which is off, would take
    std::set<GEO::index_t>               m_dst_rim_facets;
};

} // anonymous namespace

void inset_faces(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& selected_facets,
    const Inset_faces_options     options,
    Inset_faces_result* const     result,
    Component_remap* const        remap
)
{
    const bool          has_remap = (remap != nullptr) && (remap->source != nullptr) && (remap->destination != nullptr);
    Inset_faces_result  own_report;
    Inset_faces_result& report = (result != nullptr) ? *result : own_report;
    {
        Inset_faces operation{source, destination, selected_facets, options};
        operation.build(((result != nullptr) || (options.overlap == Inset_overlap::clamp)) ? &report : nullptr);
        if (has_remap) {
            operation.remap(*remap->source, *remap->destination);
        }
        if (!operation.is_at_limit() || is_sound_weld(source, destination, operation.get_changed_facets())) {
            return;
        }
    }
    // The weld at the limit leaves no mesh to go on with: just short of it (doc/erhe/geometry.md "Inset limit").
    Inset_faces_options short_options = options;
    short_options.thickness = report.thickness_limit * c_limit_stop;
    Geometry    short_of_limit{destination.get_name()};
    Inset_faces operation{source, short_of_limit, selected_facets, short_options};
    operation.build(&report);
    if (has_remap) {
        *remap->destination = Geometry_component_selection{};
        operation.remap(*remap->source, *remap->destination);
    }
    destination.copy_with_transform(short_of_limit, GEO::create_scaling_matrix(1.0f));
}

} // namespace erhe::geometry::operation
