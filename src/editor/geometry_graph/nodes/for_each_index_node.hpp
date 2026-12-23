#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

namespace editor {

// In a group that runs once per index: the index of the run, from 0, and the count (doc/editor/geometry_nodes.md "For each part").
class For_each_index_node : public Geometry_graph_node
{
public:
    For_each_index_node();

    // By the group, on the thread that evaluates it.
    void set_index(int index, int count);
    [[nodiscard]] auto is_count_read() const -> bool; // something is linked to it

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    void take_evaluation_state   (const Geometry_graph_node& from) override;

private:
    int m_index{0};
    int m_count{1}; // 0 of 1 in a group that runs once
};

}
