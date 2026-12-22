#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/texture_embedded_group.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_time_json.hpp"
#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"

#include "editor_log.hpp"
#include "graph_editor/graph_serialization.hpp"

#include <algorithm>
#include <memory>
#include <string>

namespace editor {

namespace {

// The embedded groups the nodes use and those they nest, each once, in node order.
void collect_node_groups(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::vector<std::shared_ptr<const Embedded_group>>& out)
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        const Texture_group_node* group_node = dynamic_cast<const Texture_group_node*>(node.get());
        if ((group_node != nullptr) && group_node->get_embedded_group()) {
            collect_embedded_group_closure(group_node->get_embedded_group(), out);
        }
    }
}

// The embedded descriptors the nodes use, then those the nodes' embedded groups name.
void collect_node_descriptors(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::vector<std::shared_ptr<const Embedded_descriptor>>& out)
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(node.get());
        if ((descriptor_node != nullptr) && descriptor_node->get_embedded_descriptor()) {
            out.push_back(descriptor_node->get_embedded_descriptor());
        }
    }
    std::vector<std::shared_ptr<const Embedded_group>> groups;
    collect_node_groups(nodes, groups);
    for (const std::shared_ptr<const Embedded_group>& group : groups) {
        for (const std::shared_ptr<const Embedded_group_descriptor>& descriptor : group->descriptors) {
            out.push_back(to_embedded_descriptor(descriptor));
        }
    }
}

} // namespace

auto write_embedded_descriptors_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json
{
    std::vector<std::shared_ptr<const Embedded_descriptor>> used;
    collect_node_descriptors(nodes, used);
    Embedded_descriptor_table table;
    for (const std::shared_ptr<const Embedded_descriptor>& embedded : used) {
        if (!table.add(embedded, out_refusal)) {
            return nlohmann::json{};
        }
    }
    nlohmann::json descriptors = nlohmann::json::array();
    for (const std::shared_ptr<const Embedded_descriptor>& embedded : table.get_entries()) {
        descriptors.push_back(embedded_descriptor_json(*embedded));
    }
    return descriptors;
}

auto write_embedded_groups_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json
{
    std::vector<std::shared_ptr<const Embedded_group>> used;
    collect_node_groups(nodes, used);
    Embedded_group_table table;
    for (const std::shared_ptr<const Embedded_group>& group : used) {
        if (!table.add(group, out_refusal)) {
            return nlohmann::json{};
        }
    }
    nlohmann::json groups = nlohmann::json::array();
    for (const std::shared_ptr<const Embedded_group>& group : table.get_entries()) {
        groups.push_back(embedded_group_json(*group));
    }
    return groups;
}

auto make_live_embedded_descriptors(
    const Graph_texture&             graph_texture,
    const Unused_embedded_descriptors unused,
    Embedded_descriptor_table&       out_table,
    std::string&                     out_refusal
) -> bool
{
    out_table = Embedded_descriptor_table{};
    std::vector<std::shared_ptr<const Embedded_descriptor>> used;
    collect_node_descriptors(graph_texture.nodes(), used);
    for (const std::shared_ptr<const Embedded_descriptor>& embedded : used) {
        if (!out_table.add(embedded, out_refusal)) {
            return false;
        }
    }
    if (unused == Unused_embedded_descriptors::keep) {
        for (const std::shared_ptr<const Embedded_descriptor>& entry : graph_texture.get_embedded_descriptors().get_entries()) {
            if (!out_table.find(entry->name)) {
                static_cast<void>(out_table.add(entry, out_refusal));
            }
        }
    }
    return true;
}

auto make_live_embedded_groups(
    const Graph_texture&              graph_texture,
    const Unused_embedded_descriptors unused,
    Embedded_group_table&             out_table,
    std::string&                      out_refusal
) -> bool
{
    out_table = Embedded_group_table{};
    std::vector<std::shared_ptr<const Embedded_group>> used;
    collect_node_groups(graph_texture.nodes(), used);
    for (const std::shared_ptr<const Embedded_group>& group : used) {
        if (!out_table.add(group, out_refusal)) {
            return false;
        }
    }
    if (unused == Unused_embedded_descriptors::keep) {
        for (const std::shared_ptr<const Embedded_group>& entry : graph_texture.get_embedded_groups().get_entries()) {
            if (!out_table.find(entry->name)) {
                static_cast<void>(out_table.add(entry, out_refusal));
            }
        }
    }
    return true;
}

auto write_graph_texture_graph(Graph_texture& graph_texture, std::string& out_refusal) -> nlohmann::json
{
    nlohmann::json root = write_graph_asset_json<Texture_graph_node>(graph_texture.nodes(), graph_texture.graph());
    if (!graph_texture.get_attribution().is_empty()) {
        root["attribution"] = graph_texture.get_attribution().to_json();
    }
    write_graph_time_json(root, graph_texture.get_time());
    nlohmann::json descriptors = write_embedded_descriptors_json(graph_texture.nodes(), out_refusal);
    if (descriptors.is_null()) {
        return nlohmann::json{};
    }
    if (!descriptors.empty()) {
        root["descriptors"] = std::move(descriptors);
    }
    nlohmann::json groups = write_embedded_groups_json(graph_texture.nodes(), out_refusal);
    if (groups.is_null()) {
        return nlohmann::json{};
    }
    if (!groups.empty()) {
        root["groups"] = std::move(groups);
    }
    return root;
}

auto read_graph_texture_graph(
    Graph_texture&        graph_texture,
    const nlohmann::json& root,
    App_context&          context,
    const Embedded_group* embedded_asset
) -> bool
{
    Embedded_descriptor_table embedded;
    Embedded_group_table      groups;
    if (const std::string refusal = read_embedded_tables(root, embedded_asset, embedded, groups); !refusal.empty()) {
        log_graph_editor->warn("Graph texture load: {}", refusal);
        return false;
    }
    if (const std::size_t count = count_instantiated_nodes(node_type_names(root), groups); count > texture_graph_max_instantiated_nodes) {
        log_graph_editor->warn("Graph texture load: its groups instantiate more than {} nodes", texture_graph_max_instantiated_nodes);
        return false;
    }
    const bool loaded = read_graph_asset_json<Graph_texture, Texture_graph, Texture_graph_node>(
        graph_texture, root, context, "Graph texture",
        [&embedded, &groups](App_context& node_context, const std::string& type_name, const nlohmann::json& parameters) {
            return make_saved_texture_graph_node(node_context, embedded, groups, type_name, parameters);
        },
        [](Texture_graph_node& node, const std::shared_ptr<Graph_texture>& owning) {
            node.set_owning_graph_texture(owning);
        }
    );
    if (loaded) {
        pair_texture_iteration_zones(graph_texture.nodes());
        graph_texture.set_attribution(Graph_attribution::from_json(root.value("attribution", nlohmann::json{})));
        graph_texture.set_time(read_graph_time_json(root));
        graph_texture.set_embedded_descriptors(std::move(embedded));
        graph_texture.set_embedded_groups(std::move(groups));
    }
    return loaded;
}

} // namespace editor
