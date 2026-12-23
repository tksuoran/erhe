#include "geometry_graph/nodes/shape_member_nodes.hpp"

#include "editor_log.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace editor {

namespace {

constexpr const char* c_property_names[] = {"Room height", "Floor thickness", "Wall thickness", "Child length", "Floor material", "Wall material"};
static_assert(std::size(c_property_names) == c_standard_property_count);

constexpr const char* c_side_names[] = {"-X", "+X", "-Y", "+Y", "-Z", "+Z"};

void log_refused(const Geometry_graph_node& node, const std::string& refusal)
{
    log_graph_editor->warn("{} node: {}; its fields stay as they were", node.get_name(), refusal);
}

[[nodiscard]] auto is_linked(const erhe::graph::Pin& pin) -> bool
{
    return !pin.get_links().empty();
}

// What a member says when the shape does not have it.
void add_member_warning(const Geometry_graph_node& node, const std::string& refusal, std::vector<std::string>& io_warnings)
{
    if (!is_linked(node.get_output_pins()[0])) {
        io_warnings.emplace_back("Not of the shape: link it to the Shape Output");
    } else if (!refusal.empty()) {
        io_warnings.push_back(refusal);
    }
}

// The name of the input linked to a pin, or what is there in its place.
[[nodiscard]] auto get_input_text(const Geometry_graph_node& node, const std::size_t slot) -> std::string
{
    std::string name;
    if (!is_linked(node.get_input_pins()[slot])) {
        return "not linked";
    }
    return get_linked_parameter(node, slot, name).empty() ? name : std::string{"no Group Input"};
}

} // anonymous namespace

auto get_linked_parameter(const Geometry_graph_node& node, const std::size_t slot, std::string& out_name) -> std::string
{
    const erhe::graph::Pin& pin = node.get_input_pins()[slot];
    if (!is_linked(pin)) {
        return fmt::format("the pin '{}' has no link", pin.get_name());
    }
    const erhe::graph::Node* const source = pin.get_links().front()->get_source()->get_owner_node();
    const Group_input_node* const  input  = dynamic_cast<const Group_input_node*>(source);
    if (input == nullptr) {
        return fmt::format("the pin '{}' takes a parameter, so its link comes from a Group Input and not from '{}'", pin.get_name(), source->get_name());
    }
    out_name = input->get_group_pin().name;
    return {};
}

Connector_node::Connector_node()
    : Shown_text_node{"Connector"}
{
    make_input_pin(Geometry_pin_key::vec3_value,  "position");
    make_input_pin(Geometry_pin_key::float_value, "x");
    make_input_pin(Geometry_pin_key::float_value, "y");
    make_input_pin(Geometry_pin_key::float_value, "z");
    make_input_pin(Geometry_pin_key::vec3_value,  "outward");
    make_input_pin(Geometry_pin_key::vec3_value,  "up");
    make_output_pin(Geometry_pin_key::kit_connector, "connector");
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

void Connector_node::make_shown(Shown& out) const
{
    out.title = fmt::format("{}: {}", m_fields.order, m_fields.name.empty() ? "(no name)" : m_fields.name.c_str());
    add_member_warning(*this, {}, out.warnings);
    Kit_connector connector;
    for (std::string warning : {check_kit_connector_fields({m_fields}), make_connector(m_fields.name.c_str(), connector)}) {
        if (!warning.empty()) {
            out.warnings.push_back(std::move(warning));
        }
    }
}

void Connector_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(get_shown().title.c_str());
    const auto is_slot_linked = [this](const std::size_t slot) { return is_linked(get_input_pins()[slot]); };
    // The rows of x, y and z hold the constant of the position.
    const bool      has_position = is_slot_linked(c_position_slot);
    const glm::vec3 position     = get_input(c_position_slot).get_vec3(m_fields.position);
    bool            is_changed   = false;
    graph_input_row(get_input_pins()[c_position_slot], has_position ? "linked" : "");
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t slot  = c_first_component_slot + i;
        const float       value = get_input(slot).get_float(position[static_cast<glm::length_t>(i)]);
        is_changed = graph_input_row(get_input_pins()[slot], &m_fields.position[static_cast<glm::length_t>(i)], (has_position || is_slot_linked(slot)) ? &value : nullptr, 1) || is_changed;
    }
    const glm::vec3 outward = get_input(c_outward_slot).get_vec3(m_fields.outward);
    const glm::vec3 up      = get_input(c_up_slot     ).get_vec3(m_fields.up);
    is_changed = graph_input_row(get_input_pins()[c_outward_slot], &m_fields.outward.x, is_slot_linked(c_outward_slot) ? &outward.x : nullptr, 3) || is_changed;
    is_changed = graph_input_row(get_input_pins()[c_up_slot],      &m_fields.up.x,      is_slot_linked(c_up_slot)     ? &up.x      : nullptr, 3) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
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
    graph_show_warnings(get_shown().warnings);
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
    : Shown_text_node{"Handle"}
{
    make_input_pin(Geometry_pin_key::float_value, "parameter");
    make_input_pin(Geometry_pin_key::float_value, "starts at");
    make_input_pin(Geometry_pin_key::float_value, "x of");
    make_input_pin(Geometry_pin_key::float_value, "y of");
    make_input_pin(Geometry_pin_key::float_value, "z of");
    make_input_pin(Geometry_pin_key::int_value,   "only if");
    make_output_pin(Geometry_pin_key::kit_handle, "handle");
}

auto Handle_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    if (pin.is_source()) {
        return true;
    }
    const std::size_t           slot   = pin.get_slot();
    const Kit_parameter_handle& handle = m_fields.handle;
    switch (slot) {
        case c_parameter_slot: return true;
        case c_start_slot:     return (handle.kind == Kit_handle_kind::line) && (handle.span == Kit_handle_span::from_base);
        case c_condition_slot: return !handle.condition.values.empty();
        default: {
            const std::size_t axis = slot - c_first_at_slot;
            return (static_cast<int>(axis) != get_kit_side_axis(handle.side)) && (handle.at[axis].unit == Kit_handle_unit::from_origin);
        }
    }
}

auto Handle_node::make_fields(Kit_handle_fields& out_fields) const -> std::string
{
    out_fields = m_fields;
    Kit_parameter_handle& handle = out_fields.handle;
    if (std::string refusal = get_linked_parameter(*this, c_parameter_slot, handle.parameter); !refusal.empty()) {
        return refusal;
    }
    for (const auto& [slot, name] : {
        std::pair<std::size_t, std::string*>{c_start_slot,        &handle.start_parameter},
        std::pair<std::size_t, std::string*>{c_first_at_slot + 0, &handle.at[0].parameter},
        std::pair<std::size_t, std::string*>{c_first_at_slot + 1, &handle.at[1].parameter},
        std::pair<std::size_t, std::string*>{c_first_at_slot + 2, &handle.at[2].parameter},
        std::pair<std::size_t, std::string*>{c_condition_slot,    &handle.condition.parameter}
    }) {
        if (is_linked(get_input_pins()[slot])) {
            if (std::string refusal = get_linked_parameter(*this, slot, *name); !refusal.empty()) {
                return refusal;
            }
        }
    }
    return {};
}

auto Handle_node::get_fields() const -> const Kit_handle_fields&
{
    return m_fields;
}

void Handle_node::make_shown(Shown& out) const
{
    for (std::size_t slot = 0, end = get_input_pins().size(); slot < end; ++slot) {
        out.inputs.push_back(get_input_text(*this, slot));
    }
    Kit_handle_fields fields;
    add_member_warning(*this, make_fields(fields), out.warnings);
    const std::string& parameter = fields.handle.parameter;
    out.title = fmt::format("{}: {} {}", m_fields.order, parameter.empty() ? "(no parameter)" : parameter.c_str(), c_str(m_fields.handle.side));
}

void Handle_node::evaluate(Geometry_graph&)
{
}

void Handle_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(get_shown().title.c_str());
    for (std::size_t slot = 0, end = get_input_pins().size(); slot < end; ++slot) {
        if (is_pin_shown(get_input_pins()[slot])) {
            show_input_text(slot);
        }
    }
    graph_show_warnings(get_shown().warnings);
}

void Handle_node::properties_widgets()
{
    constexpr const char* c_kinds[] = {"Face", "Line"};
    constexpr const char* c_spans[] = {"Centered", "From base", "Inside", "Proportional"};
    constexpr const char* c_units[] = {"Share of bounds", "From origin"};
    constexpr const char* c_axes [] = {"At x", "At y", "At z"};
    const float           scale     = content_scale();
    Kit_parameter_handle& handle    = m_fields.handle;
    graph_parameter_row("Order");
    bool is_changed = ImGui::DragInt("##order", &m_fields.order, 0.05f);
    is_changed = graph_enum_row("Kind", handle.kind, c_kinds,      scale) || is_changed;
    is_changed = graph_enum_row("Side", handle.side, c_side_names, scale) || is_changed;
    is_changed = graph_enum_row("Span", handle.span, c_spans,      scale) || is_changed;
    for (std::size_t axis = 0; axis < handle.at.size(); ++axis) {
        if (static_cast<int>(axis) == get_kit_side_axis(handle.side)) {
            continue; // the reach gives it
        }
        Kit_handle_coordinate& coordinate = handle.at[axis];
        ImGui::PushID(static_cast<int>(axis));
        is_changed = graph_enum_row(c_axes[axis], coordinate.unit, c_units, scale) || is_changed;
        graph_parameter_row(is_linked(get_input_pins()[c_first_at_slot + axis]) ? "Factor" : "");
        is_changed = ImGui::DragFloat("##value", &coordinate.value, 0.01f) || is_changed;
        ImGui::PopID();
    }
    is_changed = graph_names_row("Only if one of", "##condition_values", handle.condition.values) || is_changed;
    ImGui::SetItemTooltip("%s", "The labels of the input linked to 'only if' at which a piece shows the handle; empty: at all");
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
    : Shown_text_node{"Supply"}
{
    make_input_pin(Geometry_pin_key::kit_connector, "connector");
    make_input_pin(Geometry_pin_key::float_value,   "length");
    make_output_pin(Geometry_pin_key::kit_supply, "supply");
}

auto Supply_node::find_connector(const Connector_node*& out_connector) const -> std::string
{
    out_connector = nullptr;
    const erhe::graph::Pin& pin = get_input_pins()[c_connector_slot];
    if (!is_linked(pin)) {
        return "the pin 'connector' has no link";
    }
    const erhe::graph::Node* const source = pin.get_links().front()->get_source()->get_owner_node();
    out_connector = dynamic_cast<const Connector_node*>(source);
    return (out_connector != nullptr) ? std::string{} : fmt::format("the link of the pin 'connector' comes from a Connector and not from '{}'", source->get_name());
}

auto Supply_node::make_fields(Kit_supply_fields& out_fields) const -> std::string
{
    out_fields = m_fields;
    const Connector_node* connector = nullptr;
    std::string           refusal   = find_connector(connector);
    if (connector != nullptr) {
        out_fields.connector = connector->get_fields().name;
    }
    return refusal;
}

auto Supply_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() != c_length_slot) || (get_kind(m_fields.property) == Kit_property_kind::length);
}

void Supply_node::make_shown(Shown& out) const
{
    Kit_supply_fields fields;
    std::string       refusal = make_fields(fields);
    out.title = c_str(m_fields.property);
    out.inputs.resize(get_input_pins().size());
    out.inputs[c_connector_slot] = refusal.empty() ? fields.connector : "not linked";
    add_member_warning(*this, refusal, out.warnings);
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
    return get_input(c_length_slot).get_float(m_fields.length);
}

void Supply_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(get_shown().title.c_str());
    show_input_text(c_connector_slot);
    const erhe::graph::Pin& pin = get_input_pins()[c_length_slot];
    if (is_pin_shown(pin)) {
        const float length = get_length();
        if (graph_input_row(pin, &m_fields.length, is_linked(pin) ? &length : nullptr, 1)) {
            mark_dirty();
        }
    }
    graph_show_warnings(get_shown().warnings);
}

void Supply_node::properties_widgets()
{
    bool is_changed = graph_enum_row("Property", m_fields.property, c_property_names, content_scale());
    graph_parameter_row("Priority");
    is_changed = ImGui::DragInt("##priority", &m_fields.priority, 0.05f) || is_changed;
    if (get_kind(m_fields.property) == Kit_property_kind::material) {
        is_changed = graph_text_row("Slot", "##slot", m_fields.slot) || is_changed;
    } else {
        ImGui::BeginDisabled(is_linked(get_input_pins()[c_length_slot]));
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

Map_property_node::Map_property_node()
    : Shown_text_node{"Map Property"}
{
    make_input_pin (Geometry_pin_key::float_value,  "parameter");
    make_output_pin(Geometry_pin_key::kit_property, "property");
}

void Map_property_node::evaluate(Geometry_graph&)
{
}

auto Map_property_node::make_mapping(Kit_property_mapping& out_mapping) const -> std::string
{
    out_mapping = Kit_property_mapping{.property = m_fields.property, .target = m_fields.slot};
    if (get_kind(m_fields.property) == Kit_property_kind::material) {
        return is_linked(get_input_pins()[0]) ? fmt::format("the property '{}' goes to a slot and takes no link", c_str(m_fields.property)) : std::string{};
    }
    if (!m_fields.slot.empty()) {
        return fmt::format("the property '{}' is a length and goes to no slot", c_str(m_fields.property));
    }
    return get_linked_parameter(*this, 0, out_mapping.target);
}

auto Map_property_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (get_kind(m_fields.property) == Kit_property_kind::length);
}

void Map_property_node::make_shown(Shown& out) const
{
    Kit_property_mapping mapping;
    out.title = c_str(m_fields.property);
    out.inputs.push_back(get_input_text(*this, 0));
    add_member_warning(*this, make_mapping(mapping), out.warnings);
}

void Map_property_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(get_shown().title.c_str());
    if (is_pin_shown(get_input_pins()[0])) {
        show_input_text(0);
    }
    graph_show_warnings(get_shown().warnings);
}

void Map_property_node::properties_widgets()
{
    bool is_changed = graph_enum_row("Property", m_fields.property, c_property_names, content_scale());
    if (get_kind(m_fields.property) == Kit_property_kind::material) {
        is_changed = graph_text_row("Slot", "##slot", m_fields.slot) || is_changed;
    } else if (is_changed) {
        m_fields.slot.clear();
    }
    if (is_changed) {
        mark_dirty();
    }
}

auto Map_property_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_map_property_fields fields = m_fields;
    return read_kit_map_property_fields(in, fields);
}

void Map_property_node::write_parameters(nlohmann::json& out) const
{
    write_kit_map_property_fields(m_fields, out);
}

void Map_property_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_map_property_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

Detail_count_node::Detail_count_node()
    : Shown_text_node{"Detail Count"}
{
    make_input_pin (Geometry_pin_key::int_value,        "parameter");
    make_output_pin(Geometry_pin_key::kit_detail_count, "detail count");
}

void Detail_count_node::evaluate(Geometry_graph&)
{
}

auto Detail_count_node::make_detail_count(Kit_detail_count& out_count) const -> std::string
{
    out_count = m_fields;
    return get_linked_parameter(*this, 0, out_count.parameter);
}

void Detail_count_node::make_shown(Shown& out) const
{
    Kit_detail_count count;
    out.inputs.push_back(get_input_text(*this, 0));
    add_member_warning(*this, make_detail_count(count), out.warnings);
}

void Detail_count_node::imgui()
{
    show_input_text(0);
    properties_widgets();
    graph_show_warnings(get_shown().warnings);
}

void Detail_count_node::properties_widgets()
{
    bool is_changed = false;
    graph_parameter_row("Dimensions");
    is_changed = ImGui::DragInt("##dimensions", &m_fields.dimensions, 0.05f, 1, 3, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    ImGui::SetItemTooltip("%s", "How many dimensions of the mesh the count resolves: 1 for the points of a ring, 2 for a grid");
    graph_parameter_row("Step");
    is_changed = ImGui::DragInt("##step", &m_fields.step, 0.05f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    graph_parameter_row("Least");
    is_changed = ImGui::DragInt("##least", &m_fields.least, 0.05f, 0, 64, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
}

auto Detail_count_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_detail_count fields = m_fields;
    return read_kit_detail_count_fields(in, fields);
}

void Detail_count_node::write_parameters(nlohmann::json& out) const
{
    write_kit_detail_count_fields(m_fields, out);
}

void Detail_count_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_detail_count_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

Check_node::Check_node()
    : Shown_text_node{"Check"}
{
    for (const char* const name : {"a", "b", "c", "d"}) {
        make_input_pin(Geometry_pin_key::float_value, name);
    }
    make_input_pin (Geometry_pin_key::bool_value, "only if");
    make_output_pin(Geometry_pin_key::kit_check,  "check");
}

auto Check_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    const std::size_t slot = pin.get_slot();
    return pin.is_source() || (slot < 2) || (slot >= c_value_count) || has_kit_check_value(m_fields, slot);
}

auto Check_node::get_values() const -> std::array<float, c_value_count>
{
    std::array<float, c_value_count> values{};
    for (std::size_t i = 0; i < c_value_count; ++i) {
        values[i] = get_input(i).get_float(m_fields.values[i]);
    }
    return values;
}

auto Check_node::is_asked() const -> bool
{
    return get_input(c_only_if_slot).get_bool(true);
}

void Check_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

auto Check_node::get_evaluation_problem() const -> std::string
{
    const std::array<float, c_value_count> values = get_values();
    for (std::size_t i = 0; i < c_value_count; ++i) {
        if (!std::isfinite(values[i]) && is_asked()) {
            return fmt::format("the input {} is {}", get_input_pins()[i].get_name(), values[i]);
        }
    }
    return {};
}

auto Check_node::get_fields() const -> const Kit_check_fields&
{
    return m_fields;
}

auto Check_node::get_failure() const -> std::string
{
    return is_asked() ? get_kit_check_failure(m_fields, get_values()) : std::string{};
}

void Check_node::make_shown(Shown& out) const
{
    out.title = fmt::format("{}: {} (A {} B)", m_fields.order, c_str(m_fields.kind), (m_fields.failure == Kit_check_failure::less) ? "<" : ">");
    add_member_warning(*this, check_kit_check_fields({m_fields}), out.warnings);
    const std::string problem = get_evaluation_problem();
    out.inputs.push_back(!problem.empty() ? problem : get_failure());
}

void Check_node::imgui()
{
    const Shown& shown = get_shown();
    graph_text_line();
    ImGui::TextUnformatted(shown.title.c_str());
    const std::array<float, c_value_count> values     = get_values();
    bool                                   is_changed = false;
    for (std::size_t slot = 0; slot < c_value_count; ++slot) {
        const erhe::graph::Pin& pin = get_input_pins()[slot];
        if (is_pin_shown(pin)) {
            is_changed = graph_input_row(pin, &m_fields.values[slot], is_linked(pin) ? &values[slot] : nullptr, 1) || is_changed;
        }
    }
    const erhe::graph::Pin& only_if = get_input_pins()[c_only_if_slot];
    graph_input_row(only_if, !is_linked(only_if) ? "always" : (is_asked() ? "true" : "false"));
    if (is_changed) {
        mark_dirty();
    }
    const std::string& state = shown.inputs.front();
    graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), state.empty() ? "holds" : state.c_str());
    graph_show_warnings(shown.warnings);
}

void Check_node::properties_widgets()
{
    constexpr const char* c_kinds   [] = {"Combination", "Walkability"};
    constexpr const char* c_failures[] = {"A less than B", "A greater than B"};
    constexpr const char* c_labels  [] = {"A", "B", "C", "D"};
    graph_parameter_row("Order");
    bool is_changed = ImGui::DragInt("##order", &m_fields.order, 0.05f);
    is_changed = graph_enum_row("Kind",       m_fields.kind,    c_kinds,    content_scale()) || is_changed;
    ImGui::SetItemTooltip("%s", "Combination: the values give no shape. Walkability: an agent cannot walk on the piece");
    is_changed = graph_enum_row("Fails when", m_fields.failure, c_failures, content_scale()) || is_changed;
    for (std::size_t i = 0; i < c_value_count; ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::BeginDisabled(is_linked(get_input_pins()[i]));
        graph_parameter_row(c_labels[i]);
        is_changed = ImGui::DragFloat("##value", &m_fields.values[i], 0.01f) || is_changed;
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    graph_parameter_row("Message");
    ImGui::InputText("##message", &m_edit);
    const bool is_edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetItemTooltip("%s", "{a} to {d} show the values");
    if (is_edited) {
        Kit_check_fields fields = m_fields;
        m_refusal = read_kit_check_fields(nlohmann::json{{"message", m_edit}}, fields); // the text stays in the field for the author to mend
        if (m_refusal.empty()) {
            m_fields   = std::move(fields);
            is_changed = true;
        }
    }
    if (is_changed) {
        mark_dirty();
    }
    if (!m_refusal.empty()) {
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), m_refusal.c_str());
    }
    graph_show_warnings(get_shown().warnings);
}

auto Check_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_check_fields fields = m_fields;
    return read_kit_check_fields(in, fields);
}

void Check_node::write_parameters(nlohmann::json& out) const
{
    write_kit_check_fields(m_fields, out);
}

void Check_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_check_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    m_edit = m_fields.message;
    m_refusal.clear();
    mark_dirty();
}

Light_frame_node::Light_frame_node()
    : Shown_text_node{"Light Frame"}
{
    make_input_pin(Geometry_pin_key::vec3_value,  "position");
    make_input_pin(Geometry_pin_key::float_value, "x");
    make_input_pin(Geometry_pin_key::float_value, "y");
    make_input_pin(Geometry_pin_key::float_value, "z");
    make_input_pin(Geometry_pin_key::vec3_value,  "direction");
    make_input_pin(Geometry_pin_key::bool_value,  "only if");
    make_output_pin(Geometry_pin_key::kit_light_frame, "light frame");
}

void Light_frame_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

auto Light_frame_node::get_fields() const -> const Kit_light_frame_fields&
{
    return m_fields;
}

auto Light_frame_node::get_position() const -> glm::vec3
{
    glm::vec3 position = get_input(c_position_slot).get_vec3(m_fields.position);
    for (glm::length_t i = 0; i < 3; ++i) {
        position[i] = get_input(c_first_component_slot + static_cast<std::size_t>(i)).get_float(position[i]);
    }
    return position;
}

auto Light_frame_node::add_frame(const char* const name, std::vector<Kit_light_frame>& io_frames) const -> std::string
{
    if (!get_input(c_only_if_slot).get_bool(true)) {
        return {};
    }
    const glm::vec3 direction = get_input(c_direction_slot).get_vec3(m_fields.direction);
    const float     length    = glm::length(direction);
    const bool      is_unit   = std::abs(length - 1.0f) <= 1.0e-6f; // such a direction keeps its bits
    if (!std::isfinite(length) || !(length > 0.0f)) {
        return fmt::format("the light frame '{}' has no direction", name);
    }
    io_frames.push_back(Kit_light_frame{.name = name, .position = get_position(), .direction = is_unit ? direction : (direction / length), .start = m_fields.start});
    return check_light_frames(io_frames);
}

void Light_frame_node::make_shown(Shown& out) const
{
    out.title = fmt::format("{}: {} ({})", m_fields.order, m_fields.name.empty() ? "(no name)" : m_fields.name.c_str(), c_str(m_fields.start.type));
    std::vector<Kit_light_frame> frames;
    add_member_warning(*this, add_frame(m_fields.name.c_str(), frames), out.warnings);
}

void Light_frame_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(get_shown().title.c_str());
    // The rows of x, y and z hold the constant of the position.
    const bool      has_position = is_linked(get_input_pins()[c_position_slot]);
    const glm::vec3 position     = get_position();
    bool            is_changed   = false;
    graph_input_row(get_input_pins()[c_position_slot], has_position ? "linked" : "");
    for (std::size_t i = 0; i < 3; ++i) {
        const erhe::graph::Pin& pin  = get_input_pins()[c_first_component_slot + i];
        const glm::length_t     axis = static_cast<glm::length_t>(i);
        is_changed = graph_input_row(pin, &m_fields.position[axis], (has_position || is_linked(pin)) ? &position[axis] : nullptr, 1) || is_changed;
    }
    const erhe::graph::Pin& direction_pin = get_input_pins()[c_direction_slot];
    const glm::vec3         direction     = get_input(c_direction_slot).get_vec3(m_fields.direction);
    is_changed = graph_input_row(direction_pin, &m_fields.direction.x, is_linked(direction_pin) ? &direction.x : nullptr, 3) || is_changed;
    const erhe::graph::Pin& only_if = get_input_pins()[c_only_if_slot];
    graph_input_row(only_if, !is_linked(only_if) ? "always" : (get_input(c_only_if_slot).get_bool(true) ? "true" : "false"));
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
}

void Light_frame_node::properties_widgets()
{
    constexpr const char* c_types[] = {"Point", "Spot"};
    Kit_light_start& start      = m_fields.start;
    bool             is_changed = graph_text_row("Name", "##name", m_fields.name);
    graph_parameter_row("Order");
    is_changed = ImGui::DragInt("##order", &m_fields.order, 0.05f) || is_changed;
    is_changed = graph_enum_row("Type", start.type, c_types, content_scale()) || is_changed;
    graph_parameter_row("Position");
    is_changed = ImGui::DragFloat3("##position", &m_fields.position.x, 0.01f) || is_changed;
    graph_parameter_row("Direction");
    is_changed = ImGui::DragFloat3("##direction", &m_fields.direction.x, 0.01f) || is_changed;
    graph_parameter_row("Color");
    is_changed = ImGui::ColorEdit3("##color", &start.color.x, ImGuiColorEditFlags_Float) || is_changed;
    graph_parameter_row("Intensity (cd)");
    is_changed = ImGui::DragFloat("##intensity", &start.intensity, 0.5f, 0.01f, 100000.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    graph_parameter_row("Range (m)");
    is_changed = ImGui::DragFloat("##range", &start.range, 0.1f, 0.01f, 10000.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    if (start.type == Kit_light_type::spot) {
        graph_parameter_row("Inner cone");
        is_changed = ImGui::SliderAngle("##inner", &start.inner_spot_angle, 0.0f, 179.0f) || is_changed;
        graph_parameter_row("Outer cone");
        is_changed = ImGui::SliderAngle("##outer", &start.outer_spot_angle, 0.0f, 179.0f) || is_changed;
    }
    if (is_changed) {
        mark_dirty();
    }
    graph_show_warnings(get_shown().warnings);
}

auto Light_frame_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_light_frame_fields fields = m_fields;
    return read_kit_light_frame_fields(in, fields);
}

void Light_frame_node::write_parameters(nlohmann::json& out) const
{
    write_kit_light_frame_fields(m_fields, out);
}

void Light_frame_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_light_frame_fields(in, m_fields); !refusal.empty()) {
        log_refused(*this, refusal);
        return;
    }
    mark_dirty();
}

namespace {

template <typename T>
[[nodiscard]] auto collect_members(
    const Shape_output_node&  output,
    const std::size_t         slot,
    const std::string_view    type_name,
    std::vector<const T*>&    out,
    const erhe::graph::Node*& out_problem_node
) -> std::string
{
    out.clear();
    for (const erhe::graph::Link* const link : output.get_input_pins()[slot].get_links()) {
        const erhe::graph::Node* const source = link->get_source()->get_owner_node();
        const T* const                 member = dynamic_cast<const T*>(source);
        if (member == nullptr) {
            out_problem_node = source;
            return fmt::format("{}: '{}' is no node of that type; link the node itself to the shape_output", type_name, source->get_name());
        }
        out.push_back(member);
    }
    return {};
}

} // anonymous namespace

auto find_shape_members(const Shape_output_node& output, Shape_member_nodes& out, const erhe::graph::Node*& out_problem_node) -> std::string
{
    using Output = Shape_output_node;
    out_problem_node = nullptr;
    if (std::string refusal = collect_members(output, Output::c_connectors_slot,    c_connector_node_type,    out.connectors,        out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_handles_slot,       c_handle_node_type,       out.handles,           out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_supplies_slot,      c_supply_node_type,       out.supplies,          out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_properties_slot,    c_map_property_node_type, out.property_mappings, out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_detail_counts_slot, c_detail_count_node_type, out.detail_counts,     out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_checks_slot,        c_check_node_type,        out.checks,            out_problem_node); !refusal.empty()) { return refusal; }
    if (std::string refusal = collect_members(output, Output::c_light_frames_slot,  c_light_frame_node_type,  out.light_frames,      out_problem_node); !refusal.empty()) { return refusal; }
    std::ranges::stable_sort(out.connectors, {}, [](const Connector_node* const node) { return node->get_fields().order; });
    std::ranges::stable_sort(out.handles,    {}, [](const Handle_node*    const node) { return node->get_fields().order; });
    std::ranges::stable_sort(out.checks,       {}, [](const Check_node*       const node) { return node->get_fields().order; });
    std::ranges::stable_sort(out.light_frames, {}, [](const Light_frame_node* const node) { return node->get_fields().order; });

    const auto find_place = [&out](const Supply_node* const supply) { // of its connector and property
        const Connector_node* connector = nullptr;
        static_cast<void>(supply->find_connector(connector));
        return std::pair{std::ranges::find(out.connectors, connector) - out.connectors.begin(), supply->get_fields().property};
    };
    for (const Supply_node* const supply : out.supplies) {
        const Connector_node* connector = nullptr;
        if (const std::string refusal = supply->find_connector(connector); !refusal.empty()) {
            out_problem_node = supply;
            return fmt::format("{}: {}", c_supply_node_type, refusal);
        }
        if (std::ranges::find(out.connectors, connector) == out.connectors.end()) {
            out_problem_node = connector;
            return fmt::format(
                "the supply of '{}': the connector '{}' is not of the shape; link it to the shape_output",
                c_str(supply->get_fields().property), connector->get_fields().name
            );
        }
    }
    std::ranges::stable_sort(out.supplies, {}, find_place);
    return {};
}

}
