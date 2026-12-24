#include "geometry_graph/nodes/compare_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/pin.hpp"

#include <imgui/imgui.h>
#include <utility>
#include <nlohmann/json.hpp>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr erhe::property::Enum_entry c_compare_operation_entries[] = {
    {"Less",             static_cast<int32_t>(Compare_node::Compare_operation::less)},
    {"Less or Equal",    static_cast<int32_t>(Compare_node::Compare_operation::less_or_equal)},
    {"Greater",          static_cast<int32_t>(Compare_node::Compare_operation::greater)},
    {"Greater or Equal", static_cast<int32_t>(Compare_node::Compare_operation::greater_or_equal)},
    {"Equal",            static_cast<int32_t>(Compare_node::Compare_operation::equal)},
    {"Not Equal",        static_cast<int32_t>(Compare_node::Compare_operation::not_equal)},
};
const erhe::property::Enum_info c_compare_operation_enum_info{"Compare_operation", c_compare_operation_entries};

} // anonymous namespace

auto Compare_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Compare_node");
    return s_id;
}

auto Compare_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<Compare_node::Compare_operation> Compare_node::operation_property = Property<Compare_node::Compare_operation>::register_member(
    "operation", Compare_node::property_owner_type(), c_compare_operation_enum_info, &Compare_node::m_operation,
    Property_metadata{
        .flags = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui    = Property_ui{.group = "Parameters", .label = "Operation"}
    },
    mark_node_dirty
);

const Property<float> Compare_node::a_property = Property<float>::register_member(
    "a", Compare_node::property_owner_type(), &Compare_node::m_a,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.step = 0.01f, .group = "Parameters", .label = "A"}
    },
    mark_node_dirty
);

const Property<float> Compare_node::b_property = Property<float>::register_member(
    "b", Compare_node::property_owner_type(), &Compare_node::m_b,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.step = 0.01f, .group = "Parameters", .label = "B"}
    },
    mark_node_dirty
);

Compare_node::Compare_node()
    : Geometry_graph_node{"Compare"}
{
    make_input_pin(Geometry_pin_key::float_value, "A");
    make_input_pin(Geometry_pin_key::float_value, "B");
    make_output_pin(Geometry_pin_key::bool_value, "out");
}

void Compare_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float a = get_input(0).get_float(m_a);
    const float b = get_input(1).get_float(m_b);

    bool result = false;
    switch (m_operation) {
        case Compare_operation::less:             result = (a <  b); break;
        case Compare_operation::less_or_equal:    result = (a <= b); break;
        case Compare_operation::greater:          result = (a >  b); break;
        case Compare_operation::greater_or_equal: result = (a >= b); break;
        case Compare_operation::equal:            result = (a == b); break;
        case Compare_operation::not_equal:        result = (a != b); break;
    }
    set_output(0, Geometry_payload{.value = result});
}

auto Compare_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {a_property, 0, get_input(0).get_float(m_a)},
        {b_property, 1, get_input(1).get_float(m_b)}
    });
}

void Compare_node::imgui()
{
    const char* operation_names[] = { "Less", "Less or Equal", "Greater", "Greater or Equal", "Equal", "Not Equal" };
    int operation = static_cast<int>(m_operation);
    graph_parameter_row("Operation");
    if (imgui_enum_combo("operation", operation, operation_names, IM_ARRAYSIZE(operation_names), content_scale())) {
        m_operation = static_cast<Compare_operation>(operation);
        mark_dirty();
    }
    for (const auto& [slot, constant] : {std::pair<std::size_t, float*>{0, &m_a}, std::pair<std::size_t, float*>{1, &m_b}}) {
        const erhe::graph::Pin& pin   = get_input_pins()[slot];
        const float             value = get_input(slot).get_float(*constant);
        if (graph_input_row(pin, constant, pin.get_links().empty() ? nullptr : &value, 1)) { mark_dirty(); }
    }
    graph_text_line();
    ImGui::TextUnformatted(get_output(0).get_bool() ? "= true" : "= false");
}

void Compare_node::write_parameters(nlohmann::json& out) const
{
    out["operation"] = static_cast<int>(m_operation);
    out["a"]         = m_a;
    out["b"]         = m_b;
}

void Compare_node::read_parameters(const nlohmann::json& in)
{
    m_operation = read_enum_index(in, "operation", m_operation, Compare_operation::not_equal);
    m_a         = read_json_number(in, "a", m_a);
    m_b         = read_json_number(in, "b", m_b);
    mark_dirty();
}

}
