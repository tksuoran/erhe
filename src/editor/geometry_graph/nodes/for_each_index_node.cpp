#include "geometry_graph/nodes/for_each_index_node.hpp"

#include "geometry_graph/nodes/group_nodes.hpp"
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
    const Group_node* const group     = dynamic_cast<const Group_node*>(get_enclosing_group());
    const bool              has_index = (group == nullptr) || (group->get_run_count() > 0);
    graph_parameter_row("index");
    graph_line_pin(get_output_pins()[c_index_slot]);
    if (has_index) {
        ImGui::Text("%d", m_index);
    } else {
        ImGui::TextUnformatted("-");
    }
    ImGui::SetItemTooltip("%s", "Counts from 0 to count - 1. The group shows its last index, or the one that fails; - when it runs none");
    graph_parameter_row("count");
    graph_line_pin(get_output_pins()[c_count_slot]);
    ImGui::Text("%d", has_index ? m_count : 0);
}

void For_each_index_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_index = static_cast<const For_each_index_node&>(from).m_index;
    m_count = static_cast<const For_each_index_node&>(from).m_count;
}

}
