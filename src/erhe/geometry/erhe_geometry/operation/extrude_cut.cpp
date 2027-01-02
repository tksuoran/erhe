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
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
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
constexpr double       c_least_slope         = 0.1;    // of the way of a floor against its plane: under it a step is not taken
constexpr int          c_grid_bits           = 30;     // of the coordinates that geogram is given: a step is 2^-13 of the weld distance or less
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
        , m_source_grid  {input.source.get_mesh(), weld_distance}
    {
        find_volumes();
        find_parts();
        share_operands();
        find_joints();
        lean_walls();
        find_detours();
    }

    [[nodiscard]] auto get_volume_operand_count() const -> GEO::index_t { return m_operand_count; }
    [[nodiscard]] auto get_expression() const -> std::string;
    [[nodiscard]] auto get_solid_facets() const -> std::vector<bool>; // by facet of the walls
    [[nodiscard]] auto find_inside_out() const -> GEO::index_t;       // a facet of the source that moves in with no solid behind it
    [[nodiscard]] auto find_nested() const -> GEO::index_t;           // a facet of a part of the source in the solid of another part
    [[nodiscard]] auto find_crossing() -> Cut_crossing;               // after write()
    [[nodiscard]] auto get_kept_facets() const -> std::vector<bool>;  // by facet of the walls: of a part that no swept volume can meet
    void write(GEO::Mesh& out_mesh);                                  // the parts that a swept volume can meet, and the volumes

private:
    // By vertex of the walls, of a swept volume: floor is where the walls have it, volume where it is once its walls lean,
    // and top, by the moved vertex, is where a leaning wall starts beside the vertex of the source.
    enum class Space : unsigned int { source = 0, walls, volume, floor, top };
    enum class Floor_contact : unsigned int { none = 0, level, far_side };
    enum class Floor_edge : unsigned int { inner = 0, staying, leaning }; // an edge of a floor: to another floor of its volume, or with a wall

    [[nodiscard]] auto get_turns_behind(GEO::index_t facet) const -> std::optional<double>;
    [[nodiscard]] auto is_inward(const GEO::index_t facet) const -> bool { return m_operand_of_facet[facet] != 0; }
    [[nodiscard]] auto is_wall_on_neighbour(const Extrude_wall& wall, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_leant_on(const Extrude_wall& wall, GEO::index_t facet) const -> bool;
    [[nodiscard]] auto lies_on(std::span<const glm::dvec3> convex, std::span<const glm::dvec3> polygon, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_wall_on_facet(GEO::index_t wall_facet, const GEO::Mesh& mesh, GEO::index_t facet, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto is_solid(const GEO::index_t walls_facet) const -> bool { return !is_inward(get_taken(walls_facet)); }
    [[nodiscard]] auto get_joint_normal(const Cut_joint& joint) const -> glm::dvec3;
    [[nodiscard]] auto get_moved(const GEO::index_t corner) const -> GEO::index_t { return m_stand_in[m_walls_mesh.facet_corners.vertex(corner)]; }
    [[nodiscard]] auto get_floor_edge(GEO::index_t facet, GEO::index_t corner, GEO::index_t next_corner) const -> Floor_edge;
    [[nodiscard]] auto goes_past(GEO::index_t vertex, GEO::index_t other) const -> bool;
    [[nodiscard]] auto get_vertex(Space space, GEO::index_t vertex) -> GEO::index_t;

    [[nodiscard]] auto get_taken(const GEO::index_t walls_facet) const -> GEO::index_t // the facet of the source that a facet of the walls is, or is the wall of
    {
        const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
        return (walls_facet < source_facet_count) ? walls_facet : m_input.detached.walls[walls_facet - source_facet_count].detached_facet;
    }
    [[nodiscard]] auto is_met(const GEO::index_t walls_facet) const -> bool { return m_is_part_met[m_part_of_facet[get_taken(walls_facet)]]; }
    [[nodiscard]] auto go_through(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool;
    [[nodiscard]] auto lies_on_apart(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool;

    void find_volumes();
    void join_volumes(std::vector<GEO::index_t>& io_parent);
    void find_parts();
    void share_operands();
    void find_joints();
    [[nodiscard]] auto get_floor_contact(GEO::index_t floor) -> Floor_contact;
    void place_floors();
    void lean_walls();
    void find_detours();
    void add_floor(GEO::index_t facet);
    void add_floor_polygon(GEO::index_t facet, std::span<const GEO::index_t> ring, std::span<const GEO::index_t> triangles, GEO::index_t part);
    void add_wall_ends(const Extrude_wall& wall, GEO::index_t operands);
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
    Facet_grid                m_source_grid;
    std::vector<Cut_polygon>  m_polygons;         // the facets written
    std::vector<GEO::index_t> m_ring;             // their vertices, of the mesh written
    std::vector<glm::dvec3>   m_normals;          // of find_crossing(): by triangle written
    GEO::index_t              m_operand_count{0}; // of swept volumes
    std::vector<Cut_joint>    m_joints;
    std::vector<glm::dvec3>   m_floor_level;      // by vertex of the walls: where a swept volume has it before its walls lean
    std::vector<glm::dvec3>   m_volume_places;    // by vertex of the walls: where a swept volume has it
    std::vector<GEO::index_t> m_stand_in;         // by vertex of the walls: the moved vertex it is one with in a swept volume
    std::vector<bool>         m_is_inner_wall;    // by facet of the walls: between two facets that move in together, in no mesh
    std::vector<Floor_edge>   m_floor_edges;      // by corner of a facet that moves in: the edge from it
    std::vector<bool>         m_is_leaning;       // by vertex of the walls
    std::vector<bool>         m_has_detour;       // by vertex of the walls: the inner edges of the floors end where it is without the lean
    std::array<std::vector<bool>, 2> m_has_gap;   // by corner of a facet that moves in: the wall from it goes on past the floor, at its start and at its end

    std::vector<glm::dvec3>   m_top_places;       // by moved vertex
    std::vector<bool>         m_has_top;          // by moved vertex

    std::array<std::vector<GEO::index_t>, 5> m_vertex_of; // by space and vertex: of the mesh written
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
    std::vector<GEO::index_t>                m_floor_ring; // scratch of add_floor()
    std::vector<GEO::index_t>                m_floor_places;
    std::vector<GEO::index_t>                m_floor_triangles;
};

// One volume for the facets that move in joined: those that share a moved vertex, or a wall.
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
    join_volumes(parent);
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

// Facets beside each other that move to one place, each alone: their walls at the edge lie on each other. What they sweep
// is one volume, without the two walls.
void Cut_operands::join_volumes(std::vector<GEO::index_t>& io_parent)
{
    const auto find = [](std::vector<GEO::index_t>& parent, GEO::index_t vertex) -> GEO::index_t {
        while (parent[vertex] != vertex) {
            parent[vertex] = parent[parent[vertex]];
            vertex         = parent[vertex];
        }
        return vertex;
    };
    m_stand_in.resize(m_walls_mesh.vertices.nb());
    std::iota(m_stand_in.begin(), m_stand_in.end(), GEO::index_t{0});
    m_is_inner_wall.assign(m_walls_mesh.facets.nb(), false);
    std::unordered_map<GEO::index_t, std::vector<const Extrude_wall*>> walls_of_edge; // by edge of the source: those that have no other yet
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!m_input.inward_facets.contains(wall.detached_facet)) {
            continue;
        }
        const GEO::index_t edge = m_input.source.get_edge(m_source_mesh.facet_corners.vertex(wall.corner_a), m_source_mesh.facet_corners.vertex(wall.corner_b));
        if (edge == GEO::NO_EDGE) {
            continue;
        }
        const GEO::index_t                moved_a = m_walls_mesh.facet_corners.vertex(wall.corner_a);
        const GEO::index_t                moved_b = m_walls_mesh.facet_corners.vertex(wall.corner_b);
        std::vector<const Extrude_wall*>& others  = walls_of_edge[edge];
        const auto is_on_wall = [this, &wall, moved_a, moved_b](const Extrude_wall* const other) -> bool {
            const GEO::index_t other_a = m_walls_mesh.facet_corners.vertex(other->corner_a);
            const GEO::index_t other_b = m_walls_mesh.facet_corners.vertex(other->corner_b);
            return
                (m_source_mesh.facet_corners.vertex(other->corner_a) == m_source_mesh.facet_corners.vertex(wall.corner_b)) &&
                !(glm::distance(get_position(m_walls_mesh, moved_a), get_position(m_walls_mesh, other_b)) > m_weld_distance) &&
                !(glm::distance(get_position(m_walls_mesh, moved_b), get_position(m_walls_mesh, other_a)) > m_weld_distance);
        };
        const std::vector<const Extrude_wall*>::iterator found = std::ranges::find_if(others, is_on_wall);
        if (found == others.end()) {
            others.push_back(&wall);
            continue;
        }
        const Extrude_wall& other = **found;
        m_is_inner_wall[wall .facet] = true;
        m_is_inner_wall[other.facet] = true;
        for (const std::pair<GEO::index_t, GEO::index_t>& same : {std::pair{moved_a, m_walls_mesh.facet_corners.vertex(other.corner_b)}, std::pair{moved_b, m_walls_mesh.facet_corners.vertex(other.corner_a)}}) {
            const std::pair<GEO::index_t, GEO::index_t> roots = std::minmax(find(m_stand_in, same.first), find(m_stand_in, same.second));
            m_stand_in[roots.second] = roots.first;
            io_parent[find(io_parent, same.first)] = find(io_parent, same.second);
        }
        others.erase(found);
    }
    for (GEO::index_t vertex = 0; vertex < m_stand_in.size(); ++vertex) {
        m_stand_in[vertex] = find(m_stand_in, vertex);
    }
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
    const auto meet = [](const Box& box, const Box& other) -> bool {
        return glm::all(glm::lessThanEqual(box.low, other.high)) && glm::all(glm::lessThanEqual(other.low, box.high));
    };
    // By part and by volume: its facets of the walls, and its box as the mesh lies
    const glm::dmat3                       as_built{1.0};
    std::vector<std::vector<GEO::index_t>> facets_of_part  (part_count);
    std::vector<std::vector<GEO::index_t>> facets_of_volume(m_operand_count);
    std::vector<Box>                       part_boxes      (part_count);
    std::vector<Box>                       volume_boxes    (m_operand_count);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        const GEO::index_t taken = get_taken(facet);
        if (!is_inward(taken)) {
            facets_of_part[m_part_of_facet[taken]].push_back(facet);
            add(part_boxes[m_part_of_facet[taken]], as_built, m_walls_mesh, facet);
            continue;
        }
        const GEO::index_t volume = m_operand_of_facet[taken] - 1;
        facets_of_volume[volume].push_back(facet);
        add(volume_boxes[volume], as_built, m_walls_mesh, facet);
        if (facet == taken) {
            add(volume_boxes[volume], as_built, m_source_mesh, facet); // the cap
        }
    }
    std::vector<GEO::index_t> unmet;
    for (GEO::index_t part = 0; part < part_count; ++part) {
        if (!m_is_part_met[part] && !facets_of_part[part].empty()) {
            unmet.push_back(part);
        }
    }
    for (GEO::index_t volume = 0; (volume < m_operand_count) && !unmet.empty(); ++volume) {
        if (std::ranges::none_of(unmet, [&](const GEO::index_t part) { return meet(part_boxes[part], volume_boxes[volume]); })) {
            continue;
        }
        glm::dmat3       frame{1.0};
        const glm::dvec3 across = glm::cross(facing[volume], longest[volume]);
        if (glm::length(across) > 0.0) {
            const glm::dvec3 normal = glm::normalize(facing[volume]);
            const glm::dvec3 side   = glm::normalize(across);
            frame = glm::transpose(glm::dmat3{normal, side, glm::cross(normal, side)});
        }
        Box box;
        for (const GEO::index_t facet : facets_of_volume[volume]) {
            add(box, frame, m_walls_mesh, facet);
            if (facet == get_taken(facet)) {
                add(box, frame, m_source_mesh, facet);
            }
        }
        for (const GEO::index_t part : unmet) {
            if (!meet(part_boxes[part], volume_boxes[volume])) {
                continue;
            }
            Box part_box;
            for (const GEO::index_t facet : facets_of_part[part]) {
                add(part_box, frame, m_walls_mesh, facet);
            }
            m_is_part_met[part] = meet(part_box, box);
        }
        std::erase_if(unmet, [this](const GEO::index_t part) -> bool { return m_is_part_met[part]; });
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
    if (m_is_inner_wall[facet]) {
        return false;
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

// The facet is one of the walls or of the source.
auto Cut_operands::is_wall_on_facet(const GEO::index_t wall_facet, const GEO::Mesh& mesh, const GEO::index_t facet, glm::dvec3& out_normal) const -> bool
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
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        m_scratch_places.push_back(get_position(mesh, mesh.facet_corners.vertex(corner)));
    }
    if (lies_on(std::span<const glm::dvec3>{corners.data(), count}, m_scratch_places, out_normal)) {
        return true;
    }
    if (is_planar_facet(mesh, facet, m_weld_distance)) {
        return false;
    }
    // A facet that is not planar is the triangles it is cut as
    m_lean_corners.clear();
    surface::triangulate_facet(mesh, facet, m_lean_points, m_lean_ring, m_lean_corners, c_straight_sine);
    for (std::size_t i = 0; (i + 2) < m_lean_corners.size(); i += 3) {
        m_scratch_places.clear();
        for (std::size_t k = 0; k < 3; ++k) {
            m_scratch_places.push_back(get_position(mesh, mesh.facet_corners.vertex(m_lean_corners[i + k])));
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

// A floor on a far side of the solid goes through it by the margin, and one that is level with a face stops short of it,
// each vertex along its way.
void Cut_operands::place_floors()
{
    m_floor_level.resize(m_walls_mesh.vertices.nb());
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        m_floor_level[vertex] = get_position(m_walls_mesh, vertex);
    }
    std::vector<glm::dvec3> ways(m_walls_mesh.vertices.nb(), glm::dvec3{0.0}); // of unit length
    for (std::size_t i = 0; i < m_input.detached.moved_vertices.size(); ++i) {
        const GEO::index_t vertex = m_input.detached.moved_vertices[i];
        const glm::dvec3   way    = m_floor_level[vertex] - get_position(m_source_mesh, m_input.detached.origins[i]);
        ways[vertex] = (glm::length(way) > 0.0) ? glm::normalize(way) : glm::dvec3{0.0};
    }
    std::vector<double> steps(m_walls_mesh.vertices.nb(), 0.0);
    const double margin = c_cut_margin * m_weld_distance;
    for (const GEO::index_t facet : m_input.inward_facets) {
        const Floor_contact contact = get_floor_contact(facet);
        if (contact == Floor_contact::none) {
            continue;
        }
        const glm::dvec3 normal = get_unit_normal(m_walls_mesh, facet);
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
            const GEO::index_t vertex = get_moved(corner);
            const double       down   = -glm::dot(ways[vertex], normal);
            if (down > c_least_slope) {
                const double step = margin / down;
                steps[vertex] = (contact == Floor_contact::far_side) ? std::max(steps[vertex], step) : ((steps[vertex] < margin) ? -step : steps[vertex]);
            }
        }
    }
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        m_floor_level[vertex] += steps[vertex] * ways[vertex];
    }
}

// What a floor lies on: the far side of the solid, which it has to go through, or a face it is level with, as the floor of
// a pit beside it, which it has to leave whole.
auto Cut_operands::get_floor_contact(const GEO::index_t floor) -> Floor_contact
{
    glm::dvec3 low {std::numeric_limits<double>::max()};
    glm::dvec3 high{std::numeric_limits<double>::lowest()};
    for (const GEO::index_t corner : m_walls_mesh.facets.corners(floor)) {
        low  = glm::min(low,  get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner)));
        high = glm::max(high, get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(corner)));
    }
    const glm::dvec3 floor_normal = get_unit_normal(m_walls_mesh, floor);
    m_corners.clear();
    surface::triangulate_facet(m_walls_mesh, floor, m_points, m_ear_ring, m_corners, c_straight_sine);
    Floor_contact result = Floor_contact::none;
    const auto look_at = [&](const GEO::Mesh& mesh, const GEO::index_t facet) {
        const bool is_far_side = glm::dot(get_unit_normal(mesh, facet), floor_normal) < 0.0;
        if ((result == Floor_contact::far_side) || (!is_far_side && (result == Floor_contact::level))) {
            return;
        }
        m_scratch_places.clear();
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            m_scratch_places.push_back(get_position(mesh, mesh.facet_corners.vertex(corner)));
        }
        for (std::size_t i = 0; (i + 2) < m_corners.size(); i += 3) {
            std::array<glm::dvec3, 3> triangle{};
            for (std::size_t k = 0; k < 3; ++k) {
                triangle[k] = get_position(m_walls_mesh, m_walls_mesh.facet_corners.vertex(m_corners[i + k]));
            }
            glm::dvec3 normal{0.0};
            if (lies_on(triangle, m_scratch_places, normal)) {
                result = is_far_side ? Floor_contact::far_side : Floor_contact::level;
                return;
            }
        }
    };
    std::vector<GEO::index_t> near_facets;
    m_grid.find(low, high, near_facets);
    for (const GEO::index_t facet : near_facets) {
        if (is_solid(facet)) {
            look_at(m_walls_mesh, facet);
        }
    }
    m_source_grid.find(low, high, near_facets);
    for (const GEO::index_t facet : near_facets) {
        if (is_inward(facet) && (facet != floor)) { // a cap: of the solid too
            look_at(m_source_mesh, facet);
        }
    }
    return result;
}

// A wall that lies on the face beside it leans out of the solid through that face, so that the floor alone cuts the face.
void Cut_operands::lean_walls()
{
    const double            margin = c_cut_margin * m_weld_distance;
    std::vector<Least_move> moves(m_walls_mesh.vertices.nb());
    std::vector<Least_move> tops (m_walls_mesh.vertices.nb());
    m_top_places.assign(m_walls_mesh.vertices.nb(), glm::dvec3{0.0});
    m_has_top   .assign(m_walls_mesh.vertices.nb(), false);
    m_is_leaning.assign(m_walls_mesh.vertices.nb(), false);
    m_floor_edges.assign(m_source_mesh.facet_corners.nb(), Floor_edge::inner);
    place_floors();
    m_volume_places = m_floor_level;
    // A moved vertex stays in the planes of its floors, then in those of the walls that stay as they are.
    for (const GEO::index_t facet : m_input.inward_facets) {
        const glm::dvec3 normal = get_unit_normal(m_walls_mesh, facet);
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
            moves[get_moved(corner)].add(normal, 0.0);
        }
    }
    class Lean
    {
    public:
        GEO::index_t vertex{GEO::NO_INDEX}; // a moved one
        glm::dvec3   normal{0.0};           // of the face to lean out of
        glm::dvec3   place {0.0};           // in that face
        bool         is_beside{false};      // the face beside the wall
    };
    std::vector<Lean>                                leans;
    std::vector<GEO::index_t>                        near_facets;
    std::vector<Lean>                                wall_leans;
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!is_inward(wall.detached_facet) || m_is_inner_wall[wall.facet]) {
            continue;
        }
        glm::dvec3 beside_normal{0.0};
        bool       is_leaning = is_wall_on_neighbour(wall, beside_normal);
        if (is_leaning) {
            for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
                leans.push_back(Lean{.vertex = get_moved(corner), .normal = beside_normal, .place = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner)), .is_beside = true});
                m_has_top   [get_moved(corner)] = true;
                m_top_places[get_moved(corner)] = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner));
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
                if (is_leant_on(wall, facet) && is_wall_on_facet(wall.facet, m_walls_mesh, facet, normal)) {
                    wall_leans.push_back(Lean{.normal = normal, .place = get_position(m_walls_mesh, m_walls_mesh.facets.vertex(facet, 0))});
                    has_back = has_back || (glm::dot(normal, wall_normal) < 0.0);
                }
            }
            // The caps of the other operands, which the walls have no more
            m_source_grid.find(low, high, near_facets);
            std::ranges::sort(near_facets);
            for (const GEO::index_t facet : near_facets) {
                glm::dvec3 normal{0.0};
                if (is_inward(facet) && (m_operand_of_facet[facet] != m_operand_of_facet[wall.detached_facet]) && is_wall_on_facet(wall.facet, m_source_mesh, facet, normal)) {
                    wall_leans.push_back(Lean{.normal = normal, .place = get_position(m_source_mesh, m_source_mesh.facets.vertex(facet, 0))});
                    has_back = has_back || (glm::dot(normal, wall_normal) < 0.0);
                }
            }
            for (Lean lean : wall_leans) {
                if (!has_back || (glm::dot(lean.normal, wall_normal) < 0.0)) {
                    is_leaning = true;
                    for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
                        lean.vertex = get_moved(corner);
                        leans.push_back(lean);
                    }
                }
            }
        }
        m_floor_edges[wall.corner_a] = is_leaning ? Floor_edge::leaning : Floor_edge::staying;
    }
    for (const Cut_joint& joint : m_joints) {
        const glm::dvec3 normal = get_joint_normal(joint);
        m_floor_edges[joint.corner_a] = Floor_edge::leaning;
        for (const GEO::index_t corner : {joint.corner_a, joint.corner_b}) {
            leans.push_back(Lean{.vertex = get_moved(corner), .normal = normal, .place = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner))});
        }
    }
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!is_inward(wall.detached_facet) || m_is_inner_wall[wall.facet] || (m_floor_edges[wall.corner_a] != Floor_edge::staying)) {
            continue;
        }
        const glm::dvec3 normal = get_unit_normal(m_walls_mesh, wall.facet);
        for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
            moves[get_moved(corner)].add(normal, 0.0);
            tops [get_moved(corner)].add(normal, 0.0);
        }
    }
    // First onto the face, which the walls miss by the rounding of their floats, then out of it.
    std::vector<Least_move> levels = moves;
    for (const Lean& lean : leans) {
        tops[lean.vertex].add(lean.normal, margin);
    }
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        if (m_has_top[vertex]) {
            m_top_places[vertex] += tops[vertex].move;
        }
    }
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!is_inward(wall.detached_facet) || m_is_inner_wall[wall.facet] || (m_floor_edges[wall.corner_a] != Floor_edge::staying)) {
            continue;
        }
        const glm::dvec3 a = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(wall.corner_a));
        const glm::dvec3 b = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(wall.corner_b));
        m_has_top[get_moved(wall.corner_a)] = m_has_top[get_moved(wall.corner_a)] && (glm::dot(m_top_places[get_moved(wall.corner_a)] - a, a - b) > 0.0);
        m_has_top[get_moved(wall.corner_b)] = m_has_top[get_moved(wall.corner_b)] && (glm::dot(m_top_places[get_moved(wall.corner_b)] - b, b - a) > 0.0);
    }
    for (const Lean& lean : leans) {
        m_has_top[lean.vertex] = m_has_top[lean.vertex] && lean.is_beside;
    }
    for (const Lean& lean : leans) {
        const double distance = glm::dot(lean.normal, lean.place - m_floor_level[lean.vertex]);
        levels[lean.vertex].add(lean.normal, (std::abs(distance) < m_weld_distance) ? distance : 0.0);
        moves [lean.vertex].add(lean.normal, margin);
        m_is_leaning[lean.vertex] = true;
    }
    for (const GEO::index_t vertex : m_walls_mesh.vertices) {
        if (m_is_leaning[vertex]) {
            m_floor_level  [vertex] += levels[vertex].move;
            m_volume_places[vertex]  = m_floor_level[vertex] + moves[vertex].move;
        }
    }
}

// A wall that leans out of its volume takes the corners of the floor with it. An edge between two floors of the volume keeps
// its own line and ends where the corner was: led on to the leaning corner it would meet the face beside far from the corner.
void Cut_operands::find_detours()
{
    m_has_detour = m_is_leaning;
    for (const GEO::index_t facet : m_input.inward_facets) {
        const glm::dvec3 normal = get_unit_normal(m_walls_mesh, facet);
        for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
            const GEO::index_t next = get_next_corner(m_walls_mesh, facet, corner);
            if (m_floor_edges[corner] != Floor_edge::leaning) {
                continue;
            }
            const glm::dvec3 outward = glm::cross(get_position(m_walls_mesh, get_moved(next)) - get_position(m_walls_mesh, get_moved(corner)), normal);
            for (const GEO::index_t vertex : {get_moved(corner), get_moved(next)}) {
                if (!(glm::dot(m_volume_places[vertex] - m_floor_level[vertex], outward) > 0.0)) {
                    m_has_detour[vertex] = false; // the floor is smaller there: its edges end at the leaning corner
                }
            }
        }
    }
    for (std::vector<bool>& has_gap : m_has_gap) {
        has_gap.assign(m_source_mesh.facet_corners.nb(), false);
    }
}

// Whether the lean moves the vertex away from the other one, which a wall that stays joins it to.
auto Cut_operands::goes_past(const GEO::index_t vertex, const GEO::index_t other) const -> bool
{
    return glm::dot(m_volume_places[vertex] - m_floor_level[vertex], m_floor_level[vertex] - m_floor_level[other]) > 0.0;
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

auto Cut_operands::get_vertex(Space space, GEO::index_t vertex) -> GEO::index_t
{
    if ((space == Space::volume) || (space == Space::floor) || (space == Space::top)) {
        vertex = m_stand_in[vertex];
        space  = (m_is_leaning[vertex] || (space == Space::top)) ? space : Space::volume;
    }
    GEO::index_t& written = m_vertex_of[static_cast<std::size_t>(space)][vertex];
    if (written == GEO::NO_INDEX) {
        written = static_cast<GEO::index_t>(m_places.size());
        m_places.push_back((space == Space::source) ? get_position(m_source_mesh, vertex) : ((space == Space::volume) ? m_volume_places[vertex] : ((space == Space::floor) ? m_floor_level[vertex] : ((space == Space::top) ? m_top_places[vertex] : get_position(m_walls_mesh, vertex)))));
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
    // A wall that leans starts at its tops. The bottom of one that stays ends where the floor beside it ends: corners 0 and 1
    // are the start and the end of its edge, 3 and 2 are under them.
    const GEO::index_t first = mesh.facets.corners_begin(facet);
    const auto get_written = [&](const GEO::index_t corner) -> GEO::index_t {
        if (!is_reversed) {
            return get_vertex(space, mesh.facet_corners.vertex(corner));
        }
        const GEO::index_t  index = corner - first;
        const Extrude_wall& wall  = m_input.detached.walls[facet - m_source_mesh.facets.nb()];
        if (index >= 2) {
            return get_vertex(m_has_gap[3 - index][wall.corner_a] ? Space::floor : Space::volume, mesh.facet_corners.vertex(corner));
        }
        const GEO::index_t moved = get_moved((index == 0) ? wall.corner_a : wall.corner_b);
        return ((m_floor_edges[wall.corner_a] == Floor_edge::leaning) && m_has_top[moved]) ? get_vertex(Space::top, moved) : get_vertex(Space::volume, mesh.facet_corners.vertex(corner));
    };
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        m_ring.push_back(get_written(corner));
    }
    // The pieces of a facet that is not planar stay on the triangles given: each triangle is a part of its own.
    const bool is_planar = is_planar_facet(mesh, facet, m_weld_distance);
    for (std::size_t i = 0; (i + 2) < m_corners.size(); i += 3) {
        const GEO::index_t a = get_written(m_corners[i]);
        const GEO::index_t b = get_written(m_corners[i + 1]);
        const GEO::index_t c = get_written(m_corners[i + 2]);
        add_triangle(is_reversed ? b : a, is_reversed ? a : b, c, operands, origin, is_planar ? 0 : (1 + static_cast<GEO::index_t>(i / 3)));
    }
}

// What a wall has besides its quad: the strip from its edge to where it starts to lean, and of a wall that stays what it has
// past the end of its floor and of its edge, to the corners that the wall beside it leans to.
void Cut_operands::add_wall_ends(const Extrude_wall& wall, const GEO::index_t operands)
{
    const GEO::index_t origin = wall.facet | c_cut_volume_flag;
    const auto add = [&](const GEO::index_t a, const GEO::index_t b, const GEO::index_t c) { // as the walls mesh has the wall
        add_triangle(b, a, c, operands, origin, 0);
    };
    const GEO::index_t moved_a = get_moved(wall.corner_a);
    const GEO::index_t moved_b = get_moved(wall.corner_b);
    const GEO::index_t a       = get_vertex(Space::volume, m_source_mesh.facet_corners.vertex(wall.corner_a));
    const GEO::index_t b       = get_vertex(Space::volume, m_source_mesh.facet_corners.vertex(wall.corner_b));
    if (m_floor_edges[wall.corner_a] == Floor_edge::leaning) {
        if (m_has_top[moved_b]) {
            add(a, b, get_vertex(Space::top, moved_b));
        }
        if (m_has_top[moved_a]) {
            add(a, m_has_top[moved_b] ? get_vertex(Space::top, moved_b) : b, get_vertex(Space::top, moved_a));
        }
        return;
    }
    if (m_has_gap[0][wall.corner_a]) {
        add(get_vertex(Space::floor, moved_a), get_vertex(Space::volume, moved_a), a);
    }
    if (m_has_top[moved_a]) {
        add(get_vertex(Space::volume, moved_a), get_vertex(Space::top, moved_a), a);
    }
    if (m_has_gap[1][wall.corner_a]) {
        add(b, get_vertex(Space::volume, moved_b), get_vertex(Space::floor, moved_b));
    }
    if (m_has_top[moved_b]) {
        add(b, get_vertex(Space::top, moved_b), get_vertex(Space::volume, moved_b));
    }
}

// Of a facet that moves in; from one of its corners to another one.
auto Cut_operands::get_floor_edge(const GEO::index_t facet, const GEO::index_t corner, const GEO::index_t next_corner) const -> Floor_edge
{
    return (get_next_corner(m_source_mesh, facet, corner) == next_corner) ? m_floor_edges[corner] : Floor_edge::inner;
}

// The floor of a swept volume: a facet that moves in, where the distance puts it.
void Cut_operands::add_floor(const GEO::index_t facet)
{
    const GEO::index_t first = m_walls_mesh.facets.corners_begin(facet);
    m_corners.clear();
    surface::triangulate_facet(m_walls_mesh, facet, m_points, m_ear_ring, m_corners, c_straight_sine);
    Cut_polygon polygon{
        .first_vertex   = static_cast<GEO::index_t>(m_ring.size()),
        .vertex_count   = m_walls_mesh.facets.nb_vertices(facet),
        .first_triangle = static_cast<GEO::index_t>(m_operands.size()),
        .volume         = m_volume_of_facet[facet],
        .facet          = facet
    };
    m_floor_ring.clear();
    for (const GEO::index_t corner : m_walls_mesh.facets.corners(facet)) {
        m_floor_ring.push_back(corner);
        m_ring.push_back(get_vertex(Space::volume, m_walls_mesh.facet_corners.vertex(corner)));
    }
    if (is_planar_facet(m_walls_mesh, facet, m_weld_distance)) {
        for (GEO::index_t& corner : m_corners) {
            corner -= first;
        }
        add_floor_polygon(facet, m_floor_ring, m_corners, 0);
    } else {
        // Each triangle is a polygon of its own, as a part of the facet: an edge between two is one between two floors.
        constexpr std::array<GEO::index_t, 3> triangle{0, 1, 2};
        for (std::size_t i = 0; (i + 2) < m_corners.size(); i += 3) {
            add_floor_polygon(facet, std::span<const GEO::index_t>{m_corners}.subspan(i, 3), triangle, 1 + static_cast<GEO::index_t>(i / 3));
        }
    }
    polygon.triangle_count = static_cast<GEO::index_t>(m_operands.size()) - polygon.first_triangle;
    m_polygons.push_back(polygon);
}

// A polygon of corners of a floor, divided into the triangles given (of indices in the ring). A corner that leans and has
// an inner edge stays in place, and a strip from there to the leaning walls goes around it (doc/erhe/geometry.md "Extrude cut").
void Cut_operands::add_floor_polygon(const GEO::index_t facet, const std::span<const GEO::index_t> ring, const std::span<const GEO::index_t> triangles, const GEO::index_t part)
{
    const std::size_t count = ring.size();
    const auto get_moved_of = [this, &ring](const std::size_t i) -> GEO::index_t { return get_moved(ring[i]); };
    std::vector<GEO::index_t>& places = m_floor_places;
    std::vector<GEO::index_t>& made   = m_floor_triangles; // three vertices each, as the walls mesh has the facet
    places.clear();
    made  .clear();
    for (std::size_t i = 0; i < count; ++i) {
        const bool has_inner_edge = (get_floor_edge(facet, ring[(i + count - 1) % count], ring[i]) == Floor_edge::inner) || (get_floor_edge(facet, ring[i], ring[(i + 1) % count]) == Floor_edge::inner);
        places.push_back(get_vertex((has_inner_edge && m_has_detour[get_moved_of(i)]) ? Space::floor : Space::volume, get_moved_of(i)));
    }
    for (const GEO::index_t i : triangles) {
        made.push_back(places[i]);
    }
    // A vertex in the edge of a triangle
    const auto split = [&made](const GEO::index_t from, const GEO::index_t to, const GEO::index_t vertex) {
        for (std::size_t i = 0; i < made.size(); ++i) {
            const std::size_t first = i - (i % 3);
            const std::size_t next  = first + ((i + 1) % 3);
            if ((made[i] == from) && (made[next] == to)) {
                const GEO::index_t opposite = made[first + ((i + 2) % 3)];
                made[next] = vertex;
                made.insert(made.end(), {vertex, to, opposite});
                return;
            }
        }
    };
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t  next    = (i + 1) % count;
        const Floor_edge   edge    = get_floor_edge(facet, ring[i], ring[next]);
        const GEO::index_t a       = places[i];
        const GEO::index_t b       = places[next];
        const GEO::index_t moved_a = get_vertex(Space::volume, get_moved_of(i));
        const GEO::index_t moved_b = get_vertex(Space::volume, get_moved_of(next));
        if (edge == Floor_edge::leaning) {
            if (a != moved_a) {
                made.insert(made.end(), {moved_a, moved_b, a});
            }
            if (b != moved_b) {
                made.insert(made.end(), {a, moved_b, b});
            }
        } else if (edge == Floor_edge::staying) {
            GEO::index_t from = a;
            if (a != moved_a) {
                if (goes_past(get_moved_of(i), get_moved_of(next))) {
                    m_has_gap[0][ring[i]] = true;
                } else {
                    split(a, b, moved_a);
                    from = moved_a;
                }
            }
            if (b != moved_b) {
                if (goes_past(get_moved_of(next), get_moved_of(i))) {
                    m_has_gap[1][ring[i]] = true;
                } else {
                    split(from, b, moved_b);
                }
            }
        }
    }
    for (std::size_t i = 0; (i + 2) < made.size(); i += 3) {
        add_triangle(made[i + 1], made[i], made[i + 2], GEO::index_t{1} << m_operand_of_facet[facet], facet | c_cut_volume_flag, part); // facing out of the volume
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
    m_vertex_of[static_cast<std::size_t>(Space::floor) ].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    m_vertex_of[static_cast<std::size_t>(Space::top)   ].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    for (const GEO::index_t facet : m_walls_mesh.facets) { // the walls are after the facets of the source: a wall knows where its floors end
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
            add_floor(facet);
        } else if (!m_is_inner_wall[facet]) {
            add_facet(m_walls_mesh, facet, Space::volume, operand, facet | c_cut_volume_flag, m_volume_of_facet[taken]);
            add_wall_ends(m_input.detached.walls[facet - source_facet_count], operand);
        }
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

// Whether two polygons go through each other: a triangle of each has corners on both sides of the other one, farther than
// the weld distance, and what they have in common is a line longer than that.
auto Cut_operands::go_through(const Cut_polygon& polygon, const Cut_polygon& other) const -> bool
{
    // The side of each corner of a triangle, of the plane of another one; false where it does not go through the plane
    const auto get_sides = [this](const GEO::index_t triangle, const GEO::index_t of, std::array<double, 3>& out_sides) -> bool {
        const glm::dvec3& corner = m_places[m_triangles[3 * of]];
        for (GEO::index_t i = 0; i < 3; ++i) {
            out_sides[i] = glm::dot(m_places[m_triangles[(3 * triangle) + i]] - corner, m_normals[of]);
        }
        return (std::max({out_sides[0], out_sides[1], out_sides[2]}) > m_weld_distance) && (std::min({out_sides[0], out_sides[1], out_sides[2]}) < -m_weld_distance);
    };
    // Where a triangle meets the line that the two planes have in common
    const auto get_range = [this](const GEO::index_t triangle, const std::array<double, 3>& sides, const glm::dvec3& line) -> std::pair<double, double> {
        std::pair<double, double> range{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
        for (GEO::index_t i = 0; i < 3; ++i) {
            const GEO::index_t next = (i + 1) % 3;
            if (((sides[i] > 0.0) != (sides[next] > 0.0))) {
                const glm::dvec3& from  = m_places[m_triangles[(3 * triangle) + i]];
                const glm::dvec3& to    = m_places[m_triangles[(3 * triangle) + next]];
                const double      along = glm::dot(from + ((sides[i] / (sides[i] - sides[next])) * (to - from)), line);
                range.first  = std::min(range.first,  along);
                range.second = std::max(range.second, along);
            }
        }
        return range;
    };
    for (GEO::index_t second = other.first_triangle, second_end = second + other.triangle_count; second < second_end; ++second) {
        const glm::dvec3& corner = m_places[m_triangles[3 * second]];
        double            above  = 0.0;
        double            below  = 0.0;
        for (GEO::index_t i = 0; i < polygon.vertex_count; ++i) {
            const double side = glm::dot(m_places[m_ring[polygon.first_vertex + i]] - corner, m_normals[second]);
            above = std::max(above, side);
            below = std::min(below, side);
        }
        if (!(above > m_weld_distance) || !(below < -m_weld_distance)) {
            continue;
        }
        for (GEO::index_t first = polygon.first_triangle, first_end = first + polygon.triangle_count; first < first_end; ++first) {
            std::array<double, 3> first_sides{};
            std::array<double, 3> second_sides{};
            if (!get_sides(first, second, first_sides) || !get_sides(second, first, second_sides)) {
                continue;
            }
            const glm::dvec3 line   = glm::cross(m_normals[first], m_normals[second]);
            const double     length = glm::length(line);
            if (!(length > 0.0)) {
                continue;
            }
            const std::pair<double, double> first_range  = get_range(first,  first_sides,  line / length);
            const std::pair<double, double> second_range = get_range(second, second_sides, line / length);
            if ((std::min(first_range.second, second_range.second) - std::max(first_range.first, second_range.first)) > m_weld_distance) {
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
            if (go_through(polygon, other) || (is_of_solid && lies_on_apart(polygon, other))) {
                log_operation->debug("extrude cut: two facets of {}, of the source facets {} and {}, are in one place", is_of_solid ? "the solid" : "a swept volume", polygon.facet, other.facet);
                return Cut_crossing{.facet = polygon.facet, .is_volume = !is_of_solid};
            }
        }
    }
    return Cut_crossing{};
}

// The winding number of the source around the middle of the largest triangle of a facet, a weld distance behind it: 1 inside
// a solid that faces out, 0 outside of it, 2 where two parts are in one place. None for a facet without area.
auto Cut_operands::get_turns_behind(const GEO::index_t facet) const -> std::optional<double>
{
    std::vector<glm::dvec2>   points;
    std::vector<GEO::index_t> ring;
    std::vector<GEO::index_t> corners;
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
    if (!(largest > 0.0)) {
        return std::nullopt;
    }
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
    return turns / (4.0 * glm::pi<double>());
}

// The part of a facet that moves in has its solid behind the facet: else it is inside out, and there is nothing to take out.
auto Cut_operands::find_inside_out() const -> GEO::index_t
{
    std::vector<GEO::index_t> asked(m_is_part_met.size(), GEO::NO_INDEX); // of each part the largest facet that moves in
    std::vector<double>       areas(m_is_part_met.size(), 0.0);
    for (const GEO::index_t facet : m_input.inward_facets) {
        const double       area = glm::length(surface::get_vector_area(m_source_mesh, facet));
        const GEO::index_t part = m_part_of_facet[facet];
        if (area > areas[part]) {
            areas[part] = area;
            asked[part] = facet;
        }
    }
    for (const GEO::index_t facet : asked) {
        if ((facet != GEO::NO_INDEX) && (get_turns_behind(facet).value_or(1.0) < 0.5)) {
            return facet;
        }
    }
    return GEO::NO_INDEX;
}

// A part in the solid of another one, facing out as that does: the place of both would be a hole, as the inside is
// counted by parity. Looked at are the parts that are met and have their box in the box of another one.
auto Cut_operands::find_nested() const -> GEO::index_t
{
    const std::size_t part_count = m_is_part_met.size();
    if (part_count == 1) {
        return GEO::NO_INDEX;
    }
    std::vector<Facet_grid::Box> boxes(part_count, Facet_grid::Box{.low = glm::dvec3{std::numeric_limits<double>::max()}, .high = glm::dvec3{std::numeric_limits<double>::lowest()}});
    std::vector<GEO::index_t>    asked(part_count, GEO::NO_INDEX); // the largest facet
    std::vector<double>          areas(part_count, 0.0);
    for (const GEO::index_t facet : m_source_mesh.facets) {
        const GEO::index_t part = m_part_of_facet[facet];
        const double       area = glm::length(surface::get_vector_area(m_source_mesh, facet));
        if (area > areas[part]) {
            areas[part] = area;
            asked[part] = facet;
        }
        for (const GEO::index_t corner : m_source_mesh.facets.corners(facet)) {
            const glm::dvec3 place = get_position(m_source_mesh, m_source_mesh.facet_corners.vertex(corner));
            boxes[part].low  = glm::min(boxes[part].low,  place);
            boxes[part].high = glm::max(boxes[part].high, place);
        }
    }
    Facet_grid                grid{std::vector<Facet_grid::Box>{boxes}};
    std::vector<GEO::index_t> others;
    for (std::size_t part = 0; part < part_count; ++part) {
        if (!m_is_part_met[part] || (asked[part] == GEO::NO_INDEX)) {
            continue;
        }
        grid.find(boxes[part].low, boxes[part].high, others);
        const bool is_in_box = std::ranges::any_of(others, [&](const GEO::index_t other) -> bool {
            return (other != part) && m_is_part_met[other] && glm::all(glm::lessThanEqual(boxes[other].low, boxes[part].low)) && glm::all(glm::lessThanEqual(boxes[part].high, boxes[other].high));
        });
        if (is_in_box && (get_turns_behind(asked[part]).value_or(1.0) > 1.5)) {
            return asked[part];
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

void scale_vertices(GEO::Mesh& mesh, const int exponent)
{
    for (const GEO::index_t vertex : mesh.vertices) {
        GEO::vec3& place = mesh.vertices.point(vertex);
        for (GEO::index_t axis = 0; axis < 3; ++axis) {
            place[axis] = std::ldexp(place[axis], exponent);
        }
    }
}

// Puts the vertices on a grid of c_grid_bits over the largest coordinate, around 1: the exact products of geogram would
// else go under the least double, and its signs be wrong (doc/erhe/geometry.md "Extrude cut").
// Returns the power of two that scales them back.
[[nodiscard]] auto put_on_grid(GEO::Mesh& mesh) -> int
{
    double largest = 0.0;
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3& place = mesh.vertices.point(vertex);
        largest = std::max({largest, std::abs(place.x), std::abs(place.y), std::abs(place.z)});
    }
    int exponent = 0;
    static_cast<void>(std::frexp(largest, &exponent)); // largest is under 2^exponent
    scale_vertices(mesh, c_grid_bits - exponent);
    for (const GEO::index_t vertex : mesh.vertices) {
        GEO::vec3& place = mesh.vertices.point(vertex);
        place = GEO::vec3{std::rint(place.x), std::rint(place.y), std::rint(place.z)};
    }
    scale_vertices(mesh, -(c_grid_bits / 2));
    return exponent - (c_grid_bits / 2);
}

// Cuts the triangles where they meet and keeps those of the boundary of the expression, as the Booleans do.
void intersect_operands(GEO::Mesh& mesh, const std::string& expression)
{
    const int exponent = put_on_grid(mesh);
    {
        const std::lock_guard<std::recursive_mutex> geogram_guard{geogram_lock()};
        GEO::MeshSurfaceIntersection intersection{mesh};
        intersection.set_radial_sort(true);
        intersection.set_verbose(false);
        intersection.intersect();
        intersection.classify(expression);
    }
    scale_vertices(mesh, exponent);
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
// A facet of a part that no swept volume met is not looked at: what lies on it did so in the source.
[[nodiscard]] auto has_sheets(const GEO::Mesh& mesh, const std::vector<bool>& is_changed, const std::vector<bool>& is_kept, const std::span<const GEO::index_t> facet_origins, const double weld_distance, GEO::index_t& out_facet) -> bool
{
    Facet_grid                grid{mesh, weld_distance};
    std::vector<GEO::index_t> near_facets;
    std::vector<glm::dvec2>   points;
    std::vector<GEO::index_t> ring;
    std::vector<std::vector<GEO::index_t>> triangles(mesh.facets.nb()); // by facet, made at the first use
    const auto get_triangles = [&](const GEO::index_t facet) -> const std::vector<GEO::index_t>& {
        if (triangles[facet].empty()) {
            surface::triangulate_facet(mesh, facet, points, ring, triangles[facet]);
        }
        return triangles[facet];
    };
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
        grid.find(low, high, near_facets);
        for (const GEO::index_t other : near_facets) {
            if ((other == facet) || (is_changed[other] && (other < facet)) || is_kept[facet_origins[other]]) {
                continue;
            }
            if (is_on(get_triangles(facet), get_triangles(other)) || is_on(get_triangles(other), get_triangles(facet))) {
                log_operation->debug("extrude cut: facet {} of the result lies on facet {}", facet, other);
                out_facet = facet;
                return true;
            }
        }
    }
    return false;
}

// The least way of a vertex that moves in: the height of the lowest wall.
[[nodiscard]] auto get_least_depth(const Extrude_cut_input& input) -> double
{
    const GEO::Mesh& source_mesh = input.source.get_mesh();
    const GEO::Mesh& walls_mesh  = input.walls.get_mesh();
    double           least       = std::numeric_limits<double>::max();
    for (const GEO::index_t facet : input.inward_facets) {
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            least = std::min(least, glm::distance(get_position(source_mesh, source_mesh.facet_corners.vertex(corner)), get_position(walls_mesh, walls_mesh.facet_corners.vertex(corner))));
        }
    }
    return least;
}

// Whether the cut left what the weld should have joined: a vertex of a corner it made beside another vertex, or such a
// corner in a facet without width. out_facet is a facet there.
[[nodiscard]] auto has_leftovers(const GEO::Mesh& mesh, const std::span<const GEO::index_t> corner_origins, const double weld_distance, const double depth, GEO::index_t& out_facet) -> bool
{
    const double                                 close = std::clamp(0.5 * depth, weld_distance, c_leftover * weld_distance);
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
        for (int i = 0, cell_count = count.x * count.y * count.z; i < cell_count; ++i) {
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

auto is_planar_facet(const GEO::Mesh& mesh, const GEO::index_t facet, const double weld_distance) -> bool
{
    const glm::dvec3 normal    = get_unit_normal(mesh, facet);
    const glm::dvec3 first     = get_position(mesh, mesh.facets.vertex(facet, 0));
    bool             is_planar = true;
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        is_planar = is_planar && !(std::abs(glm::dot(get_position(mesh, mesh.facet_corners.vertex(corner)) - first, normal)) > weld_distance);
    }
    return is_planar;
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
    check_geogram_input(input.walls.get_mesh(), "the extruded mesh");
    GEO::index_t fault_facet = GEO::NO_INDEX; // a facet of the source, then one of the result
    if (!is_closed(input.source, fault_facet)) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::open_source, .facet = fault_facet};
    }
    const double weld_distance = get_cut_weld_distance(input.walls.get_mesh());
    const double least_depth   = get_least_depth(input);
    if (!(least_depth > weld_distance)) {
        log_operation->debug("extrude cut: the walls are not higher than the weld distance");
        return Extrude_cut_outcome{.state = Extrude_cut_state::unsound};
    }
    Cut_operands operands{input, weld_distance};
    if (const GEO::index_t facet = operands.find_inside_out(); facet != GEO::NO_INDEX) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::inside_out_source, .facet = facet};
    }
    if (const GEO::index_t facet = operands.find_nested(); facet != GEO::NO_INDEX) {
        return Extrude_cut_outcome{.state = Extrude_cut_state::crossing_source, .facet = facet};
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
    if (rebuilt.get_mesh().facets.nb() == 0) { // what the intersection left is within the weld distance
        return Extrude_cut_outcome{.state = Extrude_cut_state::nothing_left};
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
    if (has_sheets(rebuilt.get_mesh(), is_changed, facets.is_kept, facet_origins, weld_distance, fault_facet)) {
        return get_unsound();
    }
    if (has_leftovers(rebuilt.get_mesh(), corner_origins, weld_distance, least_depth, fault_facet)) {
        return get_unsound();
    }
    write_cut_result(input.source.get_mesh().facets.nb(), facet_origins, corner_origins, io_result);
    destination.copy_with_transform(rebuilt, GEO::create_scaling_matrix(1.0f)); // input.walls may be the destination
    return Extrude_cut_outcome{.state = Extrude_cut_state::cut};
}

} // namespace erhe::geometry::operation
