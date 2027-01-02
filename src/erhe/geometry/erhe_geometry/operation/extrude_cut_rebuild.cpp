#include "erhe_geometry/operation/extrude_cut.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/edit_mesh.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/planar_mesh.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

// The facets of a cut from the triangles of the intersection (doc/erhe/geometry.md "Extrude cut", rebuild).

namespace erhe::geometry::operation {

using surface::get_position;
using surface::get_unit_normal;

namespace {

constexpr double c_planar_extent      = 1073741824.0; // 2^30 units over the larger side of a piece, as divide_concave_facets()
constexpr double c_least_height_steps = 4.0;          // steps of float that a corner of a convex piece is off the line of its neighbours

using Cut_edge = std::pair<GEO::index_t, GEO::index_t>; // from, to: the piece is on its left

[[nodiscard]] auto to_key(const glm::dvec3& place) -> std::tuple<double, double, double>
{
    return {place.x, place.y, place.z};
}

// Points by the cell of a grid they are in, to find those beside a place.
class Place_grid
{
public:
    explicit Place_grid(const double cell) : m_per_cell{(cell > 0.0) ? (1.0 / cell) : 1.0} {}

    void add(const glm::dvec3& place, const GEO::index_t index)
    {
        const std::pair<std::unordered_map<uint64_t, GEO::index_t>::iterator, bool> cell = m_first.try_emplace(get_key(glm::floor(place * m_per_cell)), index);
        m_next.resize(std::max<std::size_t>(m_next.size(), index + 1), GEO::NO_INDEX);
        if (!cell.second) {
            m_next[index]      = cell.first->second;
            cell.first->second = index;
        }
    }

    // Every point added in the cell of the place and in the 26 around it.
    template <typename Visit>
    void visit_near(const glm::dvec3& place, const Visit& visit) const
    {
        const glm::dvec3 cell = glm::floor(place * m_per_cell);
        for (int i = 0; i < 27; ++i) {
            const std::unordered_map<uint64_t, GEO::index_t>::const_iterator found = m_first.find(get_key(cell + glm::dvec3{(i % 3) - 1, ((i / 3) % 3) - 1, (i / 9) - 1}));
            for (GEO::index_t index = (found != m_first.end()) ? found->second : GEO::NO_INDEX; index != GEO::NO_INDEX; index = m_next[index]) {
                visit(index);
            }
        }
    }

private:
    [[nodiscard]] static auto get_key(const glm::dvec3& cell) -> uint64_t
    {
        const uint64_t x = static_cast<uint64_t>(static_cast<int64_t>(cell.x));
        const uint64_t y = static_cast<uint64_t>(static_cast<int64_t>(cell.y));
        const uint64_t z = static_cast<uint64_t>(static_cast<int64_t>(cell.z));
        return (x * 0x9e3779b97f4a7c15u) ^ (y * 0xc2b2ae3d27d4eb4fu) ^ (z * 0x165667b19e3779f9u); // cells that share a key are looked at together
    }

    double                                     m_per_cell;
    std::unordered_map<uint64_t, GEO::index_t> m_first; // by cell: its last point
    std::vector<GEO::index_t>                  m_next;  // by point: the one before it in its cell
};

// The vertices of the result: those of the walls that a triangle still has, and new ones. A vertex of the result is a
// vertex of the walls, or the count of those plus the number of a new one.
class Cut_vertices
{
public:
    Cut_vertices(const GEO::Mesh& walls_mesh, const GEO::Mesh& cut_mesh, const double weld_distance)
        : m_walls_mesh   {walls_mesh}
        , m_cut_mesh     {cut_mesh}
        , m_weld_distance{weld_distance}
        , m_grid         {weld_distance}
        , m_group        (cut_mesh.vertices.nb())
    {
        weld();
        number();
    }

    [[nodiscard]] auto get(const GEO::index_t cut_vertex) const -> GEO::index_t { return m_vertex_of[cut_vertex]; }
    [[nodiscard]] auto is_new(const GEO::index_t vertex) const -> bool { return vertex >= m_walls_mesh.vertices.nb(); }
    [[nodiscard]] auto get_new_count() const -> GEO::index_t { return static_cast<GEO::index_t>(m_new_places.size()); }
    [[nodiscard]] auto get_place(const GEO::index_t vertex) const -> GEO::vec3f
    {
        return is_new(vertex) ? m_new_places[vertex - m_walls_mesh.vertices.nb()] : get_pointf(m_walls_mesh.vertices, vertex);
    }
    [[nodiscard]] auto get_position(const GEO::index_t vertex) const -> glm::dvec3
    {
        const GEO::vec3f place = get_place(vertex);
        return glm::dvec3{place.x, place.y, place.z};
    }

private:
    // As a float: geogram's double of one point differs in its last bits from run to run, and the sign of its zero does.
    [[nodiscard]] auto get_cut_place(const GEO::index_t vertex) const -> glm::dvec3
    {
        const GEO::vec3& place = m_cut_mesh.vertices.point(vertex);
        return glm::dvec3{static_cast<float>(place.x) + 0.0f, static_cast<float>(place.y) + 0.0f, static_cast<float>(place.z) + 0.0f}; // -0 + 0 is 0
    }

    [[nodiscard]] auto find_group(GEO::index_t vertex) -> GEO::index_t
    {
        while (m_group[vertex] != vertex) {
            m_group[vertex] = m_group[m_group[vertex]];
            vertex          = m_group[vertex];
        }
        return vertex;
    }

    // Vertices of the cut within the weld distance of each other are one.
    void weld()
    {
        std::iota(m_group.begin(), m_group.end(), GEO::index_t{0});
        for (const GEO::index_t vertex : m_cut_mesh.vertices) {
            const glm::dvec3 place = get_cut_place(vertex);
            m_grid.visit_near(place, [this, vertex, &place](const GEO::index_t other) {
                if (!(glm::distance(place, get_cut_place(other)) > m_weld_distance)) {
                    m_group[find_group(other)] = find_group(vertex);
                }
            });
            m_grid.add(place, vertex);
        }
    }

    // A group is the vertex of the walls nearest to it within the weld distance; else a new vertex at its least place.
    void number()
    {
        class Anchor
        {
        public:
            double       distance{std::numeric_limits<double>::max()};
            GEO::index_t vertex  {GEO::NO_INDEX};
        };
        std::vector<Anchor> anchors(m_group.size());
        for (const GEO::index_t vertex : m_walls_mesh.vertices) {
            const glm::dvec3 place = surface::get_position(m_walls_mesh, vertex);
            double           least = std::numeric_limits<double>::max();
            GEO::index_t     nearest = GEO::NO_INDEX;
            m_grid.visit_near(place, [this, &place, &least, &nearest](const GEO::index_t other) {
                const double distance = glm::distance(place, get_cut_place(other));
                if (!(distance > m_weld_distance) && ((distance < least) || ((distance == least) && (to_key(get_cut_place(other)) < to_key(get_cut_place(nearest)))))) {
                    least = distance;
                    nearest = other;
                }
            });
            if (nearest != GEO::NO_INDEX) {
                Anchor& anchor = anchors[find_group(nearest)];
                if (least < anchor.distance) { // of equal ones the lower vertex
                    anchor = Anchor{.distance = least, .vertex = vertex};
                }
            }
        }
        std::vector<GEO::index_t> least_of(m_group.size(), GEO::NO_INDEX); // by group: its member at the least place
        for (const GEO::index_t vertex : m_cut_mesh.vertices) {
            GEO::index_t& least = least_of[find_group(vertex)];
            if ((least == GEO::NO_INDEX) || (to_key(get_cut_place(vertex)) < to_key(get_cut_place(least)))) {
                least = vertex;
            }
        }
        std::vector<std::pair<std::array<float, 3>, GEO::index_t>> new_groups; // place, group
        for (const GEO::index_t group : m_cut_mesh.vertices) {
            if ((find_group(group) == group) && (anchors[group].vertex == GEO::NO_INDEX)) {
                const glm::dvec3 place = get_cut_place(least_of[group]);
                new_groups.push_back({{static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.z)}, group});
            }
        }
        std::ranges::sort(new_groups);
        std::vector<GEO::index_t> vertex_of_group(m_group.size(), GEO::NO_INDEX);
        for (const GEO::index_t group : m_cut_mesh.vertices) {
            vertex_of_group[group] = anchors[group].vertex;
        }
        for (const std::pair<std::array<float, 3>, GEO::index_t>& entry : new_groups) {
            vertex_of_group[entry.second] = m_walls_mesh.vertices.nb() + static_cast<GEO::index_t>(m_new_places.size());
            m_new_places.push_back(GEO::vec3f{entry.first[0], entry.first[1], entry.first[2]});
        }
        m_vertex_of.resize(m_group.size());
        for (const GEO::index_t vertex : m_cut_mesh.vertices) {
            m_vertex_of[vertex] = vertex_of_group[find_group(vertex)];
        }
    }

    const GEO::Mesh&          m_walls_mesh;
    const GEO::Mesh&          m_cut_mesh;
    double                    m_weld_distance;
    Place_grid                m_grid;       // of the vertices of the cut
    std::vector<GEO::index_t> m_group;      // by vertex of the cut: towards the one that stands for its group
    std::vector<GEO::index_t> m_vertex_of;  // by vertex of the cut
    std::vector<GEO::vec3f>   m_new_places; // sorted
};

// Finds the facet of the walls that a triangle of several operands is a piece of: geogram keeps the origin of any one.
class Origin_finder
{
public:
    Origin_finder(const GEO::Mesh& walls_mesh, const std::vector<bool>& is_solid, const double slack)
        : m_walls_mesh{walls_mesh}
        , m_is_solid  {is_solid}
        , m_slack     {slack}
    {
    }

    // The lowest facet, of the solid or of the swept volumes, that holds the point and faces along the normal.
    [[nodiscard]] auto find(const glm::dvec3& point, const glm::dvec3& normal, const bool is_of_solid) -> GEO::index_t
    {
        if (!m_grid.has_value()) {
            m_grid.emplace(m_walls_mesh, m_slack);
        }
        m_grid.value().find(point, point, m_facets);
        GEO::index_t found = GEO::NO_INDEX;
        for (const GEO::index_t facet : m_facets) {
            if ((facet < found) && (m_is_solid[facet] == is_of_solid) && holds(facet, point, normal)) {
                found = facet;
            }
        }
        return found;
    }

private:
    // In the plane of the facet, and its outline goes around the point once.
    [[nodiscard]] auto holds(const GEO::index_t facet, const glm::dvec3& point, const glm::dvec3& normal) const -> bool
    {
        const glm::dvec3 facet_normal = get_unit_normal(m_walls_mesh, facet);
        const glm::dvec3 first        = get_position(m_walls_mesh, m_walls_mesh.facets.vertex(facet, 0));
        if (!(glm::dot(facet_normal, normal) > 0.0) || (get_angle_degrees(facet_normal, normal) > selection_angle_slack_degrees) || (std::abs(glm::dot(point - first, facet_normal)) > m_slack)) {
            return false;
        }
        double turns = 0.0;
        for (GEO::index_t i = 0, count = m_walls_mesh.facets.nb_vertices(facet); i < count; ++i) {
            const glm::dvec3 a = get_position(m_walls_mesh, m_walls_mesh.facets.vertex(facet, i)) - point;
            const glm::dvec3 b = get_position(m_walls_mesh, m_walls_mesh.facets.vertex(facet, (i + 1) % count)) - point;
            turns += std::atan2(glm::dot(glm::cross(a, b), facet_normal), glm::dot(a, b));
        }
        return (turns > 3.0) && is_planar_facet(m_walls_mesh, facet, m_slack); // the pieces of another one are of the triangles it was given as
    }

    const GEO::Mesh&          m_walls_mesh;
    const std::vector<bool>&  m_is_solid;
    double                    m_slack;
    std::optional<Facet_grid> m_grid; // made at the first use
    std::vector<GEO::index_t> m_facets;
};

class Cut_triangle
{
public:
    [[nodiscard]] auto operator<=>(const Cut_triangle& other) const = default;

    GEO::index_t                origin{GEO::NO_INDEX}; // a facet of the walls
    GEO::index_t                part  {0};             // of a facet that is not planar: 1 + the triangle of it that was given
    std::array<GEO::index_t, 3> vertices{};            // of the result, the least first
};

class Cut_piece
{
public:
    [[nodiscard]] auto operator<=>(const Cut_piece& other) const = default;

    GEO::index_t              origin{GEO::NO_INDEX};
    std::vector<GEO::index_t> corners; // vertices of the result, the least first
    GEO::index_t              part{0};
};

// The outline of the triangles of one facet that are joined by edges.
class Cut_outline
{
public:
    GEO::index_t          origin{GEO::NO_INDEX};
    GEO::index_t          part  {0};
    std::vector<Cut_edge> edges; // sorted
};

// The pieces of the facets of the walls that the intersection left.
class Cut_pieces
{
public:
    Cut_pieces(const GEO::Mesh& walls_mesh, const Cut_vertices& vertices, const double weld_distance)
        : m_walls_mesh   {walls_mesh}
        , m_vertices     {vertices}
        , m_weld_distance{weld_distance}
        , m_is_corner    (vertices.get_new_count(), false)
    {
    }

    [[nodiscard]] auto build(const GEO::Mesh& cut_mesh, const Cut_facets& facets) -> bool
    {
        if (!read_triangles(cut_mesh, facets.is_solid) || !find_outlines()) {
            return false;
        }
        find_corners();
        split_edges();
        find_corners();
        for (const GEO::index_t facet : m_walls_mesh.facets) {
            if (facets.is_kept[facet]) {
                std::vector<GEO::index_t> corners;
                for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
                    corners.push_back(m_walls_mesh.facet_corners.vertex(corner));
                }
                add_piece(facet, std::move(corners));
            }
        }
        for (Cut_outline& outline : m_outlines) {
            if (!add_pieces(outline)) {
                log_operation->debug("extrude cut: a piece of facet {} has no outline to divide", outline.origin);
                fault_origin = outline.origin;
                return false;
            }
        }
        remove_fins();
        remove_needless();
        join_whole_facets();
        std::ranges::sort(pieces);
        for (const Cut_piece& piece : pieces) {
            if (!is_facing_as_origin(piece)) {
                log_operation->debug("extrude cut: a piece of facet {} is turned over", piece.origin);
                fault_origin = piece.origin;
                return false;
            }
        }
        return true;
    }

    std::vector<Cut_piece> pieces;                      // by origin, then by their corners
    GEO::index_t           fault_origin{GEO::NO_INDEX}; // after a build that failed: the facet of the walls it failed at

private:
    [[nodiscard]] auto read_triangles(const GEO::Mesh& cut_mesh, const std::vector<bool>& is_solid) -> bool;
    [[nodiscard]] auto find_outlines() -> bool;
    void split_edges();
    [[nodiscard]] auto is_put_in(GEO::index_t vertex, GEO::index_t origin) const -> bool;
    [[nodiscard]] auto is_straight(GEO::index_t before, GEO::index_t at, GEO::index_t after) const -> bool;
    [[nodiscard]] auto is_kept(const GEO::index_t vertex) const -> bool { return !m_vertices.is_new(vertex) || m_is_corner[vertex - m_walls_mesh.vertices.nb()]; }
    [[nodiscard]] auto add_pieces(Cut_outline& outline) -> bool;
    [[nodiscard]] auto divide(const Cut_outline& outline) -> bool;
    [[nodiscard]] auto is_facing_as_origin(const Cut_piece& piece) const -> bool;
    void find_corners();
    void remove_fins();
    void remove_needless();
    void join_whole_facets();
    void add_piece(GEO::index_t origin, std::vector<GEO::index_t>&& corners, GEO::index_t part = 0);

    const GEO::Mesh&          m_walls_mesh;
    const Cut_vertices&       m_vertices;
    double                    m_weld_distance;
    std::vector<Cut_triangle> m_triangles; // sorted
    std::vector<Cut_outline>  m_outlines;
    std::vector<bool>         m_is_corner; // by new vertex: some outline turns at it
};

// A triangle of several operands is the solid's where the solid is one of them, else of the lowest facet that holds it.
auto Cut_pieces::read_triangles(const GEO::Mesh& cut_mesh, const std::vector<bool>& is_solid) -> bool
{
    const GEO::Attribute<GEO::index_t> operands{cut_mesh.facets.attributes(), c_cut_operand_attribute};
    const GEO::Attribute<GEO::index_t> origins {cut_mesh.facets.attributes(), c_cut_origin_attribute};
    const GEO::Attribute<GEO::index_t> parts   {cut_mesh.facets.attributes(), c_cut_part_attribute};
    Origin_finder                      finder{m_walls_mesh, is_solid, m_weld_distance};
    for (const GEO::index_t facet : cut_mesh.facets) {
        Cut_triangle triangle{.origin = origins[facet], .part = parts[facet], .vertices = {m_vertices.get(cut_mesh.facets.vertex(facet, 0)), m_vertices.get(cut_mesh.facets.vertex(facet, 1)), m_vertices.get(cut_mesh.facets.vertex(facet, 2))}};
        if ((triangle.vertices[0] == triangle.vertices[1]) || (triangle.vertices[1] == triangle.vertices[2]) || (triangle.vertices[0] == triangle.vertices[2])) {
            continue; // used up by the weld
        }
        if (std::popcount(operands[facet]) > 1) {
            const glm::dvec3   a     = m_vertices.get_position(triangle.vertices[0]);
            const glm::dvec3   b     = m_vertices.get_position(triangle.vertices[1]);
            const glm::dvec3   c     = m_vertices.get_position(triangle.vertices[2]);
            const glm::dvec3   area  = glm::cross(b - a, c - a);
            const GEO::index_t found = (glm::length(area) > 0.0) ? finder.find((a + b + c) / 3.0, glm::normalize(area), (operands[facet] & 1u) != 0) : GEO::NO_INDEX;
            triangle.origin = (found != GEO::NO_INDEX) ? found : triangle.origin;
            triangle.part   = (found != GEO::NO_INDEX) ? 0 : triangle.part; // the finder finds planar facets alone
        }
        if (triangle.origin == c_cut_no_origin) {
            log_operation->debug("extrude cut: a piece of a cap or of a joint wall is left");
            return false;
        }
        triangle.origin &= ~c_cut_volume_flag;
        std::ranges::rotate(triangle.vertices, std::ranges::min_element(triangle.vertices));
        m_triangles.push_back(triangle);
    }
    std::ranges::sort(m_triangles);
    return true;
}

// False: two triangles of one facet run along an edge the same way, so they lie on each other.
auto Cut_pieces::find_outlines() -> bool
{
    class Side
    {
    public:
        [[nodiscard]] auto operator<=>(const Side& other) const = default;
        Cut_edge    edge;
        std::size_t triangle{0};
    };
    std::vector<Side>        sides;
    std::vector<std::size_t> part(m_triangles.size());
    std::iota(part.begin(), part.end(), std::size_t{0});
    const auto find_part = [&part](std::size_t triangle) -> std::size_t {
        while (part[triangle] != triangle) {
            part[triangle] = part[part[triangle]];
            triangle       = part[triangle];
        }
        return triangle;
    };
    std::vector<std::size_t> outline_of(m_triangles.size(), std::numeric_limits<std::size_t>::max());
    for (std::size_t first = 0, end = 0; first < m_triangles.size(); first = end) {
        sides.clear();
        for (end = first; (end < m_triangles.size()) && (m_triangles[end].origin == m_triangles[first].origin) && (m_triangles[end].part == m_triangles[first].part); ++end) {
            for (std::size_t i = 0; i < 3; ++i) {
                sides.push_back(Side{.edge = {m_triangles[end].vertices[i], m_triangles[end].vertices[(i + 1) % 3]}, .triangle = end});
            }
        }
        std::ranges::sort(sides);
        const auto find_twin = [&sides](const Cut_edge& edge) -> const Side* {
            const std::vector<Side>::const_iterator found = std::ranges::lower_bound(sides, Cut_edge{edge.second, edge.first}, {}, &Side::edge);
            return ((found != sides.end()) && (found->edge == Cut_edge{edge.second, edge.first})) ? &*found : nullptr;
        };
        for (std::size_t i = 0; i < sides.size(); ++i) {
            if ((i > 0) && (sides[i].edge == sides[i - 1].edge)) {
                log_operation->debug("extrude cut: pieces of facet {} lie on each other", m_triangles[first].origin);
                fault_origin = m_triangles[first].origin;
                return false;
            }
            if (const Side* const twin = find_twin(sides[i].edge); twin != nullptr) {
                part[find_part(twin->triangle)] = find_part(sides[i].triangle);
            }
        }
        // The parts in the order of their first triangle
        for (std::size_t triangle = first; triangle < end; ++triangle) {
            std::size_t& outline = outline_of[find_part(triangle)];
            if (outline == std::numeric_limits<std::size_t>::max()) {
                outline = m_outlines.size();
                m_outlines.push_back(Cut_outline{.origin = m_triangles[first].origin, .part = m_triangles[first].part});
            }
        }
        for (const Side& side : sides) {
            if (find_twin(side.edge) == nullptr) {
                m_outlines[outline_of[find_part(side.triangle)]].edges.push_back(side.edge);
            }
        }
    }
    return true;
}

// A vertex within the weld distance of an edge of an outline, between its ends, is a vertex of that edge: the cut put
// it there, on a line that runs along the edge within the rounding (doc/erhe/geometry.md "Extrude cut").
void Cut_pieces::split_edges()
{
    // The vertices that the cut put somewhere: the new ones, and those of the walls in an outline of a facet that has them not.
    // One that is straight in all its outlines, and has each of its edges in two of them, goes: beside a sharp corner it can be
    // within the weld distance of both edges there.
    std::vector<Cut_edge> all_edges;
    for (const Cut_outline& outline : m_outlines) {
        all_edges.insert(all_edges.end(), outline.edges.begin(), outline.edges.end());
    }
    std::ranges::sort(all_edges);
    std::vector<bool> is_open(m_is_corner.size(), false); // by new vertex: an edge of it is in one outline alone
    for (const Cut_edge& edge : all_edges) {
        if (!std::ranges::binary_search(all_edges, Cut_edge{edge.second, edge.first})) {
            for (const GEO::index_t vertex : {edge.first, edge.second}) {
                if (m_vertices.is_new(vertex)) {
                    is_open[vertex - m_walls_mesh.vertices.nb()] = true;
                }
            }
        }
    }
    std::vector<GEO::index_t> asked;
    for (const Cut_outline& outline : m_outlines) {
        for (const Cut_edge& edge : outline.edges) {
            const bool is_settled = m_vertices.is_new(edge.first) && !is_kept(edge.first) && !is_open[edge.first - m_walls_mesh.vertices.nb()];
            if (is_put_in(edge.first, outline.origin) && !is_settled) {
                asked.push_back(edge.first);
            }
        }
    }
    if (asked.empty()) {
        return;
    }
    std::ranges::sort(asked);
    asked.erase(std::unique(asked.begin(), asked.end()), asked.end());

    class Split
    {
    public:
        [[nodiscard]] auto operator<=>(const Split& other) const = default;
        std::size_t  outline{0};
        Cut_edge     edge;
        double       along{0.0};
        GEO::index_t vertex{GEO::NO_INDEX};
    };
    class Edge_of
    {
    public:
        std::size_t outline{0};
        Cut_edge    edge;
    };
    std::vector<Edge_of>         edges_of;
    std::vector<Facet_grid::Box> boxes;
    for (std::size_t outline = 0; outline < m_outlines.size(); ++outline) {
        for (const Cut_edge& edge : m_outlines[outline].edges) {
            const glm::dvec3 from = m_vertices.get_position(edge.first);
            const glm::dvec3 to   = m_vertices.get_position(edge.second);
            edges_of.push_back(Edge_of{.outline = outline, .edge = edge});
            boxes.push_back(Facet_grid::Box{.low = glm::min(from, to) - glm::dvec3{m_weld_distance}, .high = glm::max(from, to) + glm::dvec3{m_weld_distance}});
        }
    }
    Facet_grid                grid{std::move(boxes)};
    std::vector<GEO::index_t> near_edges;
    std::vector<Split>        splits;
    for (const GEO::index_t vertex : asked) {
        const glm::dvec3 place = m_vertices.get_position(vertex);
        grid.find(place, place, near_edges);
        for (const GEO::index_t index : near_edges) {
            const Cut_edge& edge = edges_of[index].edge;
            if ((edge.first == vertex) || (edge.second == vertex)) {
                continue;
            }
            const glm::dvec3 from   = m_vertices.get_position(edge.first);
            const glm::dvec3 to     = m_vertices.get_position(edge.second);
            const double     length = glm::distance(from, to);
            const double     along  = (length > 0.0) ? (glm::dot(place - from, to - from) / length) : 0.0;
            if ((along > 0.0) && (along < length) && !(glm::distance(place, from + ((along / length) * (to - from))) > m_weld_distance)) {
                splits.push_back(Split{.outline = edges_of[index].outline, .edge = edge, .along = along, .vertex = vertex});
            }
        }
    }
    std::ranges::sort(splits);
    for (std::size_t first = 0, end = 0; first < splits.size(); first = end) {
        std::vector<Cut_edge>& edges = m_outlines[splits[first].outline].edges;
        std::erase(edges, splits[first].edge);
        GEO::index_t from = splits[first].edge.first;
        for (end = first; (end < splits.size()) && (splits[end].outline == splits[first].outline) && (splits[end].edge == splits[first].edge); ++end) {
            edges.emplace_back(from, splits[end].vertex);
            from = splits[end].vertex;
        }
        edges.emplace_back(from, splits[first].edge.second);
    }
    for (std::size_t first = 0; first < splits.size(); ++first) {
        if ((first == 0) || (splits[first].outline != splits[first - 1].outline)) {
            // What runs along an edge both ways encloses nothing
            std::vector<Cut_edge>& edges = m_outlines[splits[first].outline].edges;
            std::ranges::sort(edges);
            std::vector<Cut_edge> kept;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                const std::size_t same    = static_cast<std::size_t>(std::ranges::upper_bound(edges, edges[i]) - std::ranges::lower_bound(edges, edges[i]));
                const Cut_edge    back{edges[i].second, edges[i].first};
                const std::size_t reverse = static_cast<std::size_t>(std::ranges::upper_bound(edges, back) - std::ranges::lower_bound(edges, back));
                const std::size_t index   = i - static_cast<std::size_t>(std::ranges::lower_bound(edges, edges[i]) - edges.begin());
                if (index >= std::min(same, reverse)) { // of the ones that run the same way, those without one the other way
                    kept.push_back(edges[i]);
                }
            }
            edges = std::move(kept);
        }
    }
}

// Whether the cut put the vertex in the facet: a new one, and one of the walls that the facet has not.
auto Cut_pieces::is_put_in(const GEO::index_t vertex, const GEO::index_t origin) const -> bool
{
    bool is_put = true;
    for (GEO::index_t corner = m_walls_mesh.facets.corners_begin(origin), end = m_walls_mesh.facets.corners_end(origin); (corner < end) && !m_vertices.is_new(vertex); ++corner) {
        is_put = is_put && (m_walls_mesh.facet_corners.vertex(corner) != vertex);
    }
    return is_put;
}

auto Cut_pieces::is_straight(const GEO::index_t before, const GEO::index_t at, const GEO::index_t after) const -> bool
{
    const glm::dvec3 a     = m_vertices.get_position(before);
    const glm::dvec3 b     = m_vertices.get_position(at);
    const glm::dvec3 c     = m_vertices.get_position(after);
    const double     length = glm::length(c - a);
    return (length > 0.0) && (glm::length(glm::cross(b - a, (c - a) / length)) < m_weld_distance) && (glm::dot(b - a, c - b) > 0.0);
}

// A new vertex stays where an outline turns at it, or meets itself.
void Cut_pieces::find_corners()
{
    m_is_corner.assign(m_is_corner.size(), false);
    for (const Cut_outline& outline : m_outlines) {
        for (const Cut_edge& edge : outline.edges) {
            if (!m_vertices.is_new(edge.second)) {
                continue;
            }
            const std::ranges::subrange<std::vector<Cut_edge>::const_iterator> next = std::ranges::equal_range(outline.edges, edge.second, {}, &Cut_edge::first);
            if ((next.size() != 1) || !is_straight(edge.first, edge.second, next.front().second)) {
                m_is_corner[edge.second - m_walls_mesh.vertices.nb()] = true;
            }
        }
    }
}

void Cut_pieces::add_piece(const GEO::index_t origin, std::vector<GEO::index_t>&& corners, const GEO::index_t part)
{
    if (corners.size() >= 3) {
        std::ranges::rotate(corners, std::ranges::min_element(corners));
        pieces.push_back(Cut_piece{.origin = origin, .corners = std::move(corners), .part = part});
    }
}

// A facet that is not planar and has all its triangles as they were given is the facet.
void Cut_pieces::join_whole_facets()
{
    std::ranges::sort(pieces);
    std::vector<Cut_piece> joined;
    for (std::size_t first = 0, end = 0; first < pieces.size(); first = end) {
        const GEO::index_t origin = pieces[first].origin;
        bool               is_whole = (pieces[first].part != 0);
        for (end = first; (end < pieces.size()) && (pieces[end].origin == origin); ++end) {
            is_whole = is_whole && (pieces[end].part != 0) && (pieces[end].corners.size() == 3);
            for (const GEO::index_t vertex : pieces[end].corners) {
                bool is_of_origin = false;
                for (const GEO::index_t corner : m_walls_mesh.facets.corners(origin)) {
                    is_of_origin = is_of_origin || (m_walls_mesh.facet_corners.vertex(corner) == vertex);
                }
                is_whole = is_whole && is_of_origin;
            }
        }
        if (!is_whole || ((end - first) != (m_walls_mesh.facets.nb_vertices(origin) - 2))) {
            continue;
        }
        for (std::size_t piece = first; piece < end; ++piece) {
            pieces[piece].corners.clear();
        }
        Cut_piece whole{.origin = origin};
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(origin)) {
            whole.corners.push_back(m_walls_mesh.facet_corners.vertex(corner));
        }
        std::ranges::rotate(whole.corners, std::ranges::min_element(whole.corners));
        joined.push_back(std::move(whole));
    }
    if (!joined.empty()) {
        std::erase_if(pieces, [](const Cut_piece& piece) { return piece.corners.empty(); });
        pieces.insert(pieces.end(), std::make_move_iterator(joined.begin()), std::make_move_iterator(joined.end()));
    }
}

// A triangle with two of its edges on one other piece lies on the corner of that piece, with no volume between the two:
// the triangle goes, and the piece loses the corner (doc/erhe/geometry.md "Extrude cut").
void Cut_pieces::remove_fins()
{
    const auto get_key = [](const GEO::index_t from, const GEO::index_t to) -> uint64_t {
        return (static_cast<uint64_t>(from) << 32u) | static_cast<uint64_t>(to);
    };
    std::ranges::sort(pieces);
    std::unordered_map<uint64_t, std::size_t> piece_of_edge;
    std::vector<std::size_t>                  triangles;
    for (std::size_t piece = pieces.size(); piece-- > 0;) {
        const std::vector<GEO::index_t>& corners = pieces[piece].corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            piece_of_edge[get_key(corners[i], corners[(i + 1) % corners.size()])] = piece; // of two along one edge the lower
        }
        if (corners.size() == 3) {
            triangles.push_back(piece); // the lowest is taken first
        }
    }
    bool is_changed = false;
    while (!triangles.empty()) {
        const std::size_t fin = triangles.back();
        triangles.pop_back();
        std::vector<GEO::index_t>& corners = pieces[fin].corners;
        for (std::size_t i = 0; (i < 3) && (corners.size() == 3); ++i) {
            const GEO::index_t a = corners[i];
            const GEO::index_t b = corners[(i + 1) % 3];
            const GEO::index_t c = corners[(i + 2) % 3];
            const std::unordered_map<uint64_t, std::size_t>::const_iterator first  = piece_of_edge.find(get_key(b, a));
            const std::unordered_map<uint64_t, std::size_t>::const_iterator second = piece_of_edge.find(get_key(c, b));
            if ((first == piece_of_edge.end()) || (second == piece_of_edge.end()) || (first->second != second->second) || (first->second == fin)) {
                continue;
            }
            const std::size_t          beside = first->second;
            std::vector<GEO::index_t>& ring   = pieces[beside].corners;
            const std::vector<GEO::index_t>::iterator at = std::ranges::find(ring, b);
            if ((std::ranges::count(ring, b) != 1) || (ring[(static_cast<std::size_t>(at - ring.begin()) + 1) % ring.size()] != a)) {
                continue;
            }
            for (const uint64_t key : {get_key(a, b), get_key(b, c), get_key(c, a), get_key(b, a), get_key(c, b)}) {
                piece_of_edge.erase(key);
            }
            ring.erase(at);
            corners.clear();
            is_changed = true;
            if (ring.size() < 3) {
                ring.clear(); // two triangles on each other: both go
            } else {
                piece_of_edge[get_key(c, a)] = beside;
                if (ring.size() == 3) {
                    triangles.push_back(beside);
                }
            }
        }
    }
    if (is_changed) {
        std::erase_if(pieces, [](const Cut_piece& piece) { return piece.corners.empty(); });
        for (Cut_piece& piece : pieces) {
            std::ranges::rotate(piece.corners, std::ranges::min_element(piece.corners));
        }
    }
}

// A new vertex that every piece passes straight goes: it was a corner of an outline that enclosed nothing. Two pieces that
// pass a vertex along one edge, where others end at it, lose it if the cut put it there: parts that touch along an edge, one
// of them cut. So do two pieces that alone have the vertex, turning or not: what they turn around lies on both of them.
void Cut_pieces::remove_needless()
{
    class Pass
    {
    public:
        std::size_t  piece{0};
        GEO::index_t before{GEO::NO_INDEX};
        GEO::index_t after {GEO::NO_INDEX};
        bool         is_put     {false}; // by the cut
        bool         is_straight{false};
    };
    std::vector<std::vector<Pass>> passes_of(m_walls_mesh.vertices.nb() + m_vertices.get_new_count());
    for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
        for (const GEO::index_t vertex : pieces[piece].corners) {
            passes_of[vertex].push_back(Pass{.piece = piece, .is_put = is_put_in(vertex, pieces[piece].origin)});
        }
    }
    for (GEO::index_t vertex = 0; vertex < passes_of.size(); ++vertex) {
        std::vector<Pass>& passes = passes_of[vertex];
        if (std::ranges::none_of(passes, &Pass::is_put)) {
            continue;
        }
        std::erase_if(passes, [this](const Pass& pass) { return pieces[pass.piece].corners.size() < 3; });
        for (Pass& pass : passes) { // of a piece that meets itself there: not straight
            const std::vector<GEO::index_t>& corners = pieces[pass.piece].corners;
            const std::size_t                i       = static_cast<std::size_t>(std::ranges::find(corners, vertex) - corners.begin());
            pass.before      = corners[(i + corners.size() - 1) % corners.size()];
            pass.after       = corners[(i + 1) % corners.size()];
            pass.is_straight = (corners.size() > 3) && (std::ranges::count(corners, vertex) == 1) && is_straight(pass.before, vertex, pass.after);
        }
        const bool is_straight_in_all = m_vertices.is_new(vertex) && std::ranges::all_of(passes, &Pass::is_straight);
        for (const Pass& pass : passes) {
            const bool has_twin = std::ranges::any_of(passes, [&pass, &passes](const Pass& other) -> bool {
                const bool is_along = pass.is_put && pass.is_straight && other.is_put && other.is_straight;
                return (is_along || (passes.size() == 2)) && (other.piece != pass.piece) && (other.before == pass.after) && (other.after == pass.before);
            });
            if (is_straight_in_all || has_twin) {
                std::erase(pieces[pass.piece].corners, vertex);
            }
        }
    }
    std::erase_if(pieces, [](const Cut_piece& piece) { return piece.corners.size() < 3; });
    for (Cut_piece& piece : pieces) {
        std::ranges::rotate(piece.corners, std::ranges::min_element(piece.corners));
    }
}

// One facet where the outline is one loop; else convex pieces. The vertices that are straight everywhere are left out.
auto Cut_pieces::add_pieces(Cut_outline& outline) -> bool
{
    const auto get_next = [&outline](const GEO::index_t vertex) -> GEO::index_t {
        return std::ranges::lower_bound(outline.edges, vertex, {}, &Cut_edge::first)->second;
    };
    std::vector<Cut_edge> joined; // from a vertex that is kept to the next one
    for (const Cut_edge& edge : outline.edges) {
        GEO::index_t to = edge.second;
        while (is_kept(edge.first) && !is_kept(to)) {
            to = get_next(to);
        }
        if (is_kept(edge.first) && (to != edge.first)) {
            joined.emplace_back(edge.first, to);
        }
    }
    std::ranges::sort(joined);
    // An edge and its reverse enclose nothing.
    std::vector<Cut_edge> edges;
    bool                  is_loop = true;
    for (const Cut_edge& edge : joined) {
        if (!std::ranges::binary_search(joined, Cut_edge{edge.second, edge.first})) {
            is_loop = is_loop && (edges.empty() || (edges.back().first != edge.first));
            edges.push_back(edge);
        }
    }
    if (edges.size() < 3) {
        return true;
    }
    outline.edges = std::move(edges);
    std::vector<GEO::index_t> corners{outline.edges.front().first};
    for (GEO::index_t vertex = get_next(corners.front()); is_loop && (vertex != corners.front()) && (corners.size() <= outline.edges.size()); vertex = get_next(vertex)) {
        corners.push_back(vertex);
    }
    if (is_loop && (corners.size() == outline.edges.size())) {
        add_piece(outline.origin, std::move(corners), outline.part);
        return true;
    }
    return divide(outline);
}

// An outline with holes, or one that meets itself, as convex pieces over its vertices (doc/erhe/region_2d.md "Triangulation").
auto Cut_pieces::divide(const Cut_outline& outline) -> bool
{
    const glm::dvec3 normal = get_unit_normal(m_walls_mesh, outline.origin);
    if (normal == glm::dvec3{0.0}) {
        return false;
    }
    std::vector<GEO::index_t> vertices;
    for (const Cut_edge& edge : outline.edges) {
        vertices.push_back(edge.first);
    }
    std::ranges::sort(vertices);
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());

    const glm::dvec3 size  = glm::abs(normal);
    const glm::dvec3 side  = ((size.x <= size.y) && (size.x <= size.z)) ? glm::dvec3{1.0, 0.0, 0.0} : ((size.y <= size.z) ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{0.0, 0.0, 1.0});
    const glm::dvec3 right = glm::normalize(glm::cross(side, normal));
    const glm::dvec3 up    = glm::cross(normal, right);
    std::vector<glm::dvec2> planar;
    glm::dvec2              low {std::numeric_limits<double>::max()};
    glm::dvec2              high{std::numeric_limits<double>::lowest()};
    double                  reach = 0.0;
    for (const GEO::index_t vertex : vertices) {
        const glm::dvec3 place = m_vertices.get_position(vertex);
        planar.emplace_back(glm::dot(place, right), glm::dot(place, up));
        low   = glm::min(low, planar.back());
        high  = glm::max(high, planar.back());
        reach = std::max({reach, std::abs(place.x), std::abs(place.y), std::abs(place.z)});
    }
    const double extent = std::max(high.x - low.x, high.y - low.y);
    if (!(extent > 0.0)) {
        return false;
    }
    int exponent = 0;
    static_cast<void>(std::frexp(c_planar_extent / extent, &exponent));
    const double              units = std::ldexp(1.0, exponent - 1);
    std::vector<Region_point> points;
    for (const glm::dvec2& place : planar) {
        points.push_back(Region_point{.x = static_cast<int64_t>(std::llround((place.x - low.x) * units)), .y = static_cast<int64_t>(std::llround((place.y - low.y) * units))});
    }
    std::vector<Region_point> places = points;
    std::ranges::sort(places);
    if (std::ranges::adjacent_find(places) != places.end()) {
        return false;
    }
    const auto get_point = [&vertices](const GEO::index_t vertex) -> uint32_t {
        return static_cast<uint32_t>(std::ranges::lower_bound(vertices, vertex) - vertices.begin());
    };
    std::vector<Planar_edge> edges;
    for (const Cut_edge& edge : outline.edges) {
        edges.emplace_back(get_point(edge.first), get_point(edge.second));
    }
    std::ranges::sort(edges);
    std::vector<Region_triangle> triangles;
    if (!triangulate_planar(points, edges, triangles)) {
        return false;
    }
    Planar_half_edges half_edges{triangles};
    half_edges.join_convex(points, c_least_height_steps * static_cast<double>(std::numeric_limits<float>::epsilon()) * reach * units);
    for (uint32_t h = 0, end = static_cast<uint32_t>(half_edges.next.size()); h < end; ++h) {
        std::vector<GEO::index_t> corners;
        for (uint32_t i = h; !half_edges.is_gone[i]; i = half_edges.next[i]) {
            half_edges.is_gone[i] = true;
            corners.push_back(vertices[half_edges.origin[i]]);
        }
        add_piece(outline.origin, std::move(corners), outline.part);
    }
    return true;
}

// A piece that faces the other way than its facet is a surface turned over.
auto Cut_pieces::is_facing_as_origin(const Cut_piece& piece) const -> bool
{
    glm::dvec3       area{0.0};
    const glm::dvec3 first = m_vertices.get_position(piece.corners.front());
    for (std::size_t i = 1; (i + 1) < piece.corners.size(); ++i) {
        area += glm::cross(m_vertices.get_position(piece.corners[i]) - first, m_vertices.get_position(piece.corners[i + 1]) - first);
    }
    return glm::dot(area, get_unit_normal(m_walls_mesh, piece.origin)) > 0.0;
}

// Writes the pieces as a mesh, with what the walls hold: attributes by the sources of each element.
class Cut_rebuild : public Geometry_operation
{
public:
    Cut_rebuild(const Geometry& walls, Geometry& destination, const Cut_vertices& vertices, const std::vector<bool>& is_solid, const double weld_distance)
        : Geometry_operation{walls, destination}
        , m_vertices        {vertices}
        , m_is_solid        {is_solid}
        , m_weld_distance   {weld_distance}
    {
    }

    void build(std::span<const Cut_piece> pieces, std::vector<GEO::index_t>& out_facet_origins, std::vector<GEO::index_t>& out_corner_origins);

private:
    void make_vertices(std::span<const Cut_piece> pieces);
    void make_facet(const Cut_piece& piece);
    void read_origin(GEO::index_t origin);
    void add_fitted_corner(GEO::index_t corner, GEO::index_t vertex);
    void carry_attributes();
    void carry_sharpness(std::span<const Cut_piece> pieces);

    const Cut_vertices&       m_vertices;
    const std::vector<bool>&  m_is_solid;
    double                    m_weld_distance;
    std::vector<GEO::index_t> m_written;         // by vertex of the result: in the destination
    std::vector<bool>         m_has_sources;     // by vertex of the destination
    std::vector<GEO::index_t> m_vertex_origins;  // by element of the destination: the one of the walls it is, or NO_INDEX
    std::vector<GEO::index_t> m_facet_origins;
    std::vector<GEO::index_t> m_corner_origins;
    std::vector<GEO::index_t> m_vertex_heaviest; // by element of the destination: the one of the walls it has most of
    std::vector<GEO::index_t> m_corner_heaviest;
    GEO::index_t              m_origin{GEO::NO_INDEX}; // the facet of the walls that the next three are of
    std::vector<GEO::vec3f>   m_polygon;
    GEO::vec3f                m_normal{0.0f, 0.0f, 0.0f};
    std::vector<float>        m_weights;
};

// The vertices of the walls keep their order; one that the cut left without a facet goes. The new ones follow.
void Cut_rebuild::make_vertices(const std::span<const Cut_piece> pieces)
{
    const GEO::index_t walls_vertex_count = source_mesh.vertices.nb();
    std::vector<bool>  is_used (walls_vertex_count + m_vertices.get_new_count(), false);
    std::vector<bool>  was_used(walls_vertex_count, false);
    for (const GEO::index_t corner : source_mesh.facet_corners) {
        was_used[source_mesh.facet_corners.vertex(corner)] = true;
    }
    for (const Cut_piece& piece : pieces) {
        for (const GEO::index_t vertex : piece.corners) {
            is_used[vertex] = true;
        }
    }
    m_written.assign(is_used.size(), GEO::NO_INDEX);
    for (GEO::index_t vertex = 0; vertex < is_used.size(); ++vertex) {
        if (is_used[vertex] || ((vertex < walls_vertex_count) && !was_used[vertex])) {
            m_written[vertex] = static_cast<GEO::index_t>(m_vertex_origins.size());
            m_vertex_origins.push_back((vertex < walls_vertex_count) ? vertex : GEO::NO_INDEX);
        }
    }
    m_vertex_heaviest = m_vertex_origins;
    m_has_sources.assign(m_vertex_origins.size(), false);
    if (!m_vertex_origins.empty()) {
        destination_mesh.vertices.create_vertices(static_cast<GEO::index_t>(m_vertex_origins.size()));
    }
    for (GEO::index_t vertex = 0; vertex < m_vertex_origins.size(); ++vertex) {
        if (m_vertex_origins[vertex] != GEO::NO_INDEX) {
            add_vertex_source(vertex, 1.0f, m_vertex_origins[vertex]);
            m_has_sources[vertex] = true;
        }
    }
}

void Cut_rebuild::read_origin(const GEO::index_t origin)
{
    if (origin == m_origin) {
        return;
    }
    m_origin = origin;
    m_polygon.clear();
    for (const GEO::index_t corner : source_mesh.facets.corners(origin)) {
        m_polygon.push_back(get_pointf(source_mesh.vertices, source_mesh.facet_corners.vertex(corner)));
    }
    m_normal = compute_newell_normal(m_polygon);
}

// A corner at a new place in its facet has the mean value weights of that place (doc/erhe/geometry.md "Mean value weights").
void Cut_rebuild::add_fitted_corner(const GEO::index_t corner, const GEO::index_t vertex)
{
    const GEO::index_t first  = source_mesh.facets.corners_begin(m_origin);
    const GEO::index_t written = m_written[vertex];
    compute_precise_mean_value_weights(m_polygon, m_normal, m_vertices.get_place(vertex), m_weights);
    const std::size_t heaviest = static_cast<std::size_t>(std::ranges::max_element(m_weights) - m_weights.begin());
    m_corner_heaviest.push_back(first + static_cast<GEO::index_t>(heaviest));
    for (std::size_t i = 0; i < m_weights.size(); ++i) {
        if (m_weights[i] == 0.0f) {
            continue;
        }
        add_corner_source(corner, m_weights[i], first + static_cast<GEO::index_t>(i));
        if (!m_has_sources[written]) {
            add_vertex_source(written, m_weights[i], source_mesh.facet_corners.vertex(first + static_cast<GEO::index_t>(i)));
        }
    }
    if (!m_has_sources[written]) {
        m_has_sources    [written] = true;
        m_vertex_heaviest[written] = source_mesh.facet_corners.vertex(first + static_cast<GEO::index_t>(heaviest));
    }
}

// A corner at a vertex of its facet is the corner of the facet there; the whole facet so is the facet.
void Cut_rebuild::make_facet(const Cut_piece& piece)
{
    read_origin(piece.origin);
    const GEO::index_t first = source_mesh.facets.corners_begin(piece.origin);
    const GEO::index_t count = source_mesh.facets.nb_vertices(piece.origin);
    const GEO::index_t facet = destination_mesh.facets.create_polygon(static_cast<GEO::index_t>(piece.corners.size()));
    add_facet_source(facet, 1.0f, piece.origin);
    m_facet_origins.push_back(piece.origin);

    // Of two vertices of the walls in one place, as parts that touch have them, the cut keeps one.
    const auto is_at = [this](const GEO::index_t vertex, const GEO::index_t corner) -> bool {
        const GEO::index_t own = source_mesh.facet_corners.vertex(corner);
        return (vertex == own) || (!m_vertices.is_new(vertex) && (m_vertices.get_position(vertex) == m_vertices.get_position(own)));
    };
    // The corners in the order of the facet, where the piece has its first vertex.
    std::size_t start = 0;
    for (std::size_t i = 0; i < piece.corners.size(); ++i) {
        if (is_at(piece.corners[i], first)) {
            start = i;
        }
    }
    for (GEO::index_t i = 0, end = static_cast<GEO::index_t>(piece.corners.size()); i < end; ++i) {
        const GEO::index_t vertex = piece.corners[(start + i) % piece.corners.size()];
        const GEO::index_t corner = destination_mesh.facets.corner(facet, i);
        destination_mesh.facets.set_vertex(facet, i, m_written[vertex]);
        GEO::index_t origin = GEO::NO_INDEX;
        for (GEO::index_t k = 0; (k < count) && (origin == GEO::NO_INDEX); ++k) {
            origin = is_at(vertex, first + k) ? (first + k) : GEO::NO_INDEX;
        }
        m_corner_origins.push_back(origin);
        if (origin != GEO::NO_INDEX) {
            add_corner_source(corner, 1.0f, origin);
            m_corner_heaviest.push_back(origin);
        } else {
            add_fitted_corner(corner, vertex);
        }
    }
}

// What one element of the walls gives is a copy of all it holds; what is fitted has of the unknown attributes those of its heaviest source.
void Cut_rebuild::carry_attributes()
{
    using surface::Carried_attributes;
    surface::carry_attributes(source_mesh.vertices     .attributes(), destination_mesh.vertices     .attributes(), m_vertex_heaviest, Carried_attributes::unknown);
    surface::carry_attributes(source_mesh.facet_corners.attributes(), destination_mesh.facet_corners.attributes(), m_corner_heaviest, Carried_attributes::unknown);
    surface::carry_attributes(source_mesh.vertices     .attributes(), destination_mesh.vertices     .attributes(), m_vertex_origins,  Carried_attributes::all);
    surface::carry_attributes(source_mesh.facets       .attributes(), destination_mesh.facets       .attributes(), m_facet_origins,   Carried_attributes::all);
    surface::carry_attributes(source_mesh.facet_corners.attributes(), destination_mesh.facet_corners.attributes(), m_corner_origins,  Carried_attributes::all);
}

// An edge of a piece of the solid that lies on an edge of its facet has the sharpness of that edge.
void Cut_rebuild::carry_sharpness(const std::span<const Cut_piece> pieces)
{
    const Attribute_present<float>& sharpness = source.get_attributes().edge_sharpness;
    for (const Cut_piece& piece : pieces) {
        if (!m_is_solid[piece.origin]) {
            continue;
        }
        for (const GEO::index_t corner : source_mesh.facets.corners(piece.origin)) {
            const GEO::index_t         edge  = source.get_corner_edge(corner);
            const std::optional<float> value = (edge != GEO::NO_EDGE) ? sharpness.try_get(edge) : std::nullopt;
            if (!value.has_value()) {
                continue;
            }
            const glm::dvec3 a     = get_position(source_mesh, source_mesh.edges.vertex(edge, 0));
            const glm::dvec3 along = get_position(source_mesh, source_mesh.edges.vertex(edge, 1)) - a;
            const auto is_on_edge = [this, &a, &along](const GEO::index_t vertex) -> bool {
                const glm::dvec3 offset = m_vertices.get_position(vertex) - a;
                const double     share  = glm::dot(offset, along) / glm::dot(along, along);
                return !(glm::length(offset - (share * along)) > m_weld_distance) && !(glm::length(offset) > (glm::length(along) + m_weld_distance)) && !(glm::length(offset - along) > (glm::length(along) + m_weld_distance));
            };
            for (std::size_t i = 0; i < piece.corners.size(); ++i) {
                const GEO::index_t from = piece.corners[i];
                const GEO::index_t to   = piece.corners[(i + 1) % piece.corners.size()];
                if (is_on_edge(from) && is_on_edge(to)) {
                    destination.set_edge_sharpness(m_written[from], m_written[to], value.value());
                }
            }
        }
    }
}

void Cut_rebuild::build(const std::span<const Cut_piece> pieces, std::vector<GEO::index_t>& out_facet_origins, std::vector<GEO::index_t>& out_corner_origins)
{
    make_vertices(pieces);
    for (const Cut_piece& piece : pieces) {
        make_facet(piece);
    }
    interpolate_mesh_attributes();
    carry_attributes();
    for (GEO::index_t vertex = 0; vertex < m_written.size(); ++vertex) {
        if (m_written[vertex] != GEO::NO_INDEX) {
            set_pointf(destination_mesh.vertices, m_written[vertex], m_vertices.get_place(vertex));
        }
    }
    destination.process({.flags = structural_post_process_flags});
    carry_sharpness(pieces);
    out_facet_origins  = std::move(m_facet_origins);
    out_corner_origins = std::move(m_corner_origins);
}

} // anonymous namespace

auto rebuild_cut(
    const Geometry&            walls,
    const GEO::Mesh&           cut_mesh,
    const Cut_facets&          facets,
    const double               weld_distance,
    Geometry&                  destination,
    std::vector<GEO::index_t>& out_facet_origins,
    std::vector<GEO::index_t>& out_corner_origins,
    GEO::index_t&              out_fault_origin
) -> bool
{
    const Cut_vertices vertices{walls.get_mesh(), cut_mesh, weld_distance};
    Cut_pieces         pieces{walls.get_mesh(), vertices, weld_distance};
    if (!pieces.build(cut_mesh, facets)) {
        out_fault_origin = pieces.fault_origin;
        return false;
    }
    Cut_rebuild rebuild{walls, destination, vertices, facets.is_solid, weld_distance};
    rebuild.build(pieces.pieces, out_facet_origins, out_corner_origins);
    return true;
}

} // namespace erhe::geometry::operation
