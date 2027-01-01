#include "geometry_graph/nodes/region_nodes.hpp"

#include "geometry_graph/nodes/region_outline.hpp"
#include "level/kit_profile.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Region_2d;
using erhe::geometry::Region_polyline;
using erhe::geometry::Region_status;

namespace {

constexpr Block_output c_region_output[] = {{.name = "region", .key = Geometry_pin_key::region}};

constexpr Block_input c_region{.name = "region", .key = nullptr, .type = Block_input_type::region, .tooltip = "The region to change"};
constexpr Block_input c_chord_error{
    .name       = "chord error",
    .key        = "chord_error",
    .type       = Block_input_type::number,
    .tooltip    = c_chord_error_tooltip,
    .value      = glm::vec3{0.001f},
    .drag_speed = 0.0001f,
    .format     = "%.4f"
};
constexpr Block_text c_edge_name[] = {{.key = "edge_name", .label = "Edge name", .tooltip = c_edge_name_tooltip}};

[[nodiscard]] constexpr auto make_length(const char* const name, const char* const key, const char* const tooltip, const float value) -> Block_input
{
    return Block_input{.name = name, .key = key, .type = Block_input_type::number, .tooltip = tooltip, .value = glm::vec3{value}};
}

[[nodiscard]] constexpr auto make_table(const std::span<const Block_input> inputs, const std::span<const Block_choice> choices, const std::span<const Block_text> texts) -> Block_table
{
    return Block_table{.inputs = inputs, .choices = choices, .slot = Block_slot::none, .outputs = c_region_output, .texts = texts};
}

enum Rectangle_row : std::size_t { rectangle_size_x = 0, rectangle_size_y, rectangle_corner_radius, rectangle_chord_error };
constexpr Block_input c_rectangle_inputs[] = {
    make_length("size x",        "size_x",        "The width, about 0", 1.0f),
    make_length("size y",        "size_y",        "The height, about 0", 1.0f),
    make_length("corner radius", "corner_radius", "Of the four corners; 0: sharp. At most half of the shorter side", 0.0f),
    c_chord_error
};

enum Circle_row : std::size_t { circle_radius = 0, circle_chord_error };
constexpr Block_input c_circle_inputs[] = {make_length("radius", "radius", "About 0", 0.5f), c_chord_error};

enum Ellipse_row : std::size_t { ellipse_radius_x = 0, ellipse_radius_y, ellipse_chord_error };
constexpr Block_input c_ellipse_inputs[] = {
    make_length("radius x", "radius_x", "Half of the width", 0.5f), make_length("radius y", "radius_y", "Half of the height", 0.25f), c_chord_error
};

enum Slot_row : std::size_t { slot_length = 0, slot_width, slot_chord_error };
constexpr Block_input c_slot_inputs[] = {
    make_length("length", "length", "Along x, with both round ends; at least the width", 1.0f), make_length("width", "width", "Along y: twice the radius of the ends", 0.25f), c_chord_error
};

enum Polygon_row : std::size_t { polygon_sides = 0, polygon_radius, polygon_corner_radius, polygon_chord_error };
constexpr int         c_max_polygon_sides = 1024;
constexpr Block_input c_polygon_inputs[] = {
    {.name = "sides", .key = "sides", .type = Block_input_type::count, .tooltip = "From 3 to 1024; the first corner is on the x axis", .value = glm::vec3{6.0f}},
    make_length("circumradius",  "circumradius",  "From the middle to a corner", 0.5f),
    make_length("corner radius", "corner_radius", "Of each corner; 0: sharp. At most the distance from the middle to a side", 0.0f),
    c_chord_error
};

constexpr Block_input c_profile_inputs[] = {
    {.name = "profile", .key = nullptr, .type = Block_input_type::profile, .tooltip = "The points (x, y) of a closed outline, in either direction; where it crosses itself all it winds around is inside"}
};

enum Boolean_row : std::size_t { boolean_a = 0, boolean_b };
constexpr Block_input c_boolean_inputs[] = {
    {.name = "a", .key = nullptr, .type = Block_input_type::region,  .tooltip = "The first region; its edge names win where edges of both lie on each other"},
    {.name = "b", .key = nullptr, .type = Block_input_type::regions, .tooltip = "The second region: several links are united first"}
};
constexpr const char*  c_operations[]      = {"union", "difference", "intersection", "xor"}; // erhe::geometry::Region_operation
constexpr Block_choice c_boolean_choices[] = {{
    .key     = "operation",
    .label   = "Operation",
    .tooltip = "union - what is in a or b\ndifference - what is in a and not in b\nintersection - what is in both\nxor - what is in one of them alone",
    .names   = c_operations
}};

enum Offset_row : std::size_t { offset_region = 0, offset_delta, offset_miter_limit, offset_chord_error };
constexpr Block_input c_offset_inputs[] = {
    c_region,
    make_length("delta",       "delta",       "How far each edge moves out, in meters; below 0: in", 0.1f),
    make_length("miter limit", "miter_limit", "The longest miter as a multiple of delta; a longer one is cut square at delta. At least 1", 4.0f),
    c_chord_error
};
constexpr const char*  c_joins[]          = {"miter", "round", "bevel"}; // erhe::geometry::Region_join
constexpr Block_choice c_offset_choices[] = {{.key = "join", .label = "Join", .tooltip = "What fills the corners that open:\nmiter - both edges made longer\nround - an arc\nbevel - a straight edge", .names = c_joins}};

enum Fillet_row    : std::size_t { fillet_region = 0, fillet_radius, fillet_least_turn, fillet_chord_error };
enum Fillet_choice : std::size_t { fillet_mode = 0, fillet_corners };
enum class Fillet_mode : unsigned int { fillet = 0, chamfer };
constexpr Block_input c_fillet_inputs[] = {
    c_region,
    make_length("radius", "radius", "Of the arc of a fillet; what a chamfer takes of both edges of a corner", 0.05f),
    {.name = "least turn", .key = "least_turn", .type = Block_input_type::number, .tooltip = "In degrees, up to 180: a point where the outline turns less is of a curve and no corner", .value = glm::vec3{25.0f}, .drag_speed = 0.5f},
    c_chord_error
};
constexpr const char*  c_fillet_modes[]   = {"fillet", "chamfer"};
constexpr const char*  c_corners[]        = {"all", "convex", "concave"}; // erhe::geometry::Region_corners
constexpr Block_choice c_fillet_choices[] = {
    {.key = "mode",    .label = "Mode",    .tooltip = "fillet - a round corner\nchamfer - a straight cut", .names = c_fillet_modes},
    {.key = "corners", .label = "Corners", .tooltip = "all - every corner\nconvex - those that point out of the region\nconcave - those that point into it", .names = c_corners}
};

enum Transform_row : std::size_t { transform_region = 0, transform_x, transform_y, transform_rotation, transform_scale_x, transform_scale_y };
enum class Mirror : unsigned int { none = 0, x, y };
constexpr Block_input c_transform_inputs[] = {
    c_region,
    make_length("x",       "x",       "Moves it along x, after the rotation", 0.0f),
    make_length("y",       "y",       "Moves it along y, after the rotation", 0.0f),
    {.name = "rotation", .key = "rotation", .type = Block_input_type::number, .tooltip = "In degrees, counter-clockwise about 0", .drag_speed = 0.5f},
    make_length("scale x", "scale_x", "Before the rotation; above 0", 1.0f),
    make_length("scale y", "scale_y", "Before the rotation; above 0", 1.0f)
};
constexpr const char*  c_mirrors[]           = {"none", "x", "y"}; // Mirror
constexpr Block_choice c_transform_choices[] = {{.key = "mirror", .label = "Mirror", .tooltip = "Before the rotation:\nx - left and right change places\ny - top and bottom do", .names = c_mirrors}};

enum Simplify_row : std::size_t { simplify_region = 0, simplify_tolerance };
constexpr Block_input c_simplify_inputs[] = {
    c_region,
    {.name = "tolerance", .key = "tolerance", .type = Block_input_type::number, .tooltip = "The farthest the outline moves from a point it drops, in meters", .value = glm::vec3{0.001f}, .drag_speed = 0.0001f, .format = "%.4f"}
};

constexpr double c_least_chord_error = 1.0 / erhe::geometry::region_units_per_meter;

[[nodiscard]] auto get_length_refusal(const std::string_view name, const double length) -> std::string
{
    return (length > 0.0) ? std::string{} : fmt::format("The {} is {} m; it takes more than 0", name, length);
}

// A radius that rounding left up to a unit over the limit is the limit.
[[nodiscard]] auto get_corner_radius_refusal(const double limit, double& io_radius) -> std::string
{
    if ((io_radius < 0.0) || (io_radius > (limit + c_least_chord_error))) {
        return fmt::format("The corner radius is {} m; here it takes 0 to {:.6g}", io_radius, limit);
    }
    io_radius = std::min(io_radius, limit);
    return {};
}

void add_kept_corners(const int kept_count, std::vector<std::string>& out_warnings)
{
    if (kept_count > 0) {
        out_warnings.push_back(fmt::format("{} corners stay sharp: their edges are too short for the radius", kept_count));
    }
}

[[nodiscard]] auto make_region_payload(Region_2d&& region) -> Geometry_payload
{
    return Geometry_payload{.value = std::shared_ptr<const Region_2d>{std::make_shared<Region_2d>(std::move(region))}};
}

// How many edges keep an arc of twice the half angle, in turns, within the chord error: a power of two.
constexpr int c_most_corner_edges = 1 << 16;
[[nodiscard]] auto get_corner_edge_count(const double half_turns, const double radius, const double chord_error) -> int
{
    int count = 1;
    while ((count <= c_most_corner_edges) && ((radius * (1.0 - erhe::geometry::region_direction(half_turns / static_cast<double>(count)).x)) > chord_error)) {
        count *= 2;
    }
    return count;
}

// Counter-clockwise about 0. The radius is at most half of the shorter side.
[[nodiscard]] auto make_rounded_rectangle(const glm::dvec2& size, const double radius, const double chord_error, std::vector<glm::dvec2>& out_points) -> Region_status
{
    const glm::dvec2 half = 0.5 * size;
    if (radius == 0.0) {
        out_points = {{-half.x, -half.y}, {half.x, -half.y}, {half.x, half.y}, {-half.x, half.y}};
        return Region_status::ok;
    }
    std::vector<glm::dvec2> circle;
    const Region_status     status = erhe::geometry::region_ellipse_points(glm::dvec2{0.0}, glm::dvec2{radius}, chord_error, circle);
    if (status != Region_status::ok) {
        return status;
    }
    constexpr glm::dvec2 c_corners_of_quarters[] = {{1.0, 1.0}, {-1.0, 1.0}, {-1.0, -1.0}, {1.0, -1.0}};
    const std::size_t    quarter                 = circle.size() / 4;
    const glm::dvec2     middle                  = half - glm::dvec2{radius};
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t k = 0; k <= quarter; ++k) {
            out_points.push_back((c_corners_of_quarters[i] * middle) + circle[((i * quarter) + k) % circle.size()]);
        }
    }
    return Region_status::ok;
}

} // anonymous namespace

auto get_chord_error_refusal(const double chord_error) -> std::string
{
    return (chord_error >= c_least_chord_error) ? std::string{} : fmt::format("The chord error is {} m; it takes 0.000001 or more", chord_error);
}

auto make_region_outline(std::vector<glm::dvec2>&& points, const std::string& edge_name, Region_2d& out_region) -> Region_status
{
    Region_polyline outline{.points = std::move(points), .edge_names = {}};
    if (!edge_name.empty()) {
        outline.edge_names.assign(outline.points.size(), edge_name);
    }
    return erhe::geometry::region_from_polyline(outline, out_region);
}

auto Region_node::make_result(const Region_status status, Region_2d&& region) -> Made
{
    if (status != Region_status::ok) {
        return Made{.refusal = erhe::geometry::c_str(status)};
    }
    Made made;
    made.values.push_back(make_region_payload(std::move(region)));
    return made;
}

auto Region_node::make_unlinked(const char* const input) -> Made
{
    return Made{.refusal = fmt::format("The input {} has no link", input)};
}

Region_rectangle_node::Region_rectangle_node()
    : Region_node{"Region Rectangle", make_table(c_rectangle_inputs, {}, c_edge_name)}
{
}

auto Region_rectangle_node::make() const -> Made
{
    const glm::dvec2 size{get_number(rectangle_size_x), get_number(rectangle_size_y)};
    const double     chord_error = get_number(rectangle_chord_error);
    double           radius      = get_number(rectangle_corner_radius);
    for (std::string refusal : {
        get_length_refusal("size x", size.x), get_length_refusal("size y", size.y),
        get_corner_radius_refusal(0.5 * std::min(size.x, size.y), radius), get_chord_error_refusal(chord_error)
    }) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    std::vector<glm::dvec2> points;
    Region_2d               region;
    Region_status           status = make_rounded_rectangle(size, radius, chord_error, points);
    if (status == Region_status::ok) {
        status = make_region_outline(std::move(points), get_text(0), region);
    }
    return make_result(status, std::move(region));
}

Region_circle_node::Region_circle_node()
    : Region_node{"Region Circle", make_table(c_circle_inputs, {}, c_edge_name)}
{
}

auto Region_circle_node::make() const -> Made
{
    const double radius      = get_number(circle_radius);
    const double chord_error = get_number(circle_chord_error);
    for (std::string refusal : {get_length_refusal("radius", radius), get_chord_error_refusal(chord_error)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    std::vector<glm::dvec2> points;
    Region_2d               region;
    Region_status           status = erhe::geometry::region_ellipse_points(glm::dvec2{0.0}, glm::dvec2{radius}, chord_error, points);
    if (status == Region_status::ok) {
        status = make_region_outline(std::move(points), get_text(0), region);
    }
    return make_result(status, std::move(region));
}

Region_ellipse_node::Region_ellipse_node()
    : Region_node{"Region Ellipse", make_table(c_ellipse_inputs, {}, c_edge_name)}
{
}

auto Region_ellipse_node::make() const -> Made
{
    const glm::dvec2 radii{get_number(ellipse_radius_x), get_number(ellipse_radius_y)};
    const double     chord_error = get_number(ellipse_chord_error);
    for (std::string refusal : {get_length_refusal("radius x", radii.x), get_length_refusal("radius y", radii.y), get_chord_error_refusal(chord_error)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    std::vector<glm::dvec2> points;
    Region_2d               region;
    Region_status           status = erhe::geometry::region_ellipse_points(glm::dvec2{0.0}, radii, chord_error, points);
    if (status == Region_status::ok) {
        status = make_region_outline(std::move(points), get_text(0), region);
    }
    return make_result(status, std::move(region));
}

Region_slot_node::Region_slot_node()
    : Region_node{"Region Slot", make_table(c_slot_inputs, {}, c_edge_name)}
{
}

auto Region_slot_node::make() const -> Made
{
    const double length      = get_number(slot_length);
    const double width       = get_number(slot_width);
    const double chord_error = get_number(slot_chord_error);
    for (std::string refusal : {get_length_refusal("width", width), get_chord_error_refusal(chord_error)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    if (length < width) {
        return Made{.refusal = fmt::format("The length {} m is less than the width {} m", length, width)};
    }
    std::vector<glm::dvec2> points;
    Region_2d               region;
    Region_status           status = make_rounded_rectangle(glm::dvec2{length, width}, 0.5 * width, chord_error, points);
    if (status == Region_status::ok) {
        status = make_region_outline(std::move(points), get_text(0), region);
    }
    return make_result(status, std::move(region));
}

Region_polygon_node::Region_polygon_node()
    : Region_node{"Region Polygon", make_table(c_polygon_inputs, {}, c_edge_name)}
{
}

auto Region_polygon_node::make() const -> Made
{
    const int    side_count  = get_count(polygon_sides);
    const double radius      = get_number(polygon_radius);
    const double chord_error = get_number(polygon_chord_error);
    double       corner      = get_number(polygon_corner_radius);
    if ((side_count < 3) || (side_count > c_max_polygon_sides)) {
        return Made{.refusal = fmt::format("{} sides; a polygon takes 3 to {}", side_count, c_max_polygon_sides)};
    }
    const double sides    = static_cast<double>(side_count);
    const double inradius = radius * erhe::geometry::region_direction(0.5 / sides).x;
    for (std::string refusal : {get_length_refusal("circumradius", radius), get_corner_radius_refusal(inradius, corner), get_chord_error_refusal(chord_error)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    Region_2d     region;
    Region_status status = Region_status::too_many_points;
    if (const int edge_count = get_corner_edge_count(0.5 / sides, corner, chord_error); edge_count <= c_most_corner_edges) {
        // The middle of each corner's arc is on the line to the corner; the radius 0 leaves the corner.
        const double            distance = radius - (corner / erhe::geometry::region_direction(0.5 / sides).x);
        std::vector<glm::dvec2> points;
        for (int i = 0; i < side_count; ++i) {
            const glm::dvec2 middle = distance * erhe::geometry::region_direction(static_cast<double>(i) / sides);
            for (int k = 0; k <= edge_count; ++k) {
                const double share = static_cast<double>(k) / static_cast<double>(edge_count);
                points.push_back(middle + (corner * erhe::geometry::region_direction((static_cast<double>(i) + (share - 0.5)) / sides)));
            }
        }
        status = make_region_outline(std::move(points), get_text(0), region);
    }
    return make_result(status, std::move(region));
}

Region_from_profile_node::Region_from_profile_node()
    : Region_node{"Region from Profile", make_table(c_profile_inputs, {}, c_edge_name)}
{
}

auto Region_from_profile_node::make() const -> Made
{
    const std::shared_ptr<const Kit_profile> profile = get_input(0).get_profile();
    if (!profile) {
        return Made{.refusal = "There is no profile"};
    }
    if (profile->points.size() < 3) {
        return Made{.refusal = fmt::format("The profile has {} points; an outline takes 3 or more", profile->points.size())};
    }
    std::vector<glm::dvec2> points;
    for (const glm::vec2& point : profile->points) {
        points.emplace_back(point);
    }
    Region_2d           region;
    const Region_status status = make_region_outline(std::move(points), get_text(0), region);
    return make_result(status, std::move(region));
}

Region_boolean_node::Region_boolean_node()
    : Region_node{"Region Boolean", make_table(c_boolean_inputs, c_boolean_choices, {})}
{
}

auto Region_boolean_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> a = get_input(boolean_a).get_region();
    const std::shared_ptr<const Region_2d> b = get_input(boolean_b).get_region();
    if (!a && !b) {
        return make_unlinked("a");
    }
    if (!a || !b) { // as mesh_boolean, so that a graph in the making shows something
        Made made;
        made.values.push_back(get_input(a ? boolean_a : boolean_b));
        return made;
    }
    Region_2d           region;
    const Region_status status = erhe::geometry::region_boolean(get_choice<erhe::geometry::Region_operation>(0), *a, *b, region);
    return make_result(status, std::move(region));
}

Region_offset_node::Region_offset_node()
    : Region_node{"Region Offset", make_table(c_offset_inputs, c_offset_choices, {})}
{
}

auto Region_offset_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() != offset_miter_limit) || (get_choice<erhe::geometry::Region_join>(0) == erhe::geometry::Region_join::miter);
}

auto Region_offset_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> source = get_input(offset_region).get_region();
    if (!source) {
        return make_unlinked("region");
    }
    const erhe::geometry::Region_offset_parameters parameters{
        .delta       = get_number(offset_delta),
        .join        = get_choice<erhe::geometry::Region_join>(0),
        .chord_error = get_number(offset_chord_error),
        .miter_limit = get_number(offset_miter_limit)
    };
    if (std::string refusal = get_chord_error_refusal(parameters.chord_error); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    if (parameters.miter_limit < 1.0) {
        return Made{.refusal = fmt::format("The miter limit is {}; it takes 1 or more", parameters.miter_limit)};
    }
    Region_2d           region;
    const Region_status status = erhe::geometry::region_offset(*source, parameters, region);
    return make_result(status, std::move(region));
}

Region_fillet_node::Region_fillet_node()
    : Region_node{"Region Fillet", make_table(c_fillet_inputs, c_fillet_choices, {})}
{
}

auto Region_fillet_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() != fillet_chord_error) || (get_choice<Fillet_mode>(fillet_mode) == Fillet_mode::fillet);
}

auto Region_fillet_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> source = get_input(fillet_region).get_region();
    if (!source) {
        return make_unlinked("region");
    }
    const Fillet_mode                              mode = get_choice<Fillet_mode>(fillet_mode);
    const erhe::geometry::Region_corner_parameters parameters{
        .size             = get_number(fillet_radius),
        .chord_error      = get_number(fillet_chord_error),
        .corners          = get_choice<erhe::geometry::Region_corners>(fillet_corners),
        .min_turn_degrees = get_number(fillet_least_turn)
    };
    if (parameters.size < 0.0) {
        return Made{.refusal = fmt::format("The radius is {} m; it takes 0 or more", parameters.size)};
    }
    if (!(parameters.min_turn_degrees > 0.0) || (parameters.min_turn_degrees > 180.0)) {
        return Made{.refusal = fmt::format("The least turn is {} degrees; it takes more than 0 and up to 180", parameters.min_turn_degrees)};
    }
    if (std::string refusal = get_chord_error_refusal(parameters.chord_error); (mode == Fillet_mode::fillet) && !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    Region_2d                            region;
    erhe::geometry::Region_corner_report report;
    const Region_status status = (mode == Fillet_mode::fillet)
        ? erhe::geometry::region_fillet (*source, parameters, region, report)
        : erhe::geometry::region_chamfer(*source, parameters, region, report);
    Made made = make_result(status, std::move(region));
    add_kept_corners(report.kept_count, made.warnings);
    return made;
}

Region_transform_node::Region_transform_node()
    : Region_node{"Region Transform", make_table(c_transform_inputs, c_transform_choices, {})}
{
}

auto Region_transform_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> source = get_input(transform_region).get_region();
    if (!source) {
        return make_unlinked("region");
    }
    const Mirror mirror = get_choice<Mirror>(0);
    glm::dvec2   scale{get_number(transform_scale_x), get_number(transform_scale_y)};
    if (!(scale.x > 0.0) || !(scale.y > 0.0)) {
        return Made{.refusal = fmt::format("The scale is {}, {}; it takes more than 0", scale.x, scale.y)};
    }
    scale.x = (mirror == Mirror::x) ? -scale.x : scale.x;
    scale.y = (mirror == Mirror::y) ? -scale.y : scale.y;
    const glm::dvec2                       axis = erhe::geometry::region_direction(static_cast<double>(get_number(transform_rotation)) / 360.0);
    const erhe::geometry::Region_transform transform{
        .x_axis      = scale.x * axis,
        .y_axis      = scale.y * glm::dvec2{-axis.y, axis.x},
        .translation = glm::dvec2{get_number(transform_x), get_number(transform_y)}
    };
    Region_2d           region;
    const Region_status status = erhe::geometry::region_transform(*source, transform, region);
    return make_result(status, std::move(region));
}

Region_simplify_node::Region_simplify_node()
    : Region_node{"Region Simplify", make_table(c_simplify_inputs, {}, {})}
{
}

auto Region_simplify_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> source = get_input(simplify_region).get_region();
    if (!source) {
        return make_unlinked("region");
    }
    const double tolerance = get_number(simplify_tolerance);
    if (tolerance < 0.0) {
        return Made{.refusal = fmt::format("The tolerance is {} m; it takes 0 or more", tolerance)};
    }
    Region_2d           region;
    const Region_status status = erhe::geometry::region_simplify(*source, tolerance, region);
    return make_result(status, std::move(region));
}

} // namespace editor
