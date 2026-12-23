#include "geometry_graph/nodes/shape_member_nodes.hpp"

#include "editor_log.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <array>
#include <iterator>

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

// The row of an input that takes a parameter: the parameter's name.
void parameter_input_row(const Geometry_graph_node& node, const std::size_t slot)
{
    const erhe::graph::Pin& pin = node.get_input_pins()[slot];
    std::string             name;
    graph_input_row(pin, !is_linked(pin) ? "not linked" : (get_linked_parameter(node, slot, name).empty() ? name.c_str() : "no Group Input"));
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
    : Geometry_graph_node{"Connector"}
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

auto Connector_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_connector            connector;
    add_member_warning(*this, {}, warnings);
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

auto Handle_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_handle_fields        fields;
    add_member_warning(*this, make_fields(fields), warnings);
    return warnings;
}

void Handle_node::evaluate(Geometry_graph&)
{
}

void Handle_node::imgui()
{
    const Kit_parameter_handle& handle = m_fields.handle;
    graph_text_line();
    std::string name;
    ImGui::Text("%d: %s %s", m_fields.order, get_linked_parameter(*this, c_parameter_slot, name).empty() ? name.c_str() : "(no parameter)", c_str(handle.side));
    for (std::size_t slot = 0, end = get_input_pins().size(); slot < end; ++slot) {
        if (is_pin_shown(get_input_pins()[slot])) {
            parameter_input_row(*this, slot);
        }
    }
    graph_show_warnings(*this);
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
    : Geometry_graph_node{"Supply"}
{
    make_input_pin(Geometry_pin_key::kit_connector, "connector");
    make_input_pin(Geometry_pin_key::float_value,   "length");
    make_output_pin(Geometry_pin_key::kit_supply, "supply");
}

auto Supply_node::make_fields(Kit_supply_fields& out_fields) const -> std::string
{
    out_fields = m_fields;
    const erhe::graph::Pin& pin = get_input_pins()[c_connector_slot];
    if (!is_linked(pin)) {
        return "the pin 'connector' has no link";
    }
    const erhe::graph::Node* const source    = pin.get_links().front()->get_source()->get_owner_node();
    const Connector_node* const    connector = dynamic_cast<const Connector_node*>(source);
    if (connector == nullptr) {
        return fmt::format("the link of the pin 'connector' comes from a Connector and not from '{}'", source->get_name());
    }
    out_fields.connector = connector->get_fields().name;
    return {};
}

auto Supply_node::uses_pin(const erhe::graph::Pin& pin) const -> bool
{
    return pin.is_source() || (pin.get_slot() != c_length_slot) || (get_kind(m_fields.property) == Kit_property_kind::length);
}

auto Supply_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_supply_fields        fields;
    add_member_warning(*this, make_fields(fields), warnings);
    return warnings;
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
    ImGui::TextUnformatted(c_str(m_fields.property));
    Kit_supply_fields fields;
    graph_input_row(get_input_pins()[c_connector_slot], make_fields(fields).empty() ? fields.connector.c_str() : "not linked");
    const erhe::graph::Pin& pin = get_input_pins()[c_length_slot];
    if (is_pin_shown(pin)) {
        const float length = get_length();
        if (graph_input_row(pin, &m_fields.length, is_linked(pin) ? &length : nullptr, 1)) {
            mark_dirty();
        }
    }
    graph_show_warnings(*this);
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
    : Geometry_graph_node{"Map Property"}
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

auto Map_property_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_property_mapping     mapping;
    add_member_warning(*this, make_mapping(mapping), warnings);
    return warnings;
}

void Map_property_node::imgui()
{
    graph_text_line();
    ImGui::TextUnformatted(c_str(m_fields.property));
    if (is_pin_shown(get_input_pins()[0])) {
        parameter_input_row(*this, 0);
    }
    graph_show_warnings(*this);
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
    : Geometry_graph_node{"Detail Count"}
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

auto Detail_count_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    Kit_detail_count         count;
    add_member_warning(*this, make_detail_count(count), warnings);
    return warnings;
}

void Detail_count_node::imgui()
{
    parameter_input_row(*this, 0);
    properties_widgets();
    graph_show_warnings(*this);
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

}
