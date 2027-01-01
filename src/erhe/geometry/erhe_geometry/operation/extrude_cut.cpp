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
constexpr double       c_leftover            = 5.0;    // weld distances: what the cut makes closer than this it has failed to join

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

// The solid and the swept volumes as the triangles of one mesh (doc/erhe/geometry.md "Extrude cut").
class Cut_operands
{
public:
    Cut_operands(const Extrude_cut_input& input, const double weld_distance)
        : m_input        {input}
        , m_source_mesh  {input.source.get_mesh()}
        , m_walls_mesh   {input.walls.get_mesh()}
        , m_weld_distance{weld_distance}
    {
        find_volumes();
        share_operands();
        find_joints();
        lean_walls();
    }

    [[nodiscard]] auto get_volume_operand_count() const -> GEO::index_t { return m_operand_count; }
    [[nodiscard]] auto get_expression() const -> std::string;
    [[nodiscard]] auto get_solid_facets() const -> std::vector<bool>; // by facet of the walls
    void write(GEO::Mesh& out_mesh);

private:
    enum class Space : unsigned int { source = 0, walls, volume };

    [[nodiscard]] auto is_inward(const GEO::index_t facet) const -> bool { return m_operand_of_facet[facet] != 0; }
    [[nodiscard]] auto is_wall_on_neighbour(const Extrude_wall& wall, glm::dvec3& out_normal) const -> bool;
    [[nodiscard]] auto get_joint_normal(const Cut_joint& joint) const -> glm::dvec3;
    [[nodiscard]] auto get_vertex(Space space, GEO::index_t vertex) -> GEO::index_t;

    void find_volumes();
    void share_operands();
    void find_joints();
    void lean_walls();
    void add_triangle(GEO::index_t a, GEO::index_t b, GEO::index_t c, GEO::index_t operands, GEO::index_t origin);
    void add_facet(const GEO::Mesh& mesh, GEO::index_t facet, Space space, GEO::index_t operands, GEO::index_t origin);
    void add_joint(const Cut_joint& joint);

    const Extrude_cut_input&  m_input;
    const GEO::Mesh&          m_source_mesh;
    const GEO::Mesh&          m_walls_mesh;
    double                    m_weld_distance;
    std::vector<GEO::index_t> m_operand_of_facet; // by facet of the source: 0 for one that does not move in; a volume until share_operands()
    GEO::index_t              m_operand_count{0}; // of swept volumes
    std::vector<Cut_joint>    m_joints;
    std::vector<glm::dvec3>   m_volume_places;    // by vertex of the walls: where a swept volume has it

    std::array<std::vector<GEO::index_t>, 3> m_vertex_of; // by space and vertex: of the mesh written
    std::vector<glm::dvec3>                  m_places;
    std::vector<GEO::index_t>                m_triangles;
    std::vector<GEO::index_t>                m_operands;
    std::vector<GEO::index_t>                m_origins;
    std::vector<glm::dvec2>                  m_points;    // scratch of triangulate_facet()
    std::vector<GEO::index_t>                m_ring;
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
    for (const Extrude_wall& wall : m_input.detached.walls) {
        if (!is_inward(wall.detached_facet)) {
            continue;
        }
        glm::dvec3 beside_normal{0.0};
        const bool is_on_neighbour = is_wall_on_neighbour(wall, beside_normal);
        for (const GEO::index_t corner : {wall.corner_a, wall.corner_b}) {
            const GEO::index_t moved = m_walls_mesh.facet_corners.vertex(corner);
            if (is_on_neighbour) {
                leans.emplace_back(moved, beside_normal);
            } else {
                moves[moved].add(get_unit_normal(m_walls_mesh, wall.facet), 0.0);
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
    const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
    std::vector<bool>  is_solid(m_walls_mesh.facets.nb(), false);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        is_solid[facet] = !is_inward((facet < source_facet_count) ? facet : m_input.detached.walls[facet - source_facet_count].detached_facet);
    }
    return is_solid;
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

void Cut_operands::add_triangle(const GEO::index_t a, const GEO::index_t b, const GEO::index_t c, const GEO::index_t operands, const GEO::index_t origin)
{
    m_triangles.insert(m_triangles.end(), {a, b, c});
    m_operands.push_back(operands);
    m_origins.push_back(origin);
}

// The facet of a swept volume faces out of it: the other way than the walls mesh has it.
void Cut_operands::add_facet(const GEO::Mesh& mesh, const GEO::index_t facet, const Space space, const GEO::index_t operands, const GEO::index_t origin)
{
    m_corners.clear();
    surface::triangulate_facet(mesh, facet, m_points, m_ring, m_corners, c_straight_sine);
    const bool is_reversed = (space == Space::volume);
    for (std::size_t i = 0; (i + 2) < m_corners.size(); i += 3) {
        const GEO::index_t a = get_vertex(space, mesh.facet_corners.vertex(m_corners[i]));
        const GEO::index_t b = get_vertex(space, mesh.facet_corners.vertex(m_corners[i + 1]));
        const GEO::index_t c = get_vertex(space, mesh.facet_corners.vertex(m_corners[i + 2]));
        add_triangle(is_reversed ? b : a, is_reversed ? a : b, c, operands, origin);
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
        add_triangle(b, a, c, operands, c_cut_no_origin);
        add_triangle(b, c, d, operands, c_cut_no_origin);
    }
}

void Cut_operands::write(GEO::Mesh& out_mesh)
{
    const GEO::index_t source_facet_count = m_source_mesh.facets.nb();
    m_vertex_of[static_cast<std::size_t>(Space::source)].assign(m_source_mesh.vertices.nb(), GEO::NO_INDEX);
    m_vertex_of[static_cast<std::size_t>(Space::walls) ].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    m_vertex_of[static_cast<std::size_t>(Space::volume)].assign(m_walls_mesh .vertices.nb(), GEO::NO_INDEX);
    for (const GEO::index_t facet : m_walls_mesh.facets) {
        const GEO::index_t taken = (facet < source_facet_count) ? facet : m_input.detached.walls[facet - source_facet_count].detached_facet;
        if (!is_inward(taken)) {
            add_facet(m_walls_mesh, facet, Space::walls, 1, facet);
            continue;
        }
        const GEO::index_t volume = GEO::index_t{1} << m_operand_of_facet[taken];
        if (facet < source_facet_count) {
            add_facet(m_source_mesh, facet, Space::source, 1 | volume, c_cut_no_origin); // the cap: one facet of both
        }
        add_facet(m_walls_mesh, facet, Space::volume, volume, facet | c_cut_volume_flag);
    }
    for (const Cut_joint& joint : m_joints) {
        add_joint(joint);
    }

    out_mesh.clear();
    out_mesh.vertices.set_dimension(3);
    out_mesh.vertices.create_vertices(static_cast<GEO::index_t>(m_places.size()));
    for (std::size_t vertex = 0; vertex < m_places.size(); ++vertex) {
        out_mesh.vertices.point(static_cast<GEO::index_t>(vertex)) = GEO::vec3{m_places[vertex].x, m_places[vertex].y, m_places[vertex].z};
    }
    out_mesh.facets.create_triangles(static_cast<GEO::index_t>(m_operands.size()));
    GEO::Attribute<GEO::index_t> operands{out_mesh.facets.attributes(), c_cut_operand_attribute};
    GEO::Attribute<GEO::index_t> origins {out_mesh.facets.attributes(), c_cut_origin_attribute};
    for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(m_operands.size()); facet < end; ++facet) {
        for (GEO::index_t i = 0; i < 3; ++i) {
            out_mesh.facets.set_vertex(facet, i, m_triangles[(3 * facet) + i]);
        }
        operands[facet] = m_operands[facet];
        origins [facet] = m_origins [facet];
    }
}

// Every edge has two facets.
[[nodiscard]] auto is_closed(const Geometry& geometry) -> bool
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (GEO::index_t edge = 0, end = mesh.edges.nb(); edge < end; ++edge) {
        if (geometry.get_edge_facets(edge).size() != 2) {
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

// Whether the cut left what the weld should have joined: a vertex of a corner it made beside another vertex, or such a
// corner in a facet without width. It welds at ten times the distance that is_sound_weld() looks for.
[[nodiscard]] auto has_leftovers(const GEO::Mesh& mesh, const std::span<const GEO::index_t> corner_origins, const double weld_distance) -> bool
{
    const double                                 close = c_leftover * weld_distance;
    const glm::dvec3                             line{0.3717, 0.6015, 0.7074}; // no edge of a regular solid is square to it
    std::vector<bool>                            is_made(mesh.vertices.nb(), false);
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
                is_made[vertex] = true;
            }
        }
        if (has_made && (glm::length(surface::get_vector_area(mesh, facet)) < (longest * close))) {
            return true;
        }
    }
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = i + 1; (j < places.size()) && !((places[j].first - places[i].first) > close); ++j) {
            const bool is_close = !(glm::distance(get_position(mesh, places[i].second), get_position(mesh, places[j].second)) > close);
            if (is_close && (is_made[places[i].second] || is_made[places[j].second])) {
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

auto cut_extruded(const Extrude_cut_input& input, Geometry& destination, Extrude_faces_result& io_result) -> Extrude_cut_state
{
    if (!is_closed(input.source)) {
        return Extrude_cut_state::open_source;
    }
    const double weld_distance = get_cut_weld_distance(input.walls.get_mesh());
    Cut_operands operands{input, weld_distance};
    if (operands.get_volume_operand_count() > c_max_volume_operands) {
        return Extrude_cut_state::too_many_volumes;
    }
    GEO::Mesh cut_mesh;
    operands.write(cut_mesh);
    intersect_operands(cut_mesh, operands.get_expression());

    Geometry                  rebuilt{input.walls.get_name()};
    std::vector<GEO::index_t> facet_origins;
    std::vector<GEO::index_t> corner_origins;
    if (!rebuild_cut(input.walls, cut_mesh, operands.get_solid_facets(), weld_distance, rebuilt, facet_origins, corner_origins)) {
        return Extrude_cut_state::unsound;
    }
    if (!is_closed(rebuilt)) {
        log_operation->debug("extrude cut: the result is not closed");
        return Extrude_cut_state::unsound;
    }
    if (!is_sound_weld(input.source, rebuilt, get_changed_facets(input, rebuilt.get_mesh(), facet_origins, corner_origins))) {
        log_operation->debug("extrude cut: surfaces of the result lie on each other");
        return Extrude_cut_state::unsound;
    }
    if (has_leftovers(rebuilt.get_mesh(), corner_origins, weld_distance)) {
        log_operation->debug("extrude cut: the cut left a vertex beside another one, or a facet without width");
        return Extrude_cut_state::unsound;
    }
    write_cut_result(input.source.get_mesh().facets.nb(), facet_origins, corner_origins, io_result);
    destination.copy_with_transform(rebuilt, GEO::create_scaling_matrix(1.0f)); // input.walls may be the destination
    return Extrude_cut_state::cut;
}

} // namespace erhe::geometry::operation
