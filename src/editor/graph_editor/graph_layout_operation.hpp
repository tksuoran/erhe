#pragma once

#include "graph_editor/graph_operations.hpp"
#include "operations/operation.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace editor {

class Graph_editor_node;

// The canvas layout of a node, as the graph saves it.
class Graph_node_layout
{
public:
    glm::vec2 position{0.0f};
    glm::vec2 size    {0.0f}; // requested, 0 is automatic
    float     pin_label_width{0.0f};
    int       input_pin_edge {0};
    int       output_pin_edge{0};

    [[nodiscard]] auto operator==(const Graph_node_layout& other) const -> bool = default;
};

[[nodiscard]] auto get_graph_node_layout(const Graph_editor_node& node) -> Graph_node_layout;

// Writes the layout of graph nodes and links to the graph, from which every
// window's canvas adopts it (doc/editor/graph_editor.md "Undo of the canvas layout").
class Graph_layout_operation : public Operation
{
public:
    class Node_change
    {
    public:
        std::shared_ptr<Graph_editor_node> node;
        Graph_node_layout                  before;
        Graph_node_layout                  after;
    };
    class Link_change
    {
    public:
        Graph_link_record<erhe::graph::Node> link; // a redo of the connection makes a new Link
        Graph_link_routing                   before;
        Graph_link_routing                   after;
    };

    Graph_layout_operation(std::vector<Node_change>&& nodes, std::vector<Link_change>&& links);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override;

private:
    std::vector<Node_change> m_nodes;
    std::vector<Link_change> m_links;
};

}
