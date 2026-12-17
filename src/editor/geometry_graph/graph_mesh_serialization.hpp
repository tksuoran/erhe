#pragma once

#include "erhe_asset_store/key.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>

namespace editor {

class App_context;
class Graph_mesh;

// The authored graph JSON includes the evaluation inputs and canvas layout.
[[nodiscard]] auto write_graph_mesh_graph(Graph_mesh& graph_mesh) -> nlohmann::json;

// The key of a self-contained, single-output graph (doc/plans/geometry_graph/mesh_cache.md).
[[nodiscard]] auto make_graph_mesh_bake_key(Graph_mesh& graph_mesh) -> std::optional<erhe::asset_store::Key>;

// Rebuild graph_mesh's node graph from JSON produced by
// write_graph_mesh_graph (or the editor's file format). Clears any existing
// content first. Validates version, node types, pin slots and keys; a bad
// link is refused by the acyclic graph rather than accepted. Returns false
// (leaving the graph empty) on a structural error. Not undoable - for
// scene load only.
auto read_graph_mesh_graph(Graph_mesh& graph_mesh, const nlohmann::json& root, App_context& context) -> bool;

} // namespace editor
