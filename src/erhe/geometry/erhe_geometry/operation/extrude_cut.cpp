#include "erhe_geometry/operation/extrude_cut.hpp"
#include "erhe_geometry/operation/extrude_reach.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_surface_intersection.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <mutex>
#include <numeric>
#include <span>
#include <string>
#include <utility>

namespace erhe::geometry::operation {

using surface::get_next_corner;
using surface::get_position;
using surface::get_unit_normal;

namespace {

constexpr GEO::index_t c_max_volume_operands = 31;     // geogram has 32 operands, and the solid is one
constexpr double       c_dependent_plane     = 1.0e-3; // the sine under which a plane adds nothing to those a move holds
constexpr double       c_straight_sine       = 1.0e-3; // the sine of the turn under which a corner gives geogram no triangle of its own
constexpr double       c_leftover            = 10.0;   // weld distances: what the cut makes closer than this it has failed to join
constexpr int          c_most_cells          = 64;     // of the grid that a facet is listed in; one in more is looked at in every search

// The least move that has dot(normal, move) = amount for every plane given.
class Least_move
{
public:
    void add(const glm::dvec3& normal, const double amount)
    {
        glm::dvec3 rest       = normal;
        double     rest_amount = amount;
        for (std::size_t i = 0; i < m_count; ++i) {
            const double along = glm::dot(rest, m_normals[i]);
            rest        -= along * m_normals[i];
            rest_amount -= along * m_amounts[i];
        }
        const double length = glm::length(rest);
        if ((m_count < m_normals.size()) && (length > c_dependent_plane)) {
            m_normals[m_count] = rest / length;
            m_amounts[m_count] = rest_amount / length;
            move += m_amounts[m_count] * m_normals[m_count];
            ++m_count;
        }
    }

    glm::dvec3 move{0.0};

private:
    std::array<glm::dvec3, 3> m_normals{};
    std::array<double, 3>     m_amounts{};
    std::size_t               m_count{0};
};

// An edge of a facet that moves in whose other facet moves out with it: both have a wall there in no mesh.
class Cut_joint
{
public:
    GEO::index_t corner_a{GEO::NO_INDEX}; // of the facet that moves in, as corner_b
    GEO::index_t corner_b{GEO::NO_INDEX};
    GEO::index_t operand {0};
};

// A facet as it is given to the intersection: of the solid, of a swept volume, or the cap, which is of both.
class Cut_polygon
{
public:
    GEO::index_t first_vertex  {0}; // in the ring
    GEO::index_t vertex_count  {0};
    GEO::index_t first_triangle{0};
    GEO::index_t triangle_count{0};
    GEO::index_t volume        {0}; // the swept volume it is of, 0: none
    GEO::index_t facet         {GEO::NO_INDEX}; // of the source
    bool         is_solid      {false};
};

// Where the solid, or a swept volume, goes through itself or lies on itself.
class Cut_crossing
{
public:
    GEO::index_t facet    {GEO::NO_INDEX}; // of the source; none: no crossing
    bool         is_volume{false};         // of a swept volume, not of the solid
};

// The solid and the swept volumes as the triangles of one mesh (doc/erhe/geometry.md "Extrude cut").
class Cut_operands
{
public:
    Cut_operands(const Extrude_cut_input& input, const double weld_distance)
        : m_input        {input}
        , m_source_mesh  {input.source.get_mesh()}
        , m_walls_mesh   {input.walls.get_mesh()}
        , m_weld_distance{weld_distance}
        , m_grid         {input.walls.get_mesh(), weld_distance}
    {
        find_volumes();
        find_parts();
        share_operands();
        find_joints();
        lean_walls();
    }

    [[nodiscard]] auto get_volume_operand_count() const -> GEO::index_t { return m_operand_count; }
    [[nodiscard]] auto get_expression() const -> std::string;
    [[nodiscard]] auto get_solid_facets() const -> std::vector<bool>; // by facet of the walls
    [[nodiscard]] auto find_inside_out() const -> GEO::index_t;       // a facet of the source that moves in with no solid behind it
    [[nodiscard]] auto find_crossing() -> Cut_crossing;               // after write()
    [[nodiscard]] auto get_kept_facets() const -> std::vector<bool>;  // by facet of the walls: of a part that no swept volume can meet
    void write(GEO::Mesh& out_mesh);                                  // the parts that a swept volume can meet, and the volumes

private:
    enum class Space : unsigned int { source = 0, walls, volume };

    [[nodiscard]] auto is_inward(const GEO::index_t facet) const -> bool { return m_operand_of_facet[facet] != 0; }
    [[nodiscard]] auto is_wall_on_neighbour(const Extrude_wall& wall, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_leant_on(const Extrude_wall& wall, GEO::index_t facet) const -> bool;
    [[nodiscard]] auto lies_on(std::span<const glm::dvec3> convex, std::span<const glm::dvec3> polygon, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_wall_on_facet(GEO::index_t wall_facet, GEO::index_t facet, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_solid(const GEO::index_t walls_facet) const -> bool { return !is_inward(get_taken(walls_facet)); }
    [[nodiscard]] auto get_joint_normal(const Cut_joint& joint) const -> glm::dvec3;
    [[nodiscard]] auto get_vertex(Space space, GEO::index_t vertex) -> GEO::index_t;

    [[nodiscard]] auto get_taken(const GEO::index_t walls_facet) const -> GEO::index_t // the facet of the source that a facet of the walls is, or is the wall of
    {
        const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
        return (walls_facet < source_facet_count) ? walls_facet : m_input.detached.walls[walls_facet - source_facet_count].detached_facet;
    }
    [[nodiscard]] auto is_met(const GEO::index_t walls_facet) const -> bool { return m_is_part_met[m_part_of_facet[get_taken(walls_facet)]]; }
    [[nodiscard]] auto goes_through(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool;
    [[nodiscard]] auto lies_on_apart(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool;

    void find_volumes();
    void find_parts();
    void share_operands();
    void find_joints();
    void lean_walls();
    void write_facets(GEO::Mesh& io_mesh);
    void add_triangle(GEO::index_t a, GEO::index_t b, GEO::index_t c, GEO::index_t operands, GEO::index_t origin, GEO::index_t part);
    void add_facet(const GEO::Mesh& mesh, GEO::index_t facet, Space space, GEO::index_t operands, GEO::index_t origin, GEO::index_t volume);
    void add_joint(const Cut_joint& joint);

    const Extrude_cut_input&  m_input;
    const GEO::Mesh&          m_source_mesh;
    const GEO::Mesh&          m_walls_mesh;
    double                    m_weld_distance;
    std::vector<GEO::index_t> m_operand_of_facet; // by facet of the source: 0 for one that does not move in
    std::vector<GEO::index_t> m_volume_of_facet;  // by facet of the source: the swept volume it is of, 0 for one that does not move in
    GEO::index_t              m_volume_count{0};
    std::vector<GEO::index_t> m_part_of_facet;    // by facet of the source: the part it is of, the facets joined by edges
    std::vector<bool>         m_is_part_met;      // by part: a swept volume can meet it
    Facet_grid                m_grid;             // of the walls
    std::vector<Cut_polygon>  m_polygons;         // the facets written
    std::vector<GEO::index_t> m_ring;             // their vertices, of the mesh written
    std::vector<glm::dvec3>   m_normals;          // of find_crossing(): by triangle written
    GEO::index_t              m_operand_count{0}; // of swept volumes
    std::vector<Cut_joint>    m_joints;
    std::vector<glm::dvec3>   m_volume_places;    // by vertex of the walls: where a swept volume has it

    std::array<std::vector<GEO::index_t>, 3> m_vertex_of; // by space and vertex: of the mesh written
    std::vector<glm::dvec3>                  m_places;
    std::vector<GEO::index_t>                m_triangles;
    std::vector<GEO::index_t>                m_operands;
    std::vector<GEO::index_t>                m_origins;
    std::vector<GEO::index_t>                m_parts;
    mutable std::array<std::vector<glm::dvec2>, 3> m_planar; // scratch of lies_on()
    mutable std::vector<glm::dvec3>          m_scratch_places;
    std::vector<glm::dvec2>                  m_points;    // scratch of triangulate_facet()
    std::vector<GEO::index_t>                m_ear_ring;
    mutable std::vector<glm::dvec2>          m_lean_points; // scratch of is_wall_on_facet()
    mutable std::vector<GEO::index_t>        m_lean_ring;
    mutable std::vector<GEO::index_t>        m_lean_corners;
    std::vector<GEO::index_t>                m_corners;
};

// One volume for the facets that move in joined: those that share a moved vertex.
void Cut_operands::find_volumes()
{
    std::vector<GEO::index_t> parent(m_walls_mesh.vertices.nb());
    std::iota(parent.begin(), parent.end(), GEO::index_t{0});
    const auto find = [&parent](GEO::index_t vertex) -> GEO::index_t {
        while (parent[vertex] != vertex) {
            parent[vertex] = parent[parent[vertex]];
            vertex         = parent[vertex];
        }
        return vertex;
    };
    for (const GEO::index_t facet : m_input.inward_facets) {
        const GEO::index_t first = find(m_walls_mesh.facets.vertex(facet, 0));
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
            parent[find(m_walls_mesh.facet_corners.vertex(corner))] = first;
        }
    }
    std::vector<GEO::index_t> volume_of_root(parent.size(), 0);
    m_operand_of_facet.assign(m_source_mesh.facets.nb(), 0);
    for (const GEO::index_t facet : m_input.inward_facets) {
        GEO::index_t& volume = volume_of_root[find(m_walls_mesh.facets.vertex(facet, 0))];
        if (volume == 0) {
            volume = ++m_operand_count;
        }
        m_operand_of_facet[facet] = volume;
    }
    m_volume_of_facet = m_operand_of_facet;
    m_volume_count    = m_operand_count;
}

// A part is the facets of the source joined by edges. A swept volume can meet the parts whose box meets its box: those
// are the solid of the cut, and the others stay as they are. The solid of a part is its facets that do not move in,
// where the walls have them, and the walls of those that move out.
void Cut_operands::find_parts()
{
    class Box
    {
    public:
        glm::dvec3 low {std::numeric_limits<double>::max()};
        glm::dvec3 high{std::numeric_limits<double>::lowest()};
    };
    const GEO::index_t        source_facet_count = m_source_mesh.facets.nb();
    std::vector<GEO::index_t> parent(source_facet_count);
    std::iota(parent.begin(), parent.end(), GEO::index_t{0});
    const auto find = [&parent](GEO::index_t facet) -> GEO::index_t {
        while (parent[facet] != facet) {
            parent[facet] = parent[parent[facet]];
            facet         = parent[facet];
        }
        return facet;
    };
    for (GEO::index_t edge = 0, end = m_source_mesh.edges.nb(); edge < end; ++edge) {
        const std::span<const GEO::index_t> facets = m_input.source.get_edge_facets(edge);
        for (std::size_t i = 1; i < facets.size(); ++i) {
            parent[find(facets[i])] = find(facets[0]);
        }
    }
    std::vector<GEO::index_t> part_of_root(source_facet_count, GEO::NO_INDEX);
    GEO::index_t              part_count = 0;
    m_part_of_facet.resize(source_facet_count);
    for (const GEO::index_t facet : m_source_mesh.facets) {
        GEO::index_t& part = part_of_root[find(facet)];
        if (part == GEO::NO_INDEX) {
            part = part_count++;
        }
        m_part_of_facet[facet] = part;
    }
    m_is_part_met.assign(part_count, false);
    for (const GEO::index_t facet : m_input.inward_facets) {
        m_is_part_met[m_part_of_facet[facet]] = true;
    }
    if (part_count == 1) {
        return;
    }
    // Each volume in a frame of its own, in which its box is tight: the direction its facets face, and their longest edge.
    std::vector<glm::dvec3> facing (m_operand_count, glm::dvec3{0.0});
    std::vector<glm::dvec3> longest(m_operand_count, glm::dvec3{0.0});
    for (const GEO::index_t facet : m_input.inward_facets) {
        const GEO::index_t volume = m_operand_of_facet[facet] - 1;
        facing[volume] += surface::get_vector_area(m_source_mesh, facet);
        for (const GEO::index_t corner : m_source_mesh.facets.corners(facet)) {
            const glm::dvec3 along = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(get_next_corner(m_source_mesh, facet, corner))) - get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner));
            if (glm::length(along) > glm::length(longest[volume])) {
                longest[volume] = along;
            }
        }
    }
    const auto add = [this](Box& box, const glm::dmat3& frame, const GEO::Mesh& mesh, const GEO::index_t facet) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const glm::dvec3 place = frame * get_position(mesh, mesh.facet_corners.vertex(corner));
            box.low  = glm::min(box.low,  place - glm::dvec3{m_weld_distance});
            box.high = glm::max(box.high, place + glm::dvec3{m_weld_distance});
        }
    };
    std::vector<Box> parts(part_count);
    for (GEO::index_t volume = 0; volume < m_operand_count; ++volume) {
        glm::dmat3       frame{1.0};
        const glm::dvec3 across = glm::cross(facing[volume], longest[volume]);
        if (glm::length(across) > 0.0) {
            const glm::dvec3 normal = glm::normalize(facing[volume]);
            const glm::dvec3 side   = glm::normalize(across);
            frame = glm::transpose(glm::dmat3{normal, side, glm::cross(normal, side)});
        }
        Box box;
        parts.assign(part_count, Box{});
        for (const GEO::index_t facet : m_walls_mesh.facets) {
            const GEO::index_t taken = get_taken(facet);
            if (!is_inward(taken)) {
                add(parts[m_part_of_facet[taken]], frame, m_walls_mesh, facet);
            } else if ((m_operand_of_facet[taken] - 1) == volume) {
                add(box, frame, m_walls_mesh, facet);
                if (facet == taken) {
                    add(box, frame, m_source_mesh, facet); // the cap
                }
            }
        }
        for (GEO::index_t part = 0; part < part_count; ++part) {
            m_is_part_met[part] = m_is_part_met[part] || (glm::all(glm::lessThanEqual(parts[part].low, box.high)) && glm::all(glm::lessThanEqual(box.low, parts[part].high)));
        }
    }
}

// Volumes whose boxes are apart share an operand: within one operand geogram counts the inside by parity.
void Cut_operands::share_operands()
{
    class Volume_box
    {
    public:
        glm::dvec3   min{std::numeric_limits<double>::max()};
        glm::dvec3   max{std::numeric_limits<double>::lowest()};
        GEO::index_t operand{0};
    };
    const glm::dmat3        frame = get_edge_frame(m_source_mesh); // pits of a turned solid have tight boxes in it
    std::vector<Volume_box> boxes(m_operand_count);
    for (const GEO::index_t facet : m_input.inward_facets) {
        Volume_box& box = boxes[m_operand_of_facet[facet] - 1];
        for (const GEO::index_t corner : m_source_mesh.facets.corners(facet)) {
            for (const glm::dvec3& place : {frame * get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner)), frame * get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner))}) {
                box.min = glm::min(box.min, place - glm::dvec3{m_weld_distance});
                box.max = glm::max(box.max, place + glm::dvec3{m_weld_distance});
            }
        }
    }
    std::vector<GEO::index_t> order(boxes.size());
    std::iota(order.begin(), order.end(), GEO::index_t{0});
    std::ranges::stable_sort(order, {}, [&boxes](const GEO::index_t volume) { return boxes[volume].min.x; });
    std::vector<GEO::index_t> open; // the volumes that a later one can still meet
    std::vector<bool>         is_taken;
    m_operand_count = 0;
    for (const GEO::index_t volume : order) {
        Volume_box& box = boxes[volume];
        std::erase_if(open, [&boxes, &box](const GEO::index_t other) { return boxes[other].max.x < box.min.x; });
        is_taken.assign(open.size() + 2, false);
        for (const GEO::index_t other : open) {
            const Volume_box& met = boxes[other];
            if (glm::all(glm::lessThanEqual(box.min, met.max)) && glm::all(glm::lessThanEqual(met.min, box.max)) && (met.operand < is_taken.size())) {
                is_taken[met.operand] = true;
            }
        }
        box.operand = 1;
        while (is_taken[box.operand]) {
            ++box.operand;
        }
        m_operand_count = std::max(m_operand_count, box.operand);
        open.push_back(volume);
    }
    for (const GEO::index_t facet : m_input.inward_facets) {
        m_operand_of_facet[facet] = boxes[m_operand_of_facet[facet] - 1].operand;
    }
}

void Cut_operands::find_joints()
{
    for (const GEO::index_t facet : m_input.inward_facets) {
        for (const GEO::index_t corner_a : m_source_mesh.facets.corners(facet)) {
            const GEO::index_t corner_b = get_next_corner(m_source_mesh, facet, corner_a);
            const GEO::index_t edge     = m_input.source.get_edge(m_source_mesh.facet_corners.vertex(corner_a), m_source_mesh.facet_corners.vertex(corner_b));
            if (edge == GEO::NO_EDGE) {
                continue;
            }
            for (const GEO::index_t other : m_input.source.get_edge_facets(edge)) {
                // Joined: the other facet has the moved vertices of this one at the edge.
                const bool is_moving_out = m_input.facets.contains(other) && !is_inward(other);
                if (is_moving_out && surface::is_directed_in_facet(m_walls_mesh, other, m_walls_mesh.facet_corners.vertex(corner_b), m_walls_mesh.facet_corners.vertex(corner_a))) {
                    m_joints.push_back(Cut_joint{.corner_a = corner_a, .corner_b = corner_b, .operand = m_operand_of_facet[facet]});
                }
            }
        }
    }
}

// Whether the wall of a facet that moves in lies on the face beside it, and the normal of that face.
auto Cut_operands::is_wall_on_neighbour(const Extrude_wall& wall, glm::dvec3& out_normal) const -> bool
{
    const GEO::index_t a    = m_source_mesh.facet_corners.vertex(wall.corner_a);
    const GEO::index_t b    = m_source_mesh.facet_corners.vertex(wall.corner_b);
    const GEO::index_t edge = m_input.source.get_edge(a, b);
    if (edge == GEO::NO_EDGE) {
        return false;
    }
    const std::span<const GEO::index_t> edge_facets = m_input.source.get_edge_facets(edge);
    if (edge_facets.size() != 2) {
        return false;
    }
    const GEO::index_t                  beside      = (edge_facets[0] == wall.detached_facet) ? edge_facets[1] : edge_facets[0];
    const glm::dvec3                    wall_normal = get_unit_normal(m_walls_mesh, wall.facet);
    out_normal = get_unit_normal(m_source_mesh, beside);
    if ((beside == wall.detached_facet) || (wall_normal == glm::dvec3{0.0}) || (out_normal == glm::dvec3{0.0})) {
        return false;
    }
    // The face beside runs from b to a, and is on the left of that.
    const glm::dvec3 along       = glm::normalize(get_position(m_source_mesh, a) - get_position(m_source_mesh, b));
    const glm::dvec3 into_beside = glm::cross(out_normal, along);
    const glm::dvec3 down        = get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(wall.corner_a)) - get_position(m_source_mesh, a);
    const double     angle       = get_angle_degrees(wall_normal, out_normal);
    return (std::min(angle, 180.0 - angle) < selection_angle_slack_degrees) && (glm::dot(down, into_beside) > 0.0);
}

// Whether a wall that lies on the facet leans: on a facet of the solid, on a floor of another swept volume, and of two
// walls of two volumes the higher one.
auto Cut_operands::is_leant_on(const Extrude_wall& wall, const GEO::index_t facet) const -> bool
{
    const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
    const GEO::index_t taken              = (facet < source_facet_count) ? facet : m_input.detached.walls[facet - source_facet_count].detached_facet;
    if (!is_inward(taken)) {
        return true;
    }
    return (m_operand_of_facet[taken] != m_operand_of_facet[wall.detached_facet]) && ((facet < source_facet_count) || (facet < wall.facet));
}

// Whether a convex polygon lies on another polygon over more than a line: their planes are one within the weld
// distance where the two overlap. The normal is that of the other polygon.
auto Cut_operands::lies_on(const std::span<const glm::dvec3> convex, const std::span<const glm::dvec3> polygon, glm::dvec3& out_normal) const -> bool
{
    const auto get_area = [](const std::span<const glm::dvec3> corners) -> glm::dvec3 {
        glm::dvec3 twice{0.0};
        for (std::size_t i = 1; (i + 1) < corners.size(); ++i) {
            twice += glm::cross(corners[i] - corners[0], corners[i + 1] - corners[0]);
        }
        return twice;
    };
    const glm::dvec3 convex_area  = get_area(convex);
    const glm::dvec3 polygon_area = get_area(polygon);
    if (!(glm::length(convex_area) > 0.0) || !(glm::length(polygon_area) > 0.0)) {
        return false;
    }
    out_normal = glm::normalize(polygon_area);
    const glm::dvec3 convex_normal = glm::normalize(convex_area);
    const double     angle         = get_angle_degrees(convex_normal, out_normal);
    if (!(std::min(angle, 180.0 - angle) < selection_angle_slack_degrees)) {
        return false;
    }
    // In the plane of the polygon: the polygon cut to the convex one.
    const glm::dvec3 size   = glm::abs(out_normal);
    const glm::dvec3 side   = ((size.x <= size.y) && (size.x <= size.z)) ? glm::dvec3{1.0, 0.0, 0.0} : ((size.y <= size.z) ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{0.0, 0.0, 1.0});
    const glm::dvec3 right  = glm::normalize(glm::cross(side, out_normal));
    const glm::dvec3 up     = glm::cross(out_normal, right);
    const glm::dvec3 origin = polygon[0];
    const auto get_planar_area = [](const std::vector<glm::dvec2>& points) -> double {
        double twice = 0.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const glm::dvec2& a = points[i];
            const glm::dvec2& b = points[(i + 1) % points.size()];
            twice += (a.x * b.y) - (b.x * a.y);
        }
        return 0.5 * twice;
    };
    std::vector<glm::dvec2>& outline = m_planar[0];
    std::vector<glm::dvec2>& cut     = m_planar[1];
    std::vector<glm::dvec2>& next    = m_planar[2];
    outline.clear();
    cut.clear();
    for (const glm::dvec3& place : convex) {
        outline.emplace_back(glm::dot(place - origin, right), glm::dot(place - origin, up));
    }
    for (const glm::dvec3& place : polygon) {
        cut.emplace_back(glm::dot(place - origin, right), glm::dot(place - origin, up));
    }
    if (get_planar_area(outline) < 0.0) {
        std::ranges::reverse(outline);
    }
    double longest = 0.0;
    for (std::size_t i = 0; (i < outline.size()) && !cut.empty(); ++i) {
        const glm::dvec2 from  = outline[i];
        const glm::dvec2 along = outline[(i + 1) % outline.size()] - from;
        const auto get_side = [&from, &along](const glm::dvec2& point) -> double {
            return (along.x * (point.y - from.y)) - (along.y * (point.x - from.x)); // above 0 on the left: inside
        };
        longest = std::max(longest, glm::length(along));
        next.clear();
        for (std::size_t k = 0; k < cut.size(); ++k) {
            const glm::dvec2& a      = cut[k];
            const glm::dvec2& b      = cut[(k + 1) % cut.size()];
            const double      side_a = get_side(a);
            const double      side_b = get_side(b);
            if (side_a >= 0.0) {
                next.push_back(a);
            }
            if (((side_a > 0.0) && (side_b < 0.0)) || ((side_a < 0.0) && (side_b > 0.0))) {
                next.push_back(a + ((side_a / (side_a - side_b)) * (b - a)));
            }
        }
        cut.swap(next);
    }
    if (!(std::abs(get_planar_area(cut)) > (m_weld_distance * longest))) {
        return false;
    }
    const double facing = glm::dot(out_normal, convex_normal);
    for (const glm::dvec2& point : cut) {
        const glm::dvec3 place = origin + (point.x * right) + (point.y * up);
        if (std::abs(glm::dot(convex[0] - place, convex_normal) / facing) > m_weld_distance) {
            return false;
        }
    }
    return true;
}

auto Cut_operands::is_wall_on_facet(const GEO::index_t wall_facet, const GEO::index_t facet, glm::dvec3& out_normal) const -> bool
{
    std::array<glm::dvec3, 4> corners{};
    const GEO::index_t        count = m_walls_mesh.facets.nb_vertices(wall_facet);
    if (count > corners.size()) {
        return false;
    }
    for (GEO::index_t i = 0; i < count; ++i) {
        corners[i] = get_position(m_walls_mesh, m_walls_mesh.facets.vertex(wall_facet, i));
    }
    m_scratch_places.clear();
    for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
        m_scratch_places.push_back(get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner)));
    }
    if (lies_on(std::span<const glm::dvec3>{corners.data(), count}, m_scratch_places, out_normal)) {
        return true;
    }
    if (m_scratch_places.size() == 3) {
        return false;
    }
    // A facet that is not planar is the triangles it is cut as
    m_lean_corners.clear();
    surface::triangulate_facet(m_walls_mesh, facet, m_lean_points, m_lean_ring, m_lean_corners, c_straight_sine);
    for (std::size_t i = 0; (i + 2) < m_lean_corners.size(); i += 3) {
        m_scratch_places.clear();
        for (std::size_t k = 0; k < 3; ++k) {
            m_scratch_places.push_back(get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(m_lean_corners[i + k])));
        }
        if (lies_on(std::span<const glm::dvec3>{corners.data(), count}, m_scratch_places, out_normal)) {
            return true;
        }
    }
    return false;
}

// Of the wall that the facet which moves out has at the joint, out of what it sweeps.
auto Cut_operands::get_joint_normal(const Cut_joint& joint) const -> glm::dvec3
{
    const glm::dvec3 a     = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(joint.corner_a));
    const glm::dvec3 b     = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(joint.corner_b));
    const glm::dvec3 moved = get_position(m_walls_mesh,  m_walls_mesh .facet_corners.vertex(joint.corner_a));
    const glm::dvec3 area  = glm::cross(a - b, moved - b);
    return (glm::length(area) > 0.0) ? glm::normalize(area) : glm::dvec3{0.0};
}

// A wall that lies on the face beside it leans out of the solid through that face, so that the floor alone cuts the face.
void Cut_operands::lean_walls()
{
    const double            margin = c_cut_margin * m_weld_distance;
    std::vector<Least_move> moves(m_walls_mesh.vertices.nb());
    std::vector<bool>       is_leaning(m_walls_mesh.vertices.nb(), false);
    m_volume_places.resize(m_walls_mesh.vertices.nb());
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        m_volume_places[vertex] = get_position(m_walls_mesh, vertex);
    }
    // A moved vertex stays in the planes of its floors, then in those of the walls that stay as they are.
    for (const GEO::index_t facet : m_input.inward_facets) {
        const glm::dvec3 normal = get_unit_normal(m_walls_mesh, facet);
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
            moves[m_walls_mesh.facet_corners.vertex(corner)].add(normal, 0.0);
        }
    }
    std::vector<std::pair<GEO::index_t, glm::dvec3>> leans; // moved vertex, the normal of the face to lean out of
    std::vector<GEO::index_t>                        near_facets;
    std::vector<glm::dvec3>                          wall_leans;
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!is_inward(wall.detached_facet)) {
            continue;
        }
        glm::dvec3 beside_normal{0.0};
        bool       is_leaning = is_wall_on_neighbour(wall, beside_normal);
        if (is_leaning) {
            for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
                leans.emplace_back(m_walls_mesh.facet_corners.vertex(corner), beside_normal);
            }
        } else {
            // On a face elsewhere: a side of a pocket in the plane of a side of the tunnel it opens into, or of another pit.
            glm::dvec3 low {std::numeric_limits<double>::max()};
            glm::dvec3 high{std::numeric_limits<double>::lowest()};
            for (const GEO::index_t corner : m_walls_mesh.facets.corners(wall.facet)) {
                low  = glm::min(low,  get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner)));
                high = glm::max(high, get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner)));
            }
            m_grid.find(low, high, near_facets);
            std::ranges::sort(near_facets);
            // Through a face with air behind the wall the volume has to come out; a face that the wall goes on from gives way to it.
            const glm::dvec3 wall_normal = get_unit_normal(m_walls_mesh, wall.facet);
            wall_leans.clear();
            bool has_back = false;
            for (const GEO::index_t facet : near_facets) {
                glm::dvec3 normal{0.0};
                if (is_leant_on(wall, facet) && is_wall_on_facet(wall.facet, facet, normal)) {
                    wall_leans.push_back(normal);
                    has_back = has_back || (glm::dot(normal, wall_normal) < 0.0);
                }
            }
            for (const glm::dvec3& normal : wall_leans) {
                if (!has_back || (glm::dot(normal, wall_normal) < 0.0)) {
                    is_leaning = true;
                    for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
                        leans.emplace_back(m_walls_mesh.facet_corners.vertex(corner), normal);
                    }
                }
            }
        }
        if (!is_leaning) {
            for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
                moves[m_walls_mesh.facet_corners.vertex(corner)].add(get_unit_normal(m_walls_mesh, wall.facet), 0.0);
            }
        }
    }
    for (const Cut_joint& joint : m_joints) {
        const glm::dvec3 normal = get_joint_normal(joint);
        for (const GEO::index_t corner : {joint.corner_a, joint.corner_b}) {
            leans.emplace_back(m_walls_mesh.facet_corners.vertex(corner), normal);
        }
    }
    for (const std::pair<GEO::index_t, glm::dvec3>& lean : leans) {
        moves[lean.first].add(lean.second, margin);
        is_leaning[lean.first] = true;
    }
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        if (is_leaning[vertex]) {
            m_volume_places[vertex] += moves[vertex].move;
        }
    }
}

auto Cut_operands::get_expression() const -> std::string
{
    std::string expression = "x0-(x1";
    for (GEO::index_t operand = 2; operand <= m_operand_count; ++operand) {
        expression += "+x" + std::to_string(operand);
    }
    return expression + ")";
}

auto Cut_operands::get_solid_facets() const -> std::vector<bool>
{
    std::vector<bool> solid(m_walls_mesh.facets.nb(), false);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        solid[facet] = is_solid(facet);
    }
    return solid;
}

auto Cut_operands::get_kept_facets() const -> std::vector<bool>
{
    std::vector<bool> kept(m_walls_mesh.facets.nb(), false);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        kept[facet] = !is_met(facet);
    }
    return kept;
}

auto Cut_operands::get_vertex(const Space space, const GEO::index_t vertex) -> GEO::index_t
{
    GEO::index_t& written = m_vertex_of[static_cast<std::size_t>(space)][vertex];
    if (written == GEO::NO_INDEX) {
        written = static_cast<GEO::index_t>(m_places.size());
        m_places.push_back((space == Space::source) ? get_position(m_source_mesh, vertex) : ((space == Space::walls) ? get_position(m_walls_mesh, vertex) : m_volume_places[vertex]));
    }
    return written;
}

void Cut_operands::add_triangle(const GEO::index_t a, const GEO::index_t b, const GEO::index_t c, const GEO::index_t operands, const GEO::index_t origin, const GEO::index_t part)
{
    m_triangles.insert(m_triangles.end(), {a, b, c});
    m_operands.push_back(operands);
    m_origins.push_back(origin);
    m_parts.push_back(part);
}

// The facet of a swept volume faces out of it: the other way than the walls mesh has it.
void Cut_operands::add_facet(const GEO::Mesh& mesh, const GEO::index_t facet, const Space space, const GEO::index_t operands, const GEO::index_t origin, const GEO::index_t volume)
{
    m_corners.clear();
    surface::triangulate_facet(mesh, facet, m_points, m_ear_ring, m_corners, c_straight_sine);
    const bool is_reversed = (space == Space::volume);
    m_polygons.push_back(
        Cut_polygon{
            .first_vertex   = static_cast<GEO::index_t>(m_ring.size()),
            .vertex_count   = mesh.facets.nb_vertices(facet),
            .first_triangle = static_cast<GEO::index_t>(m_operands.size()),
            .triangle_count = static_cast<GEO::index_t>(m_corners.size() / 3),
            .volume         = volume,
            .facet          = get_taken(facet),
            .is_solid       = (operands & 1u) != 0
        }
    );
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        m_ring.push_back(get_vertex(space, mesh.facet_corners.vertex(corner)));
    }
    // The pieces of a facet that is not planar stay on the triangles given: each triangle is a part of its own.
    const glm::dvec3 normal    = get_unit_normal(mesh, facet);
    const glm::dvec3 first     = get_position(mesh, mesh.facets.vertex(facet, 0));
    bool             is_planar = true;
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        is_planar = is_planar && !(std::abs(glm::dot(get_position(mesh, mesh.facet_corners.vertex(corner)) - first, normal)) > m_weld_distance);
    }
    for (std::size_t i = 0; (i + 2) < m_corners.size(); i += 3) {
        const GEO::index_t a = get_vertex(space, mesh.facet_corners.vertex(m_corners[i]));
        const GEO::index_t b = get_vertex(space, mesh.facet_corners.vertex(m_corners[i + 1]));
        const GEO::index_t c = get_vertex(space, mesh.facet_corners.vertex(m_corners[i + 2]));
        add_triangle(is_reversed ? b : a, is_reversed ? a : b, c, operands, origin, is_planar ? 0 : (1 + static_cast<GEO::index_t>(i / 3)));
    }
}

// The wall that the facet which moves out would have alone, and the same wall of the swept volume, which leans.
void Cut_operands::add_joint(const Cut_joint& joint)
{
    const GEO::index_t a       = get_vertex(Space::source, m_source_mesh.facet_corners.vertex(joint.corner_a));
    const GEO::index_t b       = get_vertex(Space::source, m_source_mesh.facet_corners.vertex(joint.corner_b));
    const GEO::index_t moved_a = m_walls_mesh.facet_corners.vertex(joint.corner_a);
    const GEO::index_t moved_b = m_walls_mesh.facet_corners.vertex(joint.corner_b);
    for (const Space space : {Space::walls, Space::volume}) {
        const GEO::index_t operands = (space == Space::walls) ? GEO::index_t{1} : (GEO::index_t{1} << joint.operand);
        const GEO::index_t c        = get_vertex(space, moved_a);
        const GEO::index_t d        = get_vertex(space, moved_b);
        add_triangle(b, a, c, operands, c_cut_no_origin, 0);
        add_triangle(b, c, d, operands, c_cut_no_origin, 0);
    }
}

void Cut_operands::write(GEO::Mesh& out_mesh)
{
    const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
    m_vertex_of[static_cast<std::size_t>(Space::source)].assign(m_source_mesh.vertices.nb(), GEO::NO_INDEX);
    m_vertex_of[static_cast<std::size_t>(Space::walls) ].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    m_vertex_of[static_cast<std::size_t>(Space::volume)].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        const GEO::index_t taken = get_taken(facet);
        if (!is_inward(taken)) {
            if (is_met(facet)) {
                add_facet(m_walls_mesh, facet, Space::walls, 1, facet, 0);
            }
            continue;
        }
        const GEO::index_t operand = GEO::index_t{1} << m_operand_of_facet[taken];
        if (facet < source_facet_count) {
            add_facet(m_source_mesh, facet, Space::source, 1 | operand, c_cut_no_origin, m_volume_of_facet[taken]); // the cap: one facet of both
        }
        add_facet(m_walls_mesh, facet, Space::volume, operand, facet | c_cut_volume_flag, m_volume_of_facet[taken]);
    }
    for (const Cut_joint& joint : m_joints) {
        add_joint(joint);
    }
    out_mesh.clear();
    out_mesh.vertices.set_dimension(3);
    write_facets(out_mesh);
}

// Adds the triangles gathered to the mesh.
void Cut_operands::write_facets(GEO::Mesh& io_mesh)
{
    const GEO::index_t first_vertex = io_mesh.vertices.create_vertices(static_cast<GEO::index_t>(m_places.size()));
    for (std::size_t vertex = 0; vertex < m_places.size(); ++vertex) {
        io_mesh.vertices.point(first_vertex + static_cast<GEO::index_t>(vertex)) = GEO::vec3{m_places[vertex].x, m_places[vertex].y, m_places[vertex].z};
    }
    const GEO::index_t           first_facet = io_mesh.facets.create_triangles(static_cast<GEO::index_t>(m_operands.size()));
    GEO::Attribute<GEO::index_t> operands{io_mesh.facets.attributes(), c_cut_operand_attribute};
    GEO::Attribute<GEO::index_t> origins {io_mesh.facets.attributes(), c_cut_origin_attribute};
    GEO::Attribute<GEO::index_t> parts   {io_mesh.facets.attributes(), c_cut_part_attribute};
    for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(m_operands.size()); facet < end; ++facet) {
        for (GEO::index_t i = 0; i < 3; ++i) {
            io_mesh.facets.set_vertex(first_facet + facet, i, first_vertex + m_triangles[(3 * facet) + i]);
        }
        operands[first_facet + facet] = m_operands[facet];
        origins [first_facet + facet] = m_origins [facet];
        parts   [first_facet + facet] = m_parts   [facet];
    }
}

// Whether an edge of the polygon goes through a triangle of the other, with more than the weld distance on every side.
auto Cut_operands::goes_through(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool
{
    const GEO::index_t      count = polygon.vertex_count;
    std::array<double, 8>   few{};
    std::vector<double>     many;
    const std::span<double> sides = (count <= few.size()) ? std::span<double>{few.data(), count} : std::span<double>{(many.resize(count), many)};
    for (GEO::index_t triangle = other.first_triangle, end = triangle + other.triangle_count; triangle < end; ++triangle) {
        const glm::dvec3& normal = m_normals[triangle];
        const glm::dvec3& corner = m_places[m_triangles[3 * triangle]];
        bool              is_above = false;
        bool              is_below = false;
        for (GEO::index_t i = 0; i < count; ++i) {
            sides[i] = glm::dot(m_places[m_ring[polygon.first_vertex + i]] - corner, normal);
            is_above = is_above || (sides[i] > m_weld_distance);
            is_below = is_below || (sides[i] < -m_weld_distance);
        }
        for (GEO::index_t i = 0; (i < count) && is_above && is_below; ++i) {
            const GEO::index_t next = (i + 1) % count;
            if (!(((sides[i] > m_weld_distance) && (sides[next] < -m_weld_distance)) || ((sides[i] < -m_weld_distance) && (sides[next] > m_weld_distance)))) {
                continue;
            }
            const glm::dvec3& from  = m_places[m_ring[polygon.first_vertex + i]];
            const glm::dvec3& to    = m_places[m_ring[polygon.first_vertex + next]];
            const glm::dvec3  place = from + ((sides[i] / (sides[i] - sides[next])) * (to - from));
            bool              is_inside = true;
            for (GEO::index_t k = 0; k < 3; ++k) {
                const glm::dvec3& edge_from = m_places[m_triangles[(3 * triangle) + k]];
                const glm::dvec3  along     = glm::normalize(m_places[m_triangles[(3 * triangle) + ((k + 1) % 3)]] - edge_from);
                is_inside = is_inside && (glm::dot(glm::cross(normal, along), place - edge_from) > m_weld_distance);
            }
            if (is_inside) {
                return true;
            }
        }
    }
    return false;
}

// Whether two polygons lie on each other: parts that touch with a face, a solid without thickness.
auto Cut_operands::lies_on_apart(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool
{
    m_scratch_places.clear();
    for (GEO::index_t i = 0; i < other.vertex_count; ++i) {
        m_scratch_places.push_back(m_places[m_ring[other.first_vertex + i]]);
    }
    for (GEO::index_t triangle = polygon.first_triangle, end = triangle + polygon.triangle_count; triangle < end; ++triangle) {
        const std::array<glm::dvec3, 3> corners{m_places[m_triangles[3 * triangle]], m_places[m_triangles[(3 * triangle) + 1]], m_places[m_triangles[(3 * triangle) + 2]]};
        glm::dvec3                      normal{0.0};
        if (lies_on(corners, m_scratch_places, normal)) {
            return true;
        }
    }
    return false;
}

// The solid that the intersection is given must not go through itself nor lie on itself, and neither must a swept
// volume: the inside of one operand is counted by parity, and surfaces on each other are what the intersection cannot sort.
auto Cut_operands::find_crossing() -> Cut_crossing
{
    m_normals.assign(m_operands.size(), glm::dvec3{0.0}); // 0 for a triangle without area: nothing is on a side of it
    for (std::size_t triangle = 0; triangle < m_operands.size(); ++triangle) {
        const glm::dvec3 area = glm::cross(m_places[m_triangles[(3 * triangle) + 1]] - m_places[m_triangles[3 * triangle]], m_places[m_triangles[(3 * triangle) + 2]] - m_places[m_triangles[3 * triangle]]);
        if (glm::length(area) > 0.0) {
            m_normals[triangle] = glm::normalize(area);
        }
    }
    std::vector<Facet_grid::Box> boxes(m_polygons.size());
    for (std::size_t polygon = 0; polygon < m_polygons.size(); ++polygon) {
        Facet_grid::Box& box = boxes[polygon];
        box.low  = glm::dvec3{std::numeric_limits<double>::max()};
        box.high = glm::dvec3{std::numeric_limits<double>::lowest()};
        for (GEO::index_t i = 0; i < m_polygons[polygon].vertex_count; ++i) {
            const glm::dvec3& place = m_places[m_ring[m_polygons[polygon].first_vertex + i]];
            box.low  = glm::min(box.low,  place - glm::dvec3{m_weld_distance});
            box.high = glm::max(box.high, place + glm::dvec3{m_weld_distance});
        }
    }
    const std::vector<Facet_grid::Box> asked = boxes;
    Facet_grid                         grid{std::move(boxes)};
    std::vector<GEO::index_t>          near_polygons;
    for (GEO::index_t first = 0, end = static_cast<GEO::index_t>(m_polygons.size()); first < end; ++first) {
        const Cut_polygon& polygon = m_polygons[first];
        grid.find(asked[first].low, asked[first].high, near_polygons);
        for (const GEO::index_t second : near_polygons) {
            const Cut_polygon& other       = m_polygons[second];
            const bool         is_of_solid = polygon.is_solid && other.is_solid;
            const bool         is_of_one   = (polygon.volume != 0) && (polygon.volume == other.volume);
            if ((second <= first) || (!is_of_solid && !is_of_one)) {
                continue;
            }
            if (goes_through(polygon, other) || goes_through(other, polygon) || (is_of_solid && lies_on_apart(polygon, other))) {
                return Cut_crossing{.facet = polygon.facet, .is_volume = !is_of_solid};
            }
        }
    }
    return Cut_crossing{};
}

// The part of a facet that moves in has its solid behind the facet: else it is inside out, and there is nothing to take out.
auto Cut_operands::find_inside_out() const -> GEO::index_t
{
    // Of each part the largest facet that moves in, and of that its largest triangle.
    std::vector<GEO::index_t> asked(m_is_part_met.size(), GEO::NO_INDEX);
    std::vector<double>       areas(m_is_part_met.size(), 0.0);
    for (const GEO::index_t facet : m_input.inward_facets) {
        const double       area = glm::length(surface::get_vector_area(m_source_mesh, facet));
        const GEO::index_t part = m_part_of_facet[facet];
        if (area > areas[part]) {
            areas[part] = area;
            asked[part] = facet;
        }
    }
    std::vector<glm::dvec2>   points;
    std::vector<GEO::index_t> ring;
    std::vector<GEO::index_t> corners;
    for (const GEO::index_t facet : asked) {
        if (facet == GEO::NO_INDEX) {
            continue;
        }
        corners.clear();
        surface::triangulate_facet(m_source_mesh, facet, points, ring, corners, c_straight_sine);
        glm::dvec3 behind{0.0};
        double     largest = 0.0;
        for (std::size_t i = 0; (i + 2) < corners.size(); i += 3) {
            const glm::dvec3 a    = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corners[i]));
            const glm::dvec3 b    = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corners[i + 1]));
            const glm::dvec3 c    = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corners[i + 2]));
            const glm::dvec3 area = glm::cross(b - a, c - a);
            if (glm::length(area) > largest) {
                largest = glm::length(area);
                behind  = ((a + b + c) / 3.0) - (m_weld_distance * (area / largest));
            }
        }
        // The winding number of the source around the place: 1 inside a solid that faces out, 0 outside of it.
        double turns = 0.0;
        const auto add_turns = [this, &behind, &turns](const GEO::index_t corner_a, const GEO::index_t corner_b, const GEO::index_t corner_c) {
            const glm::dvec3 a  = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner_a)) - behind;
            const glm::dvec3 b  = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner_b)) - behind;
            const glm::dvec3 c  = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner_c)) - behind;
            const double     la = glm::length(a);
            const double     lb = glm::length(b);
            const double     lc = glm::length(c);
            turns += 2.0 * std::atan2(glm::dot(a, glm::cross(b, c)), (la * lb * lc) + (glm::dot(a, b) * lc) + (glm::dot(b, c) * la) + (glm::dot(c, a) * lb));
        };
        for (std::size_t i = 0; (i + 2) < corners.size(); i += 3) { // the facet as the triangles that the place is behind
            add_turns(corners[i], corners[i + 1], corners[i + 2]);
        }
        for (const GEO::index_t other : m_source_mesh.facets) {
            const GEO::index_t first = m_source_mesh.facets.corners_begin(other);
            for (GEO::index_t i = 1, count = m_source_mesh.facets.nb_vertices(other); ((i + 1) < count) && (other != facet); ++i) {
                add_turns(first, first + i, first + i + 1);
            }
        }
        if ((largest > 0.0) && !(turns > (2.0 * glm::pi<double>()))) {
            return facet;
        }
    }
    return GEO::NO_INDEX;
}

// Whether the facets at an edge of more than two are parts that touch along it: around the edge they run along it one
// way and the other in turn, and no two of them lie on each other.
[[nodiscard]] auto is_touching_edge(const Geometry& geometry, const GEO::index_t edge) -> bool
{
    class Side
    {
    public:
        double angle{0.0};
        bool   is_along{false}; // the facet runs from the first vertex of the edge to the second
    };
    const GEO::Mesh&                    mesh   = geometry.get_mesh();
    const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
    const GEO::index_t                  a      = mesh.edges.vertex(edge, 0);
    const GEO::index_t                  b      = mesh.edges.vertex(edge, 1);
    const glm::dvec3                    along  = get_position(mesh, b) - get_position(mesh, a);
    if (((facets.size() % 2) != 0) || !(glm::length(along) > 0.0)) {
        return false;
    }
    const glm::dvec3   axis  = glm::normalize(along);
    const glm::dvec3   size  = glm::abs(axis);
    const glm::dvec3   other = ((size.x <= size.y) && (size.x <= size.z)) ? glm::dvec3{1.0, 0.0, 0.0} : ((size.y <= size.z) ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{0.0, 0.0, 1.0});
    const glm::dvec3   right = glm::normalize(glm::cross(axis, other));
    const glm::dvec3   up    = glm::cross(axis, right);
    std::vector<Side>  sides;
    for (const GEO::index_t facet : facets) {
        const glm::dvec3 normal   = get_unit_normal(mesh, facet);
        const bool       is_along = surface::is_directed_in_facet(mesh, facet, a, b);
        const glm::dvec3 into     = glm::cross(normal, is_along ? axis : -axis); // from the edge into the facet
        if (normal == glm::dvec3{0.0}) {
            return false;
        }
        sides.push_back(Side{.angle = std::atan2(glm::dot(into, up), glm::dot(into, right)), .is_along = is_along});
    }
    std::ranges::sort(sides, {}, &Side::angle);
    const double least = glm::radians(selection_angle_slack_degrees);
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const Side&  next = sides[(i + 1) % sides.size()];
        const double turn = (i + 1 < sides.size()) ? (next.angle - sides[i].angle) : ((next.angle + (2.0 * glm::pi<double>())) - sides[i].angle);
        if ((turn < least) || (next.is_along == sides[i].is_along)) {
            return false;
        }
    }
    return true;
}

// Every edge has two facets, or is one that parts touch along. False: out_facet is a facet at an edge that is neither.
[[nodiscard]] auto is_closed(const Geometry& geometry, GEO::index_t& out_facet) -> bool
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (GEO::index_t edge = 0, end = mesh.edges.nb(); edge < end; ++edge) {
        const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
        if ((facets.size() != 2) && ((facets.size() < 2) || !is_touching_edge(geometry, edge))) {
            out_facet = facets.empty() ? GEO::NO_INDEX : facets.front();
            return false;
        }
    }
    return (mesh.facets.nb() > 0) && (mesh.edges.nb() > 0);
}

// Cuts the triangles where they meet and keeps those of the boundary of the expression, as the Booleans do.
void intersect_operands(GEO::Mesh& mesh, const std::string& expression)
{
    check_geogram_input(mesh, "the extruded mesh");
    const std::lock_guard<std::recursive_mutex> geogram_guard{geogram_lock()};
    GEO::MeshSurfaceIntersection intersection{mesh};
    intersection.set_radial_sort(true);
    intersection.set_verbose(false);
    intersection.intersect();
    intersection.classify(expression);
}

// The facets that the cut moved, made or cut: what is_sound_weld() looks at.
[[nodiscard]] auto get_changed_facets(const Extrude_cut_input& input, const GEO::Mesh& mesh, const std::span<const GEO::index_t> facet_origins, const std::span<const GEO::index_t> corner_origins) -> std::vector<bool>
{
    const GEO::index_t source_facet_count = input.source.get_mesh().facets.nb();
    std::vector<bool>  is_changed(mesh.facets.nb(), false);
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t origin = facet_origins[facet];
        is_changed[facet] = (origin >= source_facet_count) || input.facets.contains(origin) || (mesh.facets.nb_vertices(facet) != input.walls.get_mesh().facets.nb_vertices(origin));
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            is_changed[facet] = is_changed[facet] || (corner_origins[corner] == GEO::NO_INDEX);
        }
    }
    return is_changed;
}

// Whether a facet that the cut changed lies on another one: a sheet of the solid without thickness. Looked at where
// the middle of a triangle of one facet is in a triangle of the other; out_facet is one of the two.
[[nodiscard]] auto has_sheets(const GEO::Mesh& mesh, const std::vector<bool>& is_changed, const double weld_distance, GEO::index_t& out_facet) -> bool
{
    Facet_grid                grid{mesh, weld_distance};
    std::vector<GEO::index_t> near_facets;
    std::vector<glm::dvec2>   points;
    std::vector<GEO::index_t> ring;
    std::vector<GEO::index_t> corners;
    std::vector<GEO::index_t> other_corners;
    const auto get_place = [&mesh](const GEO::index_t corner) -> glm::dvec3 {
        return get_position(mesh, mesh.facet_corners.vertex(corner));
    };
    // Whether the middle of a triangle of the first lies in a triangle of the second, within the weld distance of its plane
    const auto is_on = [&get_place, weld_distance](const std::vector<GEO::index_t>& of, const std::vector<GEO::index_t>& on) -> bool {
        for (std::size_t i = 0; (i + 2) < of.size(); i += 3) {
            const glm::dvec3 area   = glm::cross(get_place(of[i + 1]) - get_place(of[i]), get_place(of[i + 2]) - get_place(of[i]));
            const glm::dvec3 middle = (get_place(of[i]) + get_place(of[i + 1]) + get_place(of[i + 2])) / 3.0;
            for (std::size_t k = 0; (k + 2) < on.size(); k += 3) {
                const glm::dvec3 a          = get_place(on[k]);
                const glm::dvec3 b          = get_place(on[k + 1]);
                const glm::dvec3 c          = get_place(on[k + 2]);
                const glm::dvec3 other_area = glm::cross(b - a, c - a);
                if (!(glm::length(area) > 0.0) || !(glm::length(other_area) > 0.0)) {
                    continue;
                }
                const glm::dvec3 normal = glm::normalize(other_area);
                const double     angle  = get_angle_degrees(glm::normalize(area), normal);
                if (!(std::min(angle, 180.0 - angle) < selection_angle_slack_degrees) || (std::abs(glm::dot(middle - a, normal)) > weld_distance)) {
                    continue;
                }
                if ((glm::dot(glm::cross(b - a, middle - a), normal) > 0.0) && (glm::dot(glm::cross(c - b, middle - b), normal) > 0.0) && (glm::dot(glm::cross(a - c, middle - c), normal) > 0.0)) {
                    return true;
                }
            }
        }
        return false;
    };
    for (const GEO::index_t facet : mesh.facets) {
        if (!is_changed[facet]) {
            continue;
        }
        glm::dvec3 low {std::numeric_limits<double>::max()};
        glm::dvec3 high{std::numeric_limits<double>::lowest()};
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            low  = glm::min(low,  get_place(corner));
            high = glm::max(high, get_place(corner));
        }
        corners.clear();
        surface::triangulate_facet(mesh, facet, points, ring, corners);
        grid.find(low, high, near_facets);
        for (const GEO::index_t other : near_facets) {
            if ((other == facet) || (is_changed[other] && (other < facet))) {
                continue;
            }
            other_corners.clear();
            surface::triangulate_facet(mesh, other, points, ring, other_corners);
            if (is_on(corners, other_corners) || is_on(other_corners, corners)) {
                out_facet = facet;
                return true;
            }
        }
    }
    return false;
}

// Whether the cut left what the weld should have joined: a vertex of a corner it made beside another vertex, or such a
// corner in a facet without width. out_facet is a facet there.
[[nodiscard]] auto has_leftovers(const GEO::Mesh& mesh, const std::span<const GEO::index_t> corner_origins, const double weld_distance, GEO::index_t& out_facet) -> bool
{
    const double                                 close = c_leftover * weld_distance;
    const glm::dvec3                             line{0.3717, 0.6015, 0.7074}; // no edge of a regular solid is square to it
    std::vector<GEO::index_t>                    made_in(mesh.vertices.nb(), GEO::NO_INDEX); // by vertex: a facet with a corner there that the cut made
    std::vector<std::pair<double, GEO::index_t>> places;
    for (const GEO::index_t vertex : mesh.vertices) {
        places.emplace_back(glm::dot(get_position(mesh, vertex), line), vertex);
    }
    std::ranges::sort(places);
    for (const GEO::index_t facet : mesh.facets) {
        bool       has_made = false;
        double     longest  = 0.0;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            const GEO::index_t next   = mesh.facet_corners.vertex(get_next_corner(mesh, facet, corner));
            longest = std::max(longest, glm::distance(get_position(mesh, vertex), get_position(mesh, next)));
            if (corner_origins[corner] == GEO::NO_INDEX) {
                has_made        = true;
                made_in[vertex] = (made_in[vertex] == GEO::NO_INDEX) ? facet : made_in[vertex];
            }
        }
        if (has_made && (glm::length(surface::get_vector_area(mesh, facet)) < (longest * close))) {
            log_operation->debug("extrude cut: the cut left facet {} without width", facet);
            out_facet = facet;
            return true;
        }
    }
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = i + 1; (j < places.size()) && !((places[j].first - places[i].first) > close); ++j) {
            const GEO::index_t a        = places[i].second;
            const GEO::index_t b        = places[j].second;
            const double       distance = glm::distance(get_position(mesh, a), get_position(mesh, b));
            if (!(distance > close) && ((made_in[a] != GEO::NO_INDEX) || (made_in[b] != GEO::NO_INDEX))) {
                log_operation->debug("extrude cut: the cut left vertices {} and {} at {} weld distances of each other", a, b, distance / weld_distance);
                out_facet = (made_in[a] != GEO::NO_INDEX) ? made_in[a] : made_in[b];
                return true;
            }
        }
    }
    return false;
}

void write_cut_result(const GEO::index_t source_facet_count, const std::span<const GEO::index_t> facet_origins, const std::span<const GEO::index_t> corner_origins, Extrude_faces_result& io_result)
{
    std::vector<GEO::index_t> facet_sources;
    std::vector<GEO::index_t> corner_sources;
    io_result.wall_facets.clear();
    for (std::size_t facet = 0; facet < facet_origins.size(); ++facet) {
        facet_sources.push_back(io_result.facet_sources[facet_origins[facet]]);
        if (facet_origins[facet] >= source_facet_count) {
            io_result.wall_facets.push_back(static_cast<GEO::index_t>(facet));
        }
    }
    for (const GEO::index_t origin : corner_origins) {
        corner_sources.push_back((origin != GEO::NO_INDEX) ? io_result.corner_sources[origin] : GEO::NO_INDEX);
    }
    io_result.facet_sources  = std::move(facet_sources);
    io_result.corner_sources = std::move(corner_sources);
    io_result.moved_vertices .clear();
    io_result.move_directions.clear();
}

} // anonymous namespace

namespace {

[[nodiscard]] auto get_facet_boxes(const GEO::Mesh& mesh, const double slack) -> std::vector<Facet_grid::Box>
{
    std::vector<Facet_grid::Box> boxes(mesh.facets.nb());
    for (const GEO::index_t facet : mesh.facets) {
        Facet_grid::Box& box = boxes[facet];
        box.low  = glm::dvec3{std::numeric_limits<double>::max()};
        box.high = glm::dvec3{std::numeric_limits<double>::lowest()};
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const glm::dvec3 place = get_position(mesh, mesh.facet_corners.vertex(corner));
            box.low  = glm::min(box.low,  place - glm::dvec3{slack});
            box.high = glm::max(box.high, place + glm::dvec3{slack});
        }
    }
    return boxes;
}

} // anonymous namespace

Facet_grid::Facet_grid(const GEO::Mesh& mesh, const double slack)
    : Facet_grid{get_facet_boxes(mesh, slack)}
{
}

Facet_grid::Facet_grid(std::vector<Box>&& boxes)
    : m_boxes  {std::move(boxes)}
    , m_seen_in(m_boxes.size(), 0)
{
    std::vector<double> sizes;
    for (const Box& box : m_boxes) {
        sizes.push_back(std::max({box.high.x - box.low.x, box.high.y - box.low.y, box.high.z - box.low.z}));
    }
    if (sizes.empty()) {
        return;
    }
    // Cells of twice the size of the middle facet: most facets are in few cells, and a cell has few facets.
    const std::vector<double>::iterator middle = sizes.begin() + static_cast<std::ptrdiff_t>(sizes.size() / 2);
    std::ranges::nth_element(sizes, middle);
    m_per_cell = (*middle > 0.0) ? (0.5 / *middle) : 1.0;
    for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(m_boxes.size()); facet < end; ++facet) {
        const glm::ivec3 low   = get_cell(m_boxes[facet].low);
        const glm::ivec3 count = get_cell(m_boxes[facet].high) - low + glm::ivec3{1};
        if ((static_cast<double>(count.x) * static_cast<double>(count.y) * static_cast<double>(count.z)) > static_cast<double>(c_most_cells)) {
            m_large.push_back(facet);
            continue;
        }
        for (int i = 0, end = count.x * count.y * count.z; i < end; ++i) {
            m_cells[get_key(low + glm::ivec3{i % count.x, (i / count.x) % count.y, i / (count.x * count.y)})].push_back(facet);
        }
    }
}

auto Facet_grid::get_cell(const glm::dvec3& place) const -> glm::ivec3
{
    const glm::dvec3 cell = glm::floor(place * m_per_cell);
    return glm::ivec3{static_cast<int>(cell.x), static_cast<int>(cell.y), static_cast<int>(cell.z)};
}

auto Facet_grid::get_key(const glm::ivec3& cell) -> uint64_t
{
    const uint64_t x = static_cast<uint64_t>(static_cast<int64_t>(cell.x));
    const uint64_t y = static_cast<uint64_t>(static_cast<int64_t>(cell.y));
    const uint64_t z = static_cast<uint64_t>(static_cast<int64_t>(cell.z));
    return (x * 0x9e3779b97f4a7c15u) ^ (y * 0xc2b2ae3d27d4eb4fu) ^ (z * 0x165667b19e3779f9u); // cells that share a key are looked at together
}

void Facet_grid::find(const glm::dvec3& low, const glm::dvec3& high, std::vector<GEO::index_t>& out_facets)
{
    out_facets.clear();
    ++m_search;
    const auto add = [this, &low, &high, &out_facets](const GEO::index_t facet) {
        const Box& box = m_boxes[facet];
        if ((m_seen_in[facet] != m_search) && glm::all(glm::lessThanEqual(box.low, high)) && glm::all(glm::lessThanEqual(low, box.high))) {
            out_facets.push_back(facet);
        }
        m_seen_in[facet] = m_search;
    };
    for (const GEO::index_t facet : m_large) {
        add(facet);
    }
    const glm::ivec3 first = get_cell(low);
    const glm::ivec3 count = get_cell(high) - first + glm::ivec3{1};
    if ((static_cast<double>(count.x) * static_cast<double>(count.y) * static_cast<double>(count.z)) > static_cast<double>(m_cells.size())) {
        for (const std::pair<const uint64_t, std::vector<GEO::index_t>>& cell : m_cells) { // a box over more cells than there are
            for (const GEO::index_t facet : cell.second) {
                add(facet);
            }
        }
        return;
    }
    for (int i = 0, end = count.x * count.y * count.z; i < end; ++i) {
        const std::unordered_map<uint64_t, std::vector<GEO::index_t>>::const_iterator cell = m_cells.find(get_key(first + glm::ivec3{i % count.x, (i / count.x) % count.y, i / (count.x * count.y)}));
        if (cell != m_cells.end()) {
            for (const GEO::index_t facet : cell->second) {
                add(facet);
            }
        }
    }
}

auto get_cut_weld_distance(const GEO::Mesh& mesh) -> double
{
    double largest = 0.0;
    for (const GEO::index_t vertex : mesh.vertices) {
        const glm::dvec3 place = glm::abs(get_position(mesh, vertex));
        largest = std::max({largest, place.x, place.y, place.z});
    }
    return c_cut_weld * largest;
}

auto get_cut_distance(const float distance, const double reach, const double weld_distance) -> float
{
    const double margin = c_cut_margin * weld_distance;
    const bool   is_at_reach = std::abs(std::abs(static_cast<double>(distance)) - reach) < margin;
    return is_at_reach ? static_cast<float>(std::copysign(reach + margin, static_cast<double>(distance))) : distance;
}

auto cut_extruded(const Extrude_cut_input& input, Geometry& destination, Extrude_faces_result& io_result) -> Extrude_cut_outcome
{
    GEO::index_t fault_facet = GEO::NO_INDEX; // a facet of the source, then one of the result
    if (!is_closed(input.source, fault_facet)) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::open_source, .facet = fault_facet};
    }
    const double weld_distance = get_cut_weld_distance(input.walls.get_mesh());
    Cut_operands operands{input, weld_distance};
    if (const GEO::index_t facet = operands.find_inside_out(); facet != GEO::NO_INDEX) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::inside_out_source, .facet = facet};
    }
    if (operands.get_volume_operand_count() > c_max_volume_operands) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::too_many_volumes};
    }
    GEO::Mesh cut_mesh;
    operands.write(cut_mesh);
    if (const Cut_crossing crossing = operands.find_crossing(); crossing.facet != GEO::NO_INDEX) {
        return Extrude_cut_outcome{.state = crossing.is_volume ? Extrude_cut_state::crossing_sweep : Extrude_cut_state::crossing_source, .facet = crossing.facet};
    }
    intersect_operands(cut_mesh, operands.get_expression());
    if (cut_mesh.facets.nb() == 0) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::nothing_left};
    }

    Geometry                  rebuilt{input.walls.get_name()};
    std::vector<GEO::index_t> facet_origins;
    std::vector<GEO::index_t> corner_origins;
    GEO::index_t              fault_origin = GEO::NO_INDEX; // a facet of the walls
    const auto get_unsound = [&io_result, &facet_origins, &fault_origin, &fault_facet]() -> Extrude_cut_outcome {
        if ((fault_origin == GEO::NO_INDEX) && (fault_facet != GEO::NO_INDEX)) {
            fault_origin = facet_origins[fault_facet];
        }
        return Extrude_cut_outcome{.state = Extrude_cut_state::unsound, .facet = (fault_origin != GEO::NO_INDEX) ? io_result.facet_sources[fault_origin] : GEO::NO_INDEX};
    };
    const Cut_facets facets{.is_solid = operands.get_solid_facets(), .is_kept = operands.get_kept_facets()};
    if (!rebuild_cut(input.walls, cut_mesh, facets, weld_distance, rebuilt, facet_origins, corner_origins, fault_origin)) {
        return get_unsound();
    }
    if (!is_closed(rebuilt, fault_facet)) {
        log_operation->debug("extrude cut: the result is not closed");
        return get_unsound();
    }
    const std::vector<bool> is_changed = get_changed_facets(input, rebuilt.get_mesh(), facet_origins, corner_origins);
    if (!is_sound_weld(input.source, rebuilt, is_changed, &fault_facet, Weld_fins::allowed)) {
        log_operation->debug("extrude cut: surfaces of the result lie on each other");
        return get_unsound();
    }
    if (has_sheets(rebuilt.get_mesh(), is_changed, weld_distance, fault_facet)) {
        log_operation->debug("extrude cut: facet {} of the result lies on another", fault_facet);
        return get_unsound();
    }
    if (has_leftovers(rebuilt.get_mesh(), corner_origins, weld_distance, fault_facet)) {
        return get_unsound();
    }
    write_cut_result(input.source.get_mesh().facets.nb(), facet_origins, corner_origins, io_result);
    destination.copy_with_transform(rebuilt, GEO::create_scaling_matrix(1.0f)); // input.walls may be the destination
    return Extrude_cut_outcome{.state = Extrude_cut_state::cut};
}

} // namespace erhe::geometry::operation
