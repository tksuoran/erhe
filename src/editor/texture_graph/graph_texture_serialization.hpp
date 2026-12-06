#pragma once

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <vector>

namespace editor {

class App_context;
class Graph_texture;
class Texture_graph_node;

// The graph JSON "descriptors" array: the embedded descriptors the nodes use, each once.
[[nodiscard]] auto write_embedded_descriptors_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes) -> nlohmann::json;

// Serialize a Graph_texture's node graph to JSON (texture-graph v1 format:
// nodes with factory type + parameters, links by node index + pin slot). Canvas
// positions are not included (they live in the editor window's ax::NodeEditor
// context, not the asset); a scene-loaded graph lays its nodes out on the spawn
// grid when first opened. Used by scene serialization to persist a Graph_texture.
[[nodiscard]] auto write_graph_texture_graph(Graph_texture& graph_texture) -> nlohmann::json;

// Rebuild graph_texture's node graph from JSON produced by
// write_graph_texture_graph (or the editor's file format). Clears any existing
// content first; the graph's embedded descriptors become those of the JSON. Validates version, node types, pin slots and keys; a bad link
// is refused by the acyclic graph rather than accepted. Returns false (leaving
// the graph empty) on a structural error. Not undoable - for scene load only.
auto read_graph_texture_graph(Graph_texture& graph_texture, const nlohmann::json& root, App_context& context) -> bool;

} // namespace editor
