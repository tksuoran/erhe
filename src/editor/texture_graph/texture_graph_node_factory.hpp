#pragma once

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>

namespace editor {

class App_context;
class Embedded_descriptor_table;
class Embedded_group_table;
class Texture_graph_node;

// Creates a texture graph node from its factory type name (the names used by
// the toolbar, and later by graph serialization and the MCP add-node tool):
// uniform, perlin, voronoi, bricks, shape, blend, colorize, transform,
// brightness_contrast, normal_map.
//
// Mirrors make_geometry_graph_node. Every MVP node type is a
// Texture_descriptor_node wrapping the matching immutable descriptor, so this
// factory looks the descriptor up by name. Returns nullptr for an unknown type
// name; the factory type name is set on the created node.
[[nodiscard]] auto make_texture_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Texture_graph_node>;

// Same, resolving a type name in the graph's own descriptors, then its own groups, before the registered types.
[[nodiscard]] auto make_texture_graph_node(
    App_context&                     context,
    const Embedded_descriptor_table& embedded,
    const Embedded_group_table&      groups,
    const std::string&               type_name
) -> std::shared_ptr<Texture_graph_node>;

// Same, with the values a node of a saved graph has for parameters the file
// does not carry (a graph saved before the parameter existed); used by graph load.
// A saved library group whose type is no longer a library group loads as a failed group with its saved pins.
[[nodiscard]] auto make_saved_texture_graph_node(
    App_context&                     context,
    const Embedded_descriptor_table& embedded,
    const Embedded_group_table&      groups,
    const std::string&               type_name,
    const nlohmann::json&            saved_parameters
) -> std::shared_ptr<Texture_graph_node>;

} // namespace editor
