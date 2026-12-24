#include "level/kit_ring_wall.hpp"

#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_profile.hpp"
#include "level/kit_shape_checks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <tuple>
#include <utility>

namespace editor {

namespace {

constexpr float       c_pi          = std::numbers::pi_v<float>;
constexpr float       c_turn        = 2.0f * c_pi;
constexpr float       c_key_noise   = 1.0e-5f; // radians: corners in one direction from the axis have one key
constexpr std::size_t c_no_opening  = std::numeric_limits<std::size_t>::max();
constexpr uint32_t    c_no_vertex   = std::numeric_limits<uint32_t>::max();
constexpr float       c_off_outline = 1.0f / 40.0f; // of its distance from the axis, a side of an opening: a circle about 15 sides or more is within

// The angle from the frame's +z toward its +x, in (-pi, pi].
[[nodiscard]] auto get_key(const glm::vec2& point) -> float
{
    const float key = std::atan2(point.x, point.y);
    return (key <= (c_key_noise - c_pi)) ? c_pi : key;
}

// Counter-clockwise from the first key to the second, in [0, 2 pi).
[[nodiscard]] auto get_turn(const float from, const float to) -> float
{
    return (to < from) ? (to - from + c_turn) : (to - from);
}

// Above 0 where b is counter-clockwise from a, seen from above.
[[nodiscard]] auto get_cross(const glm::vec2& a, const glm::vec2& b) -> float
{
    return (b.x * a.y) - (a.x * b.y);
}

// How far the outline, which goes once around the axis, is from it in the direction of the point.
[[nodiscard]] auto get_reach(const std::span<const glm::vec2> outline, const glm::vec2& point) -> float
{
    const glm::vec2 direction = glm::normalize(point);
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const glm::vec2& a      = outline[i];
        const glm::vec2& b      = outline[(i + 1) % outline.size()];
        const float      after  = get_cross(a, direction);
        const float      before = -get_cross(b, direction); // as the next side's after, to the bit: a corner lies on one of its two sides
        if ((after >= 0.0f) && (before > 0.0f)) {
            return get_cross(a, b) / (after + before);
        }
    }
    return 0.0f;
}

// The size check_kit_mesh() measures by.
[[nodiscard]] auto get_extent(const Kit_ring_wall& wall) -> float
{
    float extent = std::max(1.0f, wall.high_y - wall.low_y);
    for (const glm::vec2& point : wall.outer) {
        extent = std::max({extent, 2.0f * std::abs(point.x), 2.0f * std::abs(point.y)});
    }
    return extent;
}

// Whether the points, counter-clockwise seen from above, make a facet check_kit_mesh() takes, with a margin for rounding.
[[nodiscard]] auto is_convex(const std::span<const glm::vec2> points, const float extent) -> bool
{
    float area = 0.0f;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const glm::vec2& at     = points[i];
        const glm::vec2  before = at - points[(i + points.size() - 1) % points.size()];
        const glm::vec2  after  = points[(i + 1) % points.size()] - at;
        const float      length = glm::length(after);
        if (!(length > (c_kit_near_miss_distance * extent)) || !(get_cross(before, after) > (1.0e-5f * glm::length(before) * length))) {
            return false;
        }
        area += 0.5f * get_cross(at - points[0], points[(i + 1) % points.size()] - points[0]);
    }
    return area > (2.0e-9f * extent * extent);
}

// The two faces of the wall.
enum class Ring : unsigned int { outer = 0, inner };
constexpr std::array c_rings{Ring::outer, Ring::inner};

// A corner of an outline or a jamb's end, in one of the faces.
class Ring_point
{
public:
    glm::vec2   position{0.0f};
    float       key     {0.0f};
    std::size_t corner  {0};
    std::size_t opening {c_no_opening}; // of a jamb
    std::size_t side    {0};            // likewise: 0 the first jamb, 1 the last
};

class Ring_points
{
public:
    std::vector<Ring_point> points; // by rising key
    std::vector<float>      s;      // of the texture, around from the first point
    float                   period{0.0f};
};

// A line through the wall from an outer point to an inner one. From it to the next one goes a cell, solid or an opening's.
class Link
{
public:
    std::size_t outer       {0};
    std::size_t inner       {0};
    std::size_t opening     {c_no_opening}; // of a jamb
    std::size_t side        {0};
    std::size_t cell_opening{c_no_opening};
};

// The openings of equal jambs.
class Opening_stack
{
public:
    std::array<Kit_wall_jamb, 2>           jambs;
    std::array<std::array<float, 2>, 2>    keys; // by ring and side
    std::vector<const Kit_wall_opening*>   openings;
};

// The wall seen from above, and its heights: every height at which an opening starts or ends goes all around.
class Ring_wall_plan
{
public:
    explicit Ring_wall_plan(const Kit_ring_wall& wall);

    // Why the points make no wall, else empty.
    [[nodiscard]] auto check() const -> std::string;

    [[nodiscard]] auto get_ring(const Ring ring) const -> const Ring_points& { return m_rings[static_cast<std::size_t>(ring)]; }
    [[nodiscard]] auto is_open (std::size_t cell, std::size_t band) const -> bool;
    // The points of the ring from the link of the cell to the next link.
    void               get_run (Ring ring, std::size_t cell, std::vector<std::size_t>& out_indices) const;
    // Their keys, which rise along the run: past the back they go on by a turn.
    void               get_run_keys(Ring ring, std::span<const std::size_t> run, std::vector<float>& out_keys) const;

    std::vector<Opening_stack> stacks;
    std::vector<Link>          links;
    std::vector<float>         levels;

private:
    void               add_ring    (Ring ring, const Kit_ring_wall& wall);
    void               add_links   (const Kit_ring_wall& wall);
    [[nodiscard]] auto find_opening(Ring ring, float key) const -> std::size_t;
    [[nodiscard]] auto check_ring  (Ring ring) const -> std::string;
    [[nodiscard]] auto check_cells () const -> std::string;

    std::array<Ring_points, 2> m_rings;
    float                      m_extent;
    float                      m_least; // two points nearer than this are one
};

Ring_wall_plan::Ring_wall_plan(const Kit_ring_wall& wall)
    : levels  {wall.low_y, wall.high_y}
    , m_extent{get_extent(wall)}
    , m_least {c_kit_near_miss_distance * m_extent}
{
    for (const Kit_wall_opening& opening : wall.openings) {
        const std::vector<Opening_stack>::iterator known = std::ranges::find(stacks, opening.jambs, &Opening_stack::jambs);
        if (known != stacks.end()) {
            known->openings.push_back(&opening);
        } else {
            stacks.push_back(Opening_stack{
                .jambs    = opening.jambs,
                .keys     = {{{get_key(opening.jambs[0].outer), get_key(opening.jambs[1].outer)}, {get_key(opening.jambs[0].inner), get_key(opening.jambs[1].inner)}}},
                .openings = {&opening}
            });
        }
        levels.push_back(opening.low_y);
        levels.push_back(opening.high_y);
    }
    std::ranges::sort(levels);
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    add_ring(Ring::outer, wall);
    add_ring(Ring::inner, wall);
    add_links(wall);
}

auto Ring_wall_plan::find_opening(const Ring ring, const float key) const -> std::size_t
{
    for (std::size_t o = 0; o < stacks.size(); ++o) {
        const std::array<float, 2>& keys = stacks[o].keys[static_cast<std::size_t>(ring)];
        if (get_turn(keys[0], key) < get_turn(keys[0], keys[1])) {
            return o;
        }
    }
    return c_no_opening;
}

// The outline's corners but those too near a jamb or inside an opening with a throat, and the jambs.
void Ring_wall_plan::add_ring(const Ring ring, const Kit_ring_wall& wall)
{
    Ring_points&                     out     = m_rings[static_cast<std::size_t>(ring)];
    const std::span<const glm::vec2> outline = (ring == Ring::outer) ? wall.outer : wall.inner;
    for (std::size_t k = 0; k < outline.size(); ++k) {
        // One key for both corners of a line through the axis: how the triangles of the level faces run depends on it.
        const float outer_key = get_key(wall.outer[k]);
        const float own_key   = get_key(outline[k]);
        const float key       = (std::abs(own_key - outer_key) <= c_key_noise) ? outer_key : own_key;
        const float margin    = std::max(wall.clearance, m_least) / glm::length(outline[k]); // a corner at the jamb itself goes too
        bool        keep      = true;
        for (const Opening_stack& stack : stacks) {
            for (const float jamb_key : stack.keys[static_cast<std::size_t>(ring)]) {
                keep = keep && (std::min(get_turn(jamb_key, key), get_turn(key, jamb_key)) >= margin);
            }
        }
        const std::size_t opening = find_opening(ring, key);
        if (keep && ((opening == c_no_opening) || !stacks[opening].jambs[0].throat.has_value())) {
            out.points.push_back(Ring_point{.position = outline[k], .key = key, .corner = k});
        }
    }
    for (std::size_t o = 0; o < stacks.size(); ++o) {
        for (std::size_t side = 0; side < 2; ++side) {
            const Kit_wall_jamb& jamb = stacks[o].jambs[side];
            out.points.push_back(Ring_point{
                .position = (ring == Ring::outer) ? jamb.outer : jamb.inner, .key = stacks[o].keys[static_cast<std::size_t>(ring)][side], .opening = o, .side = side
            });
        }
    }
    std::ranges::stable_sort(out.points, {}, &Ring_point::key);

    // Around, the texture is a whole number of tiles long.
    const std::size_t count  = out.points.size();
    float             length = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        out.s.push_back(length);
        length += glm::length(out.points[(i + 1) % count].position - out.points[i].position);
    }
    out.period = get_kit_around_length(length);
    for (float& s : out.s) {
        s *= out.period / length;
    }
}

// The jambs, and each corner that both faces have on the same side of the jambs.
void Ring_wall_plan::add_links(const Kit_ring_wall& wall)
{
    std::vector<std::size_t> inner_corners(wall.inner.size(), m_rings[1].points.size());
    std::vector<std::size_t> inner_jambs  (2 * stacks.size(), 0);
    for (std::size_t i = 0; i < m_rings[1].points.size(); ++i) {
        const Ring_point& point = m_rings[1].points[i];
        if (point.opening == c_no_opening) {
            inner_corners[point.corner] = i;
        } else {
            inner_jambs[(2 * point.opening) + point.side] = i;
        }
    }
    for (std::size_t i = 0; i < m_rings[0].points.size(); ++i) {
        const Ring_point& point = m_rings[0].points[i];
        if (point.opening != c_no_opening) {
            links.push_back(Link{
                .outer = i, .inner = inner_jambs[(2 * point.opening) + point.side], .opening = point.opening, .side = point.side,
                .cell_opening = (point.side == 0) ? point.opening : c_no_opening
            });
            continue;
        }
        const std::size_t inner = inner_corners[point.corner];
        if (inner == m_rings[1].points.size()) {
            continue;
        }
        const std::size_t opening = find_opening(Ring::outer, point.key);
        if (opening == find_opening(Ring::inner, m_rings[1].points[inner].key)) {
            links.push_back(Link{.outer = i, .inner = inner, .cell_opening = opening});
        }
    }
}

auto Ring_wall_plan::is_open(const std::size_t cell, const std::size_t band) const -> bool
{
    const std::size_t opening = links[cell].cell_opening;
    return (opening != c_no_opening) && std::ranges::any_of(stacks[opening].openings, [this, band](const Kit_wall_opening* const entry) {
        return (entry->low_y <= levels[band]) && (levels[band + 1] <= entry->high_y);
    });
}

void Ring_wall_plan::get_run(const Ring ring, const std::size_t cell, std::vector<std::size_t>& out_indices) const
{
    const std::size_t count = get_ring(ring).points.size();
    const Link&       a     = links[cell];
    const Link&       b     = links[(cell + 1) % links.size()];
    const std::size_t last  = (ring == Ring::outer) ? b.outer : b.inner;
    out_indices.clear();
    for (std::size_t i = (ring == Ring::outer) ? a.outer : a.inner; ; i = (i + 1) % count) {
        out_indices.push_back(i);
        if (i == last) {
            break;
        }
    }
}

void Ring_wall_plan::get_run_keys(const Ring ring, const std::span<const std::size_t> run, std::vector<float>& out_keys) const
{
    out_keys.clear();
    for (const std::size_t index : run) {
        out_keys.push_back(get_ring(ring).points[index].key + ((index < run.front()) ? c_turn : 0.0f));
    }
}

// The level faces from link to link, as Ring_wall_maker::add_level_face() makes them, up and down.
auto Ring_wall_plan::check_cells() const -> std::string
{
    std::array<std::vector<std::size_t>, 2> runs;
    std::array<std::vector<float>, 2>       keys;
    for (std::size_t cell = 0; cell < links.size(); ++cell) {
        for (const Ring ring : c_rings) {
            const std::size_t r = static_cast<std::size_t>(ring);
            get_run(ring, cell, runs[r]);
            get_run_keys(ring, runs[r], keys[r]);
        }
        const auto get_outer = [this, &runs](const std::size_t i) { return m_rings[0].points[runs[0][i]].position; };
        const auto get_inner = [this, &runs](const std::size_t i) { return m_rings[1].points[runs[1][i]].position; };
        bool       is_sound  = true;
        const auto check     = [this, &is_sound](const std::initializer_list<glm::vec2> points) {
            is_sound = is_sound && is_convex(std::span<const glm::vec2>{points.begin(), points.size()}, m_extent);
        };
        if ((runs[0].size() == 2) && (runs[1].size() == 2)) {
            check({get_outer(0), get_outer(1), get_inner(1), get_inner(0)});
        } else {
            const auto check_outer = [&](const std::size_t i, const std::size_t j) { check({get_outer(i), get_outer(i + 1), get_inner(j)}); };
            const auto check_inner = [&](const std::size_t i, const std::size_t j) { check({get_outer(i), get_inner(j + 1), get_inner(j)}); };
            visit_kit_band(keys[0], keys[1], check_outer, check_inner);
            visit_kit_band(keys[1], keys[0], [&](const std::size_t j, const std::size_t i) { check_inner(i, j); }, [&](const std::size_t j, const std::size_t i) { check_outer(i, j); });
        }
        if (!is_sound) {
            const glm::vec2 at = get_outer(0);
            return fmt::format("The wall folds or bends inward from ({}, {}) on: the inner points there are turned against the outer ones", at.x, at.y);
        }
    }
    return {};
}

auto Ring_wall_plan::check_ring(const Ring ring) const -> std::string
{
    const char* const              name   = (ring == Ring::outer) ? "outer" : "inner";
    const std::vector<Ring_point>& points = get_ring(ring).points;
    const std::size_t              count  = points.size();
    if (count < 3) {
        return fmt::format("The {} face has {} points; it takes 3 or more", name, count);
    }
    float length = 0.0f;
    float widest = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const Ring_point& a    = points[i];
        const Ring_point& b    = points[(i + 1) % count];
        const float       step = glm::distance(a.position, b.position);
        if (step <= m_least) {
            return fmt::format("Two points of the {} face are one, at ({}, {})", name, a.position.x, a.position.y);
        }
        length += step;
        widest = std::max(widest, step);
    }
    if (widest >= (0.499f * length)) {
        return fmt::format("The {} face goes around no room", name);
    }
    // Between the first jamb of an opening and its last is no other one.
    std::vector<const Ring_point*> jambs;
    for (const Ring_point& point : points) {
        if (point.opening != c_no_opening) {
            jambs.push_back(&point);
        }
    }
    for (std::size_t i = 0; i < jambs.size(); ++i) {
        const Ring_point& a = *jambs[i];
        const Ring_point& b = *jambs[(i + 1) % jambs.size()];
        if ((a.side == 0) && ((b.side == 0) || (a.opening != b.opening))) {
            return fmt::format("Two openings overlap on the {} face, at ({}, {})", name, b.position.x, b.position.y);
        }
    }
    return {};
}

auto Ring_wall_plan::check() const -> std::string
{
    for (std::size_t i = 0; (i + 1) < levels.size(); ++i) {
        if ((levels[i + 1] - levels[i]) <= m_least) {
            return fmt::format("The heights {} and {} are nearly one", levels[i], levels[i + 1]);
        }
    }
    for (const Ring ring : c_rings) {
        if (std::string problem = check_ring(ring); !problem.empty()) {
            return problem;
        }
    }
    const std::size_t inner_count = m_rings[1].points.size();
    std::size_t       around      = 0;
    for (std::size_t i = 0; i < links.size(); ++i) {
        around += (links[(i + 1) % links.size()].inner + inner_count - links[i].inner) % inner_count;
    }
    if ((links.size() < 2) || (around != inner_count)) {
        return "The points of the inner face come in another order than those of the outer one";
    }
    return check_cells();
}

[[nodiscard]] auto is_finite(const glm::vec2& point) -> bool
{
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto check_outline(const std::span<const glm::vec2> outline, const char* const name) -> std::string
{
    if (!std::ranges::all_of(outline, is_finite)) {
        return fmt::format("The {} outline is not finite", name);
    }
    float turned = 0.0f;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const glm::vec2& a     = outline[i];
        const glm::vec2& b     = outline[(i + 1) % outline.size()];
        const float      cross = get_cross(a, b);
        if (!(cross > 0.0f)) {
            return fmt::format("The {} outline does not run counter-clockwise around the axis, seen from above, at the point {}", name, i + 1);
        }
        turned += std::atan2(cross, glm::dot(a, b));
    }
    return (turned > (3.0f * c_pi)) ? fmt::format("The {} outline runs around the axis more than once", name) : std::string{};
}

[[nodiscard]] auto check_jamb(const Kit_ring_wall& wall, const Kit_wall_jamb& jamb) -> std::string
{
    const glm::vec2 throat = jamb.throat.value_or(0.5f * (jamb.outer + jamb.inner));
    if (!is_finite(jamb.outer) || !is_finite(jamb.inner) || !is_finite(throat)) {
        return "is not finite";
    }
    const float inside  = glm::length(jamb.inner);
    const float outside = glm::length(jamb.outer);
    if (!(inside > 0.0f) || !(inside < get_reach(wall.outer, jamb.inner)) || !(outside > get_reach(wall.inner, jamb.outer))) {
        return "does not go from the outer face to the inner one";
    }
    if (!(inside < glm::length(throat)) || !(glm::length(throat) < outside)) {
        return "has its middle point outside the wall";
    }
    for (const auto& [point, outline, name] : {std::tuple{jamb.outer, wall.outer, "outer"}, std::tuple{jamb.inner, wall.inner, "inner"}}) {
        const float reach = get_reach(outline, point);
        if (std::abs(glm::length(point) - reach) > (c_off_outline * reach)) {
            return fmt::format("has a point that is not on the {} outline, at ({}, {})", name, point.x, point.y);
        }
    }
    return {};
}

// The sides by way of their middle points: what is between them makes level faces in two halves, and where the opening
// reaches an end of the wall, that end goes on to the middle points.
[[nodiscard]] auto check_throats(const Kit_ring_wall& wall, const Kit_wall_opening& opening) -> std::string
{
    const auto& [first, last] = opening.jambs;
    const glm::vec2 first_throat = first.throat.value();
    const glm::vec2 last_throat  = last.throat.value();
    if (!(get_cross(first_throat, last_throat) > 0.0f)) {
        return "has its middle points in another order than its sides";
    }
    const auto is_between = [&first, &last](const glm::vec2& throat) {
        return
            ((get_cross(first.outer, throat) >= 0.0f) || (get_cross(first.inner, throat) >= 0.0f)) &&
            ((get_cross(throat, last.outer) >= 0.0f) || (get_cross(throat, last.inner) >= 0.0f));
    };
    if (!is_between(first_throat) || !is_between(last_throat)) {
        return "has a middle point that is not between its sides, seen from the axis";
    }
    const float      extent     = get_extent(wall);
    const std::array outer_half {first.outer,  last.outer,  last_throat, first_throat};
    const std::array inner_half {first_throat, last_throat, last.inner,  first.inner};
    if (!is_convex(outer_half, extent) || !is_convex(inner_half, extent)) {
        return "bends inward at a middle point";
    }
    const std::array first_end{first.outer, first_throat, first.inner};
    const std::array last_end {last.inner,  last_throat,  last.outer};
    const bool       is_at_end = (opening.low_y == wall.low_y) || (opening.high_y == wall.high_y);
    if (is_at_end && (!is_convex(first_end, extent) || !is_convex(last_end, extent))) {
        return "reaches the low or high y of the wall, where it takes sides that are narrower in the middle than the line from their outer to their inner points";
    }
    return {};
}

[[nodiscard]] auto check_opening(const Kit_ring_wall& wall, const Kit_wall_opening& opening) -> std::string
{
    for (const Kit_wall_jamb& jamb : opening.jambs) {
        if (std::string problem = check_jamb(wall, jamb); !problem.empty()) {
            return problem;
        }
    }
    if (opening.jambs[0].throat.has_value() != opening.jambs[1].throat.has_value()) {
        return "has a middle point on one side alone";
    }
    if (!(get_cross(opening.jambs[0].outer, opening.jambs[1].outer) > 0.0f) || !(get_cross(opening.jambs[0].inner, opening.jambs[1].inner) > 0.0f)) {
        return "does not run counter-clockwise from its first side to its second, seen from above, by less than half a turn";
    }
    if (!(opening.low_y < opening.high_y) || !(opening.low_y >= wall.low_y) || !(opening.high_y <= wall.high_y)) {
        return fmt::format("goes from the height {} to {}, in a wall from {} to {}", opening.low_y, opening.high_y, wall.low_y, wall.high_y);
    }
    return opening.jambs[0].throat.has_value() ? check_throats(wall, opening) : std::string{};
}

class Ring_wall_maker
{
public:
    Ring_wall_maker(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_ring_wall& wall);

    void build();

private:
    [[nodiscard]] auto get_vertex(Ring ring, std::size_t index, std::size_t level) -> uint32_t;
    [[nodiscard]] auto get_throat(std::size_t link, std::size_t level) -> uint32_t;
    [[nodiscard]] auto has_throat(std::size_t link) const -> bool;
    void add_walls     (std::size_t cell, std::size_t band);
    void add_jamb      (std::size_t link, std::size_t band);
    void add_level_face(std::size_t cell, std::size_t level);
    void add_throat_end(std::size_t link, std::size_t level);

    Kit_mesh_builder&                    m_builder;
    const Kit_frame&                     m_frame;
    const Ring_wall_plan                 m_plan;
    std::array<std::vector<uint32_t>, 2> m_vertices; // by level and point
    std::vector<uint32_t>                m_throat_vertices;
};

Ring_wall_maker::Ring_wall_maker(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_ring_wall& wall)
    : m_builder{builder}
    , m_frame  {frame}
    , m_plan   {wall}
{
    for (const Ring ring : c_rings) {
        m_vertices[static_cast<std::size_t>(ring)].assign(m_plan.levels.size() * m_plan.get_ring(ring).points.size(), c_no_vertex);
    }
    m_throat_vertices.assign(m_plan.levels.size() * m_plan.links.size(), c_no_vertex);
}

// Vertices are made when a facet first uses them: a corner over a doorway has none under its head.
auto Ring_wall_maker::get_vertex(const Ring ring, const std::size_t index, const std::size_t level) -> uint32_t
{
    const Ring_points& points = m_plan.get_ring(ring);
    uint32_t&          entry  = m_vertices[static_cast<std::size_t>(ring)][(level * points.points.size()) + index];
    if (entry == c_no_vertex) {
        // The faces' (s, t), each unmirrored seen from its side, t down from the wall's top.
        const glm::vec2& at = points.points[index].position;
        const float      y  = m_plan.levels[level];
        const float      s  = (ring == Ring::outer) ? points.s[index] : -points.s[index];
        entry = m_builder.add_vertex(m_frame.at(glm::vec3{at.x, y, at.y}), glm::vec2{s, m_plan.levels.back() - y});
    }
    return entry;
}

auto Ring_wall_maker::has_throat(const std::size_t link) const -> bool
{
    const std::size_t opening = m_plan.links[link].opening;
    return (opening != c_no_opening) && m_plan.stacks[opening].jambs[0].throat.has_value();
}

auto Ring_wall_maker::get_throat(const std::size_t link, const std::size_t level) -> uint32_t
{
    uint32_t& entry = m_throat_vertices[(level * m_plan.links.size()) + link];
    if (entry == c_no_vertex) {
        const Link&     at     = m_plan.links[link];
        const glm::vec2 throat = m_plan.stacks[at.opening].jambs[at.side].throat.value();
        entry = m_builder.add_vertex(m_frame.at(glm::vec3{throat.x, m_plan.levels[level], throat.y}));
    }
    return entry;
}

// The cell's outer and inner faces over the band: strips of the vertices' (s, t), s unwrapped across the first point.
void Ring_wall_maker::add_walls(const std::size_t cell, const std::size_t band)
{
    std::vector<std::size_t> run;
    std::vector<uint32_t>    low;
    std::vector<uint32_t>    high;
    for (const Ring ring : c_rings) {
        m_plan.get_run(ring, cell, run);
        low.clear();
        high.clear();
        for (const std::size_t index : run) {
            low.push_back(get_vertex(ring, index, band));
            high.push_back(get_vertex(ring, index, band + 1));
        }
        const Kit_texture_scope texture_scope{m_builder, m_plan.get_ring(ring).period, Kit_texture_kind::metric};
        if (ring == Ring::outer) {
            m_builder.add_strip(low, high);
        } else {
            m_builder.add_strip(high, low);
        }
    }
}

// The face through the wall at a link with an opening on one side.
void Ring_wall_maker::add_jamb(const std::size_t link, const std::size_t band)
{
    const std::size_t before      = (link + m_plan.links.size() - 1) % m_plan.links.size();
    const bool        open_before = m_plan.is_open(before, band);
    const bool        open_after  = m_plan.is_open(link, band);
    if (open_before == open_after) {
        return;
    }
    const Link& at = m_plan.links[link];
    std::vector<uint32_t> low {get_vertex(Ring::outer, at.outer, band)};
    std::vector<uint32_t> high{get_vertex(Ring::outer, at.outer, band + 1)};
    if (has_throat(link)) {
        low.push_back(get_throat(link, band));
        high.push_back(get_throat(link, band + 1));
    }
    low.push_back(get_vertex(Ring::inner, at.inner, band));
    high.push_back(get_vertex(Ring::inner, at.inner, band + 1));
    if (open_after) {
        m_builder.add_strip(low, high, Kit_strip_path::open, Kit_strip_map::ruled);
    } else {
        m_builder.add_strip(high, low, Kit_strip_path::open, Kit_strip_map::ruled);
    }
}

// The level face of a cell with the wall on one side of the level: the wall's base and top, a head or a sill.
void Ring_wall_maker::add_level_face(const std::size_t cell, const std::size_t level)
{
    const bool has_below  = level > 0;
    const bool has_above  = (level + 1) < m_plan.levels.size();
    const bool open_below = has_below && m_plan.is_open(cell, level - 1);
    const bool open_above = has_above && m_plan.is_open(cell, level);
    const bool below      = has_below && !open_below;
    const bool above      = has_above && !open_above;
    if (below == above) {
        return;
    }
    const std::size_t next = (cell + 1) % m_plan.links.size();
    if (has_throat(cell) && (open_below || open_above)) {
        // By way of the throat, as the jambs are.
        const Link&                   from = m_plan.links[cell];
        const Link&                   to   = m_plan.links[next];
        const std::array<uint32_t, 3> a{get_vertex(Ring::outer, from.outer, level), get_throat(cell, level), get_vertex(Ring::inner, from.inner, level)};
        const std::array<uint32_t, 3> b{get_vertex(Ring::outer, to.outer,   level), get_throat(next, level), get_vertex(Ring::inner, to.inner,   level)};
        if (below) {
            m_builder.add_strip(b, a, Kit_strip_path::open, Kit_strip_map::none);
        } else {
            m_builder.add_strip(a, b, Kit_strip_path::open, Kit_strip_map::none);
        }
        return;
    }
    std::vector<std::size_t>             run;
    std::array<std::vector<uint32_t>, 2> vertices;
    std::array<std::vector<float>, 2>    keys;
    for (std::size_t r = 0; r < c_rings.size(); ++r) {
        m_plan.get_run(c_rings[r], cell, run);
        m_plan.get_run_keys(c_rings[r], run, keys[r]);
        for (const std::size_t index : run) {
            vertices[r].push_back(get_vertex(c_rings[r], index, level));
        }
    }
    // The face up runs from the outer points to the inner ones, a face down the other way.
    const std::size_t first  = below ? 0 : 1;
    const std::size_t second = 1 - first;
    if ((vertices[0].size() == 2) && (vertices[1].size() == 2)) {
        m_builder.add_strip(vertices[first], vertices[second], Kit_strip_path::open, Kit_strip_map::none);
    } else {
        m_builder.add_band(vertices[first], keys[first], vertices[second], keys[second], Kit_strip_map::none);
    }
}

// The wall's base or top beside an opening that reaches it goes on from the face of the solid cell to the throat.
void Ring_wall_maker::add_throat_end(const std::size_t link, const std::size_t level)
{
    const bool        is_top = (level + 1) == m_plan.levels.size();
    const Link&       at     = m_plan.links[link];
    const std::size_t cell   = (at.side == 0) ? link : ((link + m_plan.links.size() - 1) % m_plan.links.size());
    if (!has_throat(link) || !m_plan.is_open(cell, is_top ? (level - 1) : 0)) {
        return;
    }
    const uint32_t                outer = get_vertex(Ring::outer, at.outer, level);
    const uint32_t                inner = get_vertex(Ring::inner, at.inner, level);
    const uint32_t                throat = get_throat(link, level);
    const std::array<uint32_t, 2> side  = ((at.side == 0) == is_top) ? std::array{outer, throat} : std::array{inner, throat};
    const std::array<uint32_t, 2> point = ((at.side == 0) == is_top) ? std::array{inner, inner}  : std::array{outer, outer};
    m_builder.add_strip(side, point, Kit_strip_path::open, Kit_strip_map::none);
}

void Ring_wall_maker::build()
{
    const std::size_t cell_count = m_plan.links.size();
    for (std::size_t band = 0; (band + 1) < m_plan.levels.size(); ++band) {
        for (std::size_t cell = 0; cell < cell_count; ++cell) {
            if (!m_plan.is_open(cell, band)) {
                add_walls(cell, band);
            }
            add_jamb(cell, band);
        }
    }
    // Every level face maps as a flat face from the frame, so those of one level continue each other.
    const Kit_texture_frame flat_frame = get_kit_flat_frame(m_frame);
    for (std::size_t level = 0; level < m_plan.levels.size(); ++level) {
        for (std::size_t cell = 0; cell < cell_count; ++cell) {
            const uint32_t first_facet = m_builder.get_facet_count();
            add_level_face(cell, level);
            if ((level == 0) || ((level + 1) == m_plan.levels.size())) {
                add_throat_end(cell, level); // the link the cell starts at
            }
            m_builder.map_planar(first_facet, flat_frame);
        }
    }
}

} // anonymous namespace

auto check_kit_ring_wall(const Kit_ring_wall& wall) -> std::string
{
    if (wall.outer.size() < 3) {
        return fmt::format("The outer outline has {} points; it takes 3 or more", wall.outer.size());
    }
    if (wall.inner.size() != wall.outer.size()) {
        return fmt::format("The inner outline has {} points and the outer one {}: each has one for each of the other", wall.inner.size(), wall.outer.size());
    }
    if (!std::isfinite(wall.low_y) || !std::isfinite(wall.high_y) || !(wall.low_y < wall.high_y)) {
        return "The wall has no height: its high y is over its low y";
    }
    if (!std::isfinite(wall.clearance) || (wall.clearance < 0.0f)) {
        return fmt::format("The clearance is {}", wall.clearance);
    }
    for (const auto& [outline, name] : {std::pair{wall.outer, "outer"}, std::pair{wall.inner, "inner"}}) {
        if (std::string problem = check_outline(outline, name); !problem.empty()) {
            return problem;
        }
    }
    for (std::size_t k = 0; k < wall.outer.size(); ++k) {
        if (!(glm::length(wall.inner[k]) < get_reach(wall.outer, wall.inner[k])) || !(get_reach(wall.inner, wall.outer[k]) < glm::length(wall.outer[k]))) {
            return fmt::format("The inner outline reaches the outer one at the point {}", k + 1);
        }
    }
    const float extent = get_extent(wall);
    if (std::string refusal = check_kit_reach(extent); !refusal.empty()) {
        return refusal;
    }
    for (std::size_t k = 0; k < wall.outer.size(); ++k) {
        const std::size_t next = (k + 1) % wall.outer.size();
        if (!is_convex(std::array{wall.outer[k], wall.outer[next], wall.inner[next], wall.inner[k]}, extent)) {
            return fmt::format("The inner outline is turned against the outer one: the wall folds or bends inward between the points {} and {}", k + 1, next + 1);
        }
    }
    for (std::size_t i = 0; i < wall.openings.size(); ++i) {
        if (const std::string problem = check_opening(wall, wall.openings[i]); !problem.empty()) {
            return fmt::format("The opening {} {}", i + 1, problem);
        }
    }
    return Ring_wall_plan{wall}.check();
}

void add_kit_ring_wall(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_ring_wall& wall)
{
    Ring_wall_maker{builder, frame, wall}.build();
}

Kit_ring_wall_part::Kit_ring_wall_part(
    const std::shared_ptr<const Kit_profile>& outer,
    const std::shared_ptr<const Kit_profile>& inner,
    std::vector<Kit_wall_opening>&&           openings,
    const Kit_ring_wall&                      wall
)
    : m_outer   {outer}
    , m_inner   {inner}
    , m_openings{std::move(openings)}
    , m_wall    {.low_y = wall.low_y, .high_y = wall.high_y, .clearance = wall.clearance}
{
}

auto Kit_ring_wall_part::get_wall() const -> Kit_ring_wall
{
    return Kit_ring_wall{
        .outer = m_outer->points, .inner = m_inner->points, .low_y = m_wall.low_y, .high_y = m_wall.high_y, .openings = m_openings, .clearance = m_wall.clearance
    };
}

void Kit_ring_wall_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    add_kit_ring_wall(builder, frame, get_wall());
}

} // namespace editor
