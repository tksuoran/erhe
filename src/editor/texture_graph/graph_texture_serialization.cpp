#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"

#include "editor_log.hpp"
#include "graph_editor/graph_serialization.hpp"

#include <algorithm>
#include <memory>
#include <string>

namespace editor {

auto write_embedded_descriptors_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes) -> nlohmann::json
{
    nlohmann::json descriptors = nlohmann::json::array();
    std::vector<const Embedded_descriptor*> written;
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(node.get());
        if ((descriptor_node == nullptr) || !descriptor_node->get_embedded_descriptor()) {
            continue;
        }
        const Embedded_descriptor* embedded = descriptor_node->get_embedded_descriptor().get();
        if (std::find(written.begin(), written.end(), embedded) != written.end()) {
            continue;
        }
        written.push_back(embedded);
        descriptors.push_back(embedded_descriptor_json(*embedded));
    }
    return descriptors;
}

auto make_live_embedded_descriptors(
    const Graph_texture&             graph_texture,
    const Unused_embedded_descriptors unused,
    Embedded_descriptor_table&       out_table,
    std::string&                     out_refusal
) -> bool
{
    out_table = Embedded_descriptor_table{};
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(node.get());
        if ((descriptor_node == nullptr) || !descriptor_node->get_embedded_descriptor()) {
            continue;
        }
        if (!out_table.add(descriptor_node->get_embedded_descriptor(), out_refusal)) {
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

auto write_graph_texture_graph(Graph_texture& graph_texture) -> nlohmann::json
{
    nlohmann::json root = write_graph_asset_json<Texture_graph_node>(graph_texture.nodes(), graph_texture.graph());
    if (!graph_texture.get_attribution().is_empty()) {
        root["attribution"] = graph_texture.get_attribution().to_json();
    }
    nlohmann::json descriptors = write_embedded_descriptors_json(graph_texture.nodes());
    if (!descriptors.empty()) {
        root["descriptors"] = std::move(descriptors);
    }
    return root;
}

auto read_graph_texture_graph(Graph_texture& graph_texture, const nlohmann::json& root, App_context& context) -> bool
{
    Embedded_descriptor_table embedded;
    if (root.is_object() && root.contains("descriptors")) {
        const std::string refusal = embedded.read_json(root["descriptors"]);
        if (!refusal.empty()) {
            log_graph_editor->warn("Graph texture load: {}", refusal);
            return false;
        }
    }
    const bool loaded = read_graph_asset_json<Graph_texture, Texture_graph, Texture_graph_node>(
        graph_texture, root, context, "Graph texture",
        [&embedded](App_context& node_context, const std::string& type_name, const nlohmann::json& parameters) {
            return make_saved_texture_graph_node(node_context, embedded, type_name, parameters);
        },
        [](Texture_graph_node& node, const std::shared_ptr<Graph_texture>& owning) {
            node.set_owning_graph_texture(owning);
        }
    );
    if (loaded) {
        pair_texture_iteration_zones(graph_texture.nodes());
        graph_texture.set_attribution(Graph_attribution::from_json(root.value("attribution", nlohmann::json{})));
        graph_texture.set_embedded_descriptors(std::move(embedded));
    }
    return loaded;
}

} // namespace editor
