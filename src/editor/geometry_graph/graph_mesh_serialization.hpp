#pragma once

#include "erhe_asset_store/key.hpp"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace editor {

class App_context;
class Embedded_group_table;
class Geometry_graph_node;
class Graph_mesh;

// The authored graph JSON includes the evaluation inputs and canvas layout.
// Null with out_refusal when two embedded groups differ under one name.
[[nodiscard]] auto write_graph_mesh_graph(Graph_mesh& graph_mesh, std::string& out_refusal) -> nlohmann::json;

// The graph JSON "groups" array: the embedded groups the nodes use and the groups those nest, each once.
// Null with out_refusal when two of them differ under one name.
[[nodiscard]] auto write_geometry_groups_json(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json;

enum class Entered_geometry_groups : unsigned int
{
    exclude = 0,
    include // also the entries the nodes of an entered group name, which its own entry may not name yet
};

// The table of the embedded groups the nodes use and those they nest, in node order; returns the refusal, else empty.
[[nodiscard]] auto collect_geometry_groups(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    Entered_geometry_groups                                  entered,
    Embedded_group_table&                                    out_table
) -> std::string;

enum class Unused_geometry_groups : unsigned int
{
    keep, // the graph's entries no live node uses follow the live ones
    drop
};

// The embedded groups the graph's live nodes use, with the groups they nest and those of entered groups; a live node's entry wins over the
// graph's of the same name. Returns the refusal when two live nodes disagree on one name, else empty.
[[nodiscard]] auto make_live_geometry_groups(const Graph_mesh& graph_mesh, Unused_geometry_groups unused, Embedded_group_table& out_table) -> std::string;

// Captures the key fields and the geometry that the evaluation worker will read.
class Graph_mesh_bake_inputs
{
public:
    Graph_mesh_bake_inputs();
    [[nodiscard]] auto fields() -> erhe::asset_store::Key_builder&;
    void add_geometry(const std::shared_ptr<const erhe::geometry::Geometry>& geometry);
    [[nodiscard]] auto finish() -> std::optional<erhe::asset_store::Key>;

private:
    erhe::asset_store::Key_builder m_builder;
    std::vector<std::shared_ptr<const erhe::geometry::Geometry>> m_geometries;
};

[[nodiscard]] auto is_self_contained_graph_mesh_node(const Geometry_graph_node& node) -> bool;

// Main thread after preparing live input captures (doc/editor/geometry_graph_mesh.md).
[[nodiscard]] auto capture_graph_mesh_bake_inputs(Graph_mesh& graph_mesh) -> std::optional<Graph_mesh_bake_inputs>;

// What the nodes of one graph level add besides their parameters; false: the graph has no key.
[[nodiscard]] auto append_node_bake_inputs(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, Graph_mesh_bake_inputs& inputs) -> bool;

// Rebuild graph_mesh's node graph from JSON produced by
// write_graph_mesh_graph (or the editor's file format). Clears any existing
// content first. Validates version, node types, pin slots and keys; a bad
// link is refused by the acyclic graph rather than accepted. The graph's group
// table becomes that of the JSON; a refused table fails the load. Returns false
// (leaving the graph empty) on a structural error. Not undoable - for
// scene load only.
auto read_graph_mesh_graph(Graph_mesh& graph_mesh, const nlohmann::json& root, App_context& context) -> bool;

} // namespace editor
