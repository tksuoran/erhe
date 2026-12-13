#pragma once

#include "erhe_graph/graph.hpp"

namespace editor {

// Texture node graph: erhe::graph::Graph with eager, dirty-flag driven,
// synchronous evaluation.
//
// Unlike the geometry graph, texture evaluation is cheap - each node only
// records how it composes into GLSL (the heavy shader compile / render happens
// at sinks during the editor frame), so there is no async shadow-clone engine
// here (doc/editor/texture_graph.md decision 8). evaluate_if_dirty() runs
// directly on the live graph.
//
// Relative target sizes (doc/editor/texture_graph.md "Buffer node") are resolved
// before an evaluation, and only after a node, a link or a size changed.
//
// Evaluation is incremental: only dirty nodes and their downstream dependents
// re-run; clean nodes keep their cached output payloads. Structural edits mark
// the affected nodes dirty at the edit site (Texture_graph_window insert /
// erase / connect / disconnect).
class Texture_graph : public erhe::graph::Graph
{
public:
    // Re-evaluates dirty nodes and their downstream dependents if any node is
    // dirty.
    void evaluate_if_dirty();

    // The same for a group's subgraph, whose target sizes the outermost graph resolves.
    void evaluate_subgraph_if_dirty();

    // The next evaluation resolves the target sizes again. Node and link changes of this graph
    // request it by themselves; Texture_graph_node::request_target_sizes() forwards the others.
    void request_target_sizes();

    // Forces the next evaluation to re-run every node regardless of per-node
    // dirty state.
    void mark_dirty();

    // True when any node (or the whole graph) is marked dirty, or target sizes are to be resolved.
    [[nodiscard]] auto is_evaluation_needed() const -> bool;

    // Returns whether a full re-evaluation was requested and clears the
    // request (kept for parity with the geometry graph and for serialization
    // load, which forces a full pass).
    [[nodiscard]] auto consume_forced_full() -> bool;

    // Any two of grayscale / rgb / rgba link; the composer converts at the
    // sink input (doc/editor/texture_graph.md "Pin types and conversions").
    [[nodiscard]] auto are_keys_compatible(std::size_t source_key, std::size_t sink_key) const -> bool override;

private:
    void evaluate_nodes();

    // Sets the size of every relative target here and in the subgraphs; one that changes is marked dirty.
    void resolve_target_sizes();

    bool m_dirty               {true};
    bool m_target_sizes_pending{true};
};

} // namespace editor
