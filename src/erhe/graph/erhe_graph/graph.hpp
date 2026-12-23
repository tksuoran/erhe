#pragma once

#include "erhe_item/item.hpp"
#include "erhe_item/item_host.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graph {

class Node;
class Pin;
class Link;
class Graph;

[[nodiscard]] inline auto make_graph_id() -> int
{
    static std::atomic<int> counter{1};
    return counter++;
}

// How often the nodes, links and pins of a graph have changed. The graph and its nodes share it, as either may go first.
class Graph_change_count
{
public:
    std::uint64_t value{0};
};

class Graph : public erhe::Item_host
{
public:
    // Implements Item_host
    auto get_host_name() const -> const char* override;

    void register_node  (Node* node);
    void unregister_node(Node* node);
    auto connect        (Pin* source_pin, Pin* sink_pin) -> Link*;
    void disconnect     (Link* link);
    // Puts the link at that index among the links of its sink pin, here and in get_links().
    void set_sink_index (Link* link, std::size_t index);
    void sort           ();

    // True when linking source_pin to sink_pin would make the graph cyclic,
    // i.e. the source pin's node is already reachable from the sink pin's
    // node by following existing links downstream (a pin connected to its
    // own node included). connect() refuses such links; UI link gestures
    // can pre-query this to reject them visually before the drop.
    [[nodiscard]] auto would_create_cycle(const Pin* source_pin, const Pin* sink_pin) const -> bool;

    // Whether a source pin with source_key may link to a sink pin with
    // sink_key; connect() refuses other links. Default: equal keys.
    [[nodiscard]] virtual auto are_keys_compatible(std::size_t source_key, std::size_t sink_key) const -> bool;

    // Not 0, and never that of another graph, also not of one at the address of a destroyed graph.
    [[nodiscard]] auto get_graph_id() const -> int;
    // Advances with each node, link and pin that comes, goes or, a link at its sink pin, moves. With get_graph_id() it
    // tells whether what was derived from a graph is still of the graph as it is.
    [[nodiscard]] auto get_change_count() const -> std::uint64_t;
    [[nodiscard]] auto get_nodes() const -> const std::vector<Node*>&;
    [[nodiscard]] auto get_nodes()       -> std::vector<Node*>&;
    [[nodiscard]] auto get_links()       -> std::vector<std::unique_ptr<Link>>&;

    std::vector<Node*>                 m_nodes;
    std::vector<std::unique_ptr<Link>> m_links;
    bool                               m_is_sorted{false};

private:
    int                                 m_graph_id    {make_graph_id()};
    std::shared_ptr<Graph_change_count> m_change_count{std::make_shared<Graph_change_count>()};
};

} // namespace erhe::graph
