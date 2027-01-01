#include "geometry_graph/nodes/region_solid_nodes.hpp"

#include "level/kit_region_blocks.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <array>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Region_2d;
using erhe::geometry::Region_loop;
using erhe::sdf::Sdf_function;

namespace {

constexpr const char* c_no_region = "The input region has no link";

enum Extrude_row    : std::size_t { extrude_frame = 0, extrude_region, extrude_front, extrude_back, extrude_taper };
enum Extrude_choice : std::size_t { extrude_axis = 0, extrude_front_end, extrude_back_end, extrude_map, extrude_map_space };
enum Extrude_slot   : std::size_t { extrude_front_slot = 0, extrude_back_slot, extrude_hole_slot };

constexpr Block_input c_extrude_inputs[] = {
    {.name = "frame",  .key = nullptr, .type = Block_input_type::frame,  .tooltip = "Where the solid stands"},
    {.name = "region", .key = nullptr, .type = Block_input_type::region, .tooltip = "The outlines and holes; at the wider end when there is a taper"},
    {.name = "front",  .key = "front", .type = Block_input_type::number, .tooltip = "Where the front is along the axis, in meters; it faces away from the back", .value = glm::vec3{0.5f}},
    {.name = "back",   .key = "back",  .type = Block_input_type::number, .tooltip = "Where the back is along the axis, in meters", .value = glm::vec3{-0.5f}},
    {
        .name       = "taper",
        .key        = "taper",
        .type       = Block_input_type::number,
        .tooltip    = "How far the edges of the front are inside of those of the back, in meters, so that holes are wider there; below 0 the back is the narrow end",
        .drag_speed = 0.001f
    }
};
constexpr const char*  c_axes    [] = {"x", "y", "z"};         // Kit_axis
constexpr const char*  c_ends    [] = {"closed", "open"};      // Kit_region_end
constexpr const char*  c_maps    [] = {"around", "along"};     // Kit_extrusion_map
constexpr const char*  c_spaces  [] = {"part", "piece"};       // Kit_map_space
constexpr Block_choice c_extrude_choices[] = {
    {.key = "axis",      .label = "Axis",        .tooltip = "The points of the region are (z, y) for x, (x, z) for y and (x, y) for z", .names = c_axes, .value = static_cast<int>(Kit_axis::z)},
    {.key = "front_end", .label = "Front end",   .tooltip = "closed - with a face\nopen - without", .names = c_ends},
    {.key = "back_end",  .label = "Back end",    .tooltip = "closed - with a face\nopen - without", .names = c_ends},
    {.key = "map",       .label = "Texture map", .tooltip = "Of the sides:\naround - across around the outline, as on a standing solid\nalong - across from the back to the front, as on a lying one", .names = c_maps},
    {.key = "map_space", .label = "Map space",   .tooltip = "Of the ends:\npart - every copy of the part has the same map\npiece - one map runs on over the copies", .names = c_spaces}
};
constexpr Block_part_slot c_extrude_slots[] = {
    {.key = "front_slot", .label = "Front slot", .tooltip = "The material slot of the front"},
    {.key = "back_slot",  .label = "Back slot",  .tooltip = "The material slot of the back"},
    {.key = "hole_slot",  .label = "Hole slot",  .tooltip = "The material slot of the sides of holes"}
};

constexpr Block_input  c_to_sdf_inputs [] = {{.name = "region", .key = nullptr, .type = Block_input_type::region, .tooltip = "The outlines and holes, each of up to 64 points"}};
constexpr Block_output c_to_sdf_outputs[] = {{.name = "function", .key = Geometry_pin_key::sdf_function}};

[[nodiscard]] auto make_polygon(const Region_2d& region, const Region_loop& loop) -> std::shared_ptr<const Sdf_function>
{
    const erhe::sdf::Sdf_function_descriptor* const descriptor = erhe::sdf::find_sdf_function_descriptor("sdf2d_from_curve");
    ERHE_VERIFY(descriptor != nullptr);
    std::vector<glm::vec2> points;
    for (const erhe::geometry::Region_point& point : region.get_points().subspan(loop.first_point, loop.point_count)) {
        points.emplace_back(erhe::geometry::region_to_meters(point));
    }
    erhe::sdf::Sdf_parameter_values parameters{*descriptor};
    parameters.set_value("points", erhe::sdf::Sdf_parameter_value{.polyline_value = std::move(points)});
    return descriptor->make({}, parameters);
}

enum class Sdf_operation : int { unite = 0, subtract }; // as the labels of the parameter op

[[nodiscard]] auto combine(const Sdf_operation operation, const std::shared_ptr<const Sdf_function>& a, const std::shared_ptr<const Sdf_function>& b) -> std::shared_ptr<const Sdf_function>
{
    const erhe::sdf::Sdf_function_descriptor* const descriptor = erhe::sdf::find_sdf_function_descriptor("sdf3d_boolean");
    ERHE_VERIFY(descriptor != nullptr);
    erhe::sdf::Sdf_parameter_values parameters{*descriptor};
    parameters.set_value("op", erhe::sdf::Sdf_parameter_value{.int_value = static_cast<int>(operation)});
    return descriptor->make(std::array{a, b}, parameters);
}

} // anonymous namespace

Extrude_region_node::Extrude_region_node()
    : Block_part_node{"Extrude Region", Block_table{.inputs = c_extrude_inputs, .choices = c_extrude_choices, .part_slots = c_extrude_slots}}
{
}

auto Extrude_region_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> region = get_input(extrude_region).get_region();
    if (!region) {
        return Made{.refusal = c_no_region};
    }
    const Kit_region_extrusion_shape shape{
        .axis       = get_choice<Kit_axis>(extrude_axis),
        .front      = get_number(extrude_front),
        .back       = get_number(extrude_back),
        .taper      = get_number(extrude_taper),
        .map        = get_choice<Kit_extrusion_map>(extrude_map),
        .map_space  = get_choice<Kit_map_space>(extrude_map_space),
        .front_end  = get_choice<Kit_region_end>(extrude_front_end),
        .back_end   = get_choice<Kit_region_end>(extrude_back_end),
        .front_slot = get_part_slot(extrude_front_slot),
        .back_slot  = get_part_slot(extrude_back_slot),
        .hole_slot  = get_part_slot(extrude_hole_slot)
    };
    std::shared_ptr<const Kit_region_extrusion_part> part;
    std::string                                      refusal = make_kit_region_extrusion(region, shape, part);
    return Made{.block = std::move(part), .refusal = std::move(refusal)};
}

Region_to_sdf2d_node::Region_to_sdf2d_node()
    : Block_part_node{"Region to SDF Function (2D)", Block_table{.inputs = c_to_sdf_inputs, .slot = Block_slot::none, .outputs = c_to_sdf_outputs}}
{
}

auto Region_to_sdf2d_node::make() const -> Made
{
    const std::shared_ptr<const Region_2d> region = get_input(0).get_region();
    if (!region) {
        return Made{.refusal = c_no_region};
    }
    if (region->is_empty()) {
        return Made{.refusal = "The region is empty"};
    }
    for (const Region_loop& loop : region->get_loops()) {
        if (loop.point_count > erhe::sdf::sdf_polyline_max_points) {
            return Made{.refusal = fmt::format(
                "An outline has {} points; a function takes up to {}: a larger chord error or Region Simplify gives fewer", loop.point_count, erhe::sdf::sdf_polyline_max_points
            )};
        }
    }
    // Each outer less its holes, which follow it; an island in a hole is an outer of its own.
    std::shared_ptr<const Sdf_function> function;
    std::shared_ptr<const Sdf_function> body;
    for (const Region_loop& loop : region->get_loops()) {
        const std::shared_ptr<const Sdf_function> polygon = make_polygon(*region, loop);
        if (loop.kind == erhe::geometry::Region_loop_kind::hole) {
            body = combine(Sdf_operation::subtract, body, polygon);
            continue;
        }
        if (body) {
            function = function ? combine(Sdf_operation::unite, function, body) : body;
        }
        body = polygon;
    }
    function = function ? combine(Sdf_operation::unite, function, body) : body;
    Made made;
    made.values.push_back(Geometry_payload{.value = function});
    return made;
}

} // namespace editor
