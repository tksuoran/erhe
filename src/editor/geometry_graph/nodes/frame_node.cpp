#include "geometry_graph/nodes/frame_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_frame.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

using Frame_form = Frame_node::Frame_form;

constexpr erhe::property::Enum_entry c_frame_form_entries[] = {
    {"Identity", static_cast<int32_t>(Frame_form::identity)},
    {"Turned",   static_cast<int32_t>(Frame_form::turned)},
    {"Leaning",  static_cast<int32_t>(Frame_form::leaning)},
    {"Sloping",  static_cast<int32_t>(Frame_form::sloping)},
    {"Rising",   static_cast<int32_t>(Frame_form::rising)},
    {"Along",    static_cast<int32_t>(Frame_form::along)},
    {"Beam",     static_cast<int32_t>(Frame_form::beam)},
};
const erhe::property::Enum_info c_frame_form_enum_info{"Frame_form", c_frame_form_entries};

[[nodiscard]] auto has_direction(const Frame_form form) -> bool
{
    return (form == Frame_form::turned) || (form == Frame_form::along) || (form == Frame_form::beam);
}

[[nodiscard]] auto visible_for_form(const Frame_form form) -> Property_ui::Visible_when
{
    return [form](const erhe::property::Dependency_object& object) -> bool {
        return static_cast<const Frame_node&>(object).get_form() == form;
    };
}

[[nodiscard]] auto make_metadata(const char* const label, Property_ui::Visible_when&& visible_when = {}) -> Property_metadata
{
    return Property_metadata{
        .flags = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui    = Property_ui{.step = 0.01f, .group = "Parameters", .label = label, .visible_when = std::move(visible_when)}
    };
}

// The frame makers take a unit direction. One that is unit already keeps its bits; one without a length gives the fallback.
[[nodiscard]] auto make_unit(const glm::vec3& direction, const glm::vec3& fallback) -> glm::vec3
{
    const float length_squared = glm::dot(direction, direction);
    if (std::abs(length_squared - 1.0f) <= 1.0e-6f) {
        return direction;
    }
    const float length = std::sqrt(length_squared);
    return (std::isfinite(length) && (length > 0.0f)) ? glm::normalize(direction) : fallback;
}

} // anonymous namespace

auto Frame_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Frame_node");
    return s_id;
}

auto Frame_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<Frame_node::Frame_form> Frame_node::form_property = Property<Frame_node::Frame_form>::register_member(
    "form", Frame_node::property_owner_type(), c_frame_form_enum_info, &Frame_node::m_form,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.group = "Parameters", .label = "Form"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Frame_node::origin_property = Property<glm::vec3>::register_member(
    "origin", Frame_node::property_owner_type(), &Frame_node::m_origin, make_metadata("Origin"), mark_node_dirty
);

const Property<glm::vec3> Frame_node::direction_property = Property<glm::vec3>::register_member(
    "direction", Frame_node::property_owner_type(), &Frame_node::m_direction,
    Property_metadata{
        .default_value = glm::vec3{1.0f, 0.0f, 0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{
            .step         = 0.01f,
            .group        = "Parameters",
            .label        = "Direction",
            .visible_when = [](const erhe::property::Dependency_object& object) -> bool {
                return has_direction(static_cast<const Frame_node&>(object).get_form());
            }
        }
    },
    mark_node_dirty
);

const Property<float> Frame_node::lean_x_property = Property<float>::register_member(
    "lean_x", Frame_node::property_owner_type(), &Frame_node::m_lean_x, make_metadata("Lean X", visible_for_form(Frame_form::leaning)), mark_node_dirty
);

const Property<float> Frame_node::lean_z_property = Property<float>::register_member(
    "lean_z", Frame_node::property_owner_type(), &Frame_node::m_lean_z, make_metadata("Lean Z", visible_for_form(Frame_form::leaning)), mark_node_dirty
);

const Property<float> Frame_node::slope_property = Property<float>::register_member(
    "slope", Frame_node::property_owner_type(), &Frame_node::m_slope, make_metadata("Slope", visible_for_form(Frame_form::sloping)), mark_node_dirty
);

const Property<float> Frame_node::rise_property = Property<float>::register_member(
    "rise", Frame_node::property_owner_type(), &Frame_node::m_rise, make_metadata("Rise", visible_for_form(Frame_form::rising)), mark_node_dirty
);

Frame_node::Frame_node()
    : Geometry_graph_node{"Frame"}
{
    make_input_pin(Geometry_pin_key::vec3_value,  "origin");
    make_input_pin(Geometry_pin_key::vec3_value,  "direction");
    make_input_pin(Geometry_pin_key::float_value, "lean x");
    make_input_pin(Geometry_pin_key::float_value, "lean z");
    make_input_pin(Geometry_pin_key::float_value, "slope");
    make_input_pin(Geometry_pin_key::float_value, "rise");
    make_output_pin(Geometry_pin_key::mat4_value, "frame");
}

void Frame_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::vec3 origin    = get_input(0).get_vec3(m_origin);
    const glm::vec3 direction = get_input(1).get_vec3(m_direction);

    Kit_frame frame{.origin = origin};
    switch (m_form) {
        case Frame_form::identity: break;
        case Frame_form::turned:   frame = make_kit_frame_turned (origin, make_unit(glm::vec3{direction.x, 0.0f, direction.z}, glm::vec3{1.0f, 0.0f, 0.0f})); break;
        case Frame_form::leaning:  frame = make_kit_frame_leaning(origin, glm::vec2{get_input(2).get_float(m_lean_x), get_input(3).get_float(m_lean_z)}); break;
        case Frame_form::sloping:  frame = make_kit_frame_sloping(origin, get_input(4).get_float(m_slope)); break;
        case Frame_form::rising:   frame = make_kit_frame_rising (origin, get_input(5).get_float(m_rise)); break;
        case Frame_form::along:    frame = make_kit_frame_along  (origin, make_unit(direction, glm::vec3{0.0f, 1.0f, 0.0f})); break;
        case Frame_form::beam:     frame = make_kit_frame_beam   (origin, make_unit(direction, glm::vec3{1.0f, 0.0f, 0.0f})); break;
    }
    set_output(
        0,
        Geometry_payload{
            .value = glm::mat4{glm::vec4{frame.x, 0.0f}, glm::vec4{frame.y, 0.0f}, glm::vec4{frame.z, 0.0f}, glm::vec4{frame.origin, 1.0f}}
        }
    );
}

auto Frame_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {origin_property, 0, get_input(0).get_vec3(m_origin)},
        {direction_property, 1, get_input(1).get_vec3(m_direction)},
        {lean_x_property, 2, get_input(2).get_float(m_lean_x)},
        {lean_z_property, 3, get_input(3).get_float(m_lean_z)},
        {slope_property, 4, get_input(4).get_float(m_slope)},
        {rise_property, 5, get_input(5).get_float(m_rise)}
    });
}

void Frame_node::imgui()
{
    const char* form_names[] = { "Identity", "Turned", "Leaning", "Sloping", "Rising", "Along", "Beam" };
    int form = static_cast<int>(m_form);
    graph_parameter_row("Form");
    if (imgui_enum_combo("form", form, form_names, IM_ARRAYSIZE(form_names), content_scale())) {
        m_form = static_cast<Frame_form>(form);
        mark_dirty();
    }
    if (graph_input_row(get_input_pins()[0], "Origin", m_origin, get_input(0).get_vec3(m_origin))) { mark_dirty(); }
    if (has_direction(m_form)) {
        if (graph_input_row(get_input_pins()[1], "Direction", m_direction, get_input(1).get_vec3(m_direction))) { mark_dirty(); }
    }
    if (m_form == Frame_form::leaning) {
        if (graph_input_row(get_input_pins()[2], "Lean X", m_lean_x, get_input(2).get_float(m_lean_x))) { mark_dirty(); }
        if (graph_input_row(get_input_pins()[3], "Lean Z", m_lean_z, get_input(3).get_float(m_lean_z))) { mark_dirty(); }
    }
    if (m_form == Frame_form::sloping) {
        if (graph_input_row(get_input_pins()[4], "Slope", m_slope, get_input(4).get_float(m_slope))) { mark_dirty(); }
    }
    if (m_form == Frame_form::rising) {
        if (graph_input_row(get_input_pins()[5], "Rise", m_rise, get_input(5).get_float(m_rise))) { mark_dirty(); }
    }
}

void Frame_node::write_parameters(nlohmann::json& out) const
{
    out["form"] = static_cast<int>(m_form);
    write_vec3(out, "origin",    m_origin);
    write_vec3(out, "direction", m_direction);
    out["lean_x"] = m_lean_x;
    out["lean_z"] = m_lean_z;
    out["slope"]  = m_slope;
    out["rise"]   = m_rise;
}

void Frame_node::read_parameters(const nlohmann::json& in)
{
    m_form      = read_enum_index(in, "form", m_form, Frame_form::beam);
    m_origin    = read_vec3(in, "origin",    m_origin);
    m_direction = read_vec3(in, "direction", m_direction);
    m_lean_x    = read_json_number(in, "lean_x", m_lean_x);
    m_lean_z    = read_json_number(in, "lean_z", m_lean_z);
    m_slope     = read_json_number(in, "slope",  m_slope);
    m_rise      = read_json_number(in, "rise",   m_rise);
    mark_dirty();
}

}
