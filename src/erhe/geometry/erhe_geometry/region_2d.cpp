#include "erhe_geometry/region_2d.hpp"

#include "erhe_geometry/region_builder.hpp"

#include <clipper2/clipper.offset.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>

namespace erhe::geometry {

namespace {

constexpr int c_max_arc_depth = 16; // an arc has at most 2^16 edges

class Arc
{
public:
    glm::dvec2 center; // units
    glm::dvec2 radii;
};

[[nodiscard]] auto is_finite(const double value) -> bool
{
    return std::isfinite(value);
}

[[nodiscard]] auto is_finite(const glm::dvec2& value) -> bool
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

// Only operations that IEEE 754 rounds correctly are used here: + - * / sqrt.
[[nodiscard]] auto get_unit_vector(const glm::dvec2& v) -> glm::dvec2
{
    const double length = std::sqrt((v.x * v.x) + (v.y * v.y));
    return glm::dvec2{v.x / length, v.y / length};
}

[[nodiscard]] auto dot_product(const glm::dvec2& a, const glm::dvec2& b) -> double
{
    return (a.x * b.x) + (a.y * b.y);
}

[[nodiscard]] auto to_units(const Region_point& point) -> glm::dvec2
{
    return glm::dvec2{static_cast<double>(point.x), static_cast<double>(point.y)};
}

// Rounds to the nearest unit.
[[nodiscard]] auto to_fixed(const glm::dvec2& units, Region_point& out_point) -> Region_status
{
    if (!is_finite(units)) {
        return Region_status::not_finite;
    }
    constexpr double limit = static_cast<double>(region_coordinate_limit);
    if ((std::abs(units.x) > limit) || (std::abs(units.y) > limit)) {
        return Region_status::out_of_range;
    }
    out_point = Region_point{.x = static_cast<int64_t>(std::round(units.x)), .y = static_cast<int64_t>(std::round(units.y))};
    return Region_status::ok;
}

// Adds rounded points to a curve and keeps the first failure.
class Curve_writer
{
public:
    void add(const glm::dvec2& units, const int32_t name_of_next_edge, const int32_t source_of_next_edge = region_no_source)
    {
        Region_point        point;
        const Region_status point_status = to_fixed(units, point);
        if (point_status == Region_status::ok) {
            curve.add(point, name_of_next_edge, source_of_next_edge);
        } else if (status == Region_status::ok) {
            status = point_status;
        }
    }

    Region_curve  curve;
    Region_status status{Region_status::ok};
};

// How often an arc is halved until its chords are within the chord error. versine: 1 - cos of half its angle.
[[nodiscard]] auto get_arc_depth(const double radius, double versine, const double chord_error) -> int
{
    int depth = 0;
    while (((radius * versine) > chord_error) && (depth <= c_max_arc_depth)) {
        versine = (0.5 * versine) / (1.0 + std::sqrt(1.0 - (0.5 * versine)));
        ++depth;
    }
    return depth;
}

// The points strictly between the unit vectors u and v, which are less than half a turn apart.
template <typename Add>
void halve_arc(const Arc& arc, const glm::dvec2& u, const glm::dvec2& v, const int depth, const Add& add)
{
    if (depth == 0) {
        return;
    }
    const glm::dvec2 middle = get_unit_vector(u + v);
    halve_arc(arc, u, middle, depth - 1, add);
    add(glm::dvec2{arc.center.x + (arc.radii.x * middle.x), arc.center.y + (arc.radii.y * middle.y)});
    halve_arc(arc, middle, v, depth - 1, add);
}

// A corner of a loop, with what joins and fillets need.
class Corner
{
public:
    glm::dvec2 in;         // unit direction of the edge that ends here
    glm::dvec2 out;        // and of the one that starts here
    double     cosine{1.0}; // of the turn
    double     versine{0.0}; // 1 - cos of half the turn
    int        side{0};    // 1: turns left, convex
};

[[nodiscard]] auto make_corner(const Region_point& previous, const Region_point& point, const Region_point& next) -> Corner
{
    Corner corner;
    corner.in     = get_unit_vector(to_units(point) - to_units(previous));
    corner.out    = get_unit_vector(to_units(next)  - to_units(point));
    corner.cosine = dot_product(corner.in, corner.out);
    corner.side   = region_orientation(previous, point, next);
    const glm::dvec2 difference   = corner.out - corner.in;
    const double     sine_squared = std::min(1.0, 0.25 * dot_product(difference, difference));
    corner.versine = sine_squared / (1.0 + std::sqrt(1.0 - sine_squared));
    return corner;
}

// Arc around center from unit vector u to v, bulging to where the corner points.
[[nodiscard]] auto add_arc(
    Curve_writer&     writer,
    const glm::dvec2& center,
    const double      radius,
    const Corner&     corner,
    const glm::dvec2& u,
    const glm::dvec2& v,
    const double      chord_error,
    const int32_t     name
) -> Region_status
{
    const int depth = get_arc_depth(radius, corner.versine, chord_error);
    if (depth > c_max_arc_depth) {
        return Region_status::too_many_points;
    }
    if (depth == 0) {
        return Region_status::ok;
    }
    const Arc        arc{.center = center, .radii = glm::dvec2{radius}};
    const glm::dvec2 middle = (corner.cosine >= 0.0) ? get_unit_vector(u + v) : get_unit_vector(corner.in - corner.out); // u + v is short near half a turn
    const auto       add    = [&writer, name](const glm::dvec2& point) { writer.add(point, name); };
    halve_arc(arc, u, middle, depth - 1, add);
    add(center + (radius * middle));
    halve_arc(arc, middle, v, depth - 1, add);
    return Region_status::ok;
}

// What is made between two edges of one name has that name.
[[nodiscard]] auto get_join_name(const int32_t in_name, const int32_t out_name) -> int32_t
{
    return (in_name == out_name) ? in_name : region_no_name;
}

[[nodiscard]] auto get_right_normal(const glm::dvec2& direction) -> glm::dvec2
{
    return glm::dvec2{direction.y, -direction.x};
}

[[nodiscard]] auto is_chord_error(const double value) -> bool
{
    return value >= (1.0 / region_units_per_meter); // false for NaN
}

[[nodiscard]] auto get_loop_points(const Region_2d& region, const Region_loop& loop) -> std::span<const Region_point>
{
    return region.get_points().subspan(loop.first_point, loop.point_count);
}

[[nodiscard]] auto get_loop_edge_names(const Region_2d& region, const Region_loop& loop) -> std::span<const int32_t>
{
    return region.get_edge_names().subspan(loop.first_point, loop.point_count);
}

// The index of a name in the table, which gets it when it is new.
[[nodiscard]] auto intern_name(std::vector<std::string>& names, const std::string_view name) -> int32_t
{
    if (name.empty()) {
        return region_no_name;
    }
    const std::vector<std::string>::iterator i = std::find(names.begin(), names.end(), name);
    if (i != names.end()) {
        return static_cast<int32_t>(i - names.begin());
    }
    names.emplace_back(name);
    return static_cast<int32_t>(names.size() - 1);
}

[[nodiscard]] auto get_curves(const Region_2d& region, std::vector<std::string>& names) -> std::vector<Region_curve>
{
    std::vector<int32_t> name_map;
    for (const std::string& name : region.get_names()) {
        name_map.push_back(intern_name(names, name));
    }
    std::vector<Region_curve> curves;
    curves.reserve(region.get_loops().size());
    for (const Region_loop& loop : region.get_loops()) {
        const std::span<const Region_point> points     = get_loop_points(region, loop);
        const std::span<const int32_t>      edge_names = get_loop_edge_names(region, loop);
        Region_curve&                       curve      = curves.emplace_back();
        for (std::size_t i = 0, end = points.size(); i < end; ++i) {
            curve.add(points[i], (edge_names[i] == region_no_name) ? region_no_name : name_map[edge_names[i]]);
        }
    }
    return curves;
}

[[nodiscard]] auto build_from_curves(
    const Region_2d&                 source,
    const std::vector<Region_curve>& curves,
    Region_2d&                       out_region,
    std::vector<int32_t>*            out_edge_sources = nullptr
) -> Region_status
{
    const std::vector<std::string> names{source.get_names().begin(), source.get_names().end()};
    return Region_builder::build(Region_operation::union_, Region_builder::Winding::positive, curves, {}, names, out_region, out_edge_sources);
}

// Largest distance of an edge of an offset from the shifted edge or the join it is a part of, in units.
constexpr double offset_tolerance = 4.0;

// Where the offset of an edge, or the join at a corner, is to be found.
class Offset_mark
{
public:
    enum class Kind : unsigned int {
        edge = 0,
        join
    };

    Kind       kind      {Kind::edge};
    glm::dvec2 a         {0.0}; // the shifted edge; the corner of a join
    glm::dvec2 b         {0.0};
    glm::dvec2 in        {0.0}; // unit directions of the edges of a join
    glm::dvec2 out       {0.0};
    double     min_radius{0.0}; // distances from the corner that a join has
    double     max_radius{0.0};
    int32_t    name      {region_no_name};
    int32_t    source    {region_no_source};
    double     min_x     {0.0};
    double     max_x     {0.0};
};

// How far an edge is from a mark, in units. Infinite for an edge that runs against a shifted edge.
[[nodiscard]] auto get_mark_distance(const Offset_mark& mark, const glm::dvec2& p, const glm::dvec2& q) -> double
{
    const auto get_point_distance = [&mark](const glm::dvec2& point) -> double {
        const glm::dvec2 offset = point - mark.a;
        if (mark.kind == Offset_mark::Kind::join) {
            const double radius = std::sqrt(dot_product(offset, offset));
            const double band   = std::max(mark.min_radius - radius, radius - mark.max_radius);
            const double wedge  = std::max(-dot_product(offset, mark.in), dot_product(offset, mark.out));
            return std::max(0.0, std::max(band, wedge));
        }
        const glm::dvec2 along   = mark.b - mark.a;
        const double     squared = dot_product(along, along);
        const double     t       = (squared > 0.0) ? std::clamp(dot_product(offset, along) / squared, 0.0, 1.0) : 0.0;
        const glm::dvec2 rest    = offset - (t * along);
        return std::sqrt(dot_product(rest, rest));
    };
    if ((mark.kind == Offset_mark::Kind::edge) && (dot_product(q - p, mark.b - mark.a) <= 0.0)) {
        return std::numeric_limits<double>::infinity();
    }
    return std::max(get_point_distance(p), get_point_distance(q));
}

[[nodiscard]] auto make_offset_marks(const Region_2d& region, const Region_offset_parameters& parameters) -> std::vector<Offset_mark>
{
    const double delta       = parameters.delta       * region_units_per_meter;
    const double chord_error = parameters.chord_error * region_units_per_meter;
    const double radius      = std::abs(delta);
    const double side        = (delta > 0.0) ? 1.0 : -1.0;

    std::vector<Offset_mark> marks;
    std::vector<double>      extensions; // of both edges beyond their shifted ends, by a join
    for (const Region_loop& loop : region.get_loops()) {
        const std::span<const Region_point> points     = get_loop_points(region, loop);
        const std::span<const int32_t>      edge_names = get_loop_edge_names(region, loop);
        const std::size_t                   count      = points.size();
        extensions.assign(count, 0.0);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t previous = (i + count - 1) % count;
            const Corner      corner   = make_corner(points[previous], points[i], points[(i + 1) % count]);
            if (corner.side == 0) {
                continue;
            }
            if ((side * static_cast<double>(corner.side)) < 0.0) {
                // The edges get shorter. Where they turn little, rounding moves their crossing far along them.
                const double     sine          = 2.0 * std::sqrt(corner.versine * (2.0 - corner.versine)) * (1.0 - corner.versine);
                const glm::dvec2 previous_edge = to_units(points[i]) - to_units(points[previous]);
                const glm::dvec2 next_edge     = to_units(points[(i + 1) % count]) - to_units(points[i]);
                const double     shorter       = std::sqrt(std::min(dot_product(previous_edge, previous_edge), dot_product(next_edge, next_edge)));
                extensions[i] = std::min(0.5 * shorter, offset_tolerance / sine);
                continue;
            }
            // The cases of ClipperOffset::OffsetPoint()
            const double half_cosine = 1.0 - corner.versine;
            const bool   is_straight = corner.cosine > 0.999;
            const bool   is_short    = (1.0 + corner.cosine) > (2.0 / (parameters.miter_limit * parameters.miter_limit));
            double       min_radius  = radius;
            double       max_radius  = radius;
            switch (parameters.join) {
                case Region_join::round: {
                    min_radius = radius - std::min(radius, chord_error);
                    break;
                }
                case Region_join::bevel: {
                    min_radius = radius * half_cosine;
                    if (is_straight) {
                        extensions[i] = radius * std::sqrt((1.0 - corner.cosine) / (1.0 + corner.cosine));
                    }
                    break;
                }
                case Region_join::miter: {
                    if (is_straight || is_short) {
                        extensions[i] = radius * std::sqrt((1.0 - corner.cosine) / (1.0 + corner.cosine));
                    } else { // cut at the distance of the offset
                        extensions[i] = radius * std::sqrt((1.0 - half_cosine) / (1.0 + half_cosine));
                        max_radius    = radius / std::sqrt(0.5 * (1.0 + half_cosine));
                    }
                    break;
                }
            }
            const glm::dvec2 point = to_units(points[i]);
            marks.push_back(Offset_mark{
                .kind       = Offset_mark::Kind::join,
                .a          = point,
                .in         = corner.in,
                .out        = corner.out,
                .min_radius = min_radius,
                .max_radius = max_radius,
                .name       = get_join_name(edge_names[previous], edge_names[i]),
                .min_x      = point.x - max_radius,
                .max_x      = point.x + max_radius
            });
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t next      = (i + 1) % count;
            const glm::dvec2  direction = get_unit_vector(to_units(points[next]) - to_units(points[i]));
            const glm::dvec2  shift     = delta * get_right_normal(direction);
            const glm::dvec2  a         = (to_units(points[i])    + shift) - (extensions[i]    * direction);
            const glm::dvec2  b         = (to_units(points[next]) + shift) + (extensions[next] * direction);
            marks.push_back(Offset_mark{
                .kind   = Offset_mark::Kind::edge,
                .a      = a,
                .b      = b,
                .name   = edge_names[i],
                .source = static_cast<int32_t>(loop.first_point + i),
                .min_x  = std::min(a.x, b.x),
                .max_x  = std::max(a.x, b.x)
            });
        }
    }
    std::stable_sort(marks.begin(), marks.end(), [](const Offset_mark& lhs, const Offset_mark& rhs) { return lhs.min_x < rhs.min_x; });
    return marks;
}

// Gives each edge the name and the source of the closest shifted edge, or else the name of the closest join.
void label_offset_edges(const std::vector<Offset_mark>& marks, std::vector<Region_curve>& curves)
{
    class Query
    {
    public:
        glm::dvec2 p;
        glm::dvec2 q;
        int32_t*   name;
        int32_t*   source;
    };
    std::vector<Query> queries;
    for (Region_curve& curve : curves) {
        for (std::size_t i = 0, end = curve.points.size(); i < end; ++i) {
            queries.push_back(Query{
                .p      = to_units(curve.points[i]),
                .q      = to_units(curve.points[((i + 1) == end) ? 0 : (i + 1)]),
                .name   = &curve.edge_names[i],
                .source = &curve.edge_sources[i]
            });
        }
    }
    std::stable_sort(queries.begin(), queries.end(), [](const Query& lhs, const Query& rhs) { return std::min(lhs.p.x, lhs.q.x) < std::min(rhs.p.x, rhs.q.x); });

    std::vector<std::size_t> active; // marks whose x range reaches the current edge
    std::size_t              next_mark = 0;
    for (const Query& query : queries) {
        const double min_x = std::min(query.p.x, query.q.x) - offset_tolerance;
        const double max_x = std::max(query.p.x, query.q.x) + offset_tolerance;
        for (; (next_mark < marks.size()) && (marks[next_mark].min_x <= max_x); ++next_mark) {
            active.push_back(next_mark);
        }
        const Offset_mark* best          = nullptr;
        double             best_distance = offset_tolerance;
        std::size_t        kept          = 0;
        for (const std::size_t i : active) {
            const Offset_mark& mark = marks[i];
            if (mark.max_x < min_x) {
                continue;
            }
            active[kept++] = i;
            const double distance = get_mark_distance(mark, query.p, query.q);
            if (distance > offset_tolerance) {
                continue;
            }
            const bool is_better = (best == nullptr) || ((mark.kind != best->kind) ? (mark.kind == Offset_mark::Kind::edge) : (distance < best_distance));
            if (is_better) {
                best          = &mark;
                best_distance = distance;
            }
        }
        active.resize(kept);
        if (best != nullptr) {
            *query.name   = best->name;
            *query.source = best->source;
        }
    }
}

enum class Corner_shape : unsigned int {
    fillet = 0,
    chamfer
};

[[nodiscard]] auto change_corners(
    const Region_2d&                region,
    const Region_corner_parameters& parameters,
    const Corner_shape              shape,
    Region_2d&                      out_region,
    Region_corner_report&           out_report
) -> Region_status
{
    if (!is_finite(parameters.size) || !is_finite(parameters.chord_error) || !is_finite(parameters.min_turn_degrees)) {
        return Region_status::not_finite;
    }
    if (
        (parameters.size < 0.0) ||
        !(parameters.min_turn_degrees > 0.0) || (parameters.min_turn_degrees > 180.0) ||
        ((shape == Corner_shape::fillet) && !is_chord_error(parameters.chord_error))
    ) {
        return Region_status::bad_parameter;
    }
    const double size           = parameters.size        * region_units_per_meter;
    const double chord_error    = parameters.chord_error * region_units_per_meter;
    const double max_cosine     = region_direction(parameters.min_turn_degrees / 360.0).x;
    Region_corner_report report;
    if (size == 0.0) {
        out_region = Region_2d{region};
        out_report = report;
        return Region_status::ok;
    }

    std::vector<Region_curve> curves;
    std::vector<Corner>       corners;
    std::vector<double>       lengths;  // of the edge after each point
    std::vector<double>       takes;    // of both edges, by a changed corner
    std::vector<bool>         is_kept;
    for (const Region_loop& loop : region.get_loops()) {
        const std::span<const Region_point> points     = get_loop_points(region, loop);
        const std::span<const int32_t>      edge_names = get_loop_edge_names(region, loop);
        const std::size_t                   count      = points.size();
        corners.clear();
        lengths.clear();
        takes  .clear();
        is_kept.assign(count, false);
        for (std::size_t i = 0; i < count; ++i) {
            const Region_point& next   = points[(i + 1) % count];
            const Corner        corner = make_corner(points[(i + count - 1) % count], points[i], next);
            const glm::dvec2    along  = to_units(next) - to_units(points[i]);
            const bool          is_wanted =
                (corner.side != 0) &&
                (corner.cosine <= max_cosine) &&
                ((parameters.corners == Region_corners::all) || ((parameters.corners == Region_corners::convex) == (corner.side > 0)));
            double take = 0.0;
            if (is_wanted) {
                if (shape == Corner_shape::chamfer) {
                    take = size;
                } else if ((size * corner.versine) > (chord_error * (1.0 - corner.versine))) { // else the corner is within the chord error of its arc
                    take = size * std::sqrt((1.0 - corner.cosine) / (1.0 + corner.cosine));
                }
            }
            corners.push_back(corner);
            lengths.push_back(std::sqrt(dot_product(along, along)));
            takes  .push_back(take);
        }
        const auto fits = [&](const std::size_t edge) -> bool { // a unit for rounding
            return (takes[edge] + takes[(edge + 1) % count]) <= (lengths[edge] + 1.0);
        };
        for (std::size_t i = 0; i < count; ++i) {
            if (takes[i] > 0.0) {
                is_kept[i] = !fits(i) || !fits((i + count - 1) % count);
                ++(is_kept[i] ? report.kept_count : report.changed_count);
            }
        }

        Curve_writer writer;
        for (std::size_t i = 0; i < count; ++i) {
            if ((takes[i] == 0.0) || is_kept[i]) {
                writer.curve.add(points[i], edge_names[i]);
                continue;
            }
            // Where two corners take an edge whole, both get the same point of it.
            const std::size_t previous   = (i + count - 1) % count;
            const Corner&     corner     = corners[i];
            const glm::dvec2  point      = to_units(points[i]);
            const double      in_sum     = takes[previous] + takes[i];
            const double      out_sum    = takes[i] + takes[(i + 1) % count];
            const glm::dvec2  arc_start  = (in_sum  >= lengths[previous])
                ? (to_units(points[previous]) + ((lengths[previous] * (takes[previous] / in_sum)) * corner.in))
                : (point - (takes[i] * corner.in));
            const glm::dvec2  arc_end    = (out_sum >= lengths[i])
                ? (point + ((lengths[i] * (takes[i] / out_sum)) * corner.out))
                : (point + (takes[i] * corner.out));
            const int32_t     name       = get_join_name(edge_names[previous], edge_names[i]);
            writer.add(arc_start, name);
            if (shape == Corner_shape::fillet) {
                const double        side   = (corner.side > 0) ? 1.0 : -1.0;
                const glm::dvec2    u      = side * get_right_normal(corner.in);
                const glm::dvec2    v      = side * get_right_normal(corner.out);
                const glm::dvec2    center = (point - (takes[i] * corner.in)) - (size * u);
                const Region_status status = add_arc(writer, center, size, corner, u, v, chord_error, name);
                if (status != Region_status::ok) {
                    return status;
                }
            }
            writer.add(arc_end, edge_names[i]);
        }
        if (writer.status != Region_status::ok) {
            return writer.status;
        }
        writer.curve.close();
        curves.push_back(std::move(writer.curve));
    }

    const Region_status status = build_from_curves(region, curves, out_region);
    if (status == Region_status::ok) {
        out_report = report;
    }
    return status;
}

} // anonymous namespace

auto region_to_meters(const Region_point& point) -> glm::dvec2
{
    return to_units(point) / region_units_per_meter;
}

auto c_str(const Region_status status) -> const char*
{
    switch (status) {
        case Region_status::ok:                   return "ok";
        case Region_status::not_finite:           return "a number is not finite";
        case Region_status::out_of_range:         return "a point is more than 4194304 m from the origin";
        case Region_status::bad_parameter:        return "a parameter is out of its range";
        case Region_status::no_area:              return "the outline encloses no area";
        case Region_status::too_many_points:      return "the chord error asks for too many points";
        case Region_status::clip_failed:          return "the outlines could not be combined";
        case Region_status::self_intersection:    return "the result crosses itself after rounding";
        case Region_status::triangulation_failed: return "the region could not be triangulated";
    }
    return "?";
}

auto Region_2d::get_edge_name(const std::size_t point_index) const -> std::string_view
{
    const int32_t name = m_edge_names.at(point_index);
    return (name == region_no_name) ? std::string_view{} : std::string_view{m_names[name]};
}

auto region_from_polylines(const std::span<const Region_polyline> polylines, const Region_fill_rule fill_rule, Region_2d& out_region) -> Region_status
{
    std::vector<std::string>  names;
    std::vector<Region_curve> curves;
    for (const Region_polyline& polyline : polylines) {
        if (!polyline.edge_names.empty() && (polyline.edge_names.size() != polyline.points.size())) {
            return Region_status::bad_parameter;
        }
        Curve_writer writer;
        for (std::size_t i = 0, end = polyline.points.size(); i < end; ++i) {
            const int32_t name = polyline.edge_names.empty() ? region_no_name : intern_name(names, polyline.edge_names[i]);
            writer.add(region_units_per_meter * polyline.points[i], name);
        }
        if (writer.status != Region_status::ok) {
            return writer.status;
        }
        writer.curve.close();
        const std::vector<Region_point>& points = writer.curve.points;
        const bool has_area = (points.size() >= 3) && std::any_of(points.begin(), points.end(), [&points](const Region_point& point) {
            return region_orientation(points[0], points[1], point) != 0;
        });
        if (!has_area) {
            return Region_status::no_area;
        }
        curves.push_back(std::move(writer.curve));
    }
    Region_2d           region;
    const Region_status status = Region_builder::build(
        Region_operation::union_,
        (fill_rule == Region_fill_rule::nonzero) ? Region_builder::Winding::nonzero : Region_builder::Winding::even_odd,
        curves,
        {},
        names,
        region
    );
    if (status != Region_status::ok) {
        return status;
    }
    if (region.is_empty() && !polylines.empty()) {
        return Region_status::no_area;
    }
    out_region = std::move(region);
    return Region_status::ok;
}

auto region_from_polyline(const Region_polyline& polyline, Region_2d& out_region) -> Region_status
{
    return region_from_polylines(std::span<const Region_polyline>{&polyline, 1}, Region_fill_rule::nonzero, out_region);
}

void region_to_polylines(const Region_2d& region, std::vector<Region_polyline>& out_polylines)
{
    out_polylines.clear();
    for (const Region_loop& loop : region.get_loops()) {
        Region_polyline& polyline = out_polylines.emplace_back();
        for (std::size_t i = loop.first_point, end = i + loop.point_count; i < end; ++i) {
            polyline.points.push_back(region_to_meters(region.get_points()[i]));
            if (!region.get_names().empty()) {
                polyline.edge_names.emplace_back(region.get_edge_name(i));
            }
        }
    }
}

auto region_boolean(const Region_operation operation, const Region_2d& a, const Region_2d& b, Region_2d& out_region) -> Region_status
{
    std::vector<std::string>        names;
    const std::vector<Region_curve> a_curves = get_curves(a, names);
    const std::vector<Region_curve> b_curves = get_curves(b, names);
    return Region_builder::build(operation, Region_builder::Winding::positive, a_curves, b_curves, names, out_region);
}

// doc/erhe/region_2d.md "Offset"
auto region_offset(
    const Region_2d&                region,
    const Region_offset_parameters& parameters,
    Region_2d&                      out_region,
    std::vector<int32_t>*           out_source_edges
) -> Region_status
{
    if (!is_finite(parameters.delta) || !is_finite(parameters.chord_error) || !is_finite(parameters.miter_limit)) {
        return Region_status::not_finite;
    }
    if (!is_chord_error(parameters.chord_error) || (parameters.miter_limit < 1.0)) {
        return Region_status::bad_parameter;
    }
    if (parameters.delta == 0.0) {
        if (out_source_edges != nullptr) {
            out_source_edges->resize(region.get_points().size());
            std::iota(out_source_edges->begin(), out_source_edges->end(), 0);
        }
        out_region = Region_2d{region};
        return Region_status::ok;
    }
    const double delta       = parameters.delta       * region_units_per_meter;
    const double chord_error = parameters.chord_error * region_units_per_meter;
    if (std::abs(delta) > (2.0 * static_cast<double>(region_coordinate_limit))) {
        return Region_status::out_of_range;
    }
    if ((parameters.join == Region_join::round) && (get_arc_depth(std::abs(delta), 1.0, chord_error) > c_max_arc_depth)) {
        return Region_status::too_many_points;
    }

    Clipper2Lib::Paths64 paths;
    for (const Region_loop& loop : region.get_loops()) {
        Clipper2Lib::Path64& path = paths.emplace_back();
        for (const Region_point& point : get_loop_points(region, loop)) {
            path.emplace_back(point.x, point.y);
        }
    }
    Clipper2Lib::JoinType join = Clipper2Lib::JoinType::Miter;
    switch (parameters.join) {
        case Region_join::miter: join = Clipper2Lib::JoinType::Miter; break;
        case Region_join::round: join = Clipper2Lib::JoinType::Round; break;
        case Region_join::bevel: join = Clipper2Lib::JoinType::Bevel; break;
    }
    Clipper2Lib::ClipperOffset offset{parameters.miter_limit, chord_error};
    offset.PreserveCollinear(true); // names end at such points
    offset.NonNegativeInput(true);  // a region winds 0 or 1 times around each point
    offset.AddPaths(paths, join, Clipper2Lib::EndType::Polygon);
    Clipper2Lib::Paths64 offset_paths;
    offset.Execute(delta, offset_paths);
    if (offset.ErrorCode() != 0) {
        return ((offset.ErrorCode() & Clipper2Lib::range_error_i) != 0) ? Region_status::out_of_range : Region_status::clip_failed;
    }

    std::vector<Region_curve> curves;
    for (const Clipper2Lib::Path64& path : offset_paths) {
        Region_curve& curve = curves.emplace_back();
        for (const Clipper2Lib::Point64& point : path) {
            curve.add(Region_point{.x = point.x, .y = point.y}, region_no_name);
        }
        curve.close();
    }
    label_offset_edges(make_offset_marks(region, parameters), curves);
    return build_from_curves(region, curves, out_region, out_source_edges);
}

auto region_fillet(
    const Region_2d&                region,
    const Region_corner_parameters& parameters,
    Region_2d&                      out_region,
    Region_corner_report&           out_report
) -> Region_status
{
    return change_corners(region, parameters, Corner_shape::fillet, out_region, out_report);
}

auto region_chamfer(
    const Region_2d&                region,
    const Region_corner_parameters& parameters,
    Region_2d&                      out_region,
    Region_corner_report&           out_report
) -> Region_status
{
    return change_corners(region, parameters, Corner_shape::chamfer, out_region, out_report);
}

// Douglas-Peucker between the points that have to stay.
auto region_simplify(const Region_2d& region, const double tolerance, Region_2d& out_region) -> Region_status
{
    if (!is_finite(tolerance)) {
        return Region_status::not_finite;
    }
    if (tolerance < 0.0) {
        return Region_status::bad_parameter;
    }
    const double units           = tolerance * region_units_per_meter;
    const double squared_maximum = units * units;

    std::vector<uint32_t> first_index;
    std::vector<bool>     is_shared(region.get_points().size(), false); // points of several loops
    region_shared_points(region, first_index);
    for (std::size_t i = 0, end = first_index.size(); i < end; ++i) {
        if (first_index[i] != i) {
            is_shared[i]              = true;
            is_shared[first_index[i]] = true;
        }
    }

    const auto get_squared_distance = [](const Region_point& point, const Region_point& a, const Region_point& b) -> double {
        const glm::dvec2 along   = to_units(b) - to_units(a);
        const glm::dvec2 offset  = to_units(point) - to_units(a);
        const double     squared = dot_product(along, along);
        const double     t       = (squared > 0.0) ? std::clamp(dot_product(offset, along) / squared, 0.0, 1.0) : 0.0;
        const glm::dvec2 rest    = offset - (t * along);
        return dot_product(rest, rest);
    };

    std::vector<Region_curve>                        curves;
    std::vector<bool>                                stays;
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    for (const Region_loop& loop : region.get_loops()) {
        const std::span<const Region_point> points     = get_loop_points(region, loop);
        const std::span<const int32_t>      edge_names = get_loop_edge_names(region, loop);
        const std::size_t                   count      = points.size();
        std::size_t                         anchor     = count;
        std::size_t                         stay_count = 0;
        stays.assign(count, false);
        for (std::size_t i = 0; i < count; ++i) {
            if ((edge_names[i] != edge_names[(i + count - 1) % count]) || is_shared[loop.first_point + i]) {
                stays[i] = true;
                anchor   = (anchor == count) ? i : anchor;
                ++stay_count;
            }
        }
        if (stay_count < 2) {
            anchor        = (anchor == count) ? 0 : anchor;
            stays[anchor] = true;
            double      greatest = -1.0;
            std::size_t farthest = anchor;
            for (std::size_t i = 0; i < count; ++i) {
                const double distance = get_squared_distance(points[i], points[anchor], points[anchor]);
                if (distance > greatest) {
                    greatest = distance;
                    farthest = i;
                }
            }
            stays[farthest] = true;
        }

        ranges.clear();
        for (std::size_t first = anchor, end = anchor + count; first < end;) {
            std::size_t last = first + 1;
            while (!stays[last % count]) {
                ++last;
            }
            ranges.emplace_back(first, last);
            first = last;
        }
        while (!ranges.empty()) {
            const std::pair<std::size_t, std::size_t> range = ranges.back();
            ranges.pop_back();
            double      greatest = squared_maximum;
            std::size_t farthest = range.first;
            for (std::size_t i = range.first + 1; i < range.second; ++i) {
                const double distance = get_squared_distance(points[i % count], points[range.first % count], points[range.second % count]);
                if (distance > greatest) {
                    greatest = distance;
                    farthest = i;
                }
            }
            if (farthest != range.first) {
                stays[farthest % count] = true;
                ranges.emplace_back(range.first, farthest);
                ranges.emplace_back(farthest, range.second);
            }
        }

        Region_curve& curve = curves.emplace_back();
        for (std::size_t i = 0; i < count; ++i) {
            if (stays[i]) {
                curve.add(points[i], edge_names[i]);
            }
        }
    }
    return build_from_curves(region, curves, out_region);
}

auto region_transform(const Region_2d& region, const Region_transform& transform, Region_2d& out_region) -> Region_status
{
    const double determinant = (transform.x_axis.x * transform.y_axis.y) - (transform.x_axis.y * transform.y_axis.x);
    if (!is_finite(transform.x_axis) || !is_finite(transform.y_axis) || !is_finite(transform.translation) || !is_finite(determinant)) {
        return Region_status::not_finite;
    }
    if (determinant == 0.0) {
        return Region_status::bad_parameter;
    }
    const glm::dvec2 translation = region_units_per_meter * transform.translation;

    std::vector<Region_curve> curves;
    for (const Region_loop& loop : region.get_loops()) {
        const std::span<const Region_point> points     = get_loop_points(region, loop);
        const std::span<const int32_t>      edge_names = get_loop_edge_names(region, loop);
        const std::size_t                   count      = points.size();
        Curve_writer                        writer;
        for (std::size_t i = 0; i < count; ++i) {
            // A mirrored loop is walked backwards: the edge after a point is then the one that was before it.
            const std::size_t j     = (determinant > 0.0) ? i : (count - 1 - i);
            const int32_t     name  = (determinant > 0.0) ? edge_names[j] : edge_names[(j + count - 1) % count];
            const glm::dvec2  point = to_units(points[j]);
            writer.add(((point.x * transform.x_axis) + (point.y * transform.y_axis)) + translation, name);
        }
        if (writer.status != Region_status::ok) {
            return writer.status;
        }
        writer.curve.close();
        curves.push_back(std::move(writer.curve));
    }
    Region_2d           result;
    const Region_status status = build_from_curves(region, curves, result);
    if (status != Region_status::ok) {
        return status;
    }
    if (result.is_empty() && !region.is_empty()) {
        return Region_status::no_area;
    }
    out_region = std::move(result);
    return Region_status::ok;
}

auto region_twice_area(const Region_2d& region) -> Int128
{
    Int128 sum;
    for (const Region_loop& loop : region.get_loops()) {
        sum += region_twice_area(get_loop_points(region, loop));
    }
    return sum;
}

auto region_area(const Region_2d& region) -> double
{
    return region_twice_area(region).to_double() / (2.0 * region_units_per_meter * region_units_per_meter);
}

auto region_bounds(const Region_2d& region, glm::dvec2& out_min, glm::dvec2& out_max) -> bool
{
    if (region.is_empty()) {
        return false;
    }
    Region_point min = region.get_points()[0];
    Region_point max = min;
    for (const Region_point& point : region.get_points()) {
        min = Region_point{.x = std::min(min.x, point.x), .y = std::min(min.y, point.y)};
        max = Region_point{.x = std::max(max.x, point.x), .y = std::max(max.y, point.y)};
    }
    out_min = region_to_meters(min);
    out_max = region_to_meters(max);
    return true;
}

auto region_shared_points(const Region_2d& region, std::vector<uint32_t>& out_first_index) -> uint32_t
{
    const std::span<const Region_point> points = region.get_points();
    std::vector<uint32_t>               order(points.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&points](const uint32_t lhs, const uint32_t rhs) {
        return (points[lhs] != points[rhs]) ? (points[lhs] < points[rhs]) : (lhs < rhs);
    });
    uint32_t shared_count = 0;
    out_first_index.resize(points.size());
    for (std::size_t i = 0, end = order.size(); i < end;) {
        std::size_t j = i;
        for (; (j < end) && (points[order[j]] == points[order[i]]); ++j) {
            out_first_index[order[j]] = order[i];
        }
        shared_count += ((j - i) > 1) ? 1 : 0;
        i = j;
    }
    return shared_count;
}

// Taylor series on an eighth of a turn to both sides; std::sin and std::cos differ between platforms.
auto region_direction(const double turns) -> glm::dvec2
{
    if (!is_finite(turns)) {
        return glm::dvec2{std::numeric_limits<double>::quiet_NaN()};
    }
    const double fraction = turns - std::floor(turns);
    const int    quarter  = static_cast<int>(std::floor((4.0 * fraction) + 0.5));
    const double x        = (fraction - (0.25 * static_cast<double>(quarter))) * glm::two_pi<double>();
    const double xx       = x * x;
    double       sine     = 1.0;
    double       cosine   = 1.0;
    for (int i = 18; i > 0; i -= 2) {
        const double n = static_cast<double>(i);
        sine   = 1.0 - ((xx / (n * (n + 1.0))) * sine);
        cosine = 1.0 - ((xx / (n * (n - 1.0))) * cosine);
    }
    sine *= x;
    switch (quarter % 4) {
        case 1:  return glm::dvec2{-sine,   cosine};
        case 2:  return glm::dvec2{-cosine, -sine};
        case 3:  return glm::dvec2{sine,    -cosine};
        default: return glm::dvec2{cosine,  sine};
    }
}

auto region_ellipse_points(const glm::dvec2& center, const glm::dvec2& radii, const double chord_error, std::vector<glm::dvec2>& out_points) -> Region_status
{
    if (!is_finite(center) || !is_finite(radii) || !is_finite(chord_error)) {
        return Region_status::not_finite;
    }
    if (!(radii.x > 0.0) || !(radii.y > 0.0) || !is_chord_error(chord_error)) {
        return Region_status::bad_parameter;
    }
    const int depth = get_arc_depth(std::max(radii.x, radii.y), 1.0 - std::sqrt(0.5), chord_error);
    if (depth > c_max_arc_depth) {
        return Region_status::too_many_points;
    }
    out_points.clear();
    const Arc  arc{.center = center, .radii = radii};
    const auto add = [&out_points](const glm::dvec2& point) { out_points.push_back(point); };
    const glm::dvec2 axes[4] = { {1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0} };
    for (int i = 0; i < 4; ++i) {
        add(center + (radii * axes[i]));
        halve_arc(arc, axes[i], axes[(i + 1) % 4], depth, add);
    }
    return Region_status::ok;
}

} // namespace erhe::geometry
