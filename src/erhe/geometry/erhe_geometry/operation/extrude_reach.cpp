#include "erhe_geometry/operation/extrude_reach.hpp"

#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/box_tree.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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
    glm::dvec3   rate_min   {0.0};
    glm::dvec3   rate_max   {0.0};
    uint32_t     first      {0};   // corner
    uint32_t     count      {0};
    glm::dvec3   normal     {0.0}; // out of the solid
    double       plane_rate {0.0}; // of the plane along the normal
    GEO::index_t facet      {GEO::NO_INDEX};
};

// Holds its targets at every amount a: within min + a * rate_min and max + a * rate_max. first and count are boxes.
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
    included, // a point within the slack of the outline is inside
    left_out  // and one within the slack of an edge that a wall stands on is not
};

class Reach_ray
{
public:
    glm::dvec3   origin   {0.0};
    glm::dvec3   direction{0.0};
    double       speed    {0.0};
    GEO::index_t vertex   {GEO::NO_INDEX}; // of the source
};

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
        const std::span<const Reach_ray>  rays
    )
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
        double           place_size  = 0.0;
        for (GEO::index_t vertex = 0, end = source_mesh.vertices.nb(); vertex < end; ++vertex) {
            const glm::dvec3 place = glm::abs(get_position(source_mesh, vertex));
            place_size = std::max(place_size, std::max(place.x, std::max(place.y, place.z)));
        }
        m_slack = c_limit_rounding * place_size; // float places tell no less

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
            const uint32_t first = static_cast<uint32_t>(m_corners.size());
            m_corners.push_back(Reach_corner{.place = at_a, .rate = glm::dvec3{0.0}, .vertex = a});
            m_corners.push_back(Reach_corner{.place = at_b, .rate = glm::dvec3{0.0}, .vertex = b});
            m_corners.push_back(Reach_corner{.place = at_b, .rate = rate_b,          .vertex = b});
            m_corners.push_back(Reach_corner{.place = at_a, .rate = rate_a,          .vertex = a});
            add_target(m_walls, first, glm::normalize(across), wall.detached_facet);
        }
        for (Reach_tree* const tree : {&m_rest, &m_floors, &m_walls}) {
            // Nothing asks for the facets taken when they move as the rays do and nothing stays.
            if (!tree->boxes.empty() && ((tree != &m_floors) || !m_is_alike || !m_rest.boxes.empty())) {
                build_box_tree(
                    tree->boxes, tree->nodes, 0, static_cast<uint32_t>(tree->boxes.size()),
                    [this](Reach_node& node, const Reach_box& box) {
                        node.rate_min = glm::min(node.rate_min, m_targets[box.index].rate_min);
                        node.rate_max = glm::max(node.rate_max, m_targets[box.index].rate_max);
                    }
                );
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
            const double height = glm::dot(target.normal, ray.origin - m_corners[target.first].place);
            const double slope  = glm::dot(target.normal, ray.direction) - target.plane_rate;
            // The ray starts clear of the plane and is not along it: else round-off alone says where they meet.
            if (!(std::abs(height) > m_slack) || !(std::abs(slope) > (c_in_plane_slack * ray.speed)) || ((height < 0.0) != (slope > 0.0))) {
                return;
            }
            const bool   is_back = (slope > 0.0);
            const double amount  = -height / slope;
            if (!(amount < (is_back ? back : front)) || holds(target, ray.vertex) || !is_inside(target, ray.origin + (amount * ray.direction), amount, Reach_outline::included)) {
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
            // An edge that ends in the plane or lies in it touches the wall.
            if (!(std::abs(height_p) > m_slack) || !(std::abs(height_q) > m_slack) || ((height_p < 0.0) == (height_q < 0.0)) || holds(target, p_vertex) || holds(target, q_vertex)) {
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
        walk(m_walls, glm::min(p, q), glm::max(p, q), glm::dvec3{0.0}, io_reach.amount, test);
    }

private:
    class Visit
    {
    public:
        uint32_t node {0};
        double   entry{0.0};
    };

    // test(target) for the targets whose boxes the box from `low` to `high`, moving along `direction`, is in at an
    // amount up to `most`, which the test may lower.
    template <typename Test>
    void walk(const Reach_tree& tree, const glm::dvec3& low, const glm::dvec3& high, const glm::dvec3& direction, const double& most, const Test& test)
    {
        if (tree.nodes.empty()) {
            return;
        }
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
        Reach_box    box{.min = m_corners[first].place, .max = m_corners[first].place, .index = static_cast<uint32_t>(m_targets.size())};
        Reach_target target{
            .rate_min = m_corners[first].rate,
            .rate_max = m_corners[first].rate,
            .first    = first,
            .count    = static_cast<uint32_t>(m_corners.size()) - first,
            .normal   = normal,
            .facet    = facet
        };
        for (uint32_t i = first; i < (first + target.count); ++i) {
            box.min            = glm::min(box.min,         m_corners[i].place);
            box.max            = glm::max(box.max,         m_corners[i].place);
            target.rate_min    = glm::min(target.rate_min, m_corners[i].rate);
            target.rate_max    = glm::max(target.rate_max, m_corners[i].rate);
            target.plane_rate += glm::dot(normal, m_corners[i].rate) / static_cast<double>(target.count);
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
                if ((outline == Reach_outline::left_out) && m_corners[target.first + i].is_outline) {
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

    double                    m_slack{0.0};
    std::vector<Reach_corner> m_corners;
    std::vector<Reach_target> m_targets;
    Reach_tree                m_rest;   // the facets that stay
    Reach_tree                m_floors; // the facets taken
    Reach_tree                m_walls;
    bool                      m_is_alike{false}; // every facet taken moves as every ray does
    std::vector<Visit>        m_stack;
    std::vector<glm::dvec2>   m_outline;
};

} // anonymous namespace

auto get_extrude_reach(
    const Geometry&                   source,
    const GEO::Mesh&                  mesh,
    const std::set<GEO::index_t>&     facets,
    const Detached_facets&            detached,
    const std::span<const glm::dvec3> directions,
    const double                      sign
) -> Extrude_reach
{
    // The vertices of the facets that move against their normals, each once.
    const GEO::Mesh&       source_mesh = source.get_mesh();
    std::vector<bool>      is_moved(source_mesh.facets.nb(), false);
    for (const GEO::index_t facet : facets) {
        is_moved[facet] = true;
    }
    std::vector<Reach_ray> rays;
    std::vector<bool>      is_taken(mesh.vertices.nb(), false);
    for (const GEO::index_t facet : facets) {
        const glm::dvec3 normal = get_unit_normal(source_mesh, facet);
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            const GEO::index_t vertex    = mesh.facet_corners.vertex(corner);
            const glm::dvec3   direction = sign * directions[vertex];
            if (!is_taken[vertex] && (glm::dot(direction, normal) < 0.0)) {
                const GEO::index_t origin = source_mesh.facet_corners.vertex(corner);
                is_taken[vertex] = true;
                rays.push_back(Reach_ray{.origin = get_position(source_mesh, origin), .direction = direction, .speed = glm::length(direction), .vertex = origin});
            }
        }
    }
    Extrude_reach reach;
    if (rays.empty()) {
        return reach;
    }
    Reach_search search{source, mesh, is_moved, detached, directions, sign, rays};
    for (const Reach_ray& ray : rays) {
        search.cast(ray, reach);
    }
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
