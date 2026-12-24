#include "geometry_graph/nodes/value_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Float_value_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Float_value_node");
    return s_id;
}

auto Float_value_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Float_value_node::value_property = Property<float>::register_member(
    "value", Float_value_node::property_owner_type(), &Float_value_node::m_value,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui     = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Value"}
    },
    mark_node_dirty
);

auto Integer_value_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Integer_value_node");
    return s_id;
}

auto Integer_value_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Integer_value_node::value_property = Property<int>::register_member(
    "value", Integer_value_node::property_owner_type(), &Integer_value_node::m_value,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.group = "Parameters", .label = "Value"}
    },
    mark_node_dirty
);

auto Vector_value_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Vector_value_node");
    return s_id;
}

auto Vector_value_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Vector_value_node::value_property = Property<glm::vec3>::register_member(
    "value", Vector_value_node::property_owner_type(), &Vector_value_node::m_value,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Value"}
    },
    mark_node_dirty
);

auto Components_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Components_node");
    return s_id;
}

auto Components_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Components_node::value_property = Property<glm::vec3>::register_member(
    "value", Components_node::property_owner_type(), &Components_node::m_value,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Value"}
    },
    mark_node_dirty
);

auto Bool_value_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Bool_value_node");
    return s_id;
}

auto Bool_value_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<bool> Bool_value_node::value_property = Property<bool>::register_member(
    "value", Bool_value_node::property_owner_type(), &Bool_value_node::m_value,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.group = "Parameters", .label = "Value"}
    },
    mark_node_dirty
);

Float_value_node::Float_value_node()
    : Geometry_graph_node{"Float"}
{
    make_output_pin(Geometry_pin_key::float_value, "value");
}

void Float_value_node::evaluate(Geometry_graph&)
{
    set_output(0, Geometry_payload{.value = m_value});
}

void Float_value_node::imgui()
{
    graph_parameter_row("Value");
    graph_line_pin(get_output_pins()[0]);
    if (ImGui::DragFloat("##value", &m_value, 0.01f)) { mark_dirty(); }
}

void Float_value_node::write_parameters(nlohmann::json& out) const
{
    out["value"] = m_value;
}

void Float_value_node::read_parameters(const nlohmann::json& in)
{
    m_value = read_json_number(in, "value", m_value);
    mark_dirty();
}

Integer_value_node::Integer_value_node()
    : Geometry_graph_node{"Integer"}
{
    make_input_pin(Geometry_pin_key::float_value, "value");
    make_output_pin(Geometry_pin_key::int_value, "value");
}

void Integer_value_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    set_output(0, Geometry_payload{.value = is_input_integer() ? static_cast<int>(std::lround(get_input(0).get_float())) : m_value});
}

auto Integer_value_node::is_input_integer() const -> bool
{
    constexpr float c_end = 2147483648.0f; // the first float above the range of int
    const float     value = get_input(0).get_float();
    return get_input(0).has_value() && (value >= -c_end) && (value < c_end); // not so for a NaN
}

auto Integer_value_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {value_property, 0, get_output(0).get_int(m_value)}
    });
}

void Integer_value_node::imgui()
{
    if (graph_input_row(get_input_pins()[0], "Value", m_value, get_output(0).get_int(m_value), Graph_drag{.speed = 0.1f})) { mark_dirty(); }
    graph_line_pin(get_output_pins()[0]);
    graph_show_warnings(*this);
}

auto Integer_value_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (std::string problem = get_evaluation_problem(); !problem.empty()) {
        warnings.push_back(std::move(problem));
    }
    return warnings;
}

auto Integer_value_node::get_evaluation_problem() const -> std::string
{
    return (get_input(0).has_value() && !is_input_integer())
        ? fmt::format("the input {} is no integer; the node gives {}", get_input(0).get_float(), m_value)
        : std::string{};
}

void Integer_value_node::write_parameters(nlohmann::json& out) const
{
    out["value"] = m_value;
}

void Integer_value_node::read_parameters(const nlohmann::json& in)
{
    m_value = read_json_number(in, "value", m_value);
    mark_dirty();
}

Vector_value_node::Vector_value_node()
    : Geometry_graph_node{"Vector"}
{
    make_input_pin(Geometry_pin_key::float_value, "x");
    make_input_pin(Geometry_pin_key::float_value, "y");
    make_input_pin(Geometry_pin_key::float_value, "z");
    make_output_pin(Geometry_pin_key::vec3_value, "value");
}

void Vector_value_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    set_output(0, Geometry_payload{.value = glm::vec3{get_input(0).get_float(m_value.x), get_input(1).get_float(m_value.y), get_input(2).get_float(m_value.z)}});
}

auto Vector_value_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {value_property, 0, glm::vec3{get_input(0).get_float(m_value.x), get_input(1).get_float(m_value.y), get_input(2).get_float(m_value.z)}, Property_pins::per_component}
    });
}

void Vector_value_node::imgui()
{
    const glm::vec3 values = get_output(0).get_vec3(m_value);
    graph_parameter_row("Value");
    graph_line_pin(get_output_pins()[0]);
    ImGui::Text("%.3f %.3f %.3f", static_cast<double>(values.x), static_cast<double>(values.y), static_cast<double>(values.z));
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const erhe::graph::Pin& pin = get_input_pins()[static_cast<std::size_t>(axis)];
        if (graph_input_row(pin, &m_value[axis], pin.get_links().empty() ? nullptr : &values[axis], 1)) { mark_dirty(); }
    }
}

void Vector_value_node::write_parameters(nlohmann::json& out) const
{
    write_vec3(out, "value", m_value);
}

void Vector_value_node::read_parameters(const nlohmann::json& in)
{
    m_value = read_vec3(in, "value", m_value);
    mark_dirty();
}

Components_node::Components_node()
    : Geometry_graph_node{"Components"}
{
    make_input_pin (Geometry_pin_key::vec3_value,  "value");
    make_output_pin(Geometry_pin_key::float_value, "x");
    make_output_pin(Geometry_pin_key::float_value, "y");
    make_output_pin(Geometry_pin_key::float_value, "z");
}

void Components_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::vec3 value = get_input(0).get_vec3(m_value);
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        set_output(static_cast<std::size_t>(axis), Geometry_payload{.value = value[axis]});
    }
}

auto Components_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {value_property, 0, get_input(0).get_vec3(m_value)}
    });
}

void Components_node::imgui()
{
    const erhe::graph::Pin& pin   = get_input_pins()[0];
    const glm::vec3         shown = get_input(0).get_vec3(m_value);
    if (graph_input_row(pin, &m_value.x, pin.get_links().empty() ? nullptr : &shown.x, 3)) { mark_dirty(); }
    for (std::size_t i = 0; i < 3; ++i) {
        graph_parameter_row(get_output_pins()[i].get_name().data());
        graph_line_pin(get_output_pins()[i]);
        ImGui::Text("%.3f", static_cast<double>(get_output(i).get_float()));
    }
}

void Components_node::write_parameters(nlohmann::json& out) const
{
    write_vec3(out, "value", m_value);
}

void Components_node::read_parameters(const nlohmann::json& in)
{
    m_value = read_vec3(in, "value", m_value);
    mark_dirty();
}

Bool_value_node::Bool_value_node()
    : Geometry_graph_node{"Bool"}
{
    make_output_pin(Geometry_pin_key::bool_value, "value");
}

void Bool_value_node::evaluate(Geometry_graph&)
{
    set_output(0, Geometry_payload{.value = m_value});
}

void Bool_value_node::imgui()
{
    graph_parameter_row("Value");
    graph_line_pin(get_output_pins()[0]);
    if (ImGui::Checkbox("##value", &m_value)) { mark_dirty(); }
}

void Bool_value_node::write_parameters(nlohmann::json& out) const
{
    out["value"] = m_value;
}

void Bool_value_node::read_parameters(const nlohmann::json& in)
{
    m_value = in.value("value", m_value);
    mark_dirty();
}

}
