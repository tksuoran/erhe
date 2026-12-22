#pragma once

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/render_geometries.hpp"
#include "editor_item_bits.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "operations/operation.hpp"

#include "config/generated/preview_edge_lines_config.hpp"
#include "erhe_asset_store/key.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <nlohmann/json_fwd.hpp>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct ImVec2;

namespace erhe::asset_store { class Asset_store; }

namespace erhe {
    class Hierarchy;
    class Item_base;
}
namespace erhe::graph {
    class Graph;
    class Pin;
}
namespace erhe::scene {
    class Xformable; using Node = Xformable;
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
class Geometry_graph_level;
class Geometry_graph_node;
class Geometry_node_replacement;
class Graph_mesh;
class Group_node;
class Geometry_group_file_chosen_message;
class Scene_root;
class Sdf_raymarch_renderer;

// What a group node offers in its context menu (doc/editor/geometry_nodes.md "Groups").
enum class Geometry_group_action : unsigned int
{
    enter = 0,
    embed,
    make_unique,
    update_interface,
    ungroup
};

enum class Evaluation_state : int
{
    idle,      // no run in flight and no graph needs evaluation
    in_flight, // a run is on a worker
    held       // a scene plays: no run starts or finishes until none does
};

// ImGui window hosting the geometry node graph editor.
//
// Follows the Graph_window (shader graph) pattern: toolbar for creating
// nodes, ax::NodeEditor canvas rendering all nodes, link creation and
// node / link deletion handling, selection integration.
//
// The window does not own THE graph: geometry graphs only live in
// Graph_mesh content-library assets, and the window edits an explicit
// target Graph_mesh (issue #252) set via set_target() - by "Open Editor"
// on the asset, by the target selector at the top of the window, or by
// the MCP graph-create tools. When the target is unset (or the asset was
// deleted - the target is a weak_ptr, so it clears itself) the window
// shows an empty state. The window no longer tracks the global selection,
// so selecting a canvas node does not risk deleting the whole asset.
//
// Evaluation runs in the background so a heavy chain does not freeze the
// UI: update_evaluation() (called once per frame from the editor main
// loop, window visible or not) picks one graph that needs evaluation
// (any Graph_mesh asset in any scene), snapshots it into
// a shadow clone - factory-built nodes with the same parameters, links,
// cached output payloads and dirty flags - and evaluates the shadow on a
// tf::Executor worker. The worker never touches live nodes, so the
// canvas, undo / redo and the MCP mutations stay fully interactive
// during evaluation; when the worker finishes, the payloads (and the
// output nodes' evaluated scene products) are copied back on the main
// thread. At most one run is in flight at a time; edits made while a
// run is in flight simply re-mark nodes dirty and trigger the next run.
class Geometry_graph_window : public Graph_editor_window_base
{
public:
    // title / ini_label default to the primary singleton's values (instance
    // slot 1); the Editor_windows manager passes slot-based values for the
    // extra "Open Editor" instances (issues #252, #265).
    Geometry_graph_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        std::string_view             title     = "Geometry Graph",
        std::string_view             ini_label = "Geometry_graph_window 1"
    );
    ~Geometry_graph_window() noexcept override;

    // Implements Imgui_window. Renders the ax::NodeEditor canvas only; the
    // node palette lives in the companion Graph_editor_palette_window
    // (see controls_imgui()) so the two can be laid out independently.
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;
    void hidden() override;

    // Renders the edited-asset header ("Editing: <name>" / empty-state hint)
    // and the node-creation palette, plus the background-evaluation status
    // line. Called by the companion palette window, not from this window's
    // imgui().
    void controls_imgui() override;

    // Undoable edits: each creates an Operation and executes it through
    // the operation stack. Used by the toolbar / canvas gestures and the
    // in-editor MCP server. All target the current graph (see
    // get_current_graph_mesh()).
    // Type names: box, sphere, torus, cone, disc, brush, scene_mesh,
    // subdivide, conway_<operator> (plus legacy "conway"), transform,
    // triangulate, normalize, reverse, repair, distribute, instance,
    // realize, join, boolean, float, integer, vector, math, passthrough,
    // output, group_input, group_output, group, or the name of an embedded group of the graph
    // (see make_geometry_graph_node()). position is the canvas-space position for
    // the new node; nullptr uses the auto-advancing spawn grid.
    auto add_node_of_type(const std::string& type_name, const ImVec2* position = nullptr) -> Geometry_graph_node*;
    auto add_node_of_type(const std::string& type_name, const ImVec2* position, std::string& out_refusal) -> Geometry_graph_node*;
    // Adds an instance of a group asset, as an entry of the graph's group table named name (empty: by its content hash).
    // groups (null: none) is a graph JSON "groups" array holding the entries the asset names. Null with out_refusal.
    auto add_group       (const nlohmann::json& asset, const std::string& name, const nlohmann::json& groups, std::string& out_refusal) -> std::shared_ptr<Geometry_graph_node>;
    // Makes a file instance one of an entry of its own graph: the definition it works with, and the entries that
    // nests, join the graph's table under content names. One undo entry; false with out_refusal.
    auto embed_group     (const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool;
    // Gives the instance a copy of its group: as Embed, and as an entry with a label of its own.
    auto make_group_unique(const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool;
    // An outdated instance takes its group as it is now; the links that kept it from that go. One undo entry.
    auto update_group_interface(const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool;
    // Moves the nodes of the shown level to a new group, and puts an instance of it in their place. label may be empty;
    // out_left_out are the nodes that stay. One undo entry; null with out_refusal.
    auto group_nodes(
        const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
        const std::string&                                       label,
        std::vector<std::size_t>&                                out_left_out,
        std::string&                                             out_refusal
    ) -> std::shared_ptr<Geometry_graph_node>;
    // Puts the nodes of the instance's group in its place. One undo entry; false with out_refusal.
    auto ungroup_node(const std::shared_ptr<Geometry_graph_node>& node, std::vector<std::size_t>& out_node_ids, std::string& out_refusal) -> bool;
    auto group_selected_items() -> bool override;
    // The action as the user asks for it: each window that shows the node tells a refusal.
    void run_group_action(const std::shared_ptr<Group_node>& node, Geometry_group_action action);
    // Writes the shown group with its unsaved edits to another file; the entered instance stays what it is.
    auto save_group_as(const std::string& path, std::vector<Geometry_group_reload_result>& out_results) -> std::string;
    void note_groups_changed(); // the palette lists the groups again
    [[nodiscard]] auto shows_node(const Geometry_graph_node& node) -> bool;
    // Entered groups (doc/editor/geometry_nodes.md "Entered groups"): the window edits the live subgraph of a group
    // node of the level it shows. The three return the refusal, else empty.
    auto enter_group(const std::shared_ptr<Geometry_graph_node>& node) -> std::string;
    // Saves the levels above depth and leaves them; a refusal stops at the level it is about. Depth 0: the Graph Mesh.
    auto leave_groups(std::size_t depth) -> std::string;
    auto save_group() -> std::string; // of the shown level, with the groups entered through it
    auto discard_group() -> std::string; // the unsaved edits of the shown level and the groups in it, as one undo entry; leaves the level
    // For a window or target that goes: leaves every level, a refused one with its edits kept on the group.
    void leave_all_groups();
    // The groups the window is in, outermost first; cleared and filled.
    void get_entered_groups(std::vector<std::shared_ptr<Group_node>>& out_groups);
    [[nodiscard]] auto is_in_group(const Group_node& group) const -> bool;
    // What the window shows and its edits change; null without a target.
    [[nodiscard]] auto get_level() -> const std::shared_ptr<Geometry_graph_level>&;
    void remove_node     (const std::shared_ptr<Geometry_graph_node>& node);
    auto connect         (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    void disconnect      (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin);

    // Undoable parameter change: applies the (possibly partial) parameter
    // object through read_parameters() and records before / after state
    // in a Geometry_graph_parameter_operation. Used by the MCP
    // geometry_graph_set_parameter tool.
    // A refused change (a live edit is open) is applied back; out_refusal names the reason.
    [[nodiscard]] auto set_node_parameters(const std::shared_ptr<Geometry_graph_node>& node, const nlohmann::json& parameters, std::string& out_refusal) -> Operation_outcome;

    // The canvas clipboard (Ctrl+C, Ctrl+V) for MCP geometry_graph_clipboard; paste returns the new node ids.
    void copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);
    auto paste_clipboard_nodes  (const ImVec2& position) -> std::vector<std::size_t>;

    // Show the window (so it renders for a screenshot) and set the node
    // editor's zoom immediately (view scale; > 1 zooms in). Deterministic
    // headless zoom-quality knob used by the #251 verification harness.
    void set_node_editor_zoom(float zoom);

    // Sets the editor-global "Show node previews" setting
    // (Editor_settings_config::graph_node_previews.enabled; persistent, on
    // by default). Turning previews ON builds those of the shown graphs. Used by the checkbox in controls_imgui and the MCP
    // geometry_graph_set_node_previews tool.
    void set_node_previews_enabled(bool enabled);

    // Canvas selection setter: clears the ax::NodeEditor selection and
    // selects the given node ids (empty = just clear). A node must have
    // been drawn at least once (the editor context creates canvas nodes on
    // first draw). Used by the in-editor MCP server to drive the Node
    // Properties window headlessly.
    void select_canvas_nodes(const std::vector<std::size_t>& node_ids);

    // Sets / clears the explicit target Graph_mesh this window edits
    // (issue #252). Stored as a weak_ptr so a deleted asset clears the
    // target automatically. Passing null clears the target (empty state).
    enum class Target_change : unsigned int {
        save_edits = 0, // the entered groups are left first
        removed         // the old target goes from its scene: the edits of group files are written without an undo step
    };
    void set_target(const std::shared_ptr<Graph_mesh>& graph_mesh, Target_change change = Target_change::save_edits);
    [[nodiscard]] auto get_target() -> std::shared_ptr<Graph_mesh>;

    // The graph currently being edited: the resolved target Graph_mesh
    // asset, or null when the target is unset / expired - the window then
    // shows an empty state and edits refuse. Resolved from the weak_ptr
    // target on every access so an MCP mutation arriving before the
    // frame's update still targets the live asset.
    [[nodiscard]] auto get_current_graph_mesh() -> const std::shared_ptr<Graph_mesh>&;

    // Resolves the target first, so MCP reads and node resolution always
    // agree with the graph a subsequent mutation targets. Empty when the
    // target is unset / expired.
    [[nodiscard]] auto get_nodes() -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;

    // Background evaluation (see the class comment). update_evaluation()
    // is the once-per-frame driver; advance_evaluation() finishes and
    // launches runs without blocking, for the get_geometry_graph barrier.
    void update_evaluation();
    [[nodiscard]] auto advance_evaluation() -> Evaluation_state;
    // Whether the graph's products are older than the graph: it needs evaluation, or a run of it is in flight.
    [[nodiscard]] auto is_evaluation_pending(const Graph_mesh& graph_mesh) const -> bool;
    [[nodiscard]] auto is_evaluation_pending(const Scene_root& scene_root) const -> bool; // of one of its graphs
    // Blocks until none is, for a writer that runs in one call.
    void wait_for_evaluation(const Scene_root& scene_root);

    // Graph-hover -> scene highlight flag maintenance. The PRIMARY window
    // runs this from update_evaluation(); EXTRA instances (issue #252,
    // "Geometry Graph [N]") are ticked by Editor_windows::
    // update_once_per_frame() - only their imgui() runs otherwise, and the
    // flags must also clear on frames where the canvas does not draw.
    void update_graph_hover_flags();

    // Non-undoable primitives used by the geometry graph operations
    // (and scene load); prefer the undoable edits above. They target a
    // specific Graph_mesh so undo/redo stays correct even if the
    // selection changes between an edit and its undo (the operations
    // bind the graph they were created for).
    void insert_node    (const Geometry_graph_level& level, const std::shared_ptr<Geometry_graph_node>& node);
    void erase_node     (const Geometry_graph_level& level, const std::shared_ptr<Geometry_graph_node>& node);
    auto connect_pins   (const Geometry_graph_level& level, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    auto disconnect_pins(const Geometry_graph_level& level, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool;
    // Implements Graph_editor_window_base: canvas node positions / sizes live
    // in the ax::NodeEditor context keyed by node id, so they are
    // graph-independent (no Graph_mesh argument); selected nodes are the
    // canvas selection (issue #252 - not the global selection).
    [[nodiscard]] auto get_node_position(const Graph_editor_node& node) -> ImVec2 override;
    [[nodiscard]] auto describe_graph_location() -> std::string override;
    void set_node_position(Graph_editor_node& node, const ImVec2& position) override;
    [[nodiscard]] auto get_node_size(const Graph_editor_node& node) -> ImVec2 override;
    [[nodiscard]] auto get_node_editor() -> ax::NodeEditor::EditorContext* override { return m_node_editor.get(); }
    void collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out) override;
    [[nodiscard]] auto find_graph_editor_node(std::size_t node_id) -> std::shared_ptr<Graph_editor_node> override;

private:
    // Keeps the refusal for the breadcrumb row and returns it.
    auto note_refusal(std::string_view action, const std::string& refusal) -> std::string;
    [[nodiscard]] auto save_level(Group_node& group) -> std::string;
    // A node set change can make a designation (Lattice_tool target) resolve differently.
    void report_graph_mesh_binding_changed();
    auto make_node       (const std::string& type_name, std::string& out_refusal) -> std::shared_ptr<Geometry_graph_node>;
    // Implements Graph_editor_window_base: fills the palette with the geometry
    // node set, and spawns a chosen type through the factory + undoable insert.
    void build_palette   () override;
    void update_palette_groups();
    void add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position) override;
    [[nodiscard]] auto get_palette_type_name(const Graph_editor_node& node) const -> const std::string& override;
    void node_context_menu_extra_items(std::size_t node_id) override;
    void background_context_menu_extra_items() override;
    void group_selected_menu_item();
    // Makes the replacement one undo entry and selects the new nodes; returns the refusal, else empty.
    [[nodiscard]] auto refuse_replacement(const Geometry_graph_level& level, const Geometry_node_replacement& replacement) const -> std::string;
    [[nodiscard]] auto replace_nodes     (const std::shared_ptr<Geometry_graph_level>& level, Geometry_node_replacement&& replacement) -> std::string;
    enum class Own_entry : unsigned int
    {
        embedded = 0, // the group as it is
        unique        // with a label no other group of the graph has
    };
    auto give_own_entry(const std::shared_ptr<Geometry_graph_node>& node, Own_entry own_entry, std::string& out_refusal) -> bool;
    void show_save_as_dialog();
    void on_group_file_chosen(const Geometry_group_file_chosen_message& message);
    // Implements the Graph_editor_window_base clipboard hooks (Cut / Copy /
    // Paste / Duplicate in the canvas context menus and shortcuts).
    [[nodiscard]] auto clipboard_kind() const -> const char* override;
    void write_clipboard_extras(nlohmann::json& root, const std::vector<std::shared_ptr<Graph_editor_node>>& nodes) override;
    [[nodiscard]] auto get_current_graph() -> erhe::graph::Graph* override;
    // Automatic layout gate: false while the edited graph still has a
    // background evaluation pending or in flight - its results (payload
    // rows, preview thumbnails) grow the nodes, and a layout applied to
    // the small pre-evaluation sizes overlaps.
    [[nodiscard]] auto is_layout_input_settled() -> bool override;
    auto paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t> override;
    void remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, std::span<erhe::graph::Link* const> links) override;
    // Issue #252: the target-item selector row drawn at the top of the
    // window. Drag-drop a Graph_mesh asset onto it, pick from the popup, or
    // clear it. Bound to m_target.
    void target_selector_imgui();
    // The path to the shown level: each part leaves to its level.
    void breadcrumb_imgui();
    void leave_group_menu_item();
    void queue_leave_group();
    void handle_enter(); // a double-clicked group node
    void handle_link_create();
    void handle_deletions();
    // Drop target covering the canvas: dropping a content-library brush
    // creates a Brush source node at the drop position, bound to that brush.
    void canvas_drag_and_drop_target(const ImVec2& rect_min, const ImVec2& rect_max);

    // Resolves the weak_ptr target into m_graph_mesh (locks it, or null
    // when unset / expired). Resets the spawn grid when the resolved
    // target changes. Replaces the old selection-scanning refresh.
    void resolve_target();
    // Drops the levels whose group left its graph or lost its subgraph, and makes m_level what the window shows.
    void resolve_levels();
    // Leaves the innermost level.
    void pop_level();

    // Accessors to the currently-edited asset's state. Callers must have
    // checked get_current_graph_mesh() for null (empty state) first.
    [[nodiscard]] auto graph() -> Geometry_graph&;
    [[nodiscard]] auto mutable_nodes() -> std::vector<std::shared_ptr<Geometry_graph_node>>&;

    // Canvas position for the next newly created node: a grid that
    // advances with every add_node_of_type(), so new nodes do not all
    // stack at (0, 0). Reset when the edited asset changes.
    auto next_node_spawn_position() -> ImVec2;

    // One background evaluation: the target graph, the shadow graph the
    // worker evaluates, plus the completion handshake. Owned by the window
    // (m_evaluation_run) on the main thread only, so the target and the GPU
    // objects of the shadow are released there; the worker holds a raw pointer.
    class Evaluation_run
    {
    public:
        explicit Evaluation_run(Preview_primitives& preview_primitives) : render_geometries{preview_primitives} {}

        std::shared_ptr<Graph_mesh>                       target;
        Render_geometries                                 render_geometries; // empty once the evaluation ends
        Geometry_graph                                    shadow_graph;
        std::optional<Graph_mesh_bake_inputs>              bake_inputs;
        std::optional<erhe::asset_store::Key>              input_key;
        std::shared_ptr<const erhe::asset_store::Asset_store> lookup_store;
        std::optional<std::size_t>                        cached_output_index;
        bool                                              prepared_cache{false};
        std::vector<std::shared_ptr<Geometry_graph_node>> shadow_nodes;
        std::vector<std::size_t>                          live_node_ids; // parallel to shadow_nodes
        std::mutex                                        mutex;
        std::condition_variable                           condition;
        bool                                              done{false};   // guarded by mutex
        bool                                              failed{false}; // written before done is set
        bool                                              publishes{true}; // false: it restores intermediates alone
    };

    // Calls Geometry_graph_node::update_live() on every live node of every
    // Graph_mesh asset (and the possibly-orphaned edited graph), so nodes
    // tracking external state (lattice transform driver) can mark themselves
    // dirty. Called once per frame from update_evaluation().
    void update_live_nodes();

    // Tells Geometry_graph_residency which graph the canvas draws, when that changes.
    void announce_shown_level();

    // The graph was edited, or is shown and misses intermediates.
    [[nodiscard]] auto is_run_needed(Graph_mesh& graph_mesh) -> bool;

    // The next graph that needs evaluation: the currently edited graph
    // first (it may be a library orphan), then the Graph_mesh assets of
    // every scene's content library. Null when all are idle.
    [[nodiscard]] auto next_graph_needing_evaluation() -> std::shared_ptr<Graph_mesh>;

    void launch_evaluation(const std::shared_ptr<Graph_mesh>& graph_mesh);
    void finish_evaluation(); // pre: m_evaluation_run && done
    [[nodiscard]] auto is_evaluation_run_done() -> bool;

    // Pushes the graph's freshly published baked products to every
    // node bound to it, in every scene. Called
    // at the end of finish_evaluation(); main thread.
    void apply_baked_products_to_bound_nodes(const std::shared_ptr<Graph_mesh>& graph_mesh);

    // Honors Graph_mesh::request_node_push() flags once per frame
    // (pushes that need no evaluation - node re-entered a scene, output
    // node removed).
    void process_node_push_requests();

    // The order in which update_node_previews() spends its budget.
    enum class Preview_render_order : unsigned int
    {
        hovered,
        overdue,
        grow,
        content, // the size is right, the picture is not
        shrink
    };
    class Preview_candidate
    {
    public:
        Geometry_graph_node* node{nullptr};
        Preview_render_order order{Preview_render_order::shrink};
        float                urgency{0.0f}; // the largest first within one order
    };

    // Renders a few pending node previews per frame; called from update_evaluation().
    void update_node_previews();
    void collect_preview_candidates(const std::shared_ptr<Graph_mesh>& graph_mesh);
    void render_node_preview(Geometry_graph_node& node, const Preview_edge_lines_config* edge_lines);

    // Compiles the raymarch program of a node's fresh sdf_function thumbnail (main thread).
    void prepare_sdf_preview(Geometry_graph_node& node);

    // Graph-hover -> scene highlight (editor::Editor_item_flags::hovered_in_graph and
    // friends). record_canvas_hover() runs right after the canvas draw and
    // stores the scene node referenced by the hovered graph node (at most
    // one graph node is hovered per frame); update_graph_hover_flags()
    // (public, see above) runs once per frame - also when the window is not
    // drawn, so the flags clear when the canvas disappears or hover ends -
    // and re-derives the flag sets like Hover_tool does for viewport hover:
    // the node gets hovered_in_graph, every ancestor child_hovered_in_graph,
    // every descendant ancestor_hovered_in_graph; the previously flagged
    // items are cleared first, and the sets refresh when the scene tree
    // structure changes (item mutation serial).
    void record_canvas_hover();

    App_context&                                      m_app_context;
    // The explicit target this window edits (issue #252). weak_ptr so a
    // deleted asset clears the target automatically. Bound to the target
    // selector widget and set via set_target().
    std::weak_ptr<Graph_mesh>                         m_target;
    // The resolved target: m_target.lock(), refreshed by resolve_target()
    // on every access. Null when the target is unset / expired (empty state).
    std::shared_ptr<Graph_mesh>                       m_graph_mesh;
    class Canvas_view
    {
    public:
        float scroll_x{0.0f};
        float scroll_y{0.0f};
        float zoom    {1.0f};
    };
    class Entered_level
    {
    public:
        std::weak_ptr<Group_node> group;
        Canvas_view               parent_view; // of the level the group was entered from
    };
    std::vector<Entered_level>                        m_entered_levels; // outermost first
    std::shared_ptr<Geometry_graph_level>             m_level;
    bool                                              m_palette_groups_listed{false}; // the palette has the groups of m_level
    erhe::message_bus::Subscription<Geometry_group_file_chosen_message> m_file_chosen_subscription;
    std::string                                       m_level_notice;   // the last refused enter, save, leave or discard, for the breadcrumb row
    const Geometry_graph_level*                       m_announced_level{nullptr}; // compared, never read
    bool                                              m_drawn{false};
    std::unique_ptr<ax::NodeEditor::EditorContext>    m_node_editor;
    bool                                              m_focus_requested{false};
    Preview_primitives                                m_preview_primitives; // before the run, which refers to it
    std::shared_ptr<Evaluation_run>                   m_evaluation_run; // non-null while a run is in flight
    int                                               m_spawn_count{0};
    // Reused scratch for the target selector's picker (cleared + refilled each frame).
    std::vector<std::shared_ptr<erhe::Item_base>>     m_target_candidates;
    // Last edge-line settings the previews were rendered with; a change arms
    // a re-render on every cached preview (see update_node_previews).
    Preview_edge_lines_config                         m_preview_edge_lines_snapshot{};
    bool                                              m_preview_edge_lines_snapshot_valid{false};
    std::vector<Preview_candidate>                    m_preview_candidates; // scratch of update_node_previews()
    // Graph-hover -> scene highlight state (see record_canvas_hover()).
    std::weak_ptr<erhe::scene::Node>                  m_canvas_hovered_scene_node;
    bool                                              m_canvas_hover_fresh{false};
    std::weak_ptr<erhe::scene::Node>                  m_graph_hover_flagged_node;
    std::vector<std::weak_ptr<erhe::Hierarchy>>       m_graph_hover_flagged_items;
    uint64_t                                          m_graph_hover_flagged_serial{0};
};

}
