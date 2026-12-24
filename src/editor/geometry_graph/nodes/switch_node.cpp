#include "geometry_graph/nodes/switch_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Switch_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Switch_node");
    return s_id;
}

auto Switch_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Switch_node::index_property = Property<int>::register_member(
    "index", Switch_node::property_owner_type(), &Switch_node::m_index,
    Property_metadata{
        .flags = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui    = Property_ui{.min = 0.0f, .max = static_cast<float>(Switch_node::c_option_count - 1), .group = "Parameters", .label = "Index"}
    },
    mark_node_dirty
);

Switch_node::Switch_node(const Type_info& type_info)
    : Geometry_graph_node{type_info.label}
    , m_pin_key          {type_info.pin_key}
{
    make_input_pin(Geometry_pin_key::int_value, "index");
    for (int option = 0; option < c_option_count; ++option) {
        make_input_pin(m_pin_key, fmt::format("option {}", option), m_pin_key == Geometry_pin_key::part); // parts join in link order
    }
    make_output_pin(m_pin_key, "out");
}

auto Switch_node::get_selected_option() const -> int
{
    int last_linked = 0;
    for (int option = 0; option < c_option_count; ++option) {
        if (!get_input_pins()[static_cast<std::size_t>(option) + 1].get_links().empty()) {
            last_linked = option;
        }
    }
    return std::clamp(get_input(0).get_int(m_index), 0, last_linked);
}

void Switch_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    // An option without a value gives the zero of the type, or no geometry or part.
    const Geometry_payload& option = get_input(static_cast<std::size_t>(get_selected_option()) + 1);
    switch (m_pin_key) {
        case Geometry_pin_key::float_value: set_output(0, Geometry_payload{.value = option.get_float()}); break;
        case Geometry_pin_key::int_value:   set_output(0, Geometry_payload{.value = option.get_int  ()}); break;
        case Geometry_pin_key::vec3_value:  set_output(0, Geometry_payload{.value = option.get_vec3 ()}); break;
        default:                            set_output(0, option); break;
    }
}

auto Switch_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {index_property, 0, get_selected_option()}
    });
}

void Switch_node::imgui()
{
    if (graph_input_row(get_input_pins()[0], "Index", m_index, get_selected_option(), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = static_cast<float>(c_option_count - 1)})) { mark_dirty(); }
    graph_text_line();
    ImGui::Text("Option: %d", get_selected_option());
}

void Switch_node::write_parameters(nlohmann::json& out) const
{
    out["index"] = m_index;
}

void Switch_node::read_parameters(const nlohmann::json& in)
{
    m_index = read_json_number(in, "index", m_index);
    mark_dirty();
}

}
