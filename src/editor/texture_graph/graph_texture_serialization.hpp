#pragma once

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Embedded_descriptor_table;
class Embedded_group;
class Embedded_group_table;
class Graph_texture;
class Texture_graph_node;

// The graph JSON "descriptors" array: the embedded descriptors the nodes and their embedded groups use, each once.
// Null with out_refusal when two of them differ under one name.
[[nodiscard]] auto write_embedded_descriptors_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json;

// The graph JSON "groups" array: the embedded groups the nodes use and the groups those nest, each once.
// Null with out_refusal when two of them differ under one name.
[[nodiscard]] auto write_embedded_groups_json(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json;

enum class Unused_embedded_descriptors : unsigned int
{
    keep, // the graph's entries no live node uses follow the live ones
    drop
};

// The descriptors the graph's live nodes use, which win over a graph entry of the same name (an undo
// can bring back a node whose descriptor the table no longer holds). False with a refusal when two
// live nodes disagree on one name.
[[nodiscard]] auto make_live_embedded_descriptors(
    const Graph_texture&             graph_texture,
    Unused_embedded_descriptors      unused,
    Embedded_descriptor_table&       out_table,
    std::string&                     out_refusal
) -> bool;

// The embedded groups the graph's live nodes use, with the groups they nest; as make_live_embedded_descriptors().
[[nodiscard]] auto make_live_embedded_groups(
    const Graph_texture&             graph_texture,
    Unused_embedded_descriptors      unused,
    Embedded_group_table&            out_table,
    std::string&                     out_refusal
) -> bool;

// Serialize a Graph_texture's node graph to JSON (texture-graph v1 format:
// nodes with factory type + parameters, links by node index + pin slot). Canvas
// positions are not included (they live in the editor window's ax::NodeEditor
// context, not the asset); a scene-loaded graph lays its nodes out on the spawn
// grid when first opened. Used by scene serialization to persist a Graph_texture.
// Null with out_refusal when two embedded entries differ under one name.
[[nodiscard]] auto write_graph_texture_graph(Graph_texture& graph_texture, std::string& out_refusal) -> nlohmann::json;

// Rebuild graph_texture's node graph from JSON produced by
// write_graph_texture_graph (or the editor's file format), replacing its
// content; the graph's embedded descriptors and groups become those of the JSON. The asset of an
// embedded group (embedded_asset) resolves its nodes in the entries the group names. Validates version, node types, pin slots and keys; a bad link
// is refused by the acyclic graph rather than accepted. Returns false, leaving
// the graph as it was, on a structural error or a refused table. Not undoable - for scene load only.
auto read_graph_texture_graph(
    Graph_texture&        graph_texture,
    const nlohmann::json& root,
    App_context&          context,
    const Embedded_group* embedded_asset = nullptr
) -> bool;

} // namespace editor
