#include "graph_editor/graph_pin_filter.hpp"

#include "erhe_graph/graph.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_graph/pin.hpp"

#include <algorithm>

namespace editor {

auto Graph_pin_filter::is_hidden(const std::size_t key) const -> bool
{
    return std::ranges::find(m_hidden_keys, key) != m_hidden_keys.end();
}

auto Graph_pin_filter::is_empty() const -> bool
{
    return m_hidden_keys.empty();
}

auto Graph_pin_filter::get_hidden_keys() const -> const std::vector<std::size_t>&
{
    return m_hidden_keys;
}

auto Graph_pin_filter::get_revision() const -> std::uint64_t
{
    return m_revision;
}

void Graph_pin_filter::hide(const std::size_t key)
{
    if (!is_hidden(key)) {
        m_hidden_keys.push_back(key);
        ++m_revision;
    }
}

void Graph_pin_filter::show(const std::size_t key)
{
    if (std::erase(m_hidden_keys, key) > 0) {
        ++m_revision;
    }
}

void Graph_pin_filter::show_all()
{
    if (!m_hidden_keys.empty()) {
        m_hidden_keys.clear();
        ++m_revision;
    }
}

auto is_link_hidden(const erhe::graph::Link& link, const Graph_pin_filter& filter) -> bool
{
    return filter.is_hidden(link.get_source()->get_key()) || filter.is_hidden(link.get_sink()->get_key());
}

void find_hidden_nodes(
    const erhe::graph::Graph&                             graph,
    const Graph_pin_filter&                               filter,
    const std::function<bool(const erhe::graph::Node&)>&  can_hide,
    Graph_node_set&                                       out_nodes
)
{
    out_nodes.clear();
    if (filter.is_empty()) {
        return;
    }
    const auto is_linked = [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); };
    // An output of a shown kind that nothing takes is one to link, so its node stays.
    const auto leads_nowhere = [&](const erhe::graph::Pin& pin) {
        return filter.is_hidden(pin.get_key()) || (
            is_linked(pin) &&
            std::ranges::all_of(pin.get_links(), [&](const erhe::graph::Link* const link) {
                return is_link_hidden(*link, filter) || out_nodes.contains(link->get_sink()->get_owner_node());
            })
        );
    };
    const auto has_hidden_links_only = [&](const erhe::graph::Pin& pin) {
        return std::ranges::all_of(pin.get_links(), [&](const erhe::graph::Link* const link) { return is_link_hidden(*link, filter); });
    };
    const auto is_node_hidden = [&](const erhe::graph::Node& node) {
        const bool has_links = std::ranges::any_of(node.get_input_pins(), is_linked) || std::ranges::any_of(node.get_output_pins(), is_linked);
        return has_links && (
            node.get_output_pins().empty()
                ? std::ranges::all_of(node.get_input_pins(),  has_hidden_links_only)
                : std::ranges::all_of(node.get_output_pins(), leads_nowhere)
        );
    };
    // Sinks first, as a sorted graph has them last: one pass finds all, and another that nothing is left.
    for (bool is_changed = true; is_changed; ) {
        is_changed = false;
        for (std::size_t i = graph.get_nodes().size(); i-- > 0; ) {
            const erhe::graph::Node* const node = graph.get_nodes()[i];
            if (!out_nodes.contains(node) && is_node_hidden(*node) && can_hide(*node)) {
                out_nodes.insert(node);
                is_changed = true;
            }
        }
    }
}

} // namespace editor
