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
    std::vector<std::size_t>&                             out_node_ids
)
{
    out_node_ids.clear();
    if (filter.is_empty()) {
        return;
    }
    const auto is_found  = [&out_node_ids](const erhe::graph::Node& node) { return std::ranges::binary_search(out_node_ids, node.get_id()); };
    const auto is_linked = [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); };
    // An output of a shown kind that nothing takes is one to link, so its node stays.
    const auto leads_nowhere = [&](const erhe::graph::Pin& pin) {
        return filter.is_hidden(pin.get_key()) || (
            is_linked(pin) &&
            std::ranges::all_of(pin.get_links(), [&](const erhe::graph::Link* const link) {
                return is_link_hidden(*link, filter) || is_found(*link->get_sink()->get_owner_node());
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
            const erhe::graph::Node& node = *graph.get_nodes()[i];
            if (!is_found(node) && is_node_hidden(node) && can_hide(node)) {
                out_node_ids.insert(std::ranges::upper_bound(out_node_ids, node.get_id()), node.get_id());
                is_changed = true;
            }
        }
    }
}

auto Hidden_nodes::update(
    const erhe::graph::Graph* const                       graph,
    const Graph_pin_filter&                               filter,
    const std::function<bool(const erhe::graph::Node&)>&  can_hide
) -> bool
{
    const int           graph_id        = (graph != nullptr) ? graph->get_graph_id() : 0;
    const std::uint64_t change_count    = (graph != nullptr) ? graph->get_change_count() : 0;
    const std::uint64_t filter_revision = (graph != nullptr) ? filter.get_revision() : 0;
    if ((graph_id == m_graph_id) && (change_count == m_change_count) && (filter_revision == m_filter_revision)) {
        return false;
    }
    m_graph_id        = graph_id;
    m_change_count    = change_count;
    m_filter_revision = filter_revision;
    m_node_ids.clear();
    if (graph != nullptr) {
        find_hidden_nodes(*graph, filter, can_hide, m_node_ids);
    }
    return true;
}

auto Hidden_nodes::contains(const std::size_t node_id) const -> bool
{
    return std::ranges::binary_search(m_node_ids, node_id);
}

auto Hidden_nodes::get_ids() const -> const std::vector<std::size_t>&
{
    return m_node_ids;
}

} // namespace editor
