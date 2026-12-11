#pragma once

#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/texture_group_document.hpp"
#include "app_message.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "operations/operation.hpp"

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ImVec2;

namespace erhe {
    class Item_base;
}
namespace erhe::graph {
    class Graph;
    class Pin;
}
namespace erhe::graphics {
    class Block_compressor;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}
namespace ax::NodeEditor {
    class EditorContext;
}

namespace editor {

class App_context;
class Bake_compression_report;
class Embedded_group;
class Graph_texture;
class Texture_graph_node;

enum class Texture_program_wake : unsigned int
{
    none          = 0,
    waiting_nodes = 1 // a program arrived: the nodes waiting for one render again
};

// What a save did to one group node that uses the saved asset.
class Texture_group_reload_result
{
public:
    std::string graph{};   // the Graph_texture holding the group node
    std::size_t node_id{0};
    std::string error{};   // empty when the node reloaded; else it keeps its previous asset
};

// ImGui window hosting the texture node graph editor.
//
// Mirrors Geometry_graph_window's structure - toolbar, ax::NodeEditor canvas,
// link creation and node / link deletion, selection integration - but with the
// cheap synchronous evaluation of Texture_graph (no background shadow-clone
// engine): update() runs the dirty-flag evaluation once per frame from the
// editor main loop, window visible or not, so composition stays current even
// when the window is hidden.
//
// This is the Phase 3 Step 1 foundation: the canvas, add-node / connect /
// disconnect primitives, and synchronous evaluation. The concrete node set,
// preview / output rendering, serialization, undo/redo and the MCP surface are
// added in later steps; the edit methods below are structured so those bolt on
// the way they do for the geometry graph.
class Texture_graph_window : public Graph_editor_window_base
{
public:
    // title / ini_label default to the primary singleton's values (instance
    // slot 1); the Editor_windows manager passes slot-based values for the
    // extra "Open Editor" instances (issues #252, #265).
    Texture_graph_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        std::string_view             title     = "Texture Graph",
        std::string_view             ini_label = "Texture_graph_window 1"
    );
    ~Texture_graph_window() noexcept override;

    // Implements Imgui_window. Renders the ax::NodeEditor canvas only; the
    // node palette lives in the companion Graph_editor_palette_window
    // (see controls_imgui()) so the two can be laid out independently.
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

    // Renders the edited-asset header ("Editing: <name>" / empty-state hint,
    // Reseed all) and the searchable node palette. Called by the companion
    // palette window, not from this window's imgui(). Kept here because it
    // operates on this window's graph state and must stay outside the
    // ax::NodeEditor canvas Begin/End.
    void controls_imgui() override;

    // Runs the synchronous dirty-flag evaluation. Called once per frame from
    // the editor main loop (see editor.cpp) so the graph stays evaluated even
    // when the window is not visible.
    void update();

    // Undoable edits: each creates an Operation and executes it through the
    // operation stack. Used by the toolbar / canvas gestures (and, from Step 5,
    // the in-editor MCP server). position is the canvas-space position for the
    // new node; nullptr uses the auto-advancing spawn grid.
    auto add_node_of_type(const std::string& type_name, const ImVec2* position = nullptr) -> Texture_graph_node*;
    void remove_node     (const std::shared_ptr<Texture_graph_node>& node);
    auto connect         (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    void disconnect      (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin);

    // Undoable parameter change: applies the (possibly partial) parameter
    // object through read_parameters() and records before / after state in a
    // Texture_graph_parameter_operation.
    // A refused change (a live edit is open) is applied back; out_refusal names the reason.
    [[nodiscard]] auto set_node_parameters(const std::shared_ptr<Texture_graph_node>& node, const nlohmann::json& parameters, std::string& out_refusal) -> Operation_outcome;

    // Undoable arity change of a generic node (Texture_graph_arity_operation); refused for a node
    // that is not generic, an arity outside 1 to its largest, or no target graph.
    [[nodiscard]] auto set_node_arity(const std::shared_ptr<Texture_graph_node>& node, std::size_t arity, std::string& out_refusal) -> Operation_outcome;

    // Sets / clears the explicit target Graph_texture this window edits
    // (issue #252). Stored as a weak_ptr so a deleted asset clears the
    // target automatically. Passing null clears the target (empty state).
    void set_target(const std::shared_ptr<Graph_texture>& graph_texture);
    [[nodiscard]] auto get_target() -> std::shared_ptr<Graph_texture>;

    // The graph currently being edited: the resolved target Graph_texture
    // asset, or null when the target is unset / expired - the window then
    // shows an empty state and edits refuse. Resolved from the weak_ptr
    // target on every access (update() / imgui() / MCP). MCP and the canvas
    // gestures operate on this one.
    [[nodiscard]] auto get_current_graph_texture() -> const std::shared_ptr<Graph_texture>&;

    // Empty when the target is unset / expired.
    [[nodiscard]] auto get_nodes() const -> const std::vector<std::shared_ptr<Texture_graph_node>>&;

    // The shared render-to-texture helper. Created lazily on first use (the part
    // ctor must not touch App_context, so the graphics device is not available
    // during construction). Returns nullptr only when no graphics device exists.
    // Used by the in-editor MCP server's texture_graph_export_png tool.
    [[nodiscard]] auto get_renderer() -> Texture_renderer*;

    // Main thread, after the bakes were submitted (doc/editor/graph_texture.md "Compressed bakes"); sets report.error on failure.
    void compress_graph_texture(Graph_texture& graph_texture, Bake_compression_report& report);

    // Whether a Graph_texture of an open scene has a bake pending (Graph_texture::has_pending_bake()).
    [[nodiscard]] auto has_pending_bakes() const -> bool;

    // The editor's compressor (App_context::block_compressor); null without a graphics device.
    [[nodiscard]] auto get_block_compressor() -> erhe::graphics::Block_compressor*;
    // The renderer's compile tasks whose programs are not installed yet; a term of get_async_status.
    [[nodiscard]] auto get_pending_program_count() const -> std::size_t;
    // Iteration zones whose run continued in the last rendered frame; a term of get_async_status.
    [[nodiscard]] auto get_iteration_run_count() const -> std::size_t;

    // Shows the window, brings it to the front of its dock tab and sets the
    // node-editor zoom immediately (no animation). Drives the
    // texture_graph_set_view MCP tool, so in-node widget scaling can be
    // verified headlessly. Mirrors Geometry_graph_window::set_node_editor_zoom;
    // the two windows own their own EditorContext, so this is not on the
    // shared Graph_editor_window_base.
    void set_node_editor_zoom(float zoom);

    // Assigns every seeded node a fresh deterministic seed (each an individually
    // undoable parameter change). Bound to the palette "Reseed all" button.
    void reseed_all();

    // The target Graph Texture's time row: live writes during a drag, one undoable operation at its end.
    void graph_time_imgui();

    // Non-undoable primitives, targeting a specific Graph_texture so undo/redo
    // stays correct even if the selection changes between an edit and its undo
    // (the operations bind the graph they were created for). Called by the
    // graph operations and by scene load.
    void insert_node    (Graph_texture& graph_texture, const std::shared_ptr<Texture_graph_node>& node);
    void erase_node     (Graph_texture& graph_texture, const std::shared_ptr<Texture_graph_node>& node);
    auto connect_pins   (Graph_texture& graph_texture, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    auto disconnect_pins(Graph_texture& graph_texture, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    // Implements Graph_editor_window_base: canvas node positions / sizes live
    // in the ax::NodeEditor context keyed by node id, so they are
    // graph-independent (no Graph_texture argument); selected nodes are the
    // canvas selection (issue #252 - not the global selection).
    [[nodiscard]] auto get_node_position(const Graph_editor_node& node) -> ImVec2 override;
    void set_node_position(Graph_editor_node& node, const ImVec2& position) override;
    [[nodiscard]] auto get_node_size(const Graph_editor_node& node) -> ImVec2 override;
    [[nodiscard]] auto get_node_editor() -> ax::NodeEditor::EditorContext* override { return m_node_editor.get(); }
    void collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out) override;
    [[nodiscard]] auto find_graph_editor_node(std::size_t node_id) -> std::shared_ptr<Graph_editor_node> override;

    // Canvas selection setter: clears the ax::NodeEditor selection and
    // selects the given node ids (empty = just clear). A node must have
    // been drawn at least once (the editor context creates canvas nodes on
    // first draw). Used by the in-editor MCP server to drive the Node
    // Properties window headlessly.
    void select_canvas_nodes(const std::vector<std::size_t>& node_ids);

    // The canvas clipboard (Ctrl+C, Ctrl+V) for MCP texture_graph_clipboard; paste returns the new node ids.
    void copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);
    [[nodiscard]] auto paste_clipboard_nodes(const ImVec2& position) -> std::vector<std::size_t>;

    // Replaces a group node of the current graph by its inner nodes, links and parameter values as one undo
    // step (doc/editor/texture_graph.md "Groups", Ungroup); returns the reason of a refusal, empty on success.
    [[nodiscard]] auto ungroup_node(std::size_t node_id, std::vector<std::size_t>& out_node_ids) -> std::string;

    // Group asset editing (doc/editor/texture_graph.md "Groups"): while a group
    // asset is open the window edits it instead of the scene's Graph_texture.
    void new_group_asset  ();
    void close_group_asset();
    // Each returns the reason of a refusal, empty on success.
    [[nodiscard]] auto open_group_asset(const std::string& path) -> std::string;
    // Opens the asset of a group node of the current graph: its file, or its entry of the owning Graph Texture's table.
    [[nodiscard]] auto open_group_asset_of_node(std::size_t node_id) -> std::string;
    [[nodiscard]] auto open_embedded_group_asset(const std::shared_ptr<Graph_texture>& owner, const std::shared_ptr<const Embedded_group>& entry) -> std::string;
    // Writes the open asset to path, or with an empty path to its own place (its file, or the owning table for an
    // embedded asset), then reloads the group nodes that use it. A path makes an embedded asset that file's.
    [[nodiscard]] auto save_group_asset(const std::string& path) -> std::string;
    // The Graph Texture owning the open embedded asset; null for a file asset or none.
    [[nodiscard]] auto get_group_document_owner() const -> std::shared_ptr<Graph_texture>;
    // Adds a linked parameter for the node's parameter, or a target to the linked parameter named into.
    [[nodiscard]] auto expose_parameter(std::size_t node_id, const std::string& parameter, const std::string& into) -> std::string;
    // Adds the node parameter's current value to a configuration of a configuration parameter.
    [[nodiscard]] auto add_configuration_value(std::size_t node_id, const std::string& parameter, const std::string& into, std::size_t configuration) -> std::string;
    // Adds a configuration parameter with one empty configuration.
    [[nodiscard]] auto new_configuration_parameter() -> std::string;
    // Undoable replacement of the open asset's parameter list.
    void set_group_parameters(std::vector<Texture_group_document_parameter>&& parameters);
    [[nodiscard]] auto get_group_document     () const -> const std::shared_ptr<Texture_group_document>&;
    [[nodiscard]] auto get_last_reload_results() const -> const std::vector<Texture_group_reload_result>&;

private:
    void group_toolbar_imgui();
    void group_panel_imgui  ();
    // Returns true when it replaced the parameter list (the caller stops iterating it).
    [[nodiscard]] auto group_parameter_imgui(std::size_t index) -> bool;
    // A text field whose edit is reported once, when it is deactivated after an edit.
    [[nodiscard]] auto panel_text_edit(const char* label, const std::string& value, std::string& out_value) -> bool;
    [[nodiscard]] auto unique_group_parameter_name(const std::string& base) const -> std::string;
    void show_group_file_dialog(Texture_group_file_action action);
    void on_group_file_chosen(const Texture_group_file_chosen_message& message);
    void reload_group_instances(Graph_texture& graph_texture, const nlohmann::json& root, const std::string& asset_key);
    [[nodiscard]] auto save_embedded_group_asset() -> std::string;
    // After a rebuild of graph_texture's tables from its live nodes: the open embedded document's graph takes the owner's entries again.
    void keep_owner_tables(const Graph_texture& graph_texture);
    // Implements Graph_editor_window_base: expose / configuration items, and opening a group node's asset.
    void node_context_menu_extra_items(std::size_t node_id) override;
    [[nodiscard]] auto describe_graph_location() -> std::string override;

    auto make_node       (const std::string& type_name) -> std::shared_ptr<Texture_graph_node>;
    // Implements Graph_editor_window_base: fills the palette from the texture
    // descriptor registry, and spawns a chosen type through the factory + an
    // undoable insert.
    void build_palette   () override;
    void add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position) override;
    // One compound undo entry for the whole batch (see the base declaration).
    void add_nodes_from_palette(const std::vector<std::string>& type_names) override;
    // Adds the "Add all" item to the canvas background context menu.
    void background_context_menu_extra_items() override;
    // Implements the Graph_editor_window_base clipboard hooks (Cut / Copy /
    // Paste / Duplicate in the canvas context menus and shortcuts).
    [[nodiscard]] auto clipboard_kind() const -> const char* override;
    void write_clipboard_extras(nlohmann::json& root, const std::vector<std::shared_ptr<Graph_editor_node>>& nodes) override;
    [[nodiscard]] auto get_current_graph() -> erhe::graph::Graph* override;
    auto paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t> override;
    void remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, std::span<erhe::graph::Link* const> links) override;
    // Adds the other node of each iteration zone that has one node in nodes.
    void complete_node_set(std::vector<std::shared_ptr<Graph_editor_node>>& nodes) override;
    // Appends a paired iterate_begin and iterate_end, not yet in a graph.
    void make_iteration_zone(std::vector<std::shared_ptr<Texture_graph_node>>& out);
    // The palette's "Iterate": both nodes in one undo step; returns the iterate_end.
    auto add_iteration_zone(Graph_texture& graph_texture, const ImVec2* position) -> Texture_graph_node*;
    // Issue #252: the target-item selector row drawn at the top of the
    // window. Drag-drop a Graph_texture asset onto it, pick from the popup,
    // or clear it. Bound to m_target.
    void target_selector_imgui();
    void handle_link_create();
    void handle_deletions();

    // Canvas position for the next newly created node: a grid that advances
    // with every add_node_of_type(), so new nodes do not all stack at (0, 0).
    auto next_node_spawn_position() -> ImVec2;

    // Evaluates a graph texture's dirty subtrees and renders the products
    // (preview thumbnails, output bakes) of nodes whose composition changed this
    // frame. Main thread, records into the frame command buffer. Cheap in steady
    // state (no dirty nodes -> no work). update() runs this for the current graph
    // and every Graph_texture in every scene's content library, so a graph a
    // material samples stays baked even when it is not the selected one.
    void evaluate_and_render(Graph_texture& graph_texture, Texture_program_wake wake);

    // Resolves the weak_ptr target into m_graph_texture (locks it, or null
    // when unset / expired). Resets the spawn grid when the resolved target
    // changes. Replaces the old selection-scanning refresh.
    void resolve_target();

    // Accessors to the currently-edited asset's state. Callers must have
    // checked get_current_graph_texture() for null (empty state) first.
    [[nodiscard]] auto graph() -> Texture_graph&;
    [[nodiscard]] auto mutable_nodes() -> std::vector<std::shared_ptr<Texture_graph_node>>&;

    App_context&                                     m_app_context;
    // The explicit target this window edits (issue #252). weak_ptr so a
    // deleted asset clears the target automatically. Bound to the target
    // selector widget and set via set_target().
    std::weak_ptr<Graph_texture>                     m_target;
    // The resolved target: m_target.lock(), refreshed by resolve_target()
    // on every access. Null when the target is unset / expired (empty state).
    std::shared_ptr<Graph_texture>                   m_graph_texture;
    std::unique_ptr<Texture_renderer>                m_renderer;
    std::uint64_t                                    m_woken_program_generation{0};
    std::size_t                                      m_iteration_run_count{0};
    std::optional<float>                             m_time_edit_before; // the time when the row's edit began
    std::unique_ptr<ax::NodeEditor::EditorContext>   m_node_editor;
    // One-shot "bring this window to the front of its dock tab" request, set by
    // set_node_editor_zoom() so a headless zoom capture actually shows the graph.
    bool                                             m_focus_requested{false};
    int                                              m_spawn_count{0};
    // Reused scratch for the target selector's picker (cleared + refilled each frame).
    std::vector<std::shared_ptr<erhe::Item_base>>    m_target_candidates;
    std::shared_ptr<Texture_group_document>          m_group_document;
    std::string                                      m_group_path_edit;
    std::string                                      m_group_status;
    std::vector<Texture_group_reload_result>         m_reload_results;
    std::vector<std::string>                         m_context_parameter_keys; // scratch for the node context menu
    std::vector<const char*>                         m_combo_items_scratch;
    unsigned int                                     m_panel_edit_id{0}; // ImGuiID of the panel text field being edited
    std::string                                      m_panel_edit_text;
    std::string                                      m_panel_edit_scratch;
    bool                                             m_file_chosen_subscribed{false};
    erhe::message_bus::Subscription<Texture_group_file_chosen_message> m_file_chosen_subscription;
};

} // namespace editor
