#include "texture_graph/texture_graph.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_target_size.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_payload.hpp"
#include "editor_log.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

namespace editor {

namespace {

// The nodes of a graph and its subgraphs as the size resolution sees them; a group node has no vertex.
class Target_size_vertices
{
public:
    std::vector<Texture_graph_node*>                           nodes;
    std::vector<Target_size_vertex>                            vertices;
    std::unordered_map<const erhe::graph::Node*, std::size_t>  indices;

    void add_nodes(const std::vector<erhe::graph::Node*>& graph_nodes)
    {
        for (erhe::graph::Node* graph_node : graph_nodes) {
            Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
            if (node == nullptr) {
                continue;
            }
            if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node); group != nullptr) {
                if (group->get_subgraph()) {
                    add_nodes(group->get_subgraph()->graph().get_nodes());
                }
                continue;
            }
            Target_size_vertex vertex{};
            if (const Target_size* target_size = node->get_target_size(); target_size != nullptr) {
                vertex.role  = (target_size->get_mode() == Target_size_mode::relative) ? Target_size_role::relative : Target_size_role::fixed;
                vertex.size  = target_size->get_size();
                vertex.scale = target_size->get_scale();
            } else if (node->is_bake_output() && (node->get_enclosing_group() == nullptr)) { // an output inside a group renders nothing
                vertex.role = Target_size_role::fixed;
                vertex.size = node->render_target_size();
            }
            indices.emplace(node, vertices.size());
            nodes.push_back(node);
            vertices.push_back(std::move(vertex));
        }
    }

    void add_links()
    {
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            for (const erhe::graph::Pin& pin : nodes[i]->get_output_pins()) {
                add_consumers(vertices[i], pin);
            }
            // What enters a group's output node leaves the group at the pin of that node.
            const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(nodes[i]->get_enclosing_group());
            if (group != nullptr) {
                const std::vector<Texture_group_output_node*>& output_nodes = group->get_output_nodes();
                const std::vector<Texture_group_output_node*>::const_iterator found = std::find(output_nodes.begin(), output_nodes.end(), nodes[i]);
                if (found != output_nodes.end()) {
                    add_consumers(vertices[i], group->get_output_pins().at(static_cast<std::size_t>(found - output_nodes.begin())));
                }
            }
            if (const Texture_iterate_end_node* zone = dynamic_cast<const Texture_iterate_end_node*>(nodes[i]); zone != nullptr) {
                const std::shared_ptr<Texture_iterate_begin_node> begin = zone->get_begin();
                if (const std::unordered_map<const erhe::graph::Node*, std::size_t>::const_iterator found = indices.find(begin.get()); found != indices.end()) {
                    vertices[i].loop_begin = found->second;
                }
            }
        }
    }

private:
    void add_consumers(Target_size_vertex& vertex, const erhe::graph::Pin& output_pin)
    {
        for (const erhe::graph::Link* link : output_pin.get_links()) {
            const erhe::graph::Node* sink = link->get_sink()->get_owner_node();
            // What enters a group is read through the input node of that pin.
            if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(sink); group != nullptr) {
                const std::vector<Texture_group_input_node*>& input_nodes = group->get_input_nodes();
                const std::size_t                             slot        = link->get_sink()->get_slot();
                sink = (slot < input_nodes.size()) ? input_nodes[slot] : nullptr;
            }
            if (const std::unordered_map<const erhe::graph::Node*, std::size_t>::const_iterator found = indices.find(sink); found != indices.end()) {
                vertex.consumers.push_back(found->second);
            }
        }
    }
};

} // anonymous namespace

void Texture_graph::mark_dirty()
{
    m_dirty = true;
}

auto Texture_graph::consume_forced_full() -> bool
{
    const bool forced_full = m_dirty;
    m_dirty = false;
    return forced_full;
}

auto Texture_graph::is_evaluation_needed() const -> bool
{
    // erhe::graph::Graph clears m_is_sorted at each node and link change, and only evaluation sorts.
    if (m_dirty || m_target_sizes_pending || !m_is_sorted) {
        return true;
    }
    for (erhe::graph::Node* node : m_nodes) {
        const Texture_graph_node* texture_graph_node = dynamic_cast<const Texture_graph_node*>(node);
        if ((texture_graph_node != nullptr) && texture_graph_node->is_dirty()) {
            return true;
        }
    }
    return false;
}

auto Texture_graph::are_keys_compatible(const std::size_t source_key, const std::size_t sink_key) const -> bool
{
    if (is_value_pin_key(source_key) && is_value_pin_key(sink_key)) {
        return erhe::texgen::is_link_compatible(pin_key_to_value_type(source_key), pin_key_to_value_type(sink_key));
    }
    return source_key == sink_key;
}

void Texture_graph::evaluate_if_dirty()
{
    if (!is_evaluation_needed()) {
        return;
    }
    const bool resolve = m_target_sizes_pending || !m_is_sorted;
    m_target_sizes_pending = false;
    sort();
    if (resolve) {
        resolve_target_sizes(); // before the evaluation, which takes the nodes it marks dirty
    }
    evaluate_nodes();
}

void Texture_graph::evaluate_subgraph_if_dirty()
{
    if (!is_evaluation_needed()) {
        return;
    }
    m_target_sizes_pending = false;
    sort();
    evaluate_nodes();
}

void Texture_graph::request_target_sizes()
{
    m_target_sizes_pending = true;
}

void Texture_graph::resolve_target_sizes()
{
    Target_size_vertices graph;
    graph.add_nodes(m_nodes);
    const bool any_relative = std::any_of(
        graph.vertices.begin(), graph.vertices.end(),
        [](const Target_size_vertex& vertex) -> bool { return vertex.role == Target_size_role::relative; }
    );
    if (!any_relative) {
        return;
    }
    graph.add_links();
    resolve_relative_sizes(graph.vertices);
    for (std::size_t i = 0, end = graph.nodes.size(); i < end; ++i) {
        const int size = graph.vertices[i].size;
        if ((graph.vertices[i].role != Target_size_role::relative) || (size == graph.nodes[i]->render_target_size())) {
            continue;
        }
        log_graph_editor->trace("Texture graph: '{}' {} resolves to {}", graph.nodes[i]->get_name(), graph.nodes[i]->get_id(), size);
        graph.nodes[i]->get_target_size()->set_resolved_size(size);
        graph.nodes[i]->mark_dirty();
    }
}

void Texture_graph::evaluate_nodes()
{
    const bool evaluate_all = m_dirty;
    for (erhe::graph::Node* node : m_nodes) {
        Texture_graph_node* texture_graph_node = dynamic_cast<Texture_graph_node*>(node);
        if (texture_graph_node == nullptr) {
            continue;
        }
        if (evaluate_all) {
            texture_graph_node->mark_dirty();
        }
        if (!texture_graph_node->is_dirty()) {
            continue; // clean node keeps its cached output payloads
        }
        log_graph_editor->trace("Texture_graph: evaluating node '{}' {}", texture_graph_node->get_name(), texture_graph_node->get_id());
        texture_graph_node->evaluate(*this);
        texture_graph_node->clear_dirty();
        // Nodes are visited in topological order, so marking link sinks dirty
        // here reaches every downstream node in this same pass.
        for (erhe::graph::Pin& pin : texture_graph_node->get_output_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                Texture_graph_node* sink_node = dynamic_cast<Texture_graph_node*>(link->get_sink()->get_owner_node());
                if (sink_node != nullptr) {
                    sink_node->mark_dirty();
                }
            }
        }
    }
    m_dirty = false;
}

} // namespace editor
