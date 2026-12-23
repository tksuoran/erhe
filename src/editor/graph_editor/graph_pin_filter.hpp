#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_set>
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

using Graph_node_set = std::unordered_set<const erhe::graph::Node*>;

// Whether an end of the link is a pin that is not shown.
[[nodiscard]] auto is_link_hidden(const erhe::graph::Link& link, const Graph_pin_filter& filter) -> bool;

// The nodes that go with the pins: a node that has links and none that is shown leads on from it. That is one whose outputs
// are all hidden or linked to hidden nodes alone, and one without outputs whose links are all hidden. can_hide has the last word.
void find_hidden_nodes(
    const erhe::graph::Graph&                             graph,
    const Graph_pin_filter&                               filter,
    const std::function<bool(const erhe::graph::Node&)>&  can_hide,
    Graph_node_set&                                       out_nodes
);

} // namespace editor
