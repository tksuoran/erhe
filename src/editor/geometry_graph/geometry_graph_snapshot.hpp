#pragma once

#include <cstddef>
#include <memory>
#include <vector>

namespace editor {

class App_context;
class Geometry_graph;
class Geometry_graph_node;

// The copies an evaluation run works on (doc/editor/geometry_nodes.md "Evaluation run"). Main thread.

// Fills the empty shadow graph with a clone of each live node, in the order of live_nodes and at every
// group nesting level, and takes the live dirty state. An entry stays null for a type no factory makes.
void make_evaluation_snapshot(
    App_context&                                             context,
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes,
    Geometry_graph&                                          live_graph,
    Geometry_graph&                                          shadow_graph,
    std::vector<std::shared_ptr<Geometry_graph_node>>&       shadow_nodes
);

// The live node the shadow was made from; null when it left live_nodes since. index is the shadow's.
[[nodiscard]] auto find_live_node(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes,
    std::size_t                                              index,
    const Geometry_graph_node&                               shadow_node
) -> Geometry_graph_node*;

// Moves payloads and evaluation state to the live node, the subgraph of a group included. False when the
// live node is no longer what the shadow was made from: it keeps its state and is dirty.
[[nodiscard]] auto take_evaluation_results(Geometry_graph_node& live_node, Geometry_graph_node& shadow_node) -> bool;

} // namespace editor
