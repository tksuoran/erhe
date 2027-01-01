#include "erhe_geometry/operation/extrude_reach.hpp"

#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/box_tree.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_position;
using surface::get_unit_normal;

namespace {

// A corner of a target: at place + amount * rate.
class Reach_corner
{
public:
    glm::dvec3   place {0.0};
    glm::dvec3   rate  {0.0};
    GEO::index_t vertex{GEO::NO_INDEX}; // of the source
    bool         is_outline{false};     // of a facet taken: a wall stands on the edge from here to the next corner
};

// The box of a target at amount 0, wider by the slack: what the tree sorts.
class Reach_box
{
public:
    glm::dvec3 min  {0.0};
    glm::dvec3 max  {0.0};
    uint32_t   index{0}; // target
};

// A facet of the source, which moves when it is taken, or a wall, which grows from its edge.
class Reach_target
{
public:
    glm::dvec3   rate_min   {0.0}; // along the axes of the boxes, as rate_max
    glm::dvec3   rate_max   {0.0};
    uint32_t     first      {0};   // corner
    uint32_t     count      {0};
    glm::dvec3   normal     {0.0}; // out of the solid
    double       plane_rate {0.0}; // of the plane along the normal
    GEO::index_t facet      {GEO::NO_INDEX};
    bool         is_plane   {true}; // a wall whose uprights and edge are in one plane
};

// Holds its targets at every amount a up to the horizon: within min + a * rate_min and max + a * rate_max. first and
// count are boxes.
class Reach_node
{
public:
    glm::dvec3 min     {0.0};
    glm::dvec3 max     {0.0};
    glm::dvec3 rate_min{std::numeric_limits<double>::max()};
    glm::dvec3 rate_max{std::numeric_limits<double>::lowest()};
    uint32_t   first   {0};
    uint32_t   count   {0};
    uint32_t   left    {0};
    uint32_t   right   {0};
};

constexpr double c_never = std::numeric_limits<double>::infinity();

class Reach_tree
{
public:
    std::vector<Reach_box>  boxes;
    std::vector<Reach_node> nodes;
};

enum class Reach_outline : unsigned int {
    strict,  // a point within the slack of an edge is outside
    left_out // one within the slack of an edge that a wall stands on is outside, one at an edge inside a face is inside
};

// The ray of a corner of a facet taken starts inside that facet (doc/erhe/geometry.md "Extrude limit").
class Reach_ray
{
public:
    glm::dvec3   origin   {0.0};
    glm::dvec3   corner   {0.0}; // the place of the vertex
    glm::dvec3   direction{0.0};
    double       speed    {0.0};
    GEO::index_t vertex   {GEO::NO_INDEX}; // of the source
};

// The ray starts this many slacks from the two edges of its corner.
constexpr double c_ray_inset_slacks = 4.0;

// A point of an edge that a wall stands on, near one of its ends: it moves in the plane of the wall.
class Reach_probe
{
public:
    glm::dvec3   origin   {0.0};
    glm::dvec3   direction{0.0};
    GEO::index_t a        {GEO::NO_INDEX}; // of the source: the ends of the edge
    GEO::index_t b        {GEO::NO_INDEX};
};

// The largest coordinate of the mesh times c_limit_rounding: float places tell no less.
[[nodiscard]] auto get_reach_slack(const GEO::Mesh& mesh) -> double
{
    double place_size = 0.0;
    for (GEO::index_t vertex = 0, end = mesh.vertices.nb(); vertex < end; ++vertex) {
        const glm::dvec3 place = glm::abs(get_position(mesh, vertex));
        place_size = std::max(place_size, std::max(place.x, std::max(place.y, place.z)));
    }
    return c_limit_rounding * place_size;
}

// Axes along which the edges of the mesh lie most: its boxes are tight along them however the mesh is turned. The rows
// are the axes; the unit matrix for a mesh along the axes of the space or without a direction of its own.
[[nodiscard]] auto get_edge_frame(const GEO::Mesh& mesh) -> glm::dmat3
{
    glm::dmat3 spread{0.0};
    for (GEO::index_t edge = 0, end = mesh.edges.nb(); edge < end; ++edge) {
        const glm::dvec3 along = get_position(mesh, mesh.edges.vertex(edge, 1)) - get_position(mesh, mesh.edges.vertex(edge, 0));
        spread += glm::outerProduct(along, along);
    }
    // Jacobi rotations make the matrix diagonal, and their product holds its axes.
    const double size = spread[0][0] + spread[1][1] + spread[2][2];
    glm::dmat3   axes{1.0};
    for (int sweep = 0; sweep < 16; ++sweep) {
        if (!((std::abs(spread[1][0]) + std::abs(spread[2][0]) + std::abs(spread[2][1])) > (1.0e-9 * size))) {
            break;
        }
        for (const glm::ivec2 pair : {glm::ivec2{0, 1}, glm::ivec2{0, 2}, glm::ivec2{1, 2}}) {
            const int    p     = pair.x;
            const int    q     = pair.y;
            const double angle = 0.5 * std::atan2(2.0 * spread[q][p], spread[q][q] - spread[p][p]);
            glm::dmat3   turn{1.0};
            turn[p][p] = std::cos(angle);
            turn[q][q] = std::cos(angle);
            turn[q][p] = std::sin(angle);
            turn[p][q] = -std::sin(angle);
            spread = glm::transpose(turn) * spread * turn;
            axes   = axes * turn;
        }
    }
    return glm::transpose(axes);
}

// A point of the facet beside its corner at `at`, c_ray_inset_slacks from the edges to `previous` and `next`.
[[nodiscard]] auto get_ray_origin(const glm::dvec3& previous, const glm::dvec3& at, const glm::dvec3& next, const glm::dvec3& normal, const double slack) -> glm::dvec3
{
    const Corner_inside inside = get_corner_inside(previous, at, next, normal);
    if (inside.direction == glm::dvec3{0.0}) {
        return at;
    }
    const double length = std::min((c_ray_inset_slacks * slack) / std::max(inside.sine, 1.0e-3), 0.25 * std::min(glm::length(next - at), glm::length(previous - at)));
    return at + (length * inside.direction);
}

class Reach_search
{
public:
    Reach_search(
        const Geometry&                   source,
        const GEO::Mesh&                  mesh,
        const std::vector<bool>&          is_moved_facet,
        const Detached_facets&            detached,
        const std::span<const glm::dvec3> directions,
        const double                      sign,
        const std::span<const Reach_ray>  rays,
        const double                      slack,
        const double                      horizon // no amount above it is asked for
    )
        : m_slack  {slack}
        , m_horizon{horizon}
        , m_frame  {get_edge_frame(source.get_mesh())}
    {
        // A facet that moves as every ray does is met by none: within the slack of a ray along a plane.
        const glm::dvec3 common = rays.front().direction;
        double           spread = 0.0;
        double           speed  = rays.front().speed;
        for (const Reach_ray& ray : rays) {
            spread = std::max(spread, glm::length(ray.direction - common));
            speed  = std::min(speed, ray.speed);
        }
        const double alike = (c_in_plane_slack * speed) - spread;
        m_is_alike = true;

        const GEO::Mesh& source_mesh = source.get_mesh();
        m_corners.reserve(source_mesh.facet_corners.nb() + (4 * detached.walls.size()));
        m_targets.reserve(source_mesh.facets.nb() + detached.walls.size());
        m_rest.boxes.reserve(source_mesh.facets.nb());
        std::vector<bool> has_wall(source_mesh.facet_corners.nb(), false); // by corner: on the edge to the next one
        for (const Extrude_wall& wall : detached.walls) {
            has_wall[wall.corner_a] = true;
        }
        for (GEO::index_t facet = 0, end = source_mesh.facets.nb(); facet < end; ++facet) {
            const glm::dvec3 normal = get_unit_normal(source_mesh, facet);
            if ((source_mesh.facets.nb_vertices(facet) < 3) || (normal == glm::dvec3{0.0})) {
                continue;
            }
            const bool     is_moved = is_moved_facet[facet];
            const uint32_t first    = static_cast<uint32_t>(m_corners.size());
            for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
                const GEO::index_t vertex = source_mesh.facet_corners.vertex(corner);
                m_corners.push_back(Reach_corner{
                    .place      = get_position(source_mesh, vertex),
                    .rate       = is_moved ? (sign * directions[mesh.facet_corners.vertex(corner)]) : glm::dvec3{0.0},
                    .vertex     = vertex,
                    .is_outline = is_moved && has_wall[corner]
                });
                m_is_alike = m_is_alike && (!is_moved || (glm::length(m_corners.back().rate - common) <= alike));
            }
            add_target(is_moved ? m_floors : m_rest, first, normal, facet);
        }
        for (const Extrude_wall& wall : detached.walls) {
            const GEO::index_t a      = source_mesh.facet_corners.vertex(wall.corner_a);
            const GEO::index_t b      = source_mesh.facet_corners.vertex(wall.corner_b);
            const glm::dvec3   at_a   = get_position(source_mesh, a);
            const glm::dvec3   at_b   = get_position(source_mesh, b);
            const glm::dvec3   rate_a = sign * directions[mesh.facet_corners.vertex(wall.corner_a)];
            const glm::dvec3   rate_b = sign * directions[mesh.facet_corners.vertex(wall.corner_b)];
            const glm::dvec3   across = glm::cross(at_b - at_a, rate_a + rate_b);
            const double       size   = glm::length(at_b - at_a) * glm::length(rate_a + rate_b);
            if (!(glm::length(across) > (c_in_plane_slack * size))) {
                continue; // no edge, no direction, or along the edge
            }
            // Outward nothing is looked for: the wall of a facet that moves out of the solid is met by no ray, vertex or
            // edge. A wall that moves in can get onto it all the same.
            const bool     is_out = (glm::dot(rate_a + rate_b, get_unit_normal(source_mesh, wall.detached_facet)) > 0.0);
            const uint32_t first  = static_cast<uint32_t>(m_corners.size());
            m_corners.push_back(Reach_corner{.place = at_a, .rate = glm::dvec3{0.0}, .vertex = a});
            m_corners.push_back(Reach_corner{.place = at_b, .rate = glm::dvec3{0.0}, .vertex = b});
            m_corners.push_back(Reach_corner{.place = at_b, .rate = rate_b,          .vertex = b});
            m_corners.push_back(Reach_corner{.place = at_a, .rate = rate_a,          .vertex = a});
            add_target(is_out ? m_out_walls : m_walls, first, glm::normalize(across), wall.detached_facet);
            const double length = glm::length(at_b - at_a);
            const double bend   = std::abs(glm::dot(glm::cross(at_b - at_a, rate_a), rate_b));
            m_targets.back().is_plane = !(bend > (c_in_plane_slack * length * glm::length(rate_a) * glm::length(rate_b)));
            if (m_targets.back().is_plane && !is_out) {
                const double share = std::min((c_ray_inset_slacks * m_slack) / length, 0.25);
                for (const double at : {share, 1.0 - share}) {
                    m_probes.push_back(Reach_probe{.origin = glm::mix(at_a, at_b, at), .direction = glm::mix(rate_a, rate_b, at), .a = a, .b = b});
                }
            }
        }
        for (Reach_tree* const tree : {&m_rest, &m_floors, &m_walls, &m_out_walls}) {
            // Nothing asks for the facets taken when they move as the rays do and nothing stays.
            if (!tree->boxes.empty() && ((tree != &m_floors) || !m_is_alike || !m_rest.boxes.empty())) {
                // Up to a horizon a node holds the box it has there, which is tighter than the least and most rate.
                const bool has_horizon = (m_horizon < c_never) && (m_horizon > 0.0);
                build_box_tree(
                    tree->boxes, tree->nodes, 0, static_cast<uint32_t>(tree->boxes.size()),
                    [this, has_horizon](Reach_node& node, const Reach_box& box) {
                        const Reach_target& target = m_targets[box.index];
                        node.rate_min = glm::min(node.rate_min, has_horizon ? (box.min + (m_horizon * target.rate_min)) : target.rate_min);
                        node.rate_max = glm::max(node.rate_max, has_horizon ? (box.max + (m_horizon * target.rate_max)) : target.rate_max);
                    }
                );
                if (has_horizon) {
                    for (Reach_node& node : tree->nodes) {
                        node.rate_min = (node.rate_min - node.min) / m_horizon;
                        node.rate_max = (node.rate_max - node.max) / m_horizon;
                    }
                }
            }
        }
    }

    // Lowers io_reach to the amount at which the ray leaves the solid.
    void cast(const Reach_ray& ray, Extrude_reach& io_reach)
    {
        // Out through the back of a target, and in through the front of one: a ray that comes in first started outside.
        double       back       = io_reach.amount;
        double       front      = std::numeric_limits<double>::infinity();
        GEO::index_t back_facet = GEO::NO_INDEX;
        const auto test = [this, &ray, &back, &front, &back_facet](const Reach_target& target) {
            const double clear  = glm::dot(target.normal, ray.corner - m_corners[target.first].place);
            const double height = glm::dot(target.normal, ray.origin - m_corners[target.first].place);
            const double slope  = glm::dot(target.normal, ray.direction) - target.plane_rate;
            // The corner is clear of the plane and the ray not along it: else round-off alone says where they meet.
            if (!(std::abs(clear) > m_slack) || !(std::abs(slope) > (c_in_plane_slack * ray.speed)) || ((clear < 0.0) != (slope > 0.0)) || ((height < 0.0) != (slope > 0.0))) {
                return;
            }
            // Where the ray goes through the plane tells whether it is met. The amount is that of the corner, unless
            // the ray is so nearly along the plane that the two are a thousand times further apart than ray and corner.
            const bool   is_back = (slope > 0.0);
            const double through = -height / slope;
            const double amount  = ((std::abs(clear - height) * ray.speed) > (1000.0 * std::abs(slope) * glm::length(ray.origin - ray.corner))) ? through : (-clear / slope);
            if (!(amount < (is_back ? back : front)) || holds(target, ray.vertex) || !is_inside(target, ray.origin + (through * ray.direction), through, Reach_outline::strict)) {
                return;
            }
            if (is_back) {
                back       = amount;
                back_facet = target.facet;
            } else {
                front = amount;
            }
        };
        walk(m_rest, ray.origin, ray.origin, ray.direction, back, test);
        if (!m_is_alike) { // facets that move as every ray does are met by none
            walk(m_floors, ray.origin, ray.origin, ray.direction, back, test);
        }
        walk(m_walls, ray.origin, ray.origin, ray.direction, back, test);
        if ((back_facet != GEO::NO_INDEX) && !(((back - front) * ray.speed) > m_slack)) {
            io_reach.amount = back;
            io_reach.facet  = back_facet;
        }
    }

    // Lowers io_reach to the amount at which a facet that moves in gets to the vertex, which stays, inside its outline.
    void meet_vertex(const glm::dvec3& place, const GEO::index_t vertex, Extrude_reach& io_reach)
    {
        const auto test = [this, &place, vertex, &io_reach](const Reach_target& target) {
            const double height = glm::dot(target.normal, place - m_corners[target.first].place);
            const double slope  = -target.plane_rate;
            if (!(height < -m_slack) || !(slope > c_in_plane_slack)) {
                return;
            }
            const double amount = -height / slope;
            if ((amount < io_reach.amount) && !holds(target, vertex) && is_inside(target, place, amount, Reach_outline::left_out)) {
                io_reach.amount = amount;
                io_reach.facet  = target.facet;
            }
        };
        walk(m_floors, place, place, glm::dvec3{0.0}, io_reach.amount, test);
    }

    // Lowers io_reach to the amount at which a wall, as it grows, gets to the point where the edge, which stays, goes
    // through its plane between its uprights.
    void meet_edge(const glm::dvec3& p, const glm::dvec3& q, const GEO::index_t p_vertex, const GEO::index_t q_vertex, Extrude_reach& io_reach)
    {
        const auto test = [this, &p, &q, p_vertex, q_vertex, &io_reach](const Reach_target& target) {
            const Reach_corner& a        = m_corners[target.first];
            const Reach_corner& b        = m_corners[target.first + 1];
            const glm::dvec3&   rate_b   = m_corners[target.first + 2].rate;
            const glm::dvec3&   rate_a   = m_corners[target.first + 3].rate;
            const double        height_p = glm::dot(target.normal, p - a.place);
            const double        height_q = glm::dot(target.normal, q - a.place);
            // An edge that ends in the plane or lies in it touches the wall; a wall that is no plane is not looked at.
            if (!target.is_plane || !(std::abs(height_p) > m_slack) || !(std::abs(height_q) > m_slack) || ((height_p < 0.0) == (height_q < 0.0)) || holds(target, p_vertex) || holds(target, q_vertex)) {
                return;
            }
            const glm::dvec3 offset = (p + ((height_p / (height_p - height_q)) * (q - p))) - a.place;
            const glm::dvec3 base   = b.place - a.place;
            const glm::dvec3 spread = rate_b - rate_a;
            const auto turn = [&target](const glm::dvec3& u, const glm::dvec3& v) -> double { return glm::dot(target.normal, glm::cross(u, v)); };
            // The point is on the line of the moved edge: turn(base + amount * spread, offset - amount * rate_a) = 0.
            std::array<double, 2> roots{};
            const int             count = get_positive_roots(turn(base, offset), turn(spread, offset) - turn(base, rate_a), -turn(spread, rate_a), roots);
            for (int i = 0; i < count; ++i) {
                const double     amount = roots[i];
                const glm::dvec3 along  = base + (amount * spread);
                const glm::dvec3 from_a = offset - (amount * rate_a);
                const double     length = glm::length(along);
                const double     place  = (length > 0.0) ? (glm::dot(from_a, along) / length) : 0.0;
                if ((amount < io_reach.amount) && ((amount * glm::length(rate_a)) > m_slack) && (place > m_slack) && (place < (length - m_slack))) {
                    io_reach.amount = amount;
                    io_reach.facet  = target.facet;
                }
            }
        };
        walk(m_walls, p, q, glm::dvec3{0.0}, io_reach.amount, test);
    }

    // Lowers io_reach to the amount at which a wall gets onto a facet that stays or onto another wall, in one plane.
    void meet_in_plane(Extrude_reach& io_reach)
    {
        // The two probes of a wall follow each other.
        for (std::size_t first = 0; (first + 1) < m_probes.size(); first += 2) {
            double       entry = io_reach.amount;
            GEO::index_t facet = GEO::NO_INDEX;
            bool         is_on = false; // from the start: a turned wall, which no amount makes right
            for (const Reach_probe& probe : {m_probes[first], m_probes[first + 1]}) {
                const double speed = glm::length(probe.direction);
                const auto test = [this, &probe, speed, &entry, &facet, &is_on](const Reach_target& target) {
                    // A wall within the slack of a flat edge of a facet lies on it, as for the turned walls.
                    const double height = glm::dot(target.normal, probe.origin - m_corners[target.first].place);
                    const double slope  = glm::dot(target.normal, probe.direction) - target.plane_rate;
                    if (!target.is_plane || (std::abs(slope) > (std::sin(glm::radians(selection_angle_slack_degrees)) * speed))) {
                        return;
                    }
                    const double amount = get_entry_in_plane(target, probe.origin, probe.direction, speed);
                    if (!(amount < c_never) || (std::abs(height + (amount * slope)) > m_slack)) {
                        return;
                    }
                    if (amount == 0.0) {
                        is_on = true;
                    } else if ((amount < entry) && !holds(target, probe.a) && !holds(target, probe.b)) {
                        entry = amount;
                        facet = target.facet;
                    }
                };
                if (speed > 0.0) {
                    walk(m_rest,      probe.origin, probe.origin, probe.direction, entry, test);
                    walk(m_walls,     probe.origin, probe.origin, probe.direction, entry, test);
                    walk(m_out_walls, probe.origin, probe.origin, probe.direction, entry, test);
                }
            }
            if (!is_on && (facet != GEO::NO_INDEX)) {
                io_reach.amount = entry;
                io_reach.facet  = facet;
            }
        }
    }

private:
    class Visit
    {
    public:
        uint32_t node {0};
        double   entry{0.0};
    };

    // test(target) for the targets whose boxes the box of `p` and `q`, moving along `direction`, is in at an amount up
    // to `most`, which the test may lower. The boxes are along the axes of the frame.
    template <typename Test>
    void walk(const Reach_tree& tree, const glm::dvec3& p, const glm::dvec3& q, const glm::dvec3& in_direction, const double& most, const Test& test)
    {
        if (tree.nodes.empty()) {
            return;
        }
        const glm::dvec3 low       = glm::min(m_frame * p, m_frame * q);
        const glm::dvec3 high      = glm::max(m_frame * p, m_frame * q);
        const glm::dvec3 direction = m_frame * in_direction;
        m_stack.clear();
        m_stack.push_back(Visit{.node = 0, .entry = get_entry(low, high, direction, tree.nodes[0], most)});
        while (!m_stack.empty()) {
            const Visit visit = m_stack.back();
            m_stack.pop_back();
            if (!(visit.entry < most)) {
                continue; // a test lowers `most` alone
            }
            const Reach_node& node = tree.nodes[visit.node];
            if (node.count == 0) {
                Visit first {.node = node.left,  .entry = get_entry(low, high, direction, tree.nodes[node.left],  most)};
                Visit second{.node = node.right, .entry = get_entry(low, high, direction, tree.nodes[node.right], most)};
                if (second.entry < first.entry) {
                    std::swap(first, second);
                }
                if (second.entry < c_never) {
                    m_stack.push_back(second);
                }
                if (first.entry < c_never) {
                    m_stack.push_back(first); // the nearer is taken first
                }
                continue;
            }
            for (uint32_t i = node.first; i < (node.first + node.count); ++i) {
                test(m_targets[tree.boxes[i].index]);
            }
        }
    }

    void add_target(Reach_tree& tree, const uint32_t first, const glm::dvec3& normal, const GEO::index_t facet)
    {
        const bool       has_horizon = (m_horizon < c_never) && (m_horizon > 0.0);
        const glm::dvec3 place       = m_frame * m_corners[first].place;
        const glm::dvec3 rate        = m_frame * m_corners[first].rate;
        Reach_box        box{.min = place, .max = place, .index = static_cast<uint32_t>(m_targets.size())};
        Reach_target     target{
            .rate_min = rate,
            .rate_max = rate,
            .first    = first,
            .count    = static_cast<uint32_t>(m_corners.size()) - first,
            .normal   = normal,
            .facet    = facet
        };
        glm::dvec3 end_min = place + (has_horizon ? (m_horizon * rate) : glm::dvec3{0.0});
        glm::dvec3 end_max = end_min;
        for (uint32_t i = first; i < (first + target.count); ++i) {
            const glm::dvec3 at    = m_frame * m_corners[i].place;
            const glm::dvec3 moves = m_frame * m_corners[i].rate;
            box.min            = glm::min(box.min,         at);
            box.max            = glm::max(box.max,         at);
            target.rate_min    = glm::min(target.rate_min, moves);
            target.rate_max    = glm::max(target.rate_max, moves);
            target.plane_rate += glm::dot(normal, m_corners[i].rate) / static_cast<double>(target.count);
            if (has_horizon) {
                end_min = glm::min(end_min, at + (m_horizon * moves));
                end_max = glm::max(end_max, at + (m_horizon * moves));
            }
        }
        // Up to a horizon each coordinate is within the line from its bound at 0 to its bound there.
        if (has_horizon) {
            target.rate_min = (end_min - box.min) / m_horizon;
            target.rate_max = (end_max - box.max) / m_horizon;
        }
        box.min -= glm::dvec3{m_slack};
        box.max += glm::dvec3{m_slack};
        tree.boxes.push_back(box);
        m_targets.push_back(target);
    }

    [[nodiscard]] auto holds(const Reach_target& target, const GEO::index_t vertex) const -> bool
    {
        for (uint32_t i = target.first; i < (target.first + target.count); ++i) {
            if (m_corners[i].vertex == vertex) {
                return true;
            }
        }
        return false;
    }

    // The least amount up to `most` at which the moving box is in the box of the node; c_never when it is at none.
    [[nodiscard]] auto get_entry(const glm::dvec3& from, const glm::dvec3& to, const glm::dvec3& direction, const Reach_node& node, const double most) const -> double
    {
        double low  = 0.0;
        double high = most;
        for (int axis = 0; axis < 3; ++axis) {
            // to + a * direction >= min + a * rate_min, and from + a * direction <= max + a * rate_max
            const double low_rate  = direction[axis] - node.rate_min[axis];
            const double low_gap   = node.min[axis] - to[axis];
            const double high_rate = direction[axis] - node.rate_max[axis];
            const double high_gap  = node.max[axis] - from[axis];
            if (low_rate > 0.0) {
                low = std::max(low, low_gap / low_rate);
            } else if (low_rate < 0.0) {
                high = std::min(high, low_gap / low_rate);
            } else if (low_gap > 0.0) {
                return c_never;
            }
            if (high_rate > 0.0) {
                high = std::min(high, high_gap / high_rate);
            } else if (high_rate < 0.0) {
                low = std::max(low, high_gap / high_rate);
            } else if (high_gap < 0.0) {
                return c_never;
            }
        }
        if (!(low <= high)) {
            return c_never;
        }
        // What is left up to `most` moves the two by less than the slack: nothing there is met sooner than at `most`.
        const glm::dvec3 rate = glm::max(glm::abs(direction - node.rate_min), glm::abs(direction - node.rate_max));
        return (((most - low) * glm::length(rate)) <= (2.0 * m_slack)) ? c_never : low;
    }

    // The amount at which the point, which moves along the plane of the target, gets inside it: 0 when it does so at
    // the start, c_never when it does not get there.
    [[nodiscard]] auto get_entry_in_plane(const Reach_target& target, const glm::dvec3& origin, const glm::dvec3& direction, const double speed) -> double
    {
        const auto turn = [&target](const glm::dvec3& u, const glm::dvec3& v) -> double { return glm::dot(target.normal, glm::cross(u, v)); };
        // The directions of a wall come from float places: off by the share that the slack is of its edge.
        const double edge      = glm::length(m_corners[target.first + 1].place - m_corners[target.first].place);
        const bool   is_wall   = (target.rate_min != glm::dvec3{0.0}) || (target.rate_max != glm::dvec3{0.0});
        const double along_any = c_in_plane_slack + ((is_wall && (edge > 0.0)) ? ((2.0 * m_slack) / edge) : 0.0);
        m_amounts.clear();
        m_amounts.push_back(0.0);
        for (uint32_t i = 0; i < target.count; ++i) {
            const Reach_corner& a      = m_corners[target.first + i];
            const Reach_corner& b      = m_corners[target.first + ((i + 1) % target.count)];
            const glm::dvec3    base   = b.place - a.place;
            const glm::dvec3    spread = b.rate - a.rate;
            const glm::dvec3    offset = origin - a.place;
            const glm::dvec3    rate   = direction - a.rate;
            // The point is on the line of the edge: turn(base + amount * spread, offset + amount * rate) = 0.
            std::array<double, 2> roots{};
            const int             count = get_positive_roots(turn(base, offset), turn(base, rate) + turn(spread, offset), turn(spread, rate), roots);
            for (int k = 0; k < count; ++k) {
                const glm::dvec3 along  = base + (roots[k] * spread);
                const double     length = glm::length(along);
                const double     place  = (length > 0.0) ? (glm::dot(offset + (roots[k] * rate), along) / length) : 0.0;
                // Not where the point goes along the edge: round-off alone says where they meet.
                if ((place > -m_slack) && (place < (length + m_slack)) && (std::abs(turn(along, rate)) > (along_any * speed * length))) {
                    m_amounts.push_back(roots[k]);
                }
            }
        }
        std::ranges::sort(m_amounts);
        m_amounts.push_back(2.0 * m_amounts.back()); // past the last edge nothing changes
        for (std::size_t i = 0; (i + 1) < m_amounts.size(); ++i) {
            const double middle = 0.5 * (m_amounts[i] + m_amounts[i + 1]);
            if ((((m_amounts[i + 1] - m_amounts[i]) * speed) > (2.0 * m_slack)) && is_inside(target, origin + (middle * direction), middle, Reach_outline::strict)) {
                return ((m_amounts[i] * speed) > (2.0 * m_slack)) ? m_amounts[i] : 0.0;
            }
        }
        return c_never;
    }

    // Whether the point of the plane is in the target as it is at the amount.
    [[nodiscard]] auto is_inside(const Reach_target& target, const glm::dvec3& point, const double amount, const Reach_outline outline) -> bool
    {
        const glm::dvec3 axis_u = glm::normalize(glm::cross(target.normal, (std::abs(target.normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
        const glm::dvec3 axis_v = glm::cross(target.normal, axis_u);
        m_outline.clear();
        for (uint32_t i = target.first; i < (target.first + target.count); ++i) {
            const glm::dvec3 offset = (m_corners[i].place + (amount * m_corners[i].rate)) - point;
            m_outline.push_back(glm::dvec2{glm::dot(offset, axis_u), glm::dot(offset, axis_v)});
        }
        bool is_odd  = false;
        bool is_near = false; // an edge inside a face
        for (std::size_t i = 0, end = m_outline.size(); i < end; ++i) {
            const glm::dvec2& a      = m_outline[i];
            const glm::dvec2& b      = m_outline[(i + 1) % end];
            const glm::dvec2  along  = b - a;
            const double      length = glm::dot(along, along);
            const double      share  = (length > 0.0) ? std::clamp(-glm::dot(a, along) / length, 0.0, 1.0) : 0.0;
            if (!(glm::length(a + (share * along)) > m_slack)) {
                if ((outline == Reach_outline::strict) || m_corners[target.first + i].is_outline) {
                    return false;
                }
                is_near = true;
            }
            // Crossings of the edge with the half line from the point along u.
            if (((a.y > 0.0) != (b.y > 0.0)) && ((a.x + ((-a.y / (b.y - a.y)) * along.x)) > 0.0)) {
                is_odd = !is_odd;
            }
        }
        return is_odd || is_near;
    }

    double                    m_slack  {0.0};
    double                    m_horizon{c_never};
    glm::dmat3                m_frame  {1.0}; // from the space to the axes of the boxes
    std::vector<Reach_corner> m_corners;
    std::vector<Reach_target> m_targets;
    Reach_tree                m_rest;   // the facets that stay
    Reach_tree                m_floors; // the facets taken
    Reach_tree                m_walls;     // of the facets that move in
    Reach_tree                m_out_walls; // of those that move out: for meet_in_plane() alone
    bool                      m_is_alike{false}; // every facet taken moves as every ray does
    std::vector<Reach_probe>  m_probes;
    std::vector<Visit>        m_stack;
    std::vector<glm::dvec2>   m_outline;
    std::vector<double>       m_amounts;
};

} // anonymous namespace

auto get_corner_inside(const glm::dvec3& previous, const glm::dvec3& at, const glm::dvec3& next, const glm::dvec3& normal) -> Corner_inside
{
    const double to_next     = glm::length(next - at);
    const double to_previous = glm::length(previous - at);
    if (!(to_next > 0.0) || !(to_previous > 0.0)) {
        return Corner_inside{};
    }
    const glm::dvec3 u     = (next - at) / to_next;
    const glm::dvec3 v     = (previous - at) / to_previous;
    const double     pi    = std::numbers::pi;
    const double     raw   = std::atan2(glm::dot(glm::cross(u, v), normal), glm::dot(u, v));
    const double     angle = (raw > 0.0) ? raw : (raw + (2.0 * pi)); // inside the facet, from u to v
    const double     turn  = c_corner_inside_turn * angle;
    return Corner_inside{
        .direction = (std::cos(turn) * u) + (std::sin(turn) * glm::cross(normal, u)),
        .sine      = std::min(std::sin(std::min(turn, 0.5 * pi)), std::sin(std::min(angle - turn, 0.5 * pi))),
        .angle     = angle
    };
}

auto get_extrude_reach(
    const Geometry&                   source,
    const GEO::Mesh&                  mesh,
    const std::set<GEO::index_t>&     facets,
    const Detached_facets&            detached,
    const std::span<const glm::dvec3> directions,
    const double                      sign,
    const double                      most
) -> Extrude_reach
{
    const GEO::Mesh&       source_mesh = source.get_mesh();
    const GEO::index_t     copies      = source_mesh.vertices.nb(); // the vertices from here on are at an outline
    const double           slack       = get_reach_slack(source_mesh);
    std::vector<bool>      is_moved(source_mesh.facets.nb(), false);
    for (const GEO::index_t facet : facets) {
        is_moved[facet] = true;
    }
    // A ray for each corner at an outline of the facets that move against their normals, and one for each vertex inside.
    std::vector<Reach_ray> rays;
    std::vector<bool>      is_taken(copies, false);
    for (const GEO::index_t facet : facets) {
        const glm::dvec3   normal = get_unit_normal(source_mesh, facet);
        const GEO::index_t first  = source_mesh.facets.corners_begin(facet);
        const GEO::index_t count  = source_mesh.facets.nb_vertices(facet);
        for (GEO::index_t i = 0; i < count; ++i) {
            const GEO::index_t vertex    = mesh.facet_corners.vertex(first + i);
            const glm::dvec3   direction = sign * directions[vertex];
            if (!(glm::dot(direction, normal) < 0.0) || ((vertex < copies) && is_taken[vertex])) {
                continue;
            }
            if (vertex < copies) {
                is_taken[vertex] = true;
            }
            const GEO::index_t origin = source_mesh.facet_corners.vertex(first + i);
            const glm::dvec3   at     = get_position(source_mesh, origin);
            rays.push_back(Reach_ray{
                .origin = get_ray_origin(
                    get_position(source_mesh, source_mesh.facet_corners.vertex(first + ((i + count - 1) % count))), at,
                    get_position(source_mesh, source_mesh.facet_corners.vertex(first + ((i + 1) % count))), normal, slack
                ),
                .corner    = at,
                .direction = direction,
                .speed     = glm::length(direction),
                .vertex    = origin
            });
        }
    }
    Extrude_reach reach{.amount = most};
    if (rays.empty()) {
        return reach;
    }
    Reach_search search{source, mesh, is_moved, detached, directions, sign, rays, slack, most};
    for (const Reach_ray& ray : rays) {
        search.cast(ray, reach);
    }
    search.meet_in_plane(reach);
    // What stays against what moves: its vertices against the facets, its edges against the walls.
    if (facets.size() == source_mesh.facets.nb()) {
        return reach;
    }
    std::vector<bool> is_staying(source_mesh.vertices.nb(), false);
    for (GEO::index_t facet = 0, end = source_mesh.facets.nb(); facet < end; ++facet) {
        if (!is_moved[facet]) {
            for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
                is_staying[source_mesh.facet_corners.vertex(corner)] = true;
            }
        }
    }
    for (GEO::index_t vertex = 0, end = source_mesh.vertices.nb(); vertex < end; ++vertex) {
        if (is_staying[vertex]) {
            search.meet_vertex(get_position(source_mesh, vertex), vertex, reach);
        }
    }
    for (GEO::index_t edge = 0, end = source_mesh.edges.nb(); edge < end; ++edge) {
        const std::span<const GEO::index_t> edge_facets = source.get_edge_facets(edge);
        if (std::ranges::any_of(edge_facets, [&is_moved](const GEO::index_t facet) { return !is_moved[facet]; })) {
            const GEO::index_t a = source_mesh.edges.vertex(edge, 0);
            const GEO::index_t b = source_mesh.edges.vertex(edge, 1);
            search.meet_edge(get_position(source_mesh, a), get_position(source_mesh, b), a, b, reach);
        }
    }
    return reach;
}

} // namespace erhe::geometry::operation
