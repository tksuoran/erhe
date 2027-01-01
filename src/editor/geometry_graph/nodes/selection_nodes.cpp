#include "geometry_graph/nodes/selection_nodes.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>

#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace editor {

using erhe::geometry::Selection_rule_ptr;

namespace {

constexpr Block_output c_selection_output[] = {{.name = "selection", .key = Geometry_pin_key::selection}};

constexpr float c_degrees_drag_speed = 0.5f;

[[nodiscard]] constexpr auto make_degrees(const char* const name, const char* const key, const char* const tooltip, const float value) -> Block_input
{
    return Block_input{.name = name, .key = key, .type = Block_input_type::number, .tooltip = tooltip, .value = glm::vec3{value}, .drag_speed = c_degrees_drag_speed};
}

[[nodiscard]] constexpr auto make_table(const std::span<const Block_input> inputs, const std::span<const Block_choice> choices, const std::span<const Block_text> texts) -> Block_table
{
    return Block_table{.inputs = inputs, .choices = choices, .slot = Block_slot::none, .outputs = c_selection_output, .texts = texts};
}

constexpr Block_text c_tag_texts[] = {{.key = "tag", .label = "Tag", .tooltip = "The faces that have this tag, such as top, side, bevel or the edge name of a region", .value = "top"}};

enum Normal_row : std::size_t { normal_direction = 0, normal_tolerance };
constexpr Block_input c_normal_inputs[] = {
    {.name = "direction", .key = "direction", .type = Block_input_type::vector, .tooltip = "Where the faces look, of any length", .value = glm::vec3{0.0f, 1.0f, 0.0f}},
    make_degrees("tolerance", "tolerance", "In degrees, 0 to 180: how far a face may turn from the direction", 10.0f)
};

enum Slope_row : std::size_t { slope_up = 0, slope_least, slope_most };
constexpr Block_input c_slope_inputs[] = {
    {.name = "up", .key = "up", .type = Block_input_type::vector, .tooltip = "The direction the slope is measured from, of any length", .value = glm::vec3{0.0f, 1.0f, 0.0f}},
    make_degrees("least", "least", "In degrees, with this angle: 0 is a floor, 90 a wall, 180 a ceiling", 80.0f),
    make_degrees("most",  "most",  "In degrees, with this angle", 100.0f)
};

constexpr Block_input c_sharp_inputs[] = {
    make_degrees("angle", "angle", "In degrees, 0 to 180: the edges where the surface turns by more than this. The edges of a box turn by 90", 30.0f)
};
constexpr const char*  c_bends[]         = {"both", "convex", "concave"}; // erhe::geometry::Edge_bend
constexpr Block_choice c_sharp_choices[] = {{.key = "bend", .label = "Bend", .tooltip = "both - every sharp edge\nconvex - those that point out, as of a box\nconcave - those that point in, as where a wall meets a floor", .names = c_bends}};

enum Pair_row : std::size_t { pair_a = 0, pair_b };
constexpr Block_input c_between_inputs[] = {
    {.name = "a", .key = nullptr, .type = Block_input_type::selections, .tooltip = "The faces on one side of the edges; several links: the faces of any of them"},
    {.name = "b", .key = nullptr, .type = Block_input_type::selections, .tooltip = "The faces on the other side, likewise"}
};
constexpr Block_input c_outline_inputs[] = {
    {.name = "a", .key = nullptr, .type = Block_input_type::selections, .tooltip = "The faces to go around; several links: the faces of any of them"}
};
constexpr Block_input c_combine_inputs[] = {
    {.name = "a", .key = nullptr, .type = Block_input_type::selections, .tooltip = "The first selection; several links: what any of them takes"},
    {.name = "b", .key = nullptr, .type = Block_input_type::selections, .tooltip = "The second selection, likewise"}
};
enum class Combine_operation : unsigned int { and_ = 0, or_, without, not_ };
constexpr const char*  c_combine_operations[] = {"and", "or", "without", "not"}; // Combine_operation
constexpr Block_choice c_combine_choices[]    = {{
    .key     = "operation",
    .label   = "Operation",
    .tooltip = "and - what both take\nor - what one of them takes\nwithout - what a takes and b does not\nnot - what a does not take",
    .names   = c_combine_operations
}};

[[nodiscard]] auto get_angle_refusal(const std::string_view name, const float degrees) -> std::string
{
    return ((degrees >= 0.0f) && (degrees <= 180.0f)) ? std::string{} : fmt::format("The {} is {} degrees; it takes 0 to 180", name, degrees);
}

[[nodiscard]] auto get_direction_refusal(const std::string_view name, const glm::vec3& direction) -> std::string
{
    return (direction != glm::vec3{0.0f}) ? std::string{} : fmt::format("The {} is 0, 0, 0, which is no direction", name);
}

constexpr const char* c_no_a = "The input a has no link";
constexpr const char* c_no_b = "The input b has no link";

} // anonymous namespace

auto Selection_node::make_result(Selection_rule_ptr rule) -> Made
{
    Made made;
    made.values.push_back(Geometry_payload{.value = std::move(rule)});
    return made;
}

Select_all_node::Select_all_node()
    : Selection_node{"Select All", make_table({}, {}, {})}
{
}

auto Select_all_node::make() const -> Made
{
    return make_result(erhe::geometry::select_all());
}

Select_tag_node::Select_tag_node()
    : Selection_node{"Select Tag", make_table({}, {}, c_tag_texts)}
{
}

auto Select_tag_node::make() const -> Made
{
    if (std::string refusal = erhe::geometry::check_facet_tag_name(get_text(0)); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    return make_result(erhe::geometry::select_tag(get_text(0)));
}

Select_normal_node::Select_normal_node()
    : Selection_node{"Select Normal", make_table(c_normal_inputs, {}, {})}
{
}

auto Select_normal_node::make() const -> Made
{
    const glm::vec3 direction = get_vector(normal_direction);
    const float     tolerance = get_number(normal_tolerance);
    for (std::string refusal : {get_direction_refusal("direction", direction), get_angle_refusal("tolerance", tolerance)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    return make_result(erhe::geometry::select_normal(glm::dvec3{direction}, tolerance));
}

Select_slope_node::Select_slope_node()
    : Selection_node{"Select Slope", make_table(c_slope_inputs, {}, {})}
{
}

auto Select_slope_node::make() const -> Made
{
    const glm::vec3 up    = get_vector(slope_up);
    const float     least = get_number(slope_least);
    const float     most  = get_number(slope_most);
    for (std::string refusal : {get_direction_refusal("up", up), get_angle_refusal("least", least), get_angle_refusal("most", most)}) {
        if (!refusal.empty()) {
            return Made{.refusal = std::move(refusal)};
        }
    }
    if (least > most) {
        return Made{.refusal = fmt::format("The least angle {} is more than the most {}", least, most)};
    }
    return make_result(erhe::geometry::select_slope(glm::dvec3{up}, least, most));
}

Select_sharp_node::Select_sharp_node()
    : Selection_node{"Select Sharp", make_table(c_sharp_inputs, c_sharp_choices, {})}
{
}

auto Select_sharp_node::make() const -> Made
{
    const float angle = get_number(0);
    if (std::string refusal = get_angle_refusal("angle", angle); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    return make_result(erhe::geometry::select_sharp(angle, get_choice<erhe::geometry::Edge_bend>(0)));
}

Select_boundary_node::Select_boundary_node()
    : Selection_node{"Select Boundary", make_table({}, {}, {})}
{
}

auto Select_boundary_node::make() const -> Made
{
    return make_result(erhe::geometry::select_boundary());
}

Select_between_node::Select_between_node()
    : Selection_node{"Select Between", make_table(c_between_inputs, {}, {})}
{
}

auto Select_between_node::make() const -> Made
{
    const Selection_rule_ptr a = get_input(pair_a).get_selection();
    const Selection_rule_ptr b = get_input(pair_b).get_selection();
    if (!a || !b) {
        return Made{.refusal = a ? c_no_b : c_no_a};
    }
    return make_result(erhe::geometry::select_between(a, b));
}

Select_outline_node::Select_outline_node()
    : Selection_node{"Select Outline", make_table(c_outline_inputs, {}, {})}
{
}

auto Select_outline_node::make() const -> Made
{
    const Selection_rule_ptr a = get_input(pair_a).get_selection();
    return a ? make_result(erhe::geometry::select_outline(a)) : Made{.refusal = c_no_a};
}

Select_combine_node::Select_combine_node()
    : Selection_node{"Select Combine", make_table(c_combine_inputs, c_combine_choices, {})}
{
}

auto Select_combine_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() != pair_b) || (get_choice<Combine_operation>(0) != Combine_operation::not_);
}

auto Select_combine_node::make() const -> Made
{
    const Combine_operation  operation = get_choice<Combine_operation>(0);
    const Selection_rule_ptr a         = get_input(pair_a).get_selection();
    const Selection_rule_ptr b         = get_input(pair_b).get_selection();
    if (!a) {
        return Made{.refusal = c_no_a};
    }
    if (operation == Combine_operation::not_) {
        Made made = make_result(erhe::geometry::select_none_of(a));
        if (b) {
            made.warnings.emplace_back("The input b is not used: not takes a alone");
        }
        return made;
    }
    if (!b) {
        return Made{.refusal = c_no_b};
    }
    switch (operation) {
        case Combine_operation::or_:     return make_result(erhe::geometry::select_either (a, b));
        case Combine_operation::without: return make_result(erhe::geometry::select_without(a, b));
        default:                         return make_result(erhe::geometry::select_both   (a, b));
    }
}

} // namespace editor
