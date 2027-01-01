#include "geometry_graph/nodes/shown_text_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <algorithm>

namespace editor {

auto Shown_text_node::get_shown() -> const Shown&
{
    Shown_state state{
        .graph_change_count = get_graph_change_count(),
        .dirty_mark_count   = get_dirty_mark_count(),
        .output_revision    = get_output_revision(),
        .is_released        = has_released_input() || has_released_output()
    };
    for (const erhe::graph::Pin& pin : get_input_pins()) {
        for (const erhe::graph::Link* const link : pin.get_links()) {
            state.dirty_mark_count += static_cast<const Geometry_graph_node*>(link->get_source()->get_owner_node())->get_dirty_mark_count();
        }
    }
    if (m_shown_state != state) {
        m_shown       = Shown{};
        m_shown_state = state;
        make_shown(m_shown);
    }
    return m_shown;
}

auto Shown_text_node::get_warnings() const -> std::vector<std::string>
{
    Shown shown;
    make_shown(shown);
    return shown.warnings;
}

auto Shown_text_node::tells_use_problem() -> bool
{
    return std::ranges::any_of(get_shown().warnings, [this](const std::string& warning) { return get_use_problem().ends_with(warning); });
}

void Shown_text_node::show_input_text(const std::size_t slot)
{
    graph_input_row(get_input_pins()[slot], get_shown().inputs[slot].c_str());
}

}
