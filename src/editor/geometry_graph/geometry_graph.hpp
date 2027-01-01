#pragma once

#include "geometry_graph/mesh_reports.hpp"

#include "erhe_geometry/operation/csg/boolean_mode.hpp"
#include "erhe_graph/graph.hpp"

#include <cstddef>

namespace erhe::scene_renderer { class Mesh_memory; }

namespace editor {

class Geometry_graph_node;
class Render_geometries;
class Sdf_raymarch_renderer;

// Whether a run builds the node previews.
enum class Geometry_graph_previews : unsigned int { off = 0, built };

// What a run evaluates (doc/editor/geometry_nodes.md "Residency").
enum class Evaluation_scope : unsigned int {
    edits = 0, // dirty nodes, their dependents and the released inputs those need
    missing    // the same, and every released payload and missing preview
};

// Geometry node graph: erhe::graph::Graph with eager, dirty-flag driven
// evaluation. Geometry flows through nodes as
// std::shared_ptr<erhe::geometry::Geometry>; nodes that modify geometry
// allocate a new Geometry (no copy-on-write yet).
//
// Evaluation is incremental: only dirty nodes and their downstream
// dependents re-run; clean nodes keep their cached output payloads.
// Structural edits mark the affected nodes dirty at the edit site
// (Geometry_graph_window insert / erase / connect / disconnect).
class Geometry_graph : public erhe::graph::Graph
{
public:
    // Implements erhe::graph::Graph
    [[nodiscard]] auto are_keys_compatible(std::size_t source_key, std::size_t sink_key) const -> bool override;

    // Re-evaluates dirty nodes and their downstream dependents if any
    // node is dirty. Geometry operations are too expensive to run every
    // frame, so unlike Shader_graph this must only do work when
    // something changed.
    void evaluate_if_dirty();

    // Forces the next evaluation to re-run every node regardless of
    // per-node dirty state.
    void mark_dirty();

    // True when any node (or the whole graph) is marked dirty; drives
    // the background evaluation launched by Geometry_graph_window.
    [[nodiscard]] auto is_evaluation_needed() const -> bool;

    // Background evaluation support: the window moves the live graph's
    // forced-full request onto the shadow graph it is about to evaluate.
    // Returns whether a full re-evaluation was requested and clears the
    // request.
    [[nodiscard]] auto consume_forced_full() -> bool;
    [[nodiscard]] auto is_forced_full() const -> bool;

    // Houdini-style display / ghost designation (one node each, 0 = none).
    // The display node's geometry replaces the output node's wired input in
    // the bake; the ghost node's geometry is additionally baked as an
    // edge-lines-only scene mesh. Ids are node ids in the live graph; shadow
    // clones resolve them through get_log_id() (which mirrors the live id),
    // so the same id works in both graphs. The setters mark every
    // scene-output node dirty on change so the next background run re-bakes.
    void set_display_node_id(std::size_t id);
    void set_ghost_node_id  (std::size_t id);
    [[nodiscard]] auto get_display_node_id() const -> std::size_t;
    [[nodiscard]] auto get_ghost_node_id  () const -> std::size_t;

    // Raw designation copy for the background-evaluation snapshot: copies
    // the ids without touching any dirty flags (the snapshot's per-node
    // dirty flags are authoritative).
    void copy_display_designation_from(const Geometry_graph& source);

    // A designated node was erased: keep the id (undo of the erase restores
    // the same node object, self-healing the designation) but re-bake so the
    // scene falls back to the wired input meanwhile.
    void handle_designated_node_removed(std::size_t id);

    // Resolves a designation id against this graph's nodes via get_log_id()
    // (live nodes: own id; shadow clones: mirrored live id). Null when the
    // id is 0 or no longer present.
    [[nodiscard]] auto find_node_by_log_id(std::size_t id) const -> Geometry_graph_node*;

    // Per-node mesh preview support: when set (background-evaluation shadow
    // graphs only; configured by Geometry_graph_window::launch_evaluation
    // from Graph_mesh::get_node_previews_enabled), evaluate() builds a
    // fill-only preview primitive for every node it evaluates. Null (the
    // default) disables preview builds.
    void set_preview_mesh_memory(erhe::scene_renderer::Mesh_memory* mesh_memory);
    [[nodiscard]] auto get_preview_mesh_memory() const -> erhe::scene_renderer::Mesh_memory*;

    // Set on background-evaluation shadow graphs: the render geometries the previews and the output of the run share.
    void set_render_geometries(Render_geometries* render_geometries);
    [[nodiscard]] auto get_render_geometries() const -> Render_geometries*;
    void set_mesh_reports(Mesh_reports* mesh_reports); // set with the render geometries; unset: the graph has its own
    [[nodiscard]] auto get_mesh_reports() const -> Mesh_reports*;

    void set_evaluation_scope(Evaluation_scope scope);
    [[nodiscard]] auto get_evaluation_scope() const -> Evaluation_scope;

    // How the mesh booleans of the run go: repeatable when a node of the graph, or the graph around the group, needs it.
    void set_outer_boolean_mode(erhe::geometry::operation::Boolean_mode mode);
    [[nodiscard]] auto get_boolean_mode() const -> erhe::geometry::operation::Boolean_mode;

    // Verification hook (MCP debug_fail_geometry_graph_node): evaluate() throws at the node with this log id.
    void debug_fail_at_node(std::size_t log_id);

    // Runs the dirty and the restoring nodes with what depends on them; evaluate_if_dirty() checks for need first.
    void evaluate();

    // Set on background-evaluation shadow graphs: the run builds the raymarch programs of the
    // sources it emits (doc/editor/geometry_nodes.md "Node previews"). Null disables the builds.
    void set_sdf_raymarch_renderer(Sdf_raymarch_renderer* renderer);
    [[nodiscard]] auto get_sdf_raymarch_renderer() const -> Sdf_raymarch_renderer*;

private:
    // Before the nodes run: spreads dirtiness downstream, and marks as restoring the clean nodes whose
    // released output is needed.
    void plan_evaluation();
    void mark_scene_output_nodes_dirty();

    bool                               m_dirty{true};
    Evaluation_scope                   m_scope{Evaluation_scope::edits};
    erhe::geometry::operation::Boolean_mode m_outer_boolean_mode{erhe::geometry::operation::Boolean_mode::fast};
    erhe::geometry::operation::Boolean_mode m_boolean_mode      {erhe::geometry::operation::Boolean_mode::fast}; // of the run
    std::size_t                        m_display_node_id{0};
    std::size_t                        m_ghost_node_id{0};
    std::size_t                        m_debug_failing_node_id{0};
    erhe::scene_renderer::Mesh_memory* m_preview_mesh_memory{nullptr};
    Sdf_raymarch_renderer*             m_sdf_raymarch_renderer{nullptr};
    Render_geometries*                 m_render_geometries{nullptr};
    Mesh_reports*                      m_mesh_reports{nullptr};
    mutable Mesh_reports               m_own_mesh_reports;
};

}
