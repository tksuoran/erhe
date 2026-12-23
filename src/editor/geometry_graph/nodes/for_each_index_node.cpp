#include "geometry_graph/nodes/for_each_index_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_graph/pin.hpp"

#include <imgui/imgui.h>

namespace editor {

namespace {

constexpr std::size_t c_index_slot = 0;
constexpr std::size_t c_count_slot = 1;

} // anonymous namespace

For_each_index_node::For_each_index_node()
    : Geometry_graph_node{"For Each Index"}
{
    make_output_pin(Geometry_pin_key::int_value, "index");
    make_output_pin(Geometry_pin_key::int_value, "count");
}

void For_each_index_node::set_index(const int index, const int count)
{
    if ((index != m_index) || (count != m_count)) {
        m_index = index;
        m_count = count;
        mark_dirty();
    }
}

auto For_each_index_node::is_count_read() const -> bool
{
    return !get_output_pins()[c_count_slot].get_links().empty();
}

void For_each_index_node::evaluate(Geometry_graph&)
{
    set_output(c_index_slot, Geometry_payload{.value = m_index});
    set_output(c_count_slot, Geometry_payload{.value = m_count});
}

void For_each_index_node::imgui()
{
    graph_parameter_row("index");
    graph_line_pin(get_output_pins()[c_index_slot]);
    ImGui::Text("%d", m_index);
    ImGui::SetItemTooltip("%s", "From 0; what shows is of the last run");
    graph_parameter_row("count");
    graph_line_pin(get_output_pins()[c_count_slot]);
    ImGui::Text("%d", m_count);
}

void For_each_index_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    take_evaluation_state(live_node);
}

void For_each_index_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_index = static_cast<const For_each_index_node&>(from).m_index;
    m_count = static_cast<const For_each_index_node&>(from).m_count;
}

}
