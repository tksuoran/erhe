#include "geometry_graph/nodes/shape_member_nodes.hpp"

#include "editor_log.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <array>
#include <iterator>

namespace editor {

namespace {

constexpr const char* c_side_names[] = {"-X", "+X", "-Y", "+Y", "-Z", "+Z"};

void log_refused(const Geometry_graph_node& node, const std::string& refusal)
{
    log_graph_editor->warn("{} node: {}; its fields stay as they were", node.get_name(), refusal);
}

} // anonymous namespace

Connector_node::Connector_node()
    : Geometry_graph_node{"Connector"}
{
    make_input_pin(Geometry_pin_key::vec3_value,  "position");
    make_input_pin(Geometry_pin_key::float_value, "x");
    make_input_pin(Geometry_pin_key::float_value, "y");
    make_input_pin(Geometry_pin_key::float_value, "z");
    make_input_pin(Geometry_pin_key::vec3_value,  "outward");
    make_input_pin(Geometry_pin_key::vec3_value,  "up");
}

void Connector_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

auto Connector_node::get_fields() const -> const Kit_connector_fields&
{
    return m_fields;
}

auto Connector_node::make_connector(const char* const name, Kit_connector& out_connector) const -> std::string
{
    glm::vec3 position = get_input(c_position_slot).get_vec3(m_fields.position);
    for (glm::length_t i = 0; i < 3; ++i) {
        position[i] = get_input(c_first_component_slot + static_cast<std::size_t>(i)).get_float(position[i]);
    }
    return make_kit_connector(
        name, m_fields.types, position, get_input(c_outward_slot).get_vec3(m_fields.outward), get_input(c_up_slot).get_vec3(m_fields.up), out_connector
    );
}

auto Connector_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_connector            connector;
    for (std::string warning : {check_kit_connector_fields({m_fields}), make_connector(m_fields.name.c_str(), connector)}) {
        if (!warning.empty()) {
            warnings.push_back(std::move(warning));
        }
    }
    return warnings;
}

void Connector_node::imgui()
{
    graph_text_line();
    ImGui::Text("%d: %s", m_fields.order, m_fields.name.empty() ? "(no name)" : m_fields.name.c_str());
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    // The rows of x, y and z hold the constant of the position.
    const bool      has_position = is_linked(c_position_slot);
    const glm::vec3 position     = get_input(c_position_slot).get_vec3(m_fields.position);
    bool            is_changed   = false;
    graph_input_row(get_input_pins()[c_position_slot], has_position ? "linked" : "");
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t slot  = c_first_component_slot + i;
        const float       value = get_input(slot).get_float(position[static_cast<glm::length_t>(i)]);
        is_changed = graph_input_row(get_input_pins()[slot], &m_fields.position[static_cast<glm::length_t>(i)], (has_position || is_linked(slot)) ? &value : nullptr, 1) || is_changed;
    }
    const glm::vec3 outward = get_input(c_outward_slot).get_vec3(m_fields.outward);
    const glm::vec3 up      = get_input(c_up_slot     ).get_vec3(m_fields.up);
    is_changed = graph_input_row(get_input_pins()[c_outward_slot], &m_fields.outward.x, is_linked(c_outward_slot) ? &outward.x : nullptr, 3) || is_changed;
    is_changed = graph_input_row(get_input_pins()[c_up_slot],      &m_fields.up.x,      is_linked(c_up_slot)      ? &up.x      : nullptr, 3) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(*this);
}

void Connector_node::properties_widgets()
{
    constexpr const char* c_type_names[] = {"Generic", "Wall", "Wall on floor", "Floor edge", "Rail"};
    static_assert(std::size(c_type_names) == c_connector_type_count);
    constexpr const char* c_rail_ends[] = {"Rider", "Host"};
    bool is_changed = graph_text_row("Name", "##name", m_fields.name);
    graph_parameter_row("Order");
    is_changed = ImGui::DragInt("##order", &m_fields.order, 0.05f) || is_changed;
    for (std::size_t i = 0; i < c_connector_type_count; ++i) {
        const Kit_connector_type type = static_cast<Kit_connector_type>(i);
        bool                     is_accepted = m_fields.types.contains(type);
        ImGui::PushID(static_cast<int>(i));
        graph_parameter_row(c_type_names[i]);
        if (ImGui::Checkbox("##type", &is_accepted)) {
            m_fields.types.bits ^= Kit_connector_types::of(type).bits;
            is_changed = true;
        }
        ImGui::PopID();
    }
    if (m_fields.types.contains(Kit_connector_type::rail)) {
        is_changed = graph_enum_row("Rail end", m_fields.types.rail_end, c_rail_ends, content_scale()) || is_changed;
    }
    graph_parameter_row("Position");
    is_changed = ImGui::DragFloat3("##position", &m_fields.position.x, 0.01f) || is_changed;
    graph_parameter_row("Outward");
    is_changed = ImGui::DragFloat3("##outward", &m_fields.outward.x, 0.01f) || is_changed;
    graph_parameter_row("Up");
    is_changed = ImGui::DragFloat3("##up", &m_fields.up.x, 0.01f) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(*this);
}

auto Connector_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_connector_fields fields = m_fields;
    return read_kit_connector_fields(in, fields);
}

void Connector_node::write_parameters(nlohmann::json& out) const
{
    write_kit_connector_fields(m_fields, out);
}

void Connector_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_connector_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

Handle_node::Handle_node()
    : Geometry_graph_node{"Handle"}
{
}

void Handle_node::evaluate(Geometry_graph&)
{
}

void Handle_node::imgui()
{
    const Kit_parameter_handle& handle = m_fields.handle;
    graph_text_line();
    ImGui::Text("%d: %s %s", m_fields.order, handle.parameter.empty() ? "(no parameter)" : handle.parameter.c_str(), c_str(handle.side));
}

void Handle_node::properties_widgets()
{
    constexpr const char* c_kinds[] = {"Face", "Line"};
    constexpr const char* c_spans[] = {"Centered", "From base", "Inside", "Proportional"};
    constexpr const char* c_units[] = {"Share of bounds", "From origin"};
    constexpr const char* c_axes [] = {"At x", "At y", "At z"};
    const float           scale     = content_scale();
    Kit_parameter_handle& handle    = m_fields.handle;
    bool is_changed = graph_text_row("Parameter", "##parameter", handle.parameter);
    graph_parameter_row("Order");
    is_changed = ImGui::DragInt("##order", &m_fields.order, 0.05f) || is_changed;
    is_changed = graph_enum_row("Kind", handle.kind, c_kinds,      scale) || is_changed;
    is_changed = graph_enum_row("Side", handle.side, c_side_names, scale) || is_changed;
    is_changed = graph_enum_row("Span", handle.span, c_spans,      scale) || is_changed;
    if (handle.kind == Kit_handle_kind::line) {
        is_changed = graph_text_row("Starts at", "##start_parameter", handle.start_parameter) || is_changed;
        ImGui::SetItemTooltip("%s", "The input whose reach a line from the base starts at");
    }
    for (std::size_t axis = 0; axis < handle.at.size(); ++axis) {
        if (static_cast<int>(axis) == get_kit_side_axis(handle.side)) {
            continue; // the reach gives it
        }
        Kit_handle_coordinate& coordinate = handle.at[axis];
        ImGui::PushID(static_cast<int>(axis));
        is_changed = graph_enum_row(c_axes[axis], coordinate.unit, c_units, scale) || is_changed;
        graph_parameter_row(coordinate.parameter.empty() ? "" : "Factor");
        is_changed = ImGui::DragFloat("##value", &coordinate.value, 0.01f) || is_changed;
        if (coordinate.unit == Kit_handle_unit::from_origin) {
            is_changed = graph_text_row("of", "##of", coordinate.parameter) || is_changed;
        }
        ImGui::PopID();
    }
    is_changed = graph_text_row ("Only if",  "##condition",        handle.condition.parameter) || is_changed;
    is_changed = graph_names_row("is one of", "##condition_values", handle.condition.values)    || is_changed;
    if (is_changed) {
        mark_dirty();
    }
}

auto Handle_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_handle_fields fields = m_fields;
    return read_kit_handle_fields(in, fields);
}

void Handle_node::write_parameters(nlohmann::json& out) const
{
    write_kit_handle_fields(m_fields, out);
}

void Handle_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_handle_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

Supply_node::Supply_node()
    : Geometry_graph_node{"Supply"}
{
    make_input_pin(Geometry_pin_key::float_value, "length");
}

void Supply_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

auto Supply_node::get_fields() const -> const Kit_supply_fields&
{
    return m_fields;
}

auto Supply_node::get_length() const -> float
{
    return get_input(0).get_float(m_fields.length);
}

void Supply_node::imgui()
{
    graph_text_line();
    ImGui::Text("%s: %s", m_fields.connector.empty() ? "(no connector)" : m_fields.connector.c_str(), c_str(m_fields.property));
    const erhe::graph::Pin& pin = get_input_pins()[0];
    if (get_kind(m_fields.property) == Kit_property_kind::material) {
        graph_input_row(pin, "not used");
        return;
    }
    const float length = get_length();
    if (graph_input_row(pin, &m_fields.length, pin.get_links().empty() ? nullptr : &length, 1)) {
        mark_dirty();
    }
}

void Supply_node::properties_widgets()
{
    constexpr const char* c_properties[] = {"Room height", "Floor thickness", "Wall thickness", "Child length", "Floor material", "Wall material"};
    static_assert(std::size(c_properties) == c_standard_property_count);
    bool is_changed = graph_text_row("Connector", "##connector", m_fields.connector);
    is_changed = graph_enum_row("Property", m_fields.property, c_properties, content_scale()) || is_changed;
    graph_parameter_row("Priority");
    is_changed = ImGui::DragInt("##priority", &m_fields.priority, 0.05f) || is_changed;
    if (get_kind(m_fields.property) == Kit_property_kind::material) {
        is_changed = graph_text_row("Slot", "##slot", m_fields.slot) || is_changed;
    } else {
        ImGui::BeginDisabled(!get_input_pins()[0].get_links().empty());
        graph_parameter_row("Length");
        is_changed = ImGui::DragFloat("##length", &m_fields.length, 0.01f) || is_changed;
        ImGui::EndDisabled();
    }
    if (is_changed) {
        mark_dirty();
    }
}

auto Supply_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_supply_fields fields = m_fields;
    return read_kit_supply_fields(in, fields);
}

void Supply_node::write_parameters(nlohmann::json& out) const
{
    write_kit_supply_fields(m_fields, out);
}

void Supply_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_supply_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

}
