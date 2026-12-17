#pragma once

#include "erhe_asset_store/key.hpp"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace editor {

class App_context;
class Geometry_graph_node;
class Graph_mesh;
class Group_node;

// The authored graph JSON includes the evaluation inputs and canvas layout.
[[nodiscard]] auto write_graph_mesh_graph(Graph_mesh& graph_mesh) -> nlohmann::json;

// Captures the key fields and the geometry that the evaluation worker will read.
class Graph_mesh_bake_inputs
{
public:
    Graph_mesh_bake_inputs();
    [[nodiscard]] auto fields() -> erhe::asset_store::Key_builder&;
    void add_geometry(const std::shared_ptr<const erhe::geometry::Geometry>& geometry);
    void add_group(const std::shared_ptr<Group_node>& group);
    [[nodiscard]] auto finish() -> std::optional<erhe::asset_store::Key>;

private:
    erhe::asset_store::Key_builder m_builder;
    std::vector<std::shared_ptr<const erhe::geometry::Geometry>> m_geometries;
    std::vector<std::shared_ptr<Group_node>> m_groups;
};

[[nodiscard]] auto is_self_contained_graph_mesh_node(const Geometry_graph_node& node) -> bool;

// Main thread after preparing live input captures (doc/plans/geometry_graph/mesh_cache.md).
[[nodiscard]] auto capture_graph_mesh_bake_inputs(
    Graph_mesh& graph_mesh,
    std::span<const std::shared_ptr<Geometry_graph_node>> shadow_nodes = {}
) -> std::optional<Graph_mesh_bake_inputs>;

// Rebuild graph_mesh's node graph from JSON produced by
// write_graph_mesh_graph (or the editor's file format). Clears any existing
// content first. Validates version, node types, pin slots and keys; a bad
// link is refused by the acyclic graph rather than accepted. Returns false
// (leaving the graph empty) on a structural error. Not undoable - for
// scene load only.
auto read_graph_mesh_graph(Graph_mesh& graph_mesh, const nlohmann::json& root, App_context& context) -> bool;

} // namespace editor
