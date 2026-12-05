#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"

#include "graph_editor/graph_serialization.hpp"

#include <memory>

namespace editor {

auto write_graph_texture_graph(Graph_texture& graph_texture) -> nlohmann::json
{
    return write_graph_asset_json<Texture_graph_node>(graph_texture.nodes(), graph_texture.graph());
}

auto read_graph_texture_graph(Graph_texture& graph_texture, const nlohmann::json& root, App_context& context) -> bool
{
    const bool loaded = read_graph_asset_json<Graph_texture, Texture_graph, Texture_graph_node>(
        graph_texture, root, context, "Graph texture",
        [](App_context& node_context, const std::string& type_name, const nlohmann::json& parameters) {
            return make_saved_texture_graph_node(node_context, type_name, parameters);
        },
        [](Texture_graph_node& node, const std::shared_ptr<Graph_texture>& owning) {
            node.set_owning_graph_texture(owning);
        }
    );
    if (loaded) {
        pair_texture_iteration_zones(graph_texture.nodes());
    }
    return loaded;
}

} // namespace editor
