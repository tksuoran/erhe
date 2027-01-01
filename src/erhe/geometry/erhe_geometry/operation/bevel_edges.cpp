#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/edit_mesh_operation.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/selection_rule.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace erhe::geometry::operation {

namespace {

// The width offset divides by sin(phi / 2); a sine below this (two facets
// folded almost onto each other) is clamped to it.
constexpr float c_min_half_angle_sine = 0.1f;

// Lines closer to parallel than this (squared sine of their angle) have no
// meet.
constexpr float c_parallel_epsilon = 1e-10f;

// 1 plus or minus the cosine of two directions below this: they are opposite, or one.
constexpr double c_least_bisector = 1e-6;

// Sums of weights closer than this are equal.
constexpr float c_same_weight_sum = 1e-3f;

// A flat edge is on the inner side of a chain when the sine of its angle to the chain is above this.
constexpr double c_least_inner_sine = 1e-3;

// Three points whose sines are below this for every amount stay on one line (doc/erhe/geometry.md "Bevel limit").
constexpr double c_limit_straight = 1e-5;

// Two points closer than this share of the way they came have met.
constexpr double c_limit_meet = 1e-5;

// Amounts closer than this share are one amount.
constexpr double c_limit_tie = 1e-6;

// An amount this share below the limit is at the limit: the limit is a float.
constexpr float c_limit_snap = 1e-5f;

// At the limit, vertices closer than this share of the size of the mesh have met, whatever way they came: float positions
// tell no less.
constexpr double c_weld_distance = 1e-6;

constexpr int c_max_weld_passes = 64;

// Two offset lines that reach an edge closer together than this share of their distances from the vertex reach it at one point.
constexpr float c_same_crossing = 1e-4f;

// Two such places further apart are one place where both are within this share of their mean and no bevel facet turns by more
// than a flat edge does (doc/erhe/geometry.md "Bevel corners").
constexpr double c_one_place = 1e-2;

// A vertex facet is in one plane when no corner is further from its mean plane than this share of its size: a square that
// folds by the angle of a flat edge along a diagonal (tan(0.1 degrees) / 8).
constexpr double c_flat_vertex_facet = 2.18e-4;

// A corner this share of the size of a vertex facet before the plane of three others that span that size is in that plane.
constexpr double c_hull_slack = 1e-6;

// With Bevel_between::planar loop slide takes the mean of two places when neither is further along the edge than this
// times the other: the two bevel facets then reach 0.75 to 1.5 times as far into the face as asked.
constexpr float c_slide_ratio = 2.0f;

// A corner of an edge facet whose sine is below this at the start is straight, and no limit.
constexpr double c_limit_start = 1e-9;

// A plane and a line whose sine is below this do not meet.
constexpr float c_least_crossing_sine = 1e-4f;

constexpr std::size_t c_no_boundary = std::numeric_limits<std::size_t>::max();

// Segments are clamped to this.
constexpr int c_max_segments = 1000;

// A profile at or above this is the square corner (infinite exponent).
constexpr float c_square_profile = 0.999f;

// Dense angle steps of the unit superellipse for its arc length.
constexpr int c_profile_arc_steps = 1024;

using Edge_key = std::pair<GEO::index_t, GEO::index_t>;

[[nodiscard]] auto make_key(const GEO::index_t a, const GEO::index_t b) -> Edge_key
{
    return (a < b) ? Edge_key{a, b} : Edge_key{b, a};
}

[[nodiscard]] auto safe_normalize(const GEO::vec3f& v, const GEO::vec3f& fallback) -> GEO::vec3f
{
    const float length = GEO::length(v);
    return (length > 1e-12f) ? (v / length) : fallback;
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

// The point of the unit superellipse |x|^r + |y|^r = 1 at angle theta in
// [0, pi / 2] (on the ray (cos theta, sin theta)); square: the max norm
// (infinite r).
[[nodiscard]] auto superellipse_point(const float theta, const float exponent, const bool square) -> GEO::vec2f
{
    const float c = std::max(0.0f, std::cos(theta));
    const float s = std::max(0.0f, std::sin(theta));
    const float m = std::max(c, s);
    float norm = m;
    if (!square) {
        norm = m * std::pow(std::pow(c / m, exponent) + std::pow(s / m, exponent), 1.0f / exponent);
    }
    return GEO::vec2f{c / norm, s / norm};
}

// The segments + 1 unit profile samples (x_k, y_k), k = 0 .. segments, from
// (1, 0) to (0, 1), spaced evenly by arc length and symmetric
// ((x_k, y_k) = (y_n-k, x_n-k)); doc/erhe/geometry.md "Bevel edges".
void compute_profile_samples(const int segments, const float profile, std::vector<GEO::vec2f>& out_samples)
{
    const std::size_t n = static_cast<std::size_t>(segments);
    out_samples.assign(n + 1, GEO::vec2f{0.0f, 0.0f});
    out_samples.front() = GEO::vec2f{1.0f, 0.0f};
    out_samples.back()  = GEO::vec2f{0.0f, 1.0f};
    if (n < 2) {
        return;
    }
    const bool  square   = (profile >= c_square_profile);
    const float exponent = square ? 0.0f : (1.0f / (1.0f - profile));
    const float quarter  = 0.5f * std::numbers::pi_v<float>;

    // Cumulative arc length over dense angle steps.
    std::vector<float> lengths(c_profile_arc_steps + 1, 0.0f);
    GEO::vec2f previous = superellipse_point(0.0f, exponent, square);
    for (int i = 1; i <= c_profile_arc_steps; ++i) {
        const float      theta = quarter * (static_cast<float>(i) / static_cast<float>(c_profile_arc_steps));
        const GEO::vec2f point = superellipse_point(theta, exponent, square);
        lengths[i] = lengths[i - 1] + GEO::length(point - previous);
        previous = point;
    }
    const float total = lengths.back();
    for (std::size_t k = 1; (2 * k) <= n; ++k) {
        float theta = 0.5f * quarter; // the middle sample of an even count
        if ((2 * k) < n) {
            const float target = total * (static_cast<float>(k) / static_cast<float>(n));
            int i = 0;
            while ((i < (c_profile_arc_steps - 1)) && (lengths[i + 1] < target)) {
                ++i;
            }
            const float span     = lengths[i + 1] - lengths[i];
            const float fraction = (span > 0.0f) ? std::clamp((target - lengths[i]) / span, 0.0f, 1.0f) : 0.0f;
            theta = quarter * ((static_cast<float>(i) + fraction) / static_cast<float>(c_profile_arc_steps));
        }
        const GEO::vec2f point = superellipse_point(theta, exponent, square);
        out_samples[k]     = point;
        out_samples[n - k] = GEO::vec2f{point.y, point.x};
    }
}

// The parameters (s, t) of the closest points a + s * u and b + t * v of two
// lines; nullopt when the lines are parallel.
[[nodiscard]] auto closest_parameters(
    const GEO::vec3f& a,
    const GEO::vec3f& u,
    const GEO::vec3f& b,
    const GEO::vec3f& v
) -> std::optional<std::pair<float, float>>
{
    const GEO::vec3f w0    = a - b;
    const float      uu    = GEO::dot(u, u);
    const float      uv    = GEO::dot(u, v);
    const float      vv    = GEO::dot(v, v);
    const float      uw    = GEO::dot(u, w0);
    const float      vw    = GEO::dot(v, w0);
    const float      denom = (uu * vv) - (uv * uv);
    if (denom <= (c_parallel_epsilon * uu * vv)) {
        return std::nullopt;
    }
    const float s = ((uv * vw) - (vv * uw)) / denom;
    const float t = ((uu * vw) - (uv * uw)) / denom;
    return std::pair<float, float>{s, t};
}

// An offset line relative to its bevel vertex, per unit amount: point +
// s * direction.
class Offset_line
{
public:
    GEO::vec3f point    {0.0f, 0.0f, 0.0f};
    GEO::vec3f direction{0.0f, 0.0f, 0.0f};
};

// The midpoint of the closest approach of two offset lines (their meet when
// they intersect); the mean of their points when they are parallel.
[[nodiscard]] auto meet(const Offset_line& line_a, const Offset_line& line_b) -> GEO::vec3f
{
    const std::optional<std::pair<float, float>> parameters = closest_parameters(line_a.point, line_a.direction, line_b.point, line_b.direction);
    if (!parameters.has_value()) {
        return 0.5f * (line_a.point + line_b.point);
    }
    const GEO::vec3f on_a = line_a.point + (parameters->first  * line_a.direction);
    const GEO::vec3f on_b = line_b.point + (parameters->second * line_b.direction);
    return 0.5f * (on_a + on_b);
}

// The meet of two offset lines of one plane; exact also where the edges are almost one line.
[[nodiscard]] auto meet_in_plane(const Offset_line& line_a, const Offset_line& line_b) -> GEO::vec3f
{
    const glm::dvec3 a{line_a.point.x, line_a.point.y, line_a.point.z};
    const glm::dvec3 b{line_b.point.x, line_b.point.y, line_b.point.z};
    const double     distance_a = glm::length(a);
    const double     distance_b = glm::length(b);
    if (!(distance_a > 0.0) || !(distance_b > 0.0)) {
        return 0.5f * (line_a.point + line_b.point);
    }
    const glm::dvec3 toward_a = a / distance_a;
    const glm::dvec3 toward_b = b / distance_b;
    const double     cosine   = glm::dot(toward_a, toward_b);
    if ((1.0 + cosine) < c_least_bisector) {
        return 0.5f * (line_a.point + line_b.point);
    }
    glm::dvec3 p = (0.5 * (distance_a + distance_b) / (1.0 + cosine)) * (toward_a + toward_b);
    if ((1.0 - cosine) > c_least_bisector) { // else the edges are one line
        p += (0.5 * (distance_a - distance_b) / (1.0 - cosine)) * (toward_a - toward_b);
    }
    return GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
}

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

// The parameter along the unit axis (a ring edge's direction from its bevel
// vertex) of the axis point closest to the offset line; nullopt when parallel.
[[nodiscard]] auto axis_parameter(const GEO::vec3f& axis, const Offset_line& line) -> std::optional<float>
{
    const std::optional<std::pair<float, float>> parameters = closest_parameters(GEO::vec3f{0.0f, 0.0f, 0.0f}, axis, line.point, line.direction);
    if (!parameters.has_value()) {
        return std::nullopt;
    }
    return parameters->first;
}

// Whether a vertex at `mean` along an edge between, in place of where `line` reaches it (`place`), leaves the bevel facet between
// `line` and `across` flat: its end turns about the beveled edge by less than the angle of a flat edge.
[[nodiscard]] auto is_flat_at_place(const double place, const double mean, const Offset_line& line, const Offset_line& across) -> bool
{
    const double ratio = mean / place;
    if (!(std::abs(ratio - 1.0) <= c_one_place)) {
        return false;
    }
    const glm::dvec3 p        = to_dvec3(line.point);
    const glm::dvec3 q        = to_dvec3(across.point);
    const double     sine     = std::abs(ratio - 1.0) * glm::length(glm::cross(p, q));
    const double     cosine   = glm::dot(p - q, (ratio * p) - q);
    const double     flat_tan = std::tan(selection_angle_slack_degrees * (std::numbers::pi / 180.0));
    return sine <= (flat_tan * cosine);
}

// A vertex of a rebuilt facet in the plane of the facet: origin + amount * direction.
class Limit_point
{
public:
    glm::dvec2 origin   {0.0};
    glm::dvec2 direction{0.0};
    bool       is_edge  {false}; // from here to the next point runs an edge of the source that is not flat
};

enum class Limit_event_kind : unsigned int
{
    none = 0,
    edge, // the edge of the source from point `edge` to the next one loses its length
    facet // a point reaches another point or edge of the facet, or a flat edge loses its length
};

class Limit_event
{
public:
    double           amount{std::numeric_limits<double>::infinity()};
    Limit_event_kind kind  {Limit_event_kind::none};
    std::size_t      edge  {0};
    bool             is_new{false}; // set by get_polygon_limit()
};

[[nodiscard]] auto cross_2d(const glm::dvec2& a, const glm::dvec2& b) -> double
{
    return (a.x * b.y) - (a.y * b.x);
}

// The roots above zero of c0 + c1 a + c2 a^2, rising; a root at zero is the start and no root.
[[nodiscard]] auto get_positive_roots(const double c0, const double c1, const double c2, std::array<double, 2>& out_roots) -> int
{
    int count = 0;
    const auto add = [&out_roots, &count](const double root) {
        if (std::isfinite(root) && (root > 0.0)) {
            out_roots[count++] = root;
        }
    };
    if (c0 == 0.0) {
        if (c2 != 0.0) {
            add(-c1 / c2);
        }
        return count;
    }
    if (c2 == 0.0) {
        if (c1 != 0.0) {
            add(-c0 / c1);
        }
        return count;
    }
    double discriminant = (c1 * c1) - (4.0 * c0 * c2);
    if (discriminant < 0.0) {
        if (discriminant < (-1e-9 * ((c1 * c1) + std::abs(4.0 * c0 * c2)))) {
            return 0;
        }
        discriminant = 0.0; // a touch: the rounding of a double root
    }
    const double q = -0.5 * (c1 + std::copysign(std::sqrt(discriminant), c1));
    add(q / c2);
    if (q != 0.0) {
        add(c0 / q);
    }
    if ((count == 2) && (out_roots[1] < out_roots[0])) {
        std::swap(out_roots[0], out_roots[1]);
    }
    return count;
}

// Lowers `event` to the least amount at which the polygon degenerates: two points meet, or a point reaches an edge.
void get_polygon_limit(const std::span<const Limit_point> points, Limit_event& event)
{
    const std::size_t n = points.size();
    const auto offer = [&event](const double amount, const Limit_event_kind kind, const std::size_t edge) {
        const bool is_less = amount < (event.amount * (1.0 - c_limit_tie));
        const bool is_tie  = !is_less && (amount <= (event.amount * (1.0 + c_limit_tie)));
        if (is_less || (is_tie && (kind == Limit_event_kind::edge) && (event.kind != Limit_event_kind::edge))) {
            event = Limit_event{.amount = is_less ? amount : std::min(amount, event.amount), .kind = kind, .edge = edge, .is_new = true};
        }
    };
    const glm::dvec2 zero{0.0};
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            const glm::dvec2 gap   = points[j].origin    - points[i].origin;
            const glm::dvec2 speed = points[j].direction - points[i].direction;
            if ((gap == zero) || (speed == zero)) {
                continue;
            }
            const double amount = -glm::dot(gap, speed) / glm::dot(speed, speed);
            if (!(amount > 0.0) || (amount > (event.amount * (1.0 + c_limit_tie)))) {
                continue;
            }
            if (glm::length(gap + (amount * speed)) > (c_limit_meet * (glm::length(gap) + (amount * glm::length(speed))))) {
                continue;
            }
            const bool is_next = (j == (i + 1));
            const bool is_wrap = (i == 0) && (j == (n - 1));
            const std::size_t edge = is_next ? i : j;
            offer(amount, ((is_next || is_wrap) && points[edge].is_edge) ? Limit_event_kind::edge : Limit_event_kind::facet, edge);
        }
    }
    std::array<double, 2> roots{};
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j       = (i + 1) % n;
        const glm::dvec2  s0      = points[j].origin    - points[i].origin;
        const glm::dvec2  s1      = points[j].direction - points[i].direction;
        const double      s0_size = glm::length(s0);
        const double      s1_size = glm::length(s1);
        for (std::size_t k = 0; k < n; ++k) {
            if ((k == i) || (k == j)) {
                continue;
            }
            const glm::dvec2 k0 = points[k].origin    - points[i].origin;
            const glm::dvec2 k1 = points[k].direction - points[i].direction;
            if ((s1 == zero) && (k1 == zero)) {
                continue;
            }
            const double k0_size = glm::length(k0);
            const double k1_size = glm::length(k1);
            double       c0      = cross_2d(s0, k0);
            const double c1      = cross_2d(s0, k1) + cross_2d(s1, k0);
            const double c2      = cross_2d(s1, k1);
            const bool   is_c0   = std::abs(c0) > (c_limit_straight * s0_size * k0_size);
            const bool   is_c1   = std::abs(c1) > (c_limit_straight * ((s0_size * k1_size) + (s1_size * k0_size)));
            const bool   is_c2   = std::abs(c2) > (c_limit_straight * s1_size * k1_size);
            if (!is_c0 && !is_c1 && !is_c2) {
                continue; // on one line for every amount: only a meeting of two points counts
            }
            if (!is_c0) {
                c0 = 0.0; // the point starts on the line
            }
            const int count = get_positive_roots(c0, c1, c2, roots);
            for (int r = 0; r < count; ++r) {
                const double amount = roots[r];
                if (amount > (event.amount * (1.0 + c_limit_tie))) {
                    break;
                }
                const glm::dvec2 edge   = s0 + (amount * s1);
                const glm::dvec2 to_k   = k0 + (amount * k1);
                const double     length = glm::length(edge);
                if (length <= (c_limit_meet * (s0_size + (amount * s1_size)))) {
                    continue; // the edge has no length here: a meeting of two points
                }
                const double t = glm::dot(to_k, edge) / (length * length);
                if ((t < -c_limit_meet) || (t > (1.0 + c_limit_meet))) {
                    continue;
                }
                offer(amount, Limit_event_kind::facet, 0);
                break;
            }
        }
    }
}

// Lowers `event` to the least amount at which a quad between two bevel vertices stops being convex seen along its own normal.
// Its corners are origin + amount * direction in 3D; at amount 0 it is the edge between the two origins, corners 0 and 1 at
// one end and 2 and 3 at the other.
void get_edge_facet_limit(const glm::dvec3& along, const std::array<glm::dvec3, 4>& d, Limit_event& event)
{
    // Vector area and corner triangles are amount * (first + amount * second).
    const glm::dvec3 normal_1 = 0.5 * glm::cross(along, (d[3] - d[1]) - (d[2] - d[0]));
    const glm::dvec3 normal_2 = 0.5 * glm::cross(d[2] - d[0], d[3] - d[1]);
    const glm::dvec3 first[4] = {
        glm::cross(d[1] - d[0], along),
        glm::cross(along, d[0] - d[1]),
        glm::cross(along, d[3] - d[2]),
        glm::cross(d[2] - d[3], along)
    };
    const glm::dvec3 second[4] = {
        glm::cross(d[1] - d[0], d[3] - d[0]),
        glm::cross(d[2] - d[1], d[0] - d[1]),
        glm::cross(d[3] - d[2], d[1] - d[2]),
        glm::cross(d[0] - d[3], d[2] - d[3])
    };
    std::array<double, 2> roots{};
    for (std::size_t i = 0; i < 4; ++i) {
        const double c0 = glm::dot(first[i], normal_1);
        if (!(c0 > (c_limit_start * glm::length(first[i]) * glm::length(normal_1)))) {
            continue; // straight or turned over at any amount: no matter of the amount
        }
        const double c1 = glm::dot(first[i], normal_2) + glm::dot(second[i], normal_1);
        const double c2 = glm::dot(second[i], normal_2);
        if ((get_positive_roots(c0, c1, c2, roots) > 0) && (roots[0] < (event.amount * (1.0 - c_limit_tie)))) {
            event = Limit_event{.amount = roots[0], .kind = Limit_event_kind::facet, .edge = 0, .is_new = true};
        }
    }
}

// One facet around a bevel vertex: the facet order there is
// prev_vertex, vertex, next_vertex.
class Wedge
{
public:
    GEO::index_t facet      {GEO::NO_INDEX};
    GEO::index_t next_vertex{GEO::NO_INDEX}; // far end of the ring edge before the wedge (e_j)
    GEO::index_t prev_vertex{GEO::NO_INDEX}; // far end of the ring edge after the wedge (e_j+1)
};

// The fan of a bevel vertex, counter-clockwise: wedge j lies between ring
// edges j and j + 1. A closed ring has as many edges as wedges (edge m is
// edge 0), an open one one more.
class Ring
{
public:
    std::vector<Wedge>        wedges;
    std::vector<GEO::index_t> edge_far_vertices;
    bool                      closed{false};
};

// The ring by faces (doc/erhe/geometry.md "Flat faces"): the flat edges left
// out, the wedges between two of the others one sector.
class Face_ring
{
public:
    class Sector
    {
    public:
        std::size_t first_wedge{0};
        std::size_t wedge_count{1};
    };
    std::vector<GEO::index_t> edge_far_vertices;
    std::vector<Sector>       sectors;
};

// The vector area of a facet and its unit normal (zero without area).
class Facet_area
{
public:
    glm::dvec3 vector_area{0.0};
    glm::dvec3 normal     {0.0};
};

// A sector whose chain of two can go to more than one of its wedges: wedges `low` up to `high` (not included).
class Chain_choice
{
public:
    GEO::index_t             vertex{GEO::NO_INDEX};
    Face_ring::Sector        sector;
    std::vector<std::size_t> chain;
    std::size_t              low  {0};
    std::size_t              high {0};
    std::size_t              split{0};
};

// A flat edge that a chain of two boundary vertices is joined to by a fan of triangles.
class Chain_fan
{
public:
    GEO::index_t             bevel_vertex{GEO::NO_INDEX};
    GEO::index_t             far_vertex  {GEO::NO_INDEX};
    GEO::index_t             facet       {GEO::NO_INDEX}; // the wedge it takes its attributes from
    std::vector<std::size_t> chain;
};

enum class Weight_precision : unsigned int
{
    single_precision = 0,
    double_precision // for the thin facets of a flat face
};

// A new vertex replacing a bevel vertex.
class Boundary_vertex
{
public:
    GEO::index_t bevel_vertex   {GEO::NO_INDEX};
    GEO::vec3f   direction      {0.0f, 0.0f, 0.0f}; // per unit amount, from the bevel vertex
    GEO::index_t edge_far_vertex{GEO::NO_INDEX};    // the far end of the ring edge it lies on (NO_INDEX: none)
    GEO::index_t scratch_vertex {GEO::NO_INDEX};
};

// A corner of a rebuilt facet: a new vertex (an index to the boundary vertices) or the old one, at this corner of the original.
class Rebuilt_corner
{
public:
    std::size_t boundary{c_no_boundary};
    std::size_t corner  {0};
};

// A facet with a corner at a bevel vertex, as it was before the bevel.
class Facet_record
{
public:
    std::vector<Edit_corner> corners;
    std::vector<GEO::vec3f>  positions;
    GEO::vec3f               normal{0.0f, 0.0f, 1.0f};
    GEO::index_t             source_facet{GEO::NO_INDEX};
};

class Bevel_edges : public Edit_mesh_operation
{
public:
    Bevel_edges(
        const Geometry&                                        source,
        Geometry&                                              destination,
        const std::set<std::pair<GEO::index_t, GEO::index_t>>& selected_edges,
        const Bevel_edges_options&                             options
    )
        : Edit_mesh_operation{source, destination}
        , m_options          {options}
        , m_amount_used      {options.amount}
    {
        m_options.segments = std::clamp(m_options.segments, 1, c_max_segments);
        m_options.profile  = std::clamp(m_options.profile, 0.0f, 1.0f);
        compute_profile_samples(m_options.segments, m_options.profile, m_profile_samples);
        const GEO::index_t vertex_count = m_edit_mesh.get_vertex_slot_count();
        for (const std::pair<GEO::index_t, GEO::index_t>& pair : selected_edges) {
            if ((pair.first >= vertex_count) || (pair.second >= vertex_count) || (pair.first == pair.second)) {
                continue;
            }
            const GEO::index_t edge = m_edit_mesh.find_edge(pair.first, pair.second);
            if (edge == GEO::NO_INDEX) {
                continue;
            }
            if (!is_bevelable(edge)) {
                log_operation->warn("bevel_edges: edge ({}, {}) is a boundary or non-manifold edge; skipped", pair.first, pair.second);
                const std::size_t facet_count = m_edit_mesh.get_edge(edge).facets.size();
                ++((facet_count < 2) ? m_skipped_boundary_edges : ((facet_count > 2) ? m_skipped_crowded_edges : m_skipped_opposed_edges));
                continue;
            }
            m_beveled.insert(make_key(pair.first, pair.second));
        }
    }

    void build(Bevel_edges_result* result)
    {
        if (!m_beveled.empty()) {
            build_rings();
        }
        if (!m_beveled.empty()) {
            compute_offsets();
            read_records();
            for (const std::pair<const GEO::index_t, Ring>& entry : m_rings) {
                place_boundary_vertices(entry.first, entry.second);
            }
            choose_chain_ends();
            prepare_rebuild();
            if ((result != nullptr) || (m_options.overlap == Bevel_overlap::clamp)) {
                compute_limit();
            }
            clamp_amount();
            rebuild();
            if (m_is_at_limit) {
                weld_at_limit();
            }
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

        m_dst_edge_facets.clear();
        for (const GEO::index_t facet : m_edge_facets) {
            m_dst_edge_facets.push_back(facet_to_dst[facet]);
        }
        std::sort(m_dst_edge_facets.begin(), m_dst_edge_facets.end());
        if (result == nullptr) {
            return;
        }
        result->boundary_vertices  .clear();
        result->boundary_directions.clear();
        result->edge_facets        .clear();
        result->vertex_facets      .clear();
        // m_boundary is in scratch vertex order; emit() keeps the order.
        for (const Boundary_vertex& boundary : m_boundary) {
            const GEO::index_t dst_vertex = get_emitted_vertex(boundary.scratch_vertex);
            if (dst_vertex == GEO::NO_INDEX) {
                continue;
            }
            result->boundary_vertices  .push_back(dst_vertex);
            result->boundary_directions.push_back(boundary.direction);
        }
        result->edge_facets       = m_dst_edge_facets;
        result->beveled_edges     = m_edge_facet_sides.size();
        result->amount_limit      = static_cast<float>(m_limit.amount);
        result->amount_used       = m_amount_used;
        result->limit_cause       = m_limit_cause;
        result->limit_edge        = m_limit_edge;
        result->limit_edge_length = m_limit_edge_length;
        result->limit_facet       = m_limit_facet;
        result->skipped_boundary_edges = m_skipped_boundary_edges;
        result->skipped_crowded_edges  = m_skipped_crowded_edges;
        result->skipped_opposed_edges  = m_skipped_opposed_edges;
        result->skipped_fan_edges      = m_skipped_fan_edges;
        for (const GEO::index_t facet : m_vertex_facets) {
            result->vertex_facets.push_back(facet_to_dst[facet]);
        }
        std::sort(result->vertex_facets.begin(), result->vertex_facets.end());
    }

    // The edge facets with their edges and vertices.
    void remap(Geometry_component_selection& dst) const
    {
        dst.vertices.clear();
        dst.facets  .clear();
        dst.edges   .clear();
        const GEO::Mesh& mesh = destination.get_mesh();
        for (const GEO::index_t facet : m_dst_edge_facets) {
            if (facet >= mesh.facets.nb()) {
                continue;
            }
            dst.facets.insert(facet);
            const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
            for (GEO::index_t local = 0; local < corner_count; ++local) {
                const GEO::index_t a = mesh.facets.vertex(facet, local);
                const GEO::index_t b = mesh.facets.vertex(facet, (local + 1) % corner_count);
                dst.vertices.insert(a);
                dst.edges.insert(make_key(a, b));
            }
        }
    }

private:
    [[nodiscard]] auto is_bevelable(const GEO::index_t edge) const -> bool
    {
        const Edit_edge& edit_edge = m_edit_mesh.get_edge(edge);
        if ((edit_edge.facets.size() != 2) || (edit_edge.facets[0] == edit_edge.facets[1])) {
            return false;
        }
        const GEO::index_t a = edit_edge.vertices[0];
        const GEO::index_t b = edit_edge.vertices[1];
        return (is_directed_in_facet(edit_edge.facets[0], a, b) != is_directed_in_facet(edit_edge.facets[1], a, b));
    }

    // True when the facet has b right after a.
    [[nodiscard]] auto is_directed_in_facet(const GEO::index_t facet, const GEO::index_t a, const GEO::index_t b) const -> bool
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

    // The fan of the vertex (doc/erhe/geometry.md "Bevel edges"); nullopt when it is not one fan.
    [[nodiscard]] auto make_ring(const GEO::index_t vertex) const -> std::optional<Ring>
    {
        std::vector<Wedge> wedges;
        for (const GEO::index_t facet : m_edit_mesh.get_vertex_facets(vertex)) {
            const std::span<const Edit_corner> corners = m_edit_mesh.get_facet_corners(facet);
            const std::size_t                  n       = corners.size();
            std::size_t                        count   = 0;
            std::size_t                        corner  = 0;
            for (std::size_t i = 0; i < n; ++i) {
                if (corners[i].vertex == vertex) {
                    ++count;
                    corner = i;
                }
            }
            if (count != 1) {
                return std::nullopt;
            }
            for (const Wedge& wedge : wedges) {
                if (wedge.facet == facet) {
                    return std::nullopt;
                }
            }
            wedges.push_back(Wedge{
                .facet       = facet,
                .next_vertex = corners[(corner + 1) % n].vertex,
                .prev_vertex = corners[(corner + n - 1) % n].vertex
            });
        }
        if (wedges.empty()) {
            return std::nullopt;
        }
        // Wedge g follows wedge f when g.next_vertex == f.prev_vertex.
        std::map<GEO::index_t, std::size_t> by_next;
        for (std::size_t i = 0; i < wedges.size(); ++i) {
            if (!by_next.emplace(wedges[i].next_vertex, i).second) {
                return std::nullopt;
            }
        }
        std::set<GEO::index_t> prev_vertices;
        for (const Wedge& wedge : wedges) {
            if (!prev_vertices.insert(wedge.prev_vertex).second) {
                return std::nullopt;
            }
        }
        std::size_t start       = 0;
        std::size_t start_count = 0;
        for (std::size_t i = 0; i < wedges.size(); ++i) {
            if (!prev_vertices.contains(wedges[i].next_vertex)) {
                start = i;
                ++start_count;
            }
        }
        if (start_count > 1) {
            return std::nullopt;
        }
        Ring ring{};
        ring.closed = (start_count == 0);
        std::size_t current = start;
        for (std::size_t step = 0; step < wedges.size(); ++step) {
            ring.wedges.push_back(wedges[current]);
            const std::map<GEO::index_t, std::size_t>::const_iterator next = by_next.find(wedges[current].prev_vertex);
            if (next == by_next.end()) {
                break;
            }
            current = next->second;
            if (current == start) {
                break;
            }
        }
        if (ring.wedges.size() != wedges.size()) {
            return std::nullopt; // more than one fan
        }
        if (ring.closed) {
            if (ring.wedges.front().next_vertex != ring.wedges.back().prev_vertex) {
                return std::nullopt;
            }
            if (ring.wedges.size() < 2) {
                return std::nullopt;
            }
        }
        ring.edge_far_vertices.push_back(ring.wedges.front().next_vertex);
        const std::size_t edge_count = ring.closed ? (ring.wedges.size() - 1) : ring.wedges.size();
        for (std::size_t j = 0; j < edge_count; ++j) {
            ring.edge_far_vertices.push_back(ring.wedges[j].prev_vertex);
        }
        return ring;
    }

    // The rings of every bevel vertex; the beveled edges at a vertex that is
    // not one fan are dropped (ring validity does not depend on the edge set,
    // so one pass settles it).
    void build_rings()
    {
        std::set<GEO::index_t> vertices;
        for (const Edge_key& key : m_beveled) {
            vertices.insert(key.first);
            vertices.insert(key.second);
        }
        std::set<GEO::index_t> invalid;
        for (const GEO::index_t vertex : vertices) {
            std::optional<Ring> ring = make_ring(vertex);
            if (!ring.has_value()) {
                invalid.insert(vertex);
                continue;
            }
            m_rings.emplace(vertex, std::move(ring.value()));
        }
        if (invalid.empty()) {
            return;
        }
        for (std::set<Edge_key>::iterator i = m_beveled.begin(); i != m_beveled.end();) {
            if (invalid.contains(i->first) || invalid.contains(i->second)) {
                log_operation->warn("bevel_edges: edge ({}, {}) has a vertex whose facets are not one fan; skipped", i->first, i->second);
                ++m_skipped_fan_edges;
                i = m_beveled.erase(i);
            } else {
                ++i;
            }
        }
        // Drop the rings of the vertices left without a beveled edge.
        std::set<GEO::index_t> remaining;
        for (const Edge_key& key : m_beveled) {
            remaining.insert(key.first);
            remaining.insert(key.second);
        }
        for (std::map<GEO::index_t, Ring>::iterator i = m_rings.begin(); i != m_rings.end();) {
            if (!remaining.contains(i->first)) {
                i = m_rings.erase(i);
            } else {
                ++i;
            }
        }
    }

    [[nodiscard]] auto get_facet_normal(const GEO::index_t facet) -> GEO::vec3f
    {
        const std::map<GEO::index_t, GEO::vec3f>::const_iterator i = m_facet_normals.find(facet);
        if (i != m_facet_normals.end()) {
            return i->second;
        }
        std::vector<GEO::vec3f> positions;
        for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
            positions.push_back(m_edit_mesh.get_position(corner.vertex));
        }
        const GEO::vec3f normal = compute_newell_normal(positions);
        m_facet_normals.emplace(facet, normal);
        return normal;
    }

    // Unit perpendicular to edge (a, b) in the facet's plane, into the facet.
    [[nodiscard]] auto get_in_facet_tangent(const GEO::index_t facet, const GEO::index_t a, const GEO::index_t b) -> GEO::vec3f
    {
        return get_in_plane_tangent(facet, get_facet_normal(facet), a, b);
    }

    // The same with the normal of the face that the facet is a part of.
    [[nodiscard]] auto get_in_plane_tangent(const GEO::index_t facet, const GEO::vec3f& normal, const GEO::index_t a, const GEO::index_t b) const -> GEO::vec3f
    {
        const bool       forward = is_directed_in_facet(facet, a, b);
        const GEO::vec3f d       = forward
            ? (m_edit_mesh.get_position(b) - m_edit_mesh.get_position(a))
            : (m_edit_mesh.get_position(a) - m_edit_mesh.get_position(b));
        return safe_normalize(GEO::cross(normal, d), GEO::vec3f{0.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] auto get_facet_area(const GEO::index_t facet) -> const Facet_area&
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

    // The flat edge of the selection rules (erhe_geometry/selection_rule.hpp).
    [[nodiscard]] auto is_flat(const GEO::index_t edge) -> bool
    {
        if ((edge == GEO::NO_INDEX) || !is_bevelable(edge)) {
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

    // The offset distance per unit amount of every beveled edge.
    void compute_offsets()
    {
        for (const Edge_key& key : m_beveled) {
            float scale = 1.0f;
            if (m_options.offset_type == Bevel_offset_type::width) {
                const GEO::index_t               edge   = m_edit_mesh.find_edge(key.first, key.second);
                const std::vector<GEO::index_t>& facets = m_edit_mesh.get_edge(edge).facets;
                const GEO::vec3f t0     = get_in_facet_tangent(facets[0], key.first, key.second);
                const GEO::vec3f t1     = get_in_facet_tangent(facets[1], key.first, key.second);
                const float      cosine = std::clamp(GEO::dot(t0, t1), -1.0f, 1.0f);
                const float      sine   = std::sqrt(std::max(0.0f, 0.5f * (1.0f - cosine)));
                scale = 1.0f / (2.0f * std::max(sine, c_min_half_angle_sine));
            }
            m_offset_scale.emplace(key, scale);
        }
    }

    // The offset line of beveled edge (vertex, far_vertex) in the facet, relative to
    // vertex, per unit amount.
    [[nodiscard]] auto get_offset_line(const GEO::index_t vertex, const GEO::index_t far_vertex, const GEO::index_t facet, const GEO::vec3f& normal) const -> Offset_line
    {
        const float      scale   = m_offset_scale.at(make_key(vertex, far_vertex));
        const GEO::vec3f tangent = get_in_plane_tangent(facet, normal, vertex, far_vertex);
        return Offset_line{
            .point     = scale * tangent,
            .direction = safe_normalize(m_edit_mesh.get_position(far_vertex) - m_edit_mesh.get_position(vertex), GEO::vec3f{1.0f, 0.0f, 0.0f})
        };
    }

    // The unit normal of a sector of more than one wedge: of all its facets, as one may be too thin to have a good one.
    [[nodiscard]] auto get_face_normal(const Ring& ring, const Face_ring::Sector& sector) -> glm::dvec3
    {
        glm::dvec3 sum{0.0};
        for (std::size_t i = 0; i < sector.wedge_count; ++i) {
            sum += get_facet_area(ring.wedges[(sector.first_wedge + i) % ring.wedges.size()].facet).vector_area;
        }
        const double length = glm::length(sum);
        return (length > 0.0) ? (sum / length) : glm::dvec3{0.0, 0.0, 1.0};
    }

    // The facet's own normal where it is the sector, so that a mesh without flat edges keeps its bits.
    [[nodiscard]] auto get_sector_normal(const Ring& ring, const Face_ring::Sector& sector, const GEO::index_t facet) -> GEO::vec3f
    {
        if (sector.wedge_count == 1) {
            return get_facet_normal(facet);
        }
        const glm::dvec3 normal = get_face_normal(ring, sector);
        return GEO::vec3f{static_cast<float>(normal.x), static_cast<float>(normal.y), static_cast<float>(normal.z)};
    }

    [[nodiscard]] auto get_axis(const GEO::index_t vertex, const GEO::index_t far_vertex) const -> GEO::vec3f
    {
        return safe_normalize(m_edit_mesh.get_position(far_vertex) - m_edit_mesh.get_position(vertex), GEO::vec3f{1.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] auto is_beveled(const GEO::index_t a, const GEO::index_t b) const -> bool
    {
        return m_beveled.contains(make_key(a, b));
    }

    auto add_boundary_vertex(const GEO::index_t vertex, const GEO::vec3f& direction, const GEO::index_t edge_far_vertex) -> std::size_t
    {
        const GEO::vec3f               position = m_edit_mesh.get_position(vertex) + (m_amount_used * direction);
        const std::vector<Edit_source> sources  = m_edit_mesh.get_vertex(vertex).sources;
        const GEO::index_t             scratch  = m_edit_mesh.add_vertex(position, sources);
        m_boundary.push_back(Boundary_vertex{
            .bevel_vertex    = vertex,
            .direction       = direction,
            .edge_far_vertex = edge_far_vertex,
            .scratch_vertex  = scratch
        });
        return m_boundary.size() - 1;
    }

    // The boundary vertex on ring edge (vertex, far_vertex) where the offset line
    // comes closest to it (or, parallel, the offset line's point).
    auto add_on_edge_vertex(const GEO::index_t vertex, const GEO::index_t far_vertex, const Offset_line& line) -> std::size_t
    {
        const GEO::vec3f           axis      = get_axis(vertex, far_vertex);
        const std::optional<float> parameter = axis_parameter(axis, line);
        if (!parameter.has_value()) {
            return add_boundary_vertex(vertex, line.point, GEO::NO_INDEX);
        }
        return add_boundary_vertex(vertex, parameter.value() * axis, far_vertex);
    }

    // A flat edge stays in the ring when it is beveled or has a sharpness, and all stay at a vertex inside one face.
    [[nodiscard]] auto make_face_ring(const GEO::index_t vertex, const Ring& ring) -> Face_ring
    {
        const std::size_t        edge_count  = ring.edge_far_vertices.size();
        const std::size_t        wedge_count = ring.wedges.size();
        std::vector<std::size_t> kept;
        bool                     has_fold = false;
        for (std::size_t j = 0; j < edge_count; ++j) {
            const GEO::index_t far_vertex = ring.edge_far_vertices[j];
            const GEO::index_t edge       = m_edit_mesh.find_edge(vertex, far_vertex);
            const bool         is_fold    = !is_flat(edge);
            has_fold = has_fold || is_fold;
            if (is_fold || is_beveled(vertex, far_vertex) || ((edge != GEO::NO_INDEX) && m_edit_mesh.get_edge_sharpness(edge).has_value())) {
                kept.push_back(j);
            }
        }
        if (!has_fold || (kept.size() < 2)) {
            kept.resize(edge_count);
            std::iota(kept.begin(), kept.end(), std::size_t{0});
        }
        Face_ring face_ring;
        for (std::size_t i = 0; i < kept.size(); ++i) {
            face_ring.edge_far_vertices.push_back(ring.edge_far_vertices[kept[i]]);
            if ((i + 1) < kept.size()) {
                face_ring.sectors.push_back({.first_wedge = kept[i], .wedge_count = kept[i + 1] - kept[i]});
            } else if (ring.closed) {
                face_ring.sectors.push_back({.first_wedge = kept[i], .wedge_count = (kept[0] + wedge_count) - kept[i]});
            }
        }
        return face_ring;
    }

    // Gives the chain of a sector to its wedges: where each flat edge inside is joined to it (doc/erhe/geometry.md "Flat faces").
    void assign_sector_chain(const GEO::index_t vertex, const Ring& ring, const Face_ring::Sector& sector, std::vector<std::size_t>&& chain)
    {
        const std::size_t ring_wedge_count = ring.wedges.size();
        const std::size_t count            = sector.wedge_count;
        const auto wedge_facet = [&ring, &sector, ring_wedge_count](const std::size_t i) -> GEO::index_t {
            return ring.wedges[(sector.first_wedge + i) % ring_wedge_count].facet;
        };
        if (count == 1) {
            m_chains.emplace(std::pair<GEO::index_t, GEO::index_t>{wedge_facet(0), vertex}, std::move(chain));
            return;
        }
        std::vector<GEO::index_t> run;
        for (std::size_t i = 0; i < count; ++i) {
            run.push_back(wedge_facet(i));
            m_run_of.emplace(std::pair<GEO::index_t, GEO::index_t>{wedge_facet(i), vertex}, m_runs.size());
        }
        m_runs.push_back(std::move(run));

        // Wedges before `split` take the chain's back, those after it its front, and `split` the chain; a fan takes its place.
        std::size_t split  = 0;
        std::size_t low    = 0;
        std::size_t high   = 0;
        bool        is_fan = false;
        if (chain.size() == 2) {
            // Ray j: the sector's first edge (0), the flat edges inside, its last edge (count).
            const auto get_ray = [this, vertex, &ring, &sector, ring_wedge_count](const std::size_t j) -> GEO::vec3f {
                const GEO::index_t far_vertex = (j == 0)
                    ? ring.wedges[sector.first_wedge % ring_wedge_count].next_vertex
                    : ring.wedges[(sector.first_wedge + j - 1) % ring_wedge_count].prev_vertex;
                return get_axis(vertex, far_vertex);
            };
            // On the inner side of the chain, a ray can be joined to either end and leaves an outward corner there.
            const glm::dvec3 normal = get_face_normal(ring, sector);
            const glm::dvec3 along  = to_dvec3(m_boundary[chain.back()].direction) - to_dvec3(m_boundary[chain.front()].direction);
            const double     length = glm::length(along);
            const auto is_inner = [&](const std::size_t j) -> bool {
                return !(length > 0.0) || (glm::dot(glm::cross(along / length, to_dvec3(get_ray(j))), normal) > c_least_inner_sine);
            };
            std::size_t first = 0;
            while ((first <= count) && !is_inner(first)) {
                ++first;
            }
            std::size_t last = first;
            while ((last < count) && is_inner(last + 1)) {
                ++last;
            }
            high = count;
            if (first <= count) {
                if (last > first) {
                    low  = first;
                    high = last;
                } else if ((first > 0) && (first < count)) {
                    is_fan = true;
                    split  = first;
                }
            }
            if (!is_fan) {
                const auto get_distance = [this](const std::size_t boundary, const GEO::vec3f& axis) -> float {
                    const GEO::vec3f& p          = m_boundary[boundary].direction;
                    const float       along_axis = std::max(0.0f, GEO::dot(p, axis));
                    return GEO::length(p - (along_axis * axis));
                };
                split = low;
                while ((split + 1) < high) {
                    const GEO::vec3f axis = get_ray(split + 1);
                    if (get_distance(chain.front(), axis) < get_distance(chain.back(), axis)) {
                        break;
                    }
                    ++split;
                }
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            const bool takes_chain = !is_fan && (i == split);
            m_chains.emplace(
                std::pair<GEO::index_t, GEO::index_t>{wedge_facet(i), vertex},
                takes_chain ? chain : std::vector<std::size_t>{(i < split) ? chain.back() : chain.front()}
            );
        }
        if (!is_fan && (chain.size() == 2) && ((low + 1) < high)) {
            m_choices.push_back(Chain_choice{.vertex = vertex, .sector = sector, .chain = chain, .low = low, .high = high, .split = split});
        }
        if (is_fan) {
            m_fans.push_back(Chain_fan{
                .bevel_vertex = vertex,
                .far_vertex   = ring.wedges[(sector.first_wedge + split - 1) % ring_wedge_count].prev_vertex,
                .facet        = wedge_facet(split - 1),
                .chain        = std::move(chain)
            });
        }
    }

    // The least amount at which a facet of the sector degenerates, with the chains as they are now and no profile.
    [[nodiscard]] auto get_sector_limit(const Chain_choice& choice, std::vector<Rebuilt_corner>& rebuilt, std::vector<Limit_point>& points) -> double
    {
        const Ring& ring = m_rings.at(choice.vertex);
        Limit_event event{};
        for (std::size_t i = 0; i < choice.sector.wedge_count; ++i) {
            const GEO::index_t  facet  = ring.wedges[(choice.sector.first_wedge + i) % ring.wedges.size()].facet;
            const Facet_record& record = m_records.at(facet);
            get_limit_points(facet, record, rebuilt, points);
            get_polygon_limit(points, event);
        }
        return event.amount;
    }

    // Of the wedges that can take the chain of a sector, the one with the largest limit: the first choice stays unless another
    // is better (doc/erhe/geometry.md "Bevel limit"). From directions and positions of the source, so the same for every amount.
    void choose_chain_ends()
    {
        std::vector<Rebuilt_corner> rebuilt;
        std::vector<Limit_point>    points;
        for (const Chain_choice& choice : m_choices) {
            const Ring&       ring = m_rings.at(choice.vertex);
            const auto set_split = [this, &choice, &ring](const std::size_t split) {
                for (std::size_t i = 0; i < choice.sector.wedge_count; ++i) {
                    const GEO::index_t facet = ring.wedges[(choice.sector.first_wedge + i) % ring.wedges.size()].facet;
                    m_chains[std::pair<GEO::index_t, GEO::index_t>{facet, choice.vertex}] =
                        (i == split) ? choice.chain : std::vector<std::size_t>{(i < split) ? choice.chain.back() : choice.chain.front()};
                }
            };
            std::size_t best       = choice.split;
            double      best_limit = get_sector_limit(choice, rebuilt, points);
            for (std::size_t split = choice.low; split < choice.high; ++split) {
                if (split == choice.split) {
                    continue;
                }
                set_split(split);
                const double limit = get_sector_limit(choice, rebuilt, points);
                if (limit > (best_limit * (1.0 + c_limit_tie))) {
                    best       = split;
                    best_limit = limit;
                }
            }
            set_split(best);
        }
    }

    // One unbeveled edge (vertex, far_vertex) between two beveled ones whose offset lines a (in the sector before it) and b
    // (after it) reach it: one boundary vertex where the two places are one, else two (doc/erhe/geometry.md "Bevel corners").
    // a_across and b_across are the other offset lines of the two beveled edges. False: loop slide takes their mean.
    [[nodiscard]] auto place_planar_corner(
        const GEO::index_t        vertex,
        const GEO::index_t        far_vertex,
        const Offset_line&        line_a,
        const Offset_line&        a_across,
        const Offset_line&        line_b,
        const Offset_line&        b_across,
        std::vector<std::size_t>& chain_a,
        std::vector<std::size_t>& chain_b,
        std::vector<std::size_t>& polygon
    ) -> bool
    {
        const GEO::vec3f           axis    = get_axis(vertex, far_vertex);
        const std::optional<float> param_a = axis_parameter(axis, line_a);
        const std::optional<float> param_b = axis_parameter(axis, line_b);
        if (!param_a.has_value() || !param_b.has_value()) {
            return false;
        }
        const float a = param_a.value();
        const float b = param_b.value();
        const float mean         = 0.5f * (a + b);
        const bool  is_one_place = (std::abs(a - b) <= (c_same_crossing * (std::abs(a) + std::abs(b)))) ||
            (((a * b) > 0.0f) && is_flat_at_place(a, mean, line_a, a_across) && is_flat_at_place(b, mean, line_b, b_across));
        if (is_one_place) {
            // On the edge, so that its corners take the attributes of the edge and the edge keeps its sharpness.
            const std::size_t on_edge = add_boundary_vertex(vertex, mean * axis, far_vertex);
            chain_a = {on_edge};
            chain_b = {on_edge};
            polygon.push_back(on_edge);
            return true;
        }
        if (m_options.loop_slide && ((a * b) > 0.0f) && (std::max(std::abs(a), std::abs(b)) <= (c_slide_ratio * std::min(std::abs(a), std::abs(b))))) {
            return false; // slides to the mean of the two
        }
        // Where the plane of one bevel (of its two offset lines) cuts the offset line of the other one, inside of that line's
        // face: the end of the other bevel. The face then has the corner on the edge where the first bevel's line reaches it,
        // which is further along the edge than its own line does, or between the vertex and there.
        const GEO::vec3f normal_a = GEO::cross(line_a.direction, a_across.point - line_a.point);
        const GEO::vec3f normal_b = GEO::cross(line_b.direction, b_across.point - line_b.point);
        const auto get_cut = [&axis](const GEO::vec3f& normal, const Offset_line& line, const float parameter, const Offset_line& cut_line, const float cut_parameter) -> std::optional<GEO::vec3f> {
            const float slope = GEO::dot(normal, cut_line.direction);
            if (!(std::abs(slope) > (c_least_crossing_sine * GEO::length(normal))) || !((parameter > cut_parameter) || (parameter > 0.0f))) {
                return std::nullopt;
            }
            const float t      = GEO::dot(normal, line.point - cut_line.point) / slope;
            const float t_edge = GEO::dot((cut_parameter * axis) - cut_line.point, cut_line.direction);
            const float reach  = GEO::length(cut_line.point) + std::abs(t_edge);
            if (!std::isfinite(t) || !((t - t_edge) > (c_same_crossing * reach))) {
                return std::nullopt;
            }
            return cut_line.point + (t * cut_line.direction);
        };
        // The bevel that reaches further along the edge cuts the end of the other one where it can, else the other way around.
        const bool                      is_a_deep = (a > b);
        const std::optional<GEO::vec3f> cut_b     = get_cut(normal_a, line_a, a, line_b, b);
        const std::optional<GEO::vec3f> cut_a     = get_cut(normal_b, line_b, b, line_a, a);
        const bool                      is_b_cut  = is_a_deep ? cut_b.has_value() : !cut_a.has_value();
        const bool                      has_cut   = cut_a.has_value() || cut_b.has_value();
        std::size_t                     on_edge   = 0;
        std::size_t                     second    = 0;
        bool                            is_in_b   = is_b_cut; // the face after the edge takes both
        if (has_cut) {
            on_edge = add_boundary_vertex(vertex, (is_b_cut ? a : b) * axis, far_vertex);
            second  = add_boundary_vertex(vertex, is_b_cut ? cut_b.value() : cut_a.value(), GEO::NO_INDEX);
        } else {
            // No such cut in a face: each line's own place on the edge. The face of the nearer one has a straight corner at
            // the other.
            on_edge = add_boundary_vertex(vertex, std::max(a, b) * axis, far_vertex);
            second  = add_boundary_vertex(vertex, std::min(a, b) * axis, far_vertex);
            is_in_b = is_a_deep;
        }
        if (is_in_b) {
            chain_a = {on_edge};
            chain_b = {second, on_edge};
            polygon.push_back(on_edge);
            polygon.push_back(second);
        } else {
            chain_a = {on_edge, second};
            chain_b = {on_edge};
            polygon.push_back(second);
            polygon.push_back(on_edge);
        }
        return true;
    }

    // The boundary vertices of one bevel vertex (doc/erhe/geometry.md "Bevel edges"), the chain
    // of every wedge and the vertex facet's vertices.
    void place_boundary_vertices(const GEO::index_t vertex, const Ring& ring)
    {
        const Face_ring   face_ring   = make_face_ring(vertex, ring);
        const std::size_t wedge_count = face_ring.sectors.size(); // a sector stands for its wedges from here on
        const std::size_t edge_count  = face_ring.edge_far_vertices.size();
        const auto far_of = [&face_ring, edge_count](const std::size_t j) -> GEO::index_t {
            return face_ring.edge_far_vertices[j % edge_count];
        };
        // The offset line in sector j of the edge at its start, or at its end.
        const auto get_line = [&](const std::size_t edge, const std::size_t j) -> Offset_line {
            const Face_ring::Sector& sector      = face_ring.sectors[j % wedge_count];
            const bool               is_at_start = (edge % edge_count) == (j % wedge_count);
            const std::size_t        wedge       = sector.first_wedge + (is_at_start ? 0 : (sector.wedge_count - 1));
            const GEO::index_t       facet       = ring.wedges[wedge % ring.wedges.size()].facet;
            return get_offset_line(vertex, far_of(edge), facet, get_sector_normal(ring, sector, facet));
        };
        std::vector<std::size_t> beveled;
        for (std::size_t j = 0; j < edge_count; ++j) {
            if (is_beveled(vertex, face_ring.edge_far_vertices[j])) {
                beveled.push_back(j);
            }
        }
        if (beveled.empty()) {
            return;
        }
        std::vector<std::vector<std::size_t>> chains(wedge_count);
        std::vector<std::size_t>              polygon;
        const bool                            is_planar = (m_options.between == Bevel_between::planar);
        // Where the plane of the bevel of ring edge `edge` (of its two offset lines) cuts ring edge j, in amounts from the
        // vertex; nothing where it does not cut the edge itself.
        const auto get_plane_cut = [&](const std::size_t edge, const std::size_t j) -> std::optional<float> {
            const std::size_t at     = edge % edge_count;
            const Offset_line after  = get_line(at, at);
            const Offset_line before = get_line(at, (at > 0) ? (at - 1) : (wedge_count - 1));
            const GEO::vec3f  normal = GEO::cross(after.direction, before.point - after.point);
            const float       slope  = GEO::dot(normal, get_axis(vertex, far_of(j)));
            if (!(std::abs(slope) > (c_least_crossing_sine * GEO::length(normal)))) {
                return std::nullopt;
            }
            const float cut = GEO::dot(normal, after.point) / slope;
            return (std::isfinite(cut) && (cut > 0.0f)) ? std::optional<float>{cut} : std::nullopt;
        };
        // The new vertex on a ring edge that no offset line reaches: where the deepest of these bevel planes cuts it, from
        // where on the edge is as it was; at the amount along it where none cuts it (doc/erhe/geometry.md "Bevel corners").
        const auto add_cut_vertex = [&](const std::size_t j, const std::span<const std::size_t> bevels) -> std::size_t {
            float deepest = 0.0f;
            for (const std::size_t edge : bevels) {
                deepest = std::max(deepest, get_plane_cut(edge, j).value_or(0.0f));
            }
            return add_boundary_vertex(vertex, ((is_planar && (deepest > 0.0f)) ? deepest : 1.0f) * get_axis(vertex, far_of(j)), far_of(j));
        };

        if (ring.closed && (beveled.size() == 1) && (wedge_count == 2)) {
            // The bevel ends in a straight crease: its full width here, and a point on the crease beyond.
            const std::size_t i     = beveled.front();
            const std::size_t right = add_boundary_vertex(vertex, get_line(i, i).point, GEO::NO_INDEX);
            const std::size_t tip   = add_boundary_vertex(vertex, get_axis(vertex, far_of(i + 1)), far_of(i + 1));
            const std::size_t left  = add_boundary_vertex(vertex, get_line(i, i + 1).point, GEO::NO_INDEX);
            chains[i]           = {tip, right};
            chains[(i + 1) % 2] = {left, tip};
            polygon             = {right, tip, left};
            m_hip_vertices.insert(vertex);
        } else if (ring.closed && (beveled.size() == 1)) {
            // A single beveled edge e_i: a boundary vertex on every other ring edge.
            const std::size_t m = wedge_count;
            const std::size_t i = beveled.front();
            std::vector<std::size_t> on_edge(m, 0);
            const Offset_line right = get_line(i, i);
            const Offset_line left  = get_line(i, i + m - 1);
            on_edge[(i + 1) % m] = add_on_edge_vertex(vertex, far_of(i + 1), right);
            const std::size_t ends[1] = {i};
            for (std::size_t j = i + 2; j <= i + m - 2; ++j) {
                on_edge[j % m] = add_cut_vertex(j, ends);
            }
            on_edge[(i + m - 1) % m] = add_on_edge_vertex(vertex, far_of(i + m - 1), left);
            chains[i % m]           = {on_edge[(i + 1) % m]};
            chains[(i + m - 1) % m] = {on_edge[(i + m - 1) % m]};
            for (std::size_t k = i + 1; k <= i + m - 2; ++k) {
                chains[k % m] = {on_edge[(k + 1) % m], on_edge[k % m]};
            }
            for (std::size_t j = i + 1; j <= i + m - 1; ++j) {
                polygon.push_back(on_edge[j % m]);
            }
        } else {
            // One boundary vertex per span of wedges between consecutive
            // beveled edges.
            const auto assign_span = [&chains, wedge_count](const std::size_t first_wedge, const std::size_t end_wedge, const std::size_t boundary) {
                for (std::size_t j = first_wedge; j < end_wedge; ++j) {
                    chains[j % wedge_count] = {boundary};
                }
            };
            if (!ring.closed) {
                // Start span: wedges 0 .. b0 - 1, the boundary vertex on e_b0-1.
                const std::size_t b0     = beveled.front();
                const Offset_line line   = get_line(b0, b0 - 1);
                const std::size_t vertex_index = add_on_edge_vertex(vertex, far_of(b0 - 1), line);
                assign_span(0, b0, vertex_index);
                polygon.push_back(vertex_index);
            }
            const std::size_t q          = beveled.size();
            const std::size_t span_count = ring.closed ? q : (q - 1);
            for (std::size_t s = 0; s < span_count; ++s) {
                const std::size_t start  = beveled[s];
                std::size_t       end    = beveled[(s + 1) % q];
                if (end <= start) {
                    end += wedge_count; // closed ring wrap
                }
                const Offset_line line_a = get_line(start, start);
                const Offset_line line_b = get_line(end, end - 1);
                const std::size_t middle = end - start - 1;
                if (is_planar && (middle >= 2)) {
                    // A vertex on every edge between: where its line reaches the first and the last, a bevel plane cuts the others.
                    const std::size_t ends[2]  = {start, end};
                    std::size_t       previous = add_on_edge_vertex(vertex, far_of(start + 1), line_a);
                    chains[start % wedge_count] = {previous};
                    polygon.push_back(previous);
                    for (std::size_t j = start + 2; j < end; ++j) {
                        const std::size_t on_edge = ((j + 1) == end)
                            ? add_on_edge_vertex(vertex, far_of(j), line_b)
                            : add_cut_vertex(j, ends);
                        chains[(j - 1) % wedge_count] = {on_edge, previous};
                        polygon.push_back(on_edge);
                        previous = on_edge;
                    }
                    chains[(end - 1) % wedge_count] = {previous};
                    continue;
                }
                if (is_planar && (middle == 1)) {
                    const std::size_t before = ring.closed ? (start + wedge_count - 1) : (start - 1);
                    if (place_planar_corner(vertex, far_of(start + 1), line_a, get_line(start, before), line_b, get_line(end, end), chains[start % wedge_count], chains[(start + 1) % wedge_count], polygon)) {
                        continue;
                    }
                }
                std::size_t boundary = 0;
                bool        placed   = false;
                if ((middle == 1) && m_options.loop_slide) {
                    const GEO::index_t         far_vertex     = far_of(start + 1);
                    const GEO::vec3f           axis    = get_axis(vertex, far_vertex);
                    const std::optional<float> param_a = axis_parameter(axis, line_a);
                    const std::optional<float> param_b = axis_parameter(axis, line_b);
                    if (param_a.has_value() || param_b.has_value()) {
                        const float parameter =
                            (param_a.has_value() && param_b.has_value()) ? (0.5f * (param_a.value() + param_b.value())) :
                            param_a.has_value()                          ? param_a.value()                                :
                                                                           param_b.value();
                        boundary = add_boundary_vertex(vertex, parameter * axis, far_vertex);
                        placed   = true;
                    }
                }
                if (!placed) {
                    const bool is_one_face = (middle == 0) && (face_ring.sectors[start].wedge_count > 1);
                    boundary = add_boundary_vertex(vertex, is_one_face ? meet_in_plane(line_a, line_b) : meet(line_a, line_b), GEO::NO_INDEX);
                }
                assign_span(start, end, boundary);
                polygon.push_back(boundary);
            }
            if (!ring.closed) {
                // End span: wedges bq .. wedge_count - 1, the boundary vertex on e_bq+1.
                const std::size_t bq     = beveled.back();
                const Offset_line line   = get_line(bq, bq);
                const std::size_t vertex_index = add_on_edge_vertex(vertex, far_of(bq + 1), line);
                assign_span(bq, wedge_count, vertex_index);
                polygon.push_back(vertex_index);
            }
        }

        for (std::size_t j = 0; j < wedge_count; ++j) {
            assign_sector_chain(vertex, ring, face_ring.sectors[j], std::move(chains[j]));
        }
        if (polygon.size() >= 3) {
            if (ring.closed && (beveled.size() >= 3)) {
                m_cutoff_vertices.insert(vertex);
            }
            m_polygons.emplace(vertex, std::move(polygon));
        }
    }

    // The profile of bevel vertex `vertex` between its boundary vertices a
    // (x = 1) and b (y = 1), created once (with segments > 1) and shared by
    // every edge facet and facet side between the two.
    void make_profile(const GEO::index_t vertex, const std::size_t a, const std::size_t b)
    {
        const std::size_t n = m_profile_samples.size() - 1;
        if (n < 2) {
            return;
        }
        const Profile_key key{vertex, std::min(a, b), std::max(a, b)};
        if (m_profiles.contains(key)) {
            return;
        }
        const GEO::vec3f direction_a = m_boundary[a].direction;
        const GEO::vec3f direction_b = m_boundary[b].direction;
        Profile profile{.first = a, .interior = {}};
        for (std::size_t k = 1; k < n; ++k) {
            const GEO::vec2f& sample = m_profile_samples[k];
            profile.interior.push_back(add_boundary_vertex(vertex, ((1.0f - sample.y) * direction_a) + ((1.0f - sample.x) * direction_b), GEO::NO_INDEX));
        }
        m_profiles.emplace(key, std::move(profile));
    }

    // The interior samples of the profile between boundary vertices a and b
    // of `vertex`, in order from a to b; false (out cleared) without one.
    auto get_profile_interior(const GEO::index_t vertex, const std::size_t a, const std::size_t b, std::vector<std::size_t>& out_interior) const -> bool
    {
        out_interior.clear();
        const std::map<Profile_key, Profile>::const_iterator i = m_profiles.find(Profile_key{vertex, std::min(a, b), std::max(a, b)});
        if (i == m_profiles.end()) {
            return false;
        }
        out_interior = i->second.interior;
        if (i->second.first != a) {
            std::reverse(out_interior.begin(), out_interior.end());
        }
        return true;
    }

    // The full profile [a, interior..., b].
    void get_profile(const GEO::index_t vertex, const std::size_t a, const std::size_t b, std::vector<std::size_t>& out_profile) const
    {
        std::vector<std::size_t> interior;
        get_profile_interior(vertex, a, b, interior);
        out_profile.clear();
        out_profile.push_back(a);
        out_profile.insert(out_profile.end(), interior.begin(), interior.end());
        out_profile.push_back(b);
    }

    // The triangles of a vertex facet whose corners are in no plane (doc/erhe/geometry.md "Bevel corners"): along the diagonals
    // of the hull of the corners that the bevel vertex sees, else around a new vertex in their middle. False: it is in a plane.
    [[nodiscard]] auto divide_vertex_facet(const GEO::index_t vertex, const std::span<const std::size_t> polygon, std::vector<std::array<std::size_t, 3>>& out_triangles) -> bool
    {
        const std::size_t count = polygon.size();
        out_triangles.clear();
        if (count < 4) {
            return false;
        }
        std::vector<glm::dvec3>& points = m_patch_points; // relative to the bevel vertex, per unit amount
        points.clear();
        glm::dvec3 middle{0.0};
        for (const std::size_t boundary : polygon) {
            points.push_back(to_dvec3(m_boundary[boundary].direction));
            middle += points.back();
        }
        middle /= static_cast<double>(count);
        glm::dvec3 area{0.0};
        double     size = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            area += glm::cross(points[i] - middle, points[(i + 1) % count] - middle);
            size  = std::max(size, 2.0 * glm::length(points[i] - middle));
        }
        const double area_length = glm::length(area);
        if (!(area_length > 0.0) || !(size > 0.0)) {
            return false;
        }
        double off = 0.0;
        for (const glm::dvec3& point : points) {
            off = std::max(off, std::abs(glm::dot(area, point - middle)) / area_length);
        }
        if (off <= (c_flat_vertex_facet * size)) {
            return false;
        }

        // A triangle of three corners in a row is of that hull when it is turned as the facet is, the bevel vertex (the
        // origin) is on the side of its plane that it is of the facet's, and no corner is.
        std::vector<std::size_t>& left = m_patch_left;
        left.resize(count);
        std::iota(left.begin(), left.end(), std::size_t{0});
        const double slack = c_hull_slack * size;
        const double side  = -glm::dot(area, middle) / area_length;
        const double sign  = (side > 0.0) ? 1.0 : -1.0;
        // By volume, so that a thin triangle, whose plane is the less exact, has the wider slack.
        const double volume_slack = slack * size * size;
        const auto is_hull_triangle = [&points, size, count, volume_slack, sign](const std::size_t a, const std::size_t b, const std::size_t c) -> bool {
            const glm::dvec3 normal = glm::cross(points[b] - points[a], points[c] - points[a]);
            if (!(glm::length(normal) > (c_hull_slack * size * size)) || !((-glm::dot(normal, points[a]) * sign) > volume_slack)) {
                return false;
            }
            for (std::size_t q = 0; q < count; ++q) {
                if ((q != a) && (q != b) && (q != c) && ((glm::dot(normal, points[q] - points[a]) * sign) > volume_slack)) {
                    return false;
                }
            }
            return true;
        };
        std::size_t at       = 0;
        std::size_t failures = 0;
        while ((std::abs(side) > slack) && (left.size() > 3) && (failures < left.size())) {
            const std::size_t n = left.size();
            at %= n;
            const std::size_t a = left[(at + n - 1) % n];
            const std::size_t b = left[at];
            const std::size_t c = left[(at + 1) % n];
            if (is_hull_triangle(a, b, c)) {
                out_triangles.push_back({polygon[a], polygon[b], polygon[c]});
                left.erase(left.begin() + static_cast<std::ptrdiff_t>(at));
                failures = 0;
            } else {
                ++at;
                ++failures;
            }
        }
        if ((std::abs(side) > slack) && (left.size() == 3) && is_hull_triangle(left[0], left[1], left[2])) {
            out_triangles.push_back({polygon[left[0]], polygon[left[1]], polygon[left[2]]});
            return true;
        }
        // Not all on that hull (a vertex of convex and concave edges): a fan.
        out_triangles.clear();
        const glm::vec3   direction{middle};
        const std::size_t center = add_boundary_vertex(vertex, GEO::vec3f{direction.x, direction.y, direction.z}, GEO::NO_INDEX);
        for (std::size_t i = 0; i < count; ++i) {
            out_triangles.push_back({center, polygon[i], polygon[(i + 1) % count]});
        }
        return true;
    }

    // The provenance of boundary vertex `boundary` as a corner of the
    // original facet `record` whose local corner `corner` was at its bevel
    // vertex.
    void interpolate_corner(
        const Facet_record&       record,
        const std::size_t         corner,
        const Boundary_vertex&    boundary,
        const Weight_precision    precision,
        std::vector<Edit_source>& out_sources
    ) const
    {
        out_sources.clear();
        const std::size_t n        = record.corners.size();
        const std::size_t next     = (corner + 1) % n;
        const std::size_t prev     = (corner + n - 1) % n;
        const GEO::vec3f  position = m_edit_mesh.get_position(boundary.scratch_vertex);
        std::size_t far_corner = n;
        if (boundary.edge_far_vertex != GEO::NO_INDEX) {
            if (record.corners[next].vertex == boundary.edge_far_vertex) {
                far_corner = next;
            } else if (record.corners[prev].vertex == boundary.edge_far_vertex) {
                far_corner = prev;
            }
        }
        if (far_corner < n) {
            // Signed: a vertex behind the corner or past the far one extrapolates along the edge.
            const GEO::vec3f along    = record.positions[far_corner] - record.positions[corner];
            const GEO::vec3f offset   = position - record.positions[corner];
            const float      length   = GEO::length(along);
            const float      fraction = (length > 0.0f) ? (GEO::length(offset) / length) : 0.0f;
            const float      t        = (GEO::dot(offset, along) < 0.0f) ? -fraction : fraction;
            accumulate_sources(out_sources, record.corners[corner    ].sources, 1.0f - t);
            accumulate_sources(out_sources, record.corners[far_corner].sources, t);
            if (out_sources.empty()) {
                out_sources = record.corners[corner].sources;
            }
            return;
        }
        const GEO::vec3f& at_vertex = record.positions[corner];
        if ((position.x == at_vertex.x) && (position.y == at_vertex.y) && (position.z == at_vertex.z)) {
            out_sources = record.corners[corner].sources;
            return;
        }
        if (precision == Weight_precision::double_precision) {
            compute_precise_mean_value_weights(record.positions, record.normal, position, m_weights);
        } else {
            const GEO::vec3f in_plane = position - (GEO::dot(position - record.positions[0], record.normal) * record.normal);
            compute_mean_value_weights(record.positions, record.normal, in_plane, m_weights);
        }
        for (std::size_t j = 0; j < n; ++j) {
            accumulate_sources(out_sources, record.corners[j].sources, m_weights[j]);
        }
    }

    // interpolate_corner() from the facet of the sector that the boundary vertex lies in, or is closest to: one answer for
    // all its facets, and none from far outside of a thin one.
    void sample_corner(
        const std::map<GEO::index_t, Facet_record>& records,
        const GEO::index_t                          facet,
        const std::size_t                           corner,
        const Boundary_vertex&                      boundary,
        std::vector<Edit_source>&                   out_sources
    )
    {
        const std::map<std::pair<GEO::index_t, GEO::index_t>, std::size_t>::const_iterator run =
            m_run_of.find(std::pair<GEO::index_t, GEO::index_t>{facet, boundary.bevel_vertex});
        if (run == m_run_of.end()) {
            interpolate_corner(records.at(facet), corner, boundary, Weight_precision::single_precision, out_sources);
            return;
        }
        float least    = 0.0f;
        bool  is_first = true;
        for (const GEO::index_t candidate : m_runs[run->second]) {
            const Facet_record& record = records.at(candidate);
            std::size_t         at     = 0;
            while (((at + 1) < record.corners.size()) && (record.corners[at].vertex != boundary.bevel_vertex)) {
                ++at;
            }
            interpolate_corner(record, at, boundary, Weight_precision::double_precision, m_candidate_sources);
            float sum = 0.0f; // 1 inside the facet, more outside
            for (const Edit_source& source : m_candidate_sources) {
                sum += std::abs(source.first);
            }
            if (is_first || (sum < (least - c_same_weight_sum))) {
                least    = sum;
                is_first = false;
                std::swap(out_sources, m_candidate_sources);
            }
        }
    }

    // The original facets touching a bevel vertex.
    void read_records()
    {
        std::map<GEO::index_t, Facet_record>& records = m_records;
        for (const std::pair<const GEO::index_t, Ring>& entry : m_rings) {
            for (const Wedge& wedge : entry.second.wedges) {
                if (records.contains(wedge.facet)) {
                    continue;
                }
                Facet_record record{};
                for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(wedge.facet)) {
                    record.corners.push_back(corner);
                    record.positions.push_back(m_edit_mesh.get_position(corner.vertex));
                }
                record.normal       = compute_newell_normal(record.positions);
                record.source_facet = m_edit_mesh.get_facet(wedge.facet).source_facet;
                records.emplace(wedge.facet, std::move(record));
            }
        }
    }

    // The sides of the edge facets and the profiles: the last new vertices, so that the limit sees them.
    void prepare_rebuild()
    {
        // One edge facet per beveled edge: (r, l, l', r'), r / r' at the two
        // ends in the facet traversing the edge from v to w, l / l' in the other.
        for (const Edge_key& key : m_beveled) {
            const GEO::index_t v = key.first;
            const GEO::index_t w = key.second;
            const GEO::index_t edge = m_edit_mesh.find_edge(v, w);
            if (edge == GEO::NO_INDEX) {
                continue;
            }
            const std::vector<GEO::index_t>& edge_facets = m_edit_mesh.get_edge(edge).facets;
            if (edge_facets.size() != 2) {
                continue;
            }
            const GEO::index_t facet_r = is_directed_in_facet(edge_facets[0], v, w) ? edge_facets[0] : edge_facets[1];
            const GEO::index_t facet_l = (facet_r == edge_facets[0]) ? edge_facets[1] : edge_facets[0];
            m_edge_facet_sides.push_back(Edge_facet_sides{.v = v, .w = w, .facet_r = facet_r, .facet_l = facet_l});
        }
        // The profiles at both ends of every beveled edge (segments > 1),
        // before any facet uses them.
        for (const Edge_facet_sides& sides : m_edge_facet_sides) {
            make_profile(sides.v, m_chains.at({sides.facet_r, sides.v}).back (), m_chains.at({sides.facet_l, sides.v}).front());
            make_profile(sides.w, m_chains.at({sides.facet_r, sides.w}).front(), m_chains.at({sides.facet_l, sides.w}).back ());
        }
    }

    // The corners of a rebuilt facet: the chains in the place of its bevel vertices, with the profile samples between the two
    // ends of a profile.
    void get_rebuilt_corners(const GEO::index_t facet, const Facet_record& record, std::vector<Rebuilt_corner>& out_corners) const
    {
        out_corners.clear();
        std::vector<std::size_t> interior;
        for (std::size_t i = 0; i < record.corners.size(); ++i) {
            const GEO::index_t vertex = record.corners[i].vertex;
            const std::map<std::pair<GEO::index_t, GEO::index_t>, std::vector<std::size_t>>::const_iterator chain =
                m_chains.find(std::pair<GEO::index_t, GEO::index_t>{facet, vertex});
            if (chain == m_chains.end()) {
                out_corners.push_back(Rebuilt_corner{.boundary = c_no_boundary, .corner = i});
                continue;
            }
            const std::vector<std::size_t>& chain_vertices = chain->second;
            for (std::size_t c = 0; c < chain_vertices.size(); ++c) {
                out_corners.push_back(Rebuilt_corner{.boundary = chain_vertices[c], .corner = i});
                if (((c + 1) < chain_vertices.size()) && get_profile_interior(vertex, chain_vertices[c], chain_vertices[c + 1], interior)) {
                    for (const std::size_t sample_index : interior) {
                        out_corners.push_back(Rebuilt_corner{.boundary = sample_index, .corner = i});
                    }
                }
            }
        }
    }

    // The corners of a fan: the far vertex of its flat edge, or the new vertex there, and the chain with its profile samples.
    void get_fan_corners(const Chain_fan& fan, const Facet_record& record, Rebuilt_corner& out_apex, std::vector<Rebuilt_corner>& out_chain) const
    {
        std::size_t at     = 0;
        std::size_t far_at = 0;
        for (std::size_t i = 0; i < record.corners.size(); ++i) {
            if (record.corners[i].vertex == fan.bevel_vertex) {
                at = i;
            }
            if (record.corners[i].vertex == fan.far_vertex) {
                far_at = i;
            }
        }
        // A far vertex that is beveled too has its own new vertex beside this flat edge.
        const std::map<std::pair<GEO::index_t, GEO::index_t>, std::vector<std::size_t>>::const_iterator far_chain =
            m_chains.find(std::pair<GEO::index_t, GEO::index_t>{fan.facet, fan.far_vertex});
        out_apex = Rebuilt_corner{.boundary = (far_chain != m_chains.end()) ? far_chain->second.back() : c_no_boundary, .corner = far_at};
        out_chain.clear();
        std::vector<std::size_t> interior;
        for (std::size_t c = 0; c < fan.chain.size(); ++c) {
            out_chain.push_back(Rebuilt_corner{.boundary = fan.chain[c], .corner = at});
            if (((c + 1) < fan.chain.size()) && get_profile_interior(fan.bevel_vertex, fan.chain[c], fan.chain[c + 1], interior)) {
                for (const std::size_t sample_index : interior) {
                    out_chain.push_back(Rebuilt_corner{.boundary = sample_index, .corner = at});
                }
            }
        }
    }

    // A corner of a rebuilt facet as a point of the facet's plane that moves with the amount.
    [[nodiscard]] auto get_limit_point(const glm::dvec3& axis_u, const glm::dvec3& axis_v, const Facet_record& record, const Rebuilt_corner& corner) const -> Limit_point
    {
        if (corner.boundary == c_no_boundary) {
            const glm::dvec3 position = to_dvec3(record.positions[corner.corner]);
            return Limit_point{.origin = glm::dvec2{glm::dot(position, axis_u), glm::dot(position, axis_v)}, .direction = glm::dvec2{0.0}};
        }
        const Boundary_vertex& boundary  = m_boundary[corner.boundary];
        const glm::dvec3       position  = to_dvec3(m_edit_mesh.get_position(boundary.bevel_vertex));
        const glm::dvec3       direction = to_dvec3(boundary.direction);
        return Limit_point{
            .origin    = glm::dvec2{glm::dot(position,  axis_u), glm::dot(position,  axis_v)},
            .direction = glm::dvec2{glm::dot(direction, axis_u), glm::dot(direction, axis_v)}
        };
    }

    // The corners of a rebuilt facet as points of its plane.
    void get_limit_points(const GEO::index_t facet, const Facet_record& record, std::vector<Rebuilt_corner>& out_corners, std::vector<Limit_point>& out_points)
    {
        const glm::dvec3 normal = to_dvec3(record.normal);
        const glm::dvec3 axis_u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
        const glm::dvec3 axis_v = glm::cross(normal, axis_u);
        get_rebuilt_corners(facet, record, out_corners);
        out_points.clear();
        for (const Rebuilt_corner& corner : out_corners) {
            out_points.push_back(get_limit_point(axis_u, axis_v, record, corner));
        }
        for (std::size_t i = 0; i < out_corners.size(); ++i) {
            const std::size_t from = out_corners[i].corner;
            const std::size_t to   = out_corners[(i + 1) % out_corners.size()].corner;
            out_points[i].is_edge = (from != to) && !is_flat(m_edit_mesh.find_edge(record.corners[from].vertex, record.corners[to].vertex));
        }
    }

    // The least amount at which a rebuilt facet degenerates, and what sets it (doc/erhe/geometry.md "Bevel limit").
    void compute_limit()
    {
        std::vector<Rebuilt_corner> rebuilt;
        std::vector<Limit_point>    points;
        Rebuilt_corner              apex{};
        const auto take = [this](const Limit_event& event, const Facet_record& record, const GEO::index_t vertex_a, const GEO::index_t vertex_b) {
            m_limit       = event;
            m_limit_facet = record.source_facet;
            if (event.kind == Limit_event_kind::edge) {
                m_limit_cause       = Bevel_limit_cause::edge;
                m_limit_edge        = make_key(vertex_a, vertex_b);
                m_limit_edge_length = GEO::length(m_edit_mesh.get_position(vertex_a) - m_edit_mesh.get_position(vertex_b));
            } else {
                m_limit_cause       = Bevel_limit_cause::facet;
                m_limit_edge        = Edge_key{GEO::NO_INDEX, GEO::NO_INDEX};
                m_limit_edge_length = 0.0f;
            }
        };
        for (const std::pair<const GEO::index_t, Facet_record>& entry : m_records) {
            const Facet_record& record = entry.second;
            get_limit_points(entry.first, record, rebuilt, points);
            Limit_event event{.amount = m_limit.amount, .kind = m_limit.kind};
            get_polygon_limit(points, event);
            if (event.is_new) {
                const std::size_t next = (event.edge + 1) % rebuilt.size();
                take(event, record, record.corners[rebuilt[event.edge].corner].vertex, record.corners[rebuilt[next].corner].vertex);
            }
        }
        // The edge facets, which loop slide and a vertex off its offset line twist.
        std::vector<std::size_t> profile_v;
        std::vector<std::size_t> profile_w;
        for (const Edge_facet_sides& sides : m_edge_facet_sides) {
            get_profile(sides.v, m_chains.at({sides.facet_r, sides.v}).back (), m_chains.at({sides.facet_l, sides.v}).front(), profile_v);
            get_profile(sides.w, m_chains.at({sides.facet_r, sides.w}).front(), m_chains.at({sides.facet_l, sides.w}).back (), profile_w);
            if (profile_v.size() != profile_w.size()) {
                continue;
            }
            const glm::dvec3 along = to_dvec3(m_edit_mesh.get_position(sides.w)) - to_dvec3(m_edit_mesh.get_position(sides.v));
            for (std::size_t j = 0; (j + 1) < profile_v.size(); ++j) {
                const std::array<glm::dvec3, 4> directions{
                    to_dvec3(m_boundary[profile_v[j]].direction), to_dvec3(m_boundary[profile_v[j + 1]].direction),
                    to_dvec3(m_boundary[profile_w[j + 1]].direction), to_dvec3(m_boundary[profile_w[j]].direction)
                };
                Limit_event event{.amount = m_limit.amount, .kind = m_limit.kind};
                get_edge_facet_limit(along, directions, event);
                if (event.is_new) {
                    take(event, m_records.at(sides.facet_r), GEO::NO_INDEX, GEO::NO_INDEX);
                }
            }
        }
        for (const Chain_fan& fan : m_fans) {
            const Facet_record& record = m_records.at(fan.facet);
            const glm::dvec3    normal = to_dvec3(record.normal);
            const glm::dvec3    axis_u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
            const glm::dvec3    axis_v = glm::cross(normal, axis_u);
            get_fan_corners(fan, record, apex, rebuilt);
            for (std::size_t c = 0; (c + 1) < rebuilt.size(); ++c) {
                const Limit_point triangle[3] = {
                    get_limit_point(axis_u, axis_v, record, apex),
                    get_limit_point(axis_u, axis_v, record, rebuilt[c]),
                    get_limit_point(axis_u, axis_v, record, rebuilt[c + 1])
                };
                Limit_event event{.amount = m_limit.amount, .kind = m_limit.kind};
                get_polygon_limit(triangle, event);
                if (event.is_new) {
                    take(event, record, GEO::NO_INDEX, GEO::NO_INDEX);
                }
            }
        }
    }

    // With Bevel_overlap::clamp an amount at or above the limit becomes the limit.
    void clamp_amount()
    {
        const bool has_limit = (m_limit.kind != Limit_event_kind::none);
        const float limit    = static_cast<float>(m_limit.amount);
        if ((m_options.overlap != Bevel_overlap::clamp) || !has_limit || !(m_options.amount > 0.0f) || (m_options.amount < (limit * (1.0f - c_limit_snap)))) {
            return;
        }
        m_amount_used = limit;
        m_is_at_limit = true;
        for (const Boundary_vertex& boundary : m_boundary) {
            m_edit_mesh.set_position(boundary.scratch_vertex, m_edit_mesh.get_position(boundary.bevel_vertex) + (m_amount_used * boundary.direction));
        }
    }

    // Rebuilds the facets around the bevel vertices, creates the edge and
    // vertex facets and deletes the bevel vertices (with the beveled edges).
    void rebuild()
    {
        const std::map<GEO::index_t, Facet_record>& records = m_records;

        // The sharpness of the unbeveled ring edges the boundary vertices lie
        // on, read before the rebuild replaces them.
        std::vector<std::pair<std::size_t, float>> on_edge_sharpness;
        for (std::size_t i = 0; i < m_boundary.size(); ++i) {
            const Boundary_vertex& boundary = m_boundary[i];
            if (boundary.edge_far_vertex == GEO::NO_INDEX) {
                continue;
            }
            const GEO::index_t edge = m_edit_mesh.find_edge(boundary.bevel_vertex, boundary.edge_far_vertex);
            if (edge == GEO::NO_INDEX) {
                continue;
            }
            const std::optional<float> sharpness = m_edit_mesh.get_edge_sharpness(edge);
            if (sharpness.has_value()) {
                on_edge_sharpness.emplace_back(i, sharpness.value());
            }
        }

        // Rebuild every such facet with its bevel vertex corners replaced by
        // the chains (with the profile samples between the two ends of a
        // profile).
        std::vector<Edit_corner>    corners;
        std::vector<GEO::index_t>   vertices;
        std::vector<Edit_source>    sources;
        std::vector<std::size_t>    interior;
        std::vector<Rebuilt_corner> rebuilt_corners;
        for (const std::pair<const GEO::index_t, Facet_record>& entry : records) {
            const GEO::index_t  facet  = entry.first;
            const Facet_record& record = entry.second;
            get_rebuilt_corners(facet, record, rebuilt_corners);
            corners.clear();
            for (const Rebuilt_corner& rebuilt_corner : rebuilt_corners) {
                if (rebuilt_corner.boundary == c_no_boundary) {
                    corners.push_back(record.corners[rebuilt_corner.corner]);
                    continue;
                }
                const Boundary_vertex& boundary = m_boundary[rebuilt_corner.boundary];
                sample_corner(records, facet, rebuilt_corner.corner, boundary, sources);
                corners.push_back(Edit_corner{.vertex = boundary.scratch_vertex, .sources = sources});
            }
            if (corners.size() == record.corners.size()) {
                // Same corner count: the facet keeps its handle.
                vertices.clear();
                for (const Edit_corner& corner : corners) {
                    vertices.push_back(corner.vertex);
                }
                m_edit_mesh.set_facet_vertices(facet, vertices);
                for (std::size_t i = 0; i < corners.size(); ++i) {
                    if (corners[i].vertex != record.corners[i].vertex) {
                        m_edit_mesh.set_corner_sources(facet, static_cast<GEO::index_t>(i), corners[i].sources);
                    }
                }
                continue;
            }
            const GEO::index_t facets_to_delete[] = {facet};
            m_edit_mesh.delete_elements(facets_to_delete, Delete_context::only_faces);
            const GEO::index_t rebuilt = m_edit_mesh.create_facet_from_corners(corners, record.source_facet);
            if (rebuilt == GEO::NO_INDEX) {
                log_operation->warn("bevel_edges: facet {} was not rebuilt", facet);
            }
        }

        // The fans: a triangle of the face between the far vertex of a flat edge and each two chain vertices in a row.
        std::vector<Edit_corner> fan_corners;
        Rebuilt_corner           apex_corner{};
        for (const Chain_fan& fan : m_fans) {
            const Facet_record& record = records.at(fan.facet);
            get_fan_corners(fan, record, apex_corner, rebuilt_corners);
            Edit_corner apex = record.corners[apex_corner.corner];
            if (apex_corner.boundary != c_no_boundary) {
                const Boundary_vertex& boundary = m_boundary[apex_corner.boundary];
                sample_corner(records, fan.facet, apex_corner.corner, boundary, sources);
                apex = Edit_corner{.vertex = boundary.scratch_vertex, .sources = sources};
            }
            fan_corners.clear();
            for (const Rebuilt_corner& rebuilt_corner : rebuilt_corners) {
                const Boundary_vertex& boundary = m_boundary[rebuilt_corner.boundary];
                sample_corner(records, fan.facet, rebuilt_corner.corner, boundary, sources);
                fan_corners.push_back(Edit_corner{.vertex = boundary.scratch_vertex, .sources = sources});
            }
            for (std::size_t c = 0; (c + 1) < fan_corners.size(); ++c) {
                const Edit_corner  triangle[3] = {apex, fan_corners[c], fan_corners[c + 1]};
                const GEO::index_t facet       = m_edit_mesh.create_facet_from_corners(triangle, record.source_facet);
                if (facet == GEO::NO_INDEX) {
                    log_operation->warn("bevel_edges: a facet between vertex {} and the bevel of vertex {} was not created", fan.far_vertex, fan.bevel_vertex);
                }
            }
        }

        // The edge facets (the facet lists read above, before the rebuild):
        // one quad per segment between the matching samples of the profiles
        // at the two ends (one segment: the quad (r_v, l_v, l_w, r_w)).
        std::vector<std::size_t> profile_v;
        std::vector<std::size_t> profile_w;
        std::vector<Edit_source> sources_v;
        std::vector<Edit_source> sources_w;
        for (const Edge_facet_sides& sides : m_edge_facet_sides) {
            const Facet_record& record_r = records.at(sides.facet_r);
            const Facet_record& record_l = records.at(sides.facet_l);
            const auto corner_sources = [](const Facet_record& record, const GEO::index_t vertex) -> const std::vector<Edit_source>& {
                for (const Edit_corner& corner : record.corners) {
                    if (corner.vertex == vertex) {
                        return corner.sources;
                    }
                }
                return record.corners.front().sources;
            };
            get_profile(sides.v, m_chains.at({sides.facet_r, sides.v}).back (), m_chains.at({sides.facet_l, sides.v}).front(), profile_v);
            get_profile(sides.w, m_chains.at({sides.facet_r, sides.w}).front(), m_chains.at({sides.facet_l, sides.w}).back (), profile_w);
            if (profile_v.size() != profile_w.size()) {
                log_operation->warn("bevel_edges: the profiles of edge ({}, {}) differ in size; skipped", sides.v, sides.w);
                continue;
            }
            const std::size_t last = profile_v.size() - 1;
            // Sample k of the end at `vertex`: the right facet's corner there
            // blended toward the left facet's by k / last.
            const auto blend_sources = [&](const GEO::index_t vertex, const std::size_t k, std::vector<Edit_source>& out) {
                const std::vector<Edit_source>& right = corner_sources(record_r, vertex);
                const std::vector<Edit_source>& left  = corner_sources(record_l, vertex);
                if (k == 0) {
                    out = right;
                    return;
                }
                if (k == last) {
                    out = left;
                    return;
                }
                const float t = static_cast<float>(k) / static_cast<float>(last);
                out.clear();
                accumulate_sources(out, right, 1.0f - t);
                accumulate_sources(out, left,  t);
            };
            for (std::size_t j = 0; j < last; ++j) {
                corners.clear();
                blend_sources(sides.v, j,     sources_v);
                corners.push_back(Edit_corner{.vertex = m_boundary[profile_v[j]].scratch_vertex, .sources = sources_v});
                blend_sources(sides.v, j + 1, sources_v);
                corners.push_back(Edit_corner{.vertex = m_boundary[profile_v[j + 1]].scratch_vertex, .sources = sources_v});
                blend_sources(sides.w, j + 1, sources_w);
                corners.push_back(Edit_corner{.vertex = m_boundary[profile_w[j + 1]].scratch_vertex, .sources = sources_w});
                blend_sources(sides.w, j,     sources_w);
                corners.push_back(Edit_corner{.vertex = m_boundary[profile_w[j]].scratch_vertex, .sources = sources_w});
                const GEO::index_t facet = m_edit_mesh.create_facet_from_corners(corners, record_r.source_facet);
                if (facet == GEO::NO_INDEX) {
                    log_operation->warn("bevel_edges: edge facet of edge ({}, {}) was not created", sides.v, sides.w);
                    continue;
                }
                m_edit_mesh.set_facet_tag(facet, c_tag_bevel, Facet_tag_carry::none);
                m_edge_facets.push_back(facet);
            }
        }

        // Vertex facets: the boundary vertices in ring order (with the
        // profile samples along the sides), or the cutoff patch; corners
        // averaging every original corner at the vertex.
        std::vector<std::size_t>              polygon;
        std::vector<std::vector<std::size_t>> sides;
        std::array<std::vector<std::size_t>, 2> sides_of_corner;
        for (const std::pair<const GEO::index_t, std::vector<std::size_t>>& entry : m_polygons) {
            const GEO::index_t vertex = entry.first;
            const Ring&        ring   = m_rings.at(vertex);
            sources.clear();
            const float weight = 1.0f / static_cast<float>(ring.wedges.size());
            for (const Wedge& wedge : ring.wedges) {
                const Facet_record& record = records.at(wedge.facet);
                for (const Edit_corner& corner : record.corners) {
                    if (corner.vertex == vertex) {
                        accumulate_sources(sources, corner.sources, weight);
                    }
                }
            }
            const GEO::index_t source_facet = records.at(ring.wedges.front().facet).source_facet;
            const auto add_vertex_facet = [&](std::span<const std::size_t> boundary_indices) {
                corners.clear();
                for (const std::size_t boundary_index : boundary_indices) {
                    corners.push_back(Edit_corner{.vertex = m_boundary[boundary_index].scratch_vertex, .sources = sources});
                }
                const GEO::index_t facet = m_edit_mesh.create_facet_from_corners(corners, source_facet);
                if (facet == GEO::NO_INDEX) {
                    log_operation->warn("bevel_edges: vertex facet of vertex {} was not created", vertex);
                    return;
                }
                m_edit_mesh.set_facet_tag(facet, c_tag_bevel, Facet_tag_carry::none);
                m_vertex_facets.push_back(facet);
            };
            // With Bevel_between::planar a vertex facet that is in no plane is divided into triangles.
            const auto add_vertex_patch = [&](std::span<const std::size_t> boundary_indices) {
                if ((m_options.between != Bevel_between::planar) || !divide_vertex_facet(vertex, boundary_indices, m_patch_triangles)) {
                    add_vertex_facet(boundary_indices);
                    return;
                }
                for (const std::array<std::size_t, 3>& triangle : m_patch_triangles) {
                    add_vertex_facet(triangle);
                }
            };
            const std::vector<std::size_t>& ring_polygon = entry.second;
            const std::size_t               k            = ring_polygon.size();
            const std::size_t               n            = m_profile_samples.size() - 1;
            if ((n >= 2) && m_hip_vertices.contains(vertex)) {
                // The end of a bevel in a crease: the polygon is (right, tip, left), and the profile is not in its plane.
                get_profile(vertex, ring_polygon[2], ring_polygon[0], polygon);
                for (std::size_t i = 0; (i + 1) < polygon.size(); ++i) {
                    const std::size_t triangle[3] = {ring_polygon[1], polygon[i], polygon[i + 1]};
                    add_vertex_facet(triangle);
                }
                continue;
            }
            if ((n >= 2) && (k == 3) && (m_options.between == Bevel_between::planar)) {
                // Two profiles from one corner, which are in two planes: triangles between their samples.
                bool is_done = false;
                for (std::size_t i = 0; (i < 3) && !is_done; ++i) {
                    std::vector<std::size_t>& side_a = sides_of_corner[0];
                    std::vector<std::size_t>& side_b = sides_of_corner[1];
                    get_profile(vertex, ring_polygon[i], ring_polygon[(i + 1) % 3], side_a);
                    get_profile(vertex, ring_polygon[i], ring_polygon[(i + 2) % 3], side_b);
                    if ((side_a.size() != (n + 1)) || (side_b.size() != (n + 1)) || get_profile_interior(vertex, ring_polygon[(i + 1) % 3], ring_polygon[(i + 2) % 3], interior)) {
                        continue;
                    }
                    const std::size_t first[3] = {side_a[0], side_a[1], side_b[1]};
                    add_vertex_facet(first);
                    for (std::size_t j = 1; j < n; ++j) {
                        const std::size_t outer[3] = {side_a[j], side_a[j + 1], side_b[j + 1]};
                        const std::size_t inner[3] = {side_a[j], side_b[j + 1], side_b[j]};
                        add_vertex_facet(outer);
                        add_vertex_facet(inner);
                    }
                    is_done = true;
                }
                if (is_done) {
                    continue;
                }
            }
            bool cutoff = (n >= 2) && m_cutoff_vertices.contains(vertex);
            if (cutoff) {
                sides.resize(k);
                for (std::size_t i = 0; i < k; ++i) {
                    get_profile(vertex, ring_polygon[i], ring_polygon[(i + 1) % k], sides[i]);
                    if (sides[i].size() != (n + 1)) {
                        cutoff = false; // a side without a profile: one polygon below
                    }
                }
            }
            if (!cutoff) {
                polygon.clear();
                for (std::size_t i = 0; i < k; ++i) {
                    polygon.push_back(ring_polygon[i]);
                    if (get_profile_interior(vertex, ring_polygon[i], ring_polygon[(i + 1) % k], interior)) {
                        polygon.insert(polygon.end(), interior.begin(), interior.end());
                    }
                }
                add_vertex_patch(polygon);
                continue;
            }
            // The cutoff patch (doc/erhe/geometry.md "Bevel edges").
            const std::size_t h = n / 2;
            polygon.clear();
            for (std::size_t i = 0; i < k; ++i) {
                polygon.push_back(sides[i][h]);
                if ((n - h) != h) {
                    polygon.push_back(sides[i][n - h]);
                }
            }
            add_vertex_patch(polygon);
            for (std::size_t i = 0; i < k; ++i) {
                const std::vector<std::size_t>& side      = sides[i];
                const std::vector<std::size_t>& next_side = sides[(i + 1) % k];
                const std::size_t triangle[3] = {side[n - 1], side[n], next_side[1]};
                add_vertex_facet(triangle);
                for (std::size_t j = 1; j < h; ++j) {
                    const std::size_t quad[4] = {side[n - j - 1], side[n - j], next_side[j], next_side[j + 1]};
                    add_vertex_patch(quad);
                }
            }
        }

        // The shortened unbeveled ring edges keep their sharpness: from the
        // boundary vertex to the far vertex, or to the far vertex's boundary
        // vertex on the same edge when the far vertex is beveled too.
        for (const std::pair<std::size_t, float>& entry : on_edge_sharpness) {
            const Boundary_vertex& boundary = m_boundary[entry.first];
            GEO::index_t           other    = boundary.edge_far_vertex;
            if (m_rings.contains(other)) {
                other = GEO::NO_INDEX;
                for (const Boundary_vertex& candidate : m_boundary) {
                    // With two new vertices on the edge at one end, the one that the shortened edge ends at.
                    if ((candidate.bevel_vertex == boundary.edge_far_vertex) && (candidate.edge_far_vertex == boundary.bevel_vertex) &&
                        ((other == GEO::NO_INDEX) || (m_edit_mesh.find_edge(boundary.scratch_vertex, candidate.scratch_vertex) != GEO::NO_INDEX))) {
                        other = candidate.scratch_vertex;
                    }
                }
            }
            if (other == GEO::NO_INDEX) {
                continue;
            }
            const GEO::index_t edge = m_edit_mesh.find_edge(boundary.scratch_vertex, other);
            if (edge != GEO::NO_INDEX) {
                m_edit_mesh.set_edge_sharpness(edge, entry.second);
            }
        }

        // The bevel vertices go, with their edges (the beveled edges and the
        // wire edges the rebuilt facets left behind).
        std::vector<GEO::index_t> bevel_vertices;
        for (const std::pair<const GEO::index_t, Ring>& entry : m_rings) {
            bevel_vertices.push_back(entry.first);
        }
        m_edit_mesh.delete_elements(bevel_vertices, Delete_context::vertices);
    }

    // At the limit: welds the new vertices that met another vertex or an edge of their facet, which drops the facets left
    // without area (doc/erhe/geometry.md "Bevel limit").
    void weld_at_limit()
    {
        std::vector<bool> is_new(m_edit_mesh.get_vertex_slot_count(), false);
        for (const Boundary_vertex& boundary : m_boundary) {
            is_new[boundary.scratch_vertex] = true;
        }
        glm::dvec3 low {std::numeric_limits<double>::max()};
        glm::dvec3 high{std::numeric_limits<double>::lowest()};
        for (GEO::index_t vertex = 0; vertex < m_edit_mesh.get_vertex_slot_count(); ++vertex) {
            if (m_edit_mesh.is_vertex_alive(vertex)) {
                low  = glm::min(low,  to_dvec3(m_edit_mesh.get_position(vertex)));
                high = glm::max(high, to_dvec3(m_edit_mesh.get_position(vertex)));
            }
        }
        const double least_tolerance = c_weld_distance * glm::length(high - low);
        // The measure of the limit: two vertices have met within c_limit_meet of the way they came.
        std::vector<glm::dvec3> directions(m_edit_mesh.get_vertex_slot_count(), glm::dvec3{0.0});
        for (const Boundary_vertex& boundary : m_boundary) {
            directions[boundary.scratch_vertex] = to_dvec3(boundary.direction);
        }
        const double amount = static_cast<double>(m_amount_used);
        const auto get_tolerance = [&directions, amount, least_tolerance](const GEO::index_t a, const glm::dvec3& at_a, const GEO::index_t b, const glm::dvec3& at_b) -> double {
            const glm::dvec3 speed = directions[b] - directions[a];
            const glm::dvec3 gap   = (at_b - at_a) - (amount * speed); // at amount 0
            return std::max(least_tolerance, c_limit_meet * (glm::length(gap) + (amount * glm::length(speed))));
        };

        std::map<GEO::index_t, GEO::index_t>               targets; // vertex -> survivor: an old vertex, or the lower index
        std::map<GEO::index_t, std::pair<float, GEO::index_t>> splits; // edge -> where, and the vertex that lies there
        std::vector<std::pair<GEO::index_t, GEO::index_t>> merges;
        std::vector<glm::dvec3>                            positions;
        std::vector<GEO::index_t>                          vertices;
        const auto read_facet = [&](const GEO::index_t facet) -> bool {
            if (!m_edit_mesh.is_facet_alive(facet)) {
                return false;
            }
            bool has_new = false;
            positions.clear();
            vertices.clear();
            for (const Edit_corner& corner : m_edit_mesh.get_facet_corners(facet)) {
                has_new = has_new || is_new[corner.vertex];
                vertices.push_back(corner.vertex);
                positions.push_back(to_dvec3(m_edit_mesh.get_position(corner.vertex)));
            }
            return has_new;
        };
        bool is_done = false;
        for (int pass = 0; (pass < c_max_weld_passes) && !is_done; ++pass) {
            targets.clear();
            for (GEO::index_t facet = 0; facet < m_edit_mesh.get_facet_slot_count(); ++facet) {
                if (!read_facet(facet)) {
                    continue;
                }
                for (std::size_t i = 0; i < vertices.size(); ++i) {
                    for (std::size_t j = i + 1; j < vertices.size(); ++j) {
                        const GEO::index_t a = vertices[i];
                        const GEO::index_t b = vertices[j];
                        if ((!is_new[a] && !is_new[b]) || (glm::distance(positions[i], positions[j]) > get_tolerance(a, positions[i], b, positions[j]))) {
                            continue;
                        }
                        const bool a_stays = (is_new[a] == is_new[b]) ? (a < b) : !is_new[a];
                        targets.emplace(a_stays ? b : a, a_stays ? a : b);
                    }
                }
            }
            if (targets.empty()) {
                // A vertex inside an edge of its facet: the edge gets a vertex there, and the two are welded.
                splits.clear();
                for (GEO::index_t facet = 0; facet < m_edit_mesh.get_facet_slot_count(); ++facet) {
                    if (!read_facet(facet)) {
                        continue;
                    }
                    const std::size_t n = vertices.size();
                    for (std::size_t i = 0; i < n; ++i) {
                        const std::size_t  j    = (i + 1) % n;
                        const GEO::index_t edge = m_edit_mesh.find_edge(vertices[i], vertices[j]);
                        if ((edge == GEO::NO_INDEX) || splits.contains(edge)) {
                            continue;
                        }
                        const bool        is_forward = (m_edit_mesh.get_edge(edge).vertices[0] == vertices[i]);
                        const glm::dvec3& from       = positions[is_forward ? i : j];
                        const glm::dvec3  along      = positions[is_forward ? j : i] - from;
                        for (std::size_t k = 0; k < n; ++k) {
                            if ((k == i) || (k == j) || (!is_new[vertices[k]] && !is_new[vertices[i]] && !is_new[vertices[j]])) {
                                continue;
                            }
                            const double t         = glm::dot(positions[k] - from, along) / glm::dot(along, along);
                            const double tolerance = std::max(get_tolerance(vertices[k], positions[k], vertices[i], positions[i]), get_tolerance(vertices[k], positions[k], vertices[j], positions[j]));
                            if ((t > 0.0) && (t < 1.0) && (glm::distance(positions[k], from + (t * along)) <= tolerance)) {
                                splits.emplace(edge, std::pair<float, GEO::index_t>{static_cast<float>(t), vertices[k]});
                                break;
                            }
                        }
                    }
                }
                for (const std::pair<const GEO::index_t, std::pair<float, GEO::index_t>>& split : splits) {
                    const GEO::index_t vertex = m_edit_mesh.split_edge(split.first, split.second.first);
                    is_new.resize(m_edit_mesh.get_vertex_slot_count(), true);
                    directions.resize(m_edit_mesh.get_vertex_slot_count(), glm::dvec3{0.0});
                    targets.emplace(vertex, split.second.second);
                }
            }
            is_done = targets.empty();
            merges.assign(targets.begin(), targets.end());
            m_edit_mesh.weld_vertices(merges);
        }
        if (!is_done) {
            log_operation->warn("bevel_edges: the weld at the limit {} did not end in {} passes", m_amount_used, c_max_weld_passes);
        }
        const auto drop_dead = [this](std::vector<GEO::index_t>& facets) {
            std::erase_if(facets, [this](const GEO::index_t facet) -> bool { return !m_edit_mesh.is_facet_alive(facet); });
        };
        drop_dead(m_edge_facets);
        drop_dead(m_vertex_facets);
    }

    class Edge_facet_sides
    {
    public:
        GEO::index_t v      {GEO::NO_INDEX};
        GEO::index_t w      {GEO::NO_INDEX};
        GEO::index_t facet_r{GEO::NO_INDEX};
        GEO::index_t facet_l{GEO::NO_INDEX};
    };

    // Profile of a bevel vertex between two of its boundary vertices, keyed
    // by (bevel vertex, lower boundary index, higher boundary index).
    using Profile_key = std::tuple<GEO::index_t, std::size_t, std::size_t>;
    class Profile
    {
    public:
        std::size_t              first{0};  // the boundary vertex at x = 1
        std::vector<std::size_t> interior;  // samples 1 .. n - 1 from `first`
    };

    Bevel_edges_options                                                          m_options;
    float                                                                        m_amount_used{0.0f};
    bool                                                                         m_is_at_limit{false};
    Limit_event                                                                  m_limit;
    Bevel_limit_cause                                                            m_limit_cause{Bevel_limit_cause::none};
    Edge_key                                                                     m_limit_edge{GEO::NO_INDEX, GEO::NO_INDEX};
    float                                                                        m_limit_edge_length{0.0f};
    GEO::index_t                                                                 m_limit_facet{GEO::NO_INDEX};
    std::size_t                                                                  m_skipped_boundary_edges{0};
    std::size_t                                                                  m_skipped_crowded_edges{0};
    std::size_t                                                                  m_skipped_opposed_edges{0};
    std::size_t                                                                  m_skipped_fan_edges{0};
    std::map<GEO::index_t, Facet_record>                                         m_records;       // the facets at the bevel vertices, as they were
    std::vector<GEO::vec2f>                                                      m_profile_samples; // unit (x, y), segments + 1
    std::map<Profile_key, Profile>                                               m_profiles;
    std::set<GEO::index_t>                                                       m_cutoff_vertices; // closed fans with three or more beveled edges
    std::set<GEO::index_t>                                                       m_hip_vertices;    // a single beveled edge ends in a crease
    std::set<Edge_key>                                                           m_beveled;       // canonical scratch vertex pairs
    std::map<GEO::index_t, Ring>                                                 m_rings;         // per bevel vertex
    std::map<Edge_key, float>                                                    m_offset_scale;  // offset per unit amount, per beveled edge
    std::map<GEO::index_t, GEO::vec3f>                                           m_facet_normals;
    std::map<GEO::index_t, Facet_area>                                           m_facet_areas;
    std::vector<std::vector<GEO::index_t>>                                       m_runs;          // the facets of each sector of more than one wedge
    std::map<std::pair<GEO::index_t, GEO::index_t>, std::size_t>                 m_run_of;        // (facet, bevel vertex) -> index to m_runs
    std::vector<Chain_fan>                                                       m_fans;
    std::vector<Chain_choice>                                                    m_choices;
    std::vector<Edit_source>                                                     m_candidate_sources;
    std::vector<Boundary_vertex>                                                 m_boundary;
    std::map<std::pair<GEO::index_t, GEO::index_t>, std::vector<std::size_t>>    m_chains;        // (facet, bevel vertex) -> boundary vertices in facet order
    std::map<GEO::index_t, std::vector<std::size_t>>                             m_polygons;      // bevel vertex -> boundary vertices in ring order
    std::vector<Edge_facet_sides>                                                m_edge_facet_sides;
    std::vector<GEO::index_t>                                                    m_edge_facets;   // scratch facets
    std::vector<GEO::index_t>                                                    m_vertex_facets; // scratch facets
    std::vector<GEO::index_t>                                                    m_dst_edge_facets;
    mutable std::vector<float>                                                   m_weights;
    std::vector<glm::dvec3>                                                      m_patch_points;
    std::vector<std::size_t>                                                     m_patch_left;
    std::vector<std::array<std::size_t, 3>>                                      m_patch_triangles;
};

} // anonymous namespace

void bevel_edges(
    const Geometry&                                        source,
    Geometry&                                              destination,
    const std::set<std::pair<GEO::index_t, GEO::index_t>>& selected_edges,
    const Bevel_edges_options                              options,
    Bevel_edges_result* const                              result,
    Component_remap* const                                 remap
)
{
    Bevel_edges operation{source, destination, selected_edges, options};
    operation.build(result);
    if ((remap != nullptr) && (remap->source != nullptr) && (remap->destination != nullptr)) {
        operation.remap(*remap->destination);
    }
}

} // namespace erhe::geometry::operation
