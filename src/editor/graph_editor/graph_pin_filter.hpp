#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace erhe::graph {
    class Graph;
    class Link;
    class Node;
}

namespace editor {

// The kinds of pins, by key, that one canvas does not show (doc/editor/graph_editor.md "Pin kinds").
class Graph_pin_filter
{
public:
    [[nodiscard]] auto is_hidden      (std::size_t key) const -> bool;
    [[nodiscard]] auto is_empty       () const -> bool;
    [[nodiscard]] auto get_hidden_keys() const -> const std::vector<std::size_t>&;
    // Advances with each change; 0: nothing was ever hidden.
    [[nodiscard]] auto get_revision   () const -> std::uint64_t;

    void hide    (std::size_t key);
    void show    (std::size_t key);
    void show_all();

private:
    std::vector<std::size_t> m_hidden_keys;
    std::uint64_t            m_revision{0};
};

// Whether an end of the link is a pin that is not shown.
[[nodiscard]] auto is_link_hidden(const erhe::graph::Link& link, const Graph_pin_filter& filter) -> bool;

// The nodes that go with the pins: a node that has links and none that is shown leads on from it. That is one whose outputs
// are all hidden or linked to hidden nodes alone, and one without outputs whose links are all hidden. can_hide has the last word.
// Gives their item ids, sorted; the capacity of the list is kept.
void find_hidden_nodes(
    const erhe::graph::Graph&                             graph,
    const Graph_pin_filter&                               filter,
    const std::function<bool(const erhe::graph::Node&)>&  can_hide,
    std::vector<std::size_t>&                             out_node_ids
);

// The hidden nodes of the graph a canvas shows. It holds ids, which no later node gets, so a deleted node leaves nothing behind.
class Hidden_nodes
{
public:
    // Finds them again when the graph or the filter has changed since, and tells whether it did; a null graph has none.
    auto update(
        const erhe::graph::Graph*                             graph,
        const Graph_pin_filter&                               filter,
        const std::function<bool(const erhe::graph::Node&)>&  can_hide
    ) -> bool;

    [[nodiscard]] auto contains(std::size_t node_id) const -> bool;
    [[nodiscard]] auto get_ids () const -> const std::vector<std::size_t>&; // sorted

private:
    std::vector<std::size_t> m_node_ids;
    int                      m_graph_id       {0}; // 0: of no graph
    std::uint64_t            m_change_count   {0};
    std::uint64_t            m_filter_revision{0};
};

} // namespace editor
