#include "graph_editor/graph_layout_operation.hpp"

#include "graph_editor/graph_editor_node.hpp"

namespace editor {

namespace {

void set_layout(Graph_editor_node& node, const Graph_node_layout& layout)
{
    node.set_canvas_position(layout.position.x, layout.position.y);
    node.set_ui_size        (layout.size.x,     layout.size.y);
    node.set_pin_label_width(layout.pin_label_width);
    node.set_input_pin_edge (layout.input_pin_edge);
    node.set_output_pin_edge(layout.output_pin_edge);
}

void set_routing(const Graph_link_record<erhe::graph::Node>& record, const Graph_link_routing& routing)
{
    erhe::graph::Pin* source_pin = nullptr;
    erhe::graph::Pin* sink_pin   = nullptr;
    if (record.resolve("Graph layout", source_pin, sink_pin)) {
        set_graph_link_routing(source_pin, sink_pin, routing);
        if (Graph_editor_node* const node = dynamic_cast<Graph_editor_node*>(record.sink_node.get()); node != nullptr) {
            node->note_layout_changed();
        }
    }
}

} // anonymous namespace

auto get_graph_node_layout(const Graph_editor_node& node) -> Graph_node_layout
{
    return Graph_node_layout{
        .position        = glm::vec2{node.get_canvas_x(), node.get_canvas_y()},
        .size            = glm::vec2{node.get_ui_width(), node.get_ui_height()},
        .pin_label_width = node.get_pin_label_width(),
        .input_pin_edge  = node.get_input_pin_edge(),
        .output_pin_edge = node.get_output_pin_edge()
    };
}

Graph_layout_operation::Graph_layout_operation(std::vector<Node_change>&& nodes, std::vector<Link_change>&& links)
    : m_nodes{std::move(nodes)}
    , m_links{std::move(links)}
{
    set_description(
        (m_links.empty() && (m_nodes.size() == 1))
            ? fmt::format("Graph layout of node '{}'", m_nodes.front().node->get_name())
            : fmt::format("Graph layout of {} nodes and {} links", m_nodes.size(), m_links.size())
    );
}

void Graph_layout_operation::execute(App_context&)
{
    for (const Node_change& change : m_nodes) {
        set_layout(*change.node, change.after);
    }
    for (const Link_change& change : m_links) {
        set_routing(change.link, change.after);
    }
}

auto Graph_layout_operation::drop_edits(const Edit_filter& filter) -> Dropped_edits
{
    const std::size_t dropped_count =
        std::erase_if(m_nodes, [&filter](const Node_change& change) { return filter(*change.node); }) +
        std::erase_if(m_links, [&filter](const Link_change& change) { return filter(*change.link.sink_node); });
    return (dropped_count == 0) ? Dropped_edits::none : (m_nodes.empty() && m_links.empty()) ? Dropped_edits::all : Dropped_edits::some;
}

void Graph_layout_operation::undo(App_context&)
{
    for (const Node_change& change : m_nodes) {
        set_layout(*change.node, change.before);
    }
    for (const Link_change& change : m_links) {
        set_routing(change.link, change.before);
    }
}

}
