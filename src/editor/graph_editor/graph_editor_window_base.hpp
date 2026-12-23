#pragma once

#include "graph_editor/graph_layout_operation.hpp"
#include "graph_editor/graph_pin_filter.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include "erhe_graph/link.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct ImVec2;

namespace ax::NodeEditor {
    class EditorContext;
    struct LinkId;
    struct PinId;
}
namespace erhe { class Hierarchy; }
namespace erhe::graph {
    class Graph;
    class Link;
    class Node;
    class Pin;
}
namespace erhe::scene {
    class Xformable; using Node = Xformable;
}

namespace editor {

class App_context;
class Graph_editor_node;

// Common base of the node-graph editor windows (doc/editor/graph_editor.md "The canvas loop").
class Graph_editor_window_base : public erhe::imgui::Imgui_window
{
public:
    Graph_editor_window_base(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        std::string_view             title,
        std::string_view             ini_label
    );
    ~Graph_editor_window_base() noexcept override;

    // Implements Imgui_window
    auto flags() -> ImGuiWindowFlags override;

    // Undoable edits of the shown graph; connect() is false when the link is refused.
    virtual auto connect   (erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool = 0;
    virtual void disconnect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) = 0;

    // Clears the canvas selection and selects the nodes, each drawn at least once before (MCP select_nodes tools). What the
    // canvas hides is not selected.
    void select_canvas_nodes(const std::vector<std::size_t>& node_ids);
    void add_link_to_canvas_selection(const erhe::graph::Link& link);

    // Shows the window in front of its dock tab at that zoom, without an animation (MCP set_view tools).
    void set_node_editor_zoom(float zoom);

    // Applies the hover of the last drawn canvas to the scene: once per frame, also when the window is not drawn.
    void update_graph_hover_flags();

    // Deletes the nodes and links selected on this window's canvas as one undo step: the Delete key and
    // Edit > Delete while this window holds the edit focus (doc/editor/selection.md "Edit focus"), and MCP
    // delete_selected_graph_items. False when nothing was selected.
    auto delete_selected_items() -> bool;

    // The clipboard keys and Edit menu items while this window holds the edit focus. Cut / copy / duplicate act on
    // the selected nodes, or the hovered node when none is selected; false when there is none. Paste runs in this
    // window's next frame, at the pointer when it is over the canvas, else at the canvas center.
    auto cut_selected_items      () -> bool;
    auto copy_selected_items     () -> bool;
    auto duplicate_selected_items() -> bool;
    // Ctrl+G, on the same nodes; false in an editor without it.
    virtual auto group_selected_items() -> bool;
    auto request_paste           () -> bool;

    // The graph the canvas shows, or nullptr in the empty state.
    [[nodiscard]] virtual auto get_current_graph() -> erhe::graph::Graph* = 0;

    // Draws the node palette (search box + categories). The companion
    // Graph_editor_palette_window forwards here so the palette and the canvas
    // can be docked / sized independently.
    virtual void controls_imgui() = 0;

    // Stable per-instance slot (1 = the primary singleton owned by Editor,
    // 2... = the extra "Open Editor" instances) carried in the window title
    // and the "<Type>_graph_window N" ini label. The lowest free slot is
    // reused after an extra instance is destroyed, so window layout and open
    // state persist across sessions (issue #265).
    void set_instance_slot(int slot) { m_instance_slot = slot; }
    [[nodiscard]] auto get_instance_slot() const -> int { return m_instance_slot; }

    // Node Properties window support. Node selection lives purely in each
    // window's ax::NodeEditor context (issue #252 - it is deliberately not
    // synced into the global selection), so the Node Properties window asks
    // every graph editor window for its canvas-selected nodes directly.
    // Appends this window's selected nodes to out.
    virtual void collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out) = 0;

    // Appends this window's canvas-selected links to out. Link selection -
    // like node selection - lives in the window's ax::NodeEditor context;
    // the returned pointers stay valid while the link exists in the graph.
    void collect_selected_links(std::vector<erhe::graph::Link*>& out);

    // The node with the given item id in the currently edited graph, or null.
    [[nodiscard]] virtual auto find_graph_editor_node(std::size_t node_id) -> std::shared_ptr<Graph_editor_node> = 0;

    // Canvas node geometry, keyed by node id in the window's ax::NodeEditor
    // context (graph-independent). Size is the content-derived on-canvas
    // extent (read-only by nature; adjust through the node's ui scale).
    [[nodiscard]] virtual auto get_node_position(const Graph_editor_node& node) -> ImVec2;
    // Non-const: the position is stored on the node (the model authority)
    // in addition to this window's canvas context.
    virtual void set_node_position(Graph_editor_node& node, const ImVec2& position);
    [[nodiscard]] auto get_node_size(const Graph_editor_node& node) -> ImVec2;

    // The window's ax::NodeEditor context (canvas state: node positions, link
    // routing mid points). Used by the clipboard machinery and the MCP graph
    // tools; never null.
    [[nodiscard]] auto get_node_editor() -> ax::NodeEditor::EditorContext* { return m_node_editor.get(); }

    // Spawns a palette node type from outside the window (inventory / hotbar
    // slots): shows the window and creates the node on the auto-advancing
    // spawn grid. No-op in the empty state (no graph being edited).
    void spawn_node_from_slot(const std::string& type_name);

    // The primary graph editor window whose clipboard_kind() matches, or
    // nullptr (used to route inventory / hotbar graph-node slots and dropped
    // palette payloads to the right editor).
    [[nodiscard]] static auto find_window_by_kind(App_context& context, const char* kind) -> Graph_editor_window_base*;

    // Shared automatic layout (all graph editors). Nodes flow left to right:
    // sources on the left, sinks on the right, one column per depth, a
    // node's column chosen by its longest link distance to the deepest node
    // of its subgraph (so sinks right-align). One longest path is laid on a
    // single horizontal line; the other nodes of each column stack below it.
    // The graph need not be connected: each disjoint subgraph is laid out
    // separately, largest first, stacked top to bottom.
    //
    // The layout is applied deferred by apply_automatic_layout(): node sizes
    // are measured canvas extents, so it waits until every node has been
    // drawn with a stable size (a node can grow a frame after it first
    // appears, e.g. when a preview thumbnail arrives).
    enum class Layout_origin : unsigned int {
        user_edit = 0, // recorded for undo
        graph_build    // follows from building or opening the graph: not recorded
    };
    void request_automatic_layout(Layout_origin origin);
    // Whether a layout of the shown graph waits to be applied, or the view to frame it; both need the window to be drawn.
    [[nodiscard]] auto is_layout_pending() -> bool;

    // Requests a plain grid layout instead of the DAG layout: nodes in graph
    // order, row-major, each cell sized to the widest / tallest node so nothing
    // overlaps. Used by "Add all" (below), where every node is unconnected and
    // the DAG layout would degenerate to one node per connected component and
    // stack them in a single tall column. Shares the deferred-size machinery of
    // request_automatic_layout(): the layout waits for measured sizes.
    void request_grid_layout();

    // Spawns one node of every palette type and grid-lays the result
    // (request_grid_layout). Payload-blind, like node_palette() - it walks
    // m_palette_categories and spawns through add_nodes_from_palette(), so a
    // newly registered node type is included without touching this code.
    // Intended for visual verification: it puts the whole node library on the
    // canvas at once, where a node that fails to compose, renders black or
    // mis-lays-out its widgets is obvious at a glance. Public so the canvas
    // context menu, and the texture_graph_add_all MCP tool, share one path.
    void add_all_palette_nodes();

    // One selectable palette entry (a spawnable node type).
    class Palette_entry
    {
    public:
        std::string type_name;
        std::string label;
        std::string menu_group{};
    };
    // One palette category (e.g. "Primitives") and its entries.
    class Palette_category
    {
    public:
        std::string                name;
        std::vector<Palette_entry> entries;
    };

    // The palette, built on first use (the get_geometry_graph_palette MCP tool).
    [[nodiscard]] auto get_palette_categories() -> const std::vector<Palette_category>&;

    // The kinds of pins this window's canvas shows (doc/editor/graph_editor.md "Pin kinds").
    class Pin_kind
    {
    public:
        std::size_t key{0};
        std::string name;
        std::string label; // the name in words, for the popup
        ImU32       color{0};
    };
    // Those of the shown graph and those that are hidden, by key.
    void collect_pin_kinds(std::vector<Pin_kind>& out);
    [[nodiscard]] auto get_pin_filter() const -> const Graph_pin_filter&;
    // Hides the kinds of the names and shows all others. Returns the refusal, else empty.
    [[nodiscard]] auto set_hidden_pin_kinds(const std::vector<std::string>& names) -> std::string;
    // The nodes of the shown graph that are hidden with their pins.
    [[nodiscard]] auto get_hidden_nodes() -> const std::vector<std::size_t>&;

    // Title row fill of a node: the color of its palette category (IM_COL32), 0 for a type outside the palette.
    [[nodiscard]] auto get_node_header_color(const Graph_editor_node& node) -> unsigned int;
    // The palette entry whose color a node has: its own type, unless the type is one of a changing set.
    [[nodiscard]] virtual auto get_palette_type_name(const Graph_editor_node& node) const -> const std::string&;

protected:
    // Draws the shown graph on a canvas over the rest of the window and handles its gestures; nothing without a graph.
    void draw_canvas(App_context& context, const char* canvas_name);

    // Hooks of the canvas loop (doc/editor/graph_editor.md "The canvas loop").
    virtual void draw_node (App_context& context, Graph_editor_node& node);
    virtual void draw_links(erhe::graph::Graph& graph);
    // Right after the node draw loop, inside Begin / End: applies the canvas selection a paste or duplicate deferred, since
    // the canvas has a new node only once it was drawn.
    virtual void apply_canvas_selection();
    // Whether the canvas shows the node; it shows a link when it shows both ends and their pins.
    [[nodiscard]] auto is_on_canvas(const erhe::graph::Node& node) const -> bool;
    // Whether the editor puts the node on its canvas at all; the base does with every node.
    [[nodiscard]] virtual auto takes_node(const erhe::graph::Node& node) const -> bool;
    // Whether the node may go with its hidden pins; the base says so of every node.
    [[nodiscard]] virtual auto can_hide_with_pins(const erhe::graph::Node& node) const -> bool;
    // The name of a pin kind of this editor's graphs, and the kinds of pins that only its canvas has.
    [[nodiscard]] virtual auto get_pin_kind_name (std::size_t key) const -> std::string = 0;
    [[nodiscard]] virtual auto get_pin_kind_color(std::size_t key) const -> ImU32 = 0;
    virtual void collect_canvas_pin_kinds(std::vector<Pin_kind>& out) const;
    // The button of the choice, in a line of its own above the canvas.
    void pin_filter_imgui();
    // Before the canvas draws; nodes and links that became hidden lose their canvas selection.
    void update_hidden_nodes();
    [[nodiscard]] auto is_on_canvas(const erhe::graph::Link& link) const -> bool;
    [[nodiscard]] virtual auto get_link_color(const erhe::graph::Link& link) const -> ImVec4;
    // Whether cut, copy and duplicate take the node; the base takes every node.
    [[nodiscard]] virtual auto can_copy(const Graph_editor_node& node) const -> bool;
    // Whether a graph whose nodes all share one place is laid out when it is first shown.
    [[nodiscard]] virtual auto lays_out_stacked_nodes() const -> bool;
    // The columns the automatic layout gives nodes without links; the base has them in one.
    [[nodiscard]] virtual auto get_lone_node_columns(std::size_t lone_node_count) const -> std::size_t;
    // Pins as the canvas knows them, in the order of the drag; the base takes them for pins of the graph.
    [[nodiscard]] virtual auto is_link_allowed(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs) -> bool;
    virtual void create_link(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs);
    virtual void on_node_double_clicked(const std::shared_ptr<Graph_editor_node>& node);
    // The scene node highlighted while the graph node is hovered; the base has none.
    [[nodiscard]] virtual auto get_referenced_scene_node(const Graph_editor_node& node) const -> std::shared_ptr<erhe::scene::Node>;
    // Whole-canvas drag-drop target; the base accepts only palette payloads (accept_palette_drop()).
    virtual void canvas_drop_target(const ImVec2& rect_min, const ImVec2& rect_max);

    void request_focus() { m_focus_requested = true; }
    // Takes the requested ImGui focus; call at the top of imgui().
    void apply_focus_request();

    // Searchable, categorized node palette: a filter box and one collapsing
    // header per category whose selectables spawn a node. Payload-blind - it
    // reads m_palette_categories (filled lazily by build_palette()) and spawns
    // via add_node_from_palette().
    void node_palette();

    // Right-click "Add node" menu on the canvas background: a submenu per
    // palette category whose items spawn a node. Call inside the ax::NodeEditor
    // Begin/End, bracketed by the editor's own Suspend/Resume.
    void node_background_context_menu();

    // Accepts a node-palette payload (c_graph_node_payload_type) of this
    // editor's kind. Must be called inside an open drag-drop target block
    // covering the canvas: while the drag is in flight it draws a ghost of
    // the prospective node at the cursor; on delivery it spawns the node at
    // the drop position.
    void accept_palette_drop(const ImVec2& rect_min, const ImVec2& rect_max);

    // Ghost rectangle for an in-flight canvas drop: node footprint (canvas
    // units) anchored with its top-left corner at the cursor - where the
    // spawned node's origin lands - scaled to the canvas zoom, clipped to
    // the canvas rect, with a label inside.
    void draw_canvas_drop_ghost(const ImVec2& rect_min, const ImVec2& rect_max, const char* label, const ImVec2& footprint);

    // Adopts an active interactive node-resize drag (EnableNodeResize on the
    // editor context): while the user drags a node's edge / corner, applies
    // the reported size to the node's requested extent (Node Properties
    // "Size") and the reported position (left / top edges move the node).
    // Call right after the canvas End().
    void apply_node_resize();

    enum class View_after_change : unsigned int {
        keep = 0,
        content // frames the content once it has been drawn
    };
    // The canvas shows another graph from now on: forgets the unrecorded edits and the deferred selection of the old one.
    void on_shown_graph_changed(View_after_change view);

    // Applies a pending request_automatic_layout() once every canvas node
    // has a stable measured size, then frames the result on the next frame
    // (NavigateToContent). Call right after the canvas End().
    void apply_automatic_layout();

    // Reconciles this window's canvas with the layout state stored IN THE
    // GRAPH MODEL - node positions on the nodes
    // (Graph_editor_node::set_canvas_position) and link wire routing on the
    // links (erhe::graph::Link mid points + curve params). The model is the
    // shared authority, so every window shows the same layout and it
    // persists with the graph. Per item: one this window has not seen yet
    // seeds the canvas from the model (or adopts the canvas default into
    // the model); canvas state that changed since the last agreement here
    // (drag, resize, paste, layout, pen-tool gestures) is written to the
    // model; otherwise a model change from elsewhere (another window, MCP,
    // load) is pushed to the canvas. Call right after the canvas End(),
    // before apply_automatic_layout().
    // What it writes to the model is a user's edit of the canvas, recorded as
    // one Graph_layout_operation per gesture.
    void sync_canvas_with_model(App_context& context);

    // Canvas node id for a graph node. The graph editors draw graph nodes
    // directly, so the canvas id is the node's item id (default); the
    // rendergraph viewer draws proxy nodes and overrides this to map to them.
    [[nodiscard]] virtual auto get_layout_node_id(const erhe::graph::Node& node) const -> std::size_t;

    // A pending automatic layout also waits for this: false while the
    // graph's node CONTENT is still in flux - e.g. async evaluation
    // results (payload rows) and the preview thumbnails they trigger,
    // which grow the nodes seconds after an MCP build requested the
    // layout. The two-frame measured-size settle alone cannot see growth
    // that arrives after such a pause, and a layout applied to the small
    // pre-evaluation sizes overlaps once the nodes grow.
    [[nodiscard]] virtual auto is_layout_input_settled() -> bool { return true; }

    // Cut / Copy / Paste / Duplicate for canvas nodes. The clipboard is
    // editor-global (one per process, tagged with clipboard_kind()), so nodes
    // copy between windows - and between graphs - of the same editor kind.
    // Copy serializes the selected nodes (factory type + parameters + layout +
    // canvas position) and the links among them; paste rebuilds them through
    // the concrete window's factory as one undo step, preserving relative
    // layout anchored at the paste position, and selects the pasted nodes.

    // Right-click menu on a canvas node: Cut / Copy / Paste / Duplicate /
    // Delete, acting on the canvas selection (right-clicking a node outside
    // the selection first retargets the selection to it). Call inside the
    // ax::NodeEditor Begin/End, like node_background_context_menu().
    void node_context_menu();

    // Runs a paste request_paste() deferred; the rect is the canvas in screen space. Call after the canvas End().
    void apply_pending_paste(const ImVec2& rect_min, const ImVec2& rect_max);

    // Serializes the nodes to the editor-global clipboard (no-op when empty).
    void copy_nodes(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);
    // Whether the clipboard holds content this editor kind can paste.
    [[nodiscard]] auto can_paste() const -> bool;
    // Pastes the clipboard with the block's top-left corner at the given
    // canvas position (no-op when can_paste() is false); returns the new node ids.
    auto paste_clipboard(const ImVec2& canvas_position) -> std::vector<std::size_t>;
    // Copy + paste slightly offset, without touching the shared clipboard.
    void duplicate_nodes(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);

    // Per-editor hooks for the clipboard machinery.
    // Tags clipboard content ("geometry_graph" / "texture_graph") so paste
    // only accepts content from the same editor kind.
    [[nodiscard]] virtual auto clipboard_kind() const -> const char* = 0;
    // Adds what the copied nodes need beside their types and parameters; the base adds nothing.
    virtual void write_clipboard_extras(nlohmann::json& root, const std::vector<std::shared_ptr<Graph_editor_node>>& nodes);
    // Rebuilds clipboard-format JSON as one undo step (paste_graph_nodes with
    // the concrete factory / operation types); returns the new node ids.
    virtual auto paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t> = 0;
    // Removes the nodes and the links as one undo step (remove_graph_nodes).
    virtual void remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, std::span<erhe::graph::Link* const> links) = 0;

    // The color and thickness of a link that is dragged to a pin; allowed as is_link_allowed() says.
    enum class New_link : unsigned int { refused = 0, allowed };
    class New_link_style
    {
    public:
        ImVec4 color    {1.0f, 1.0f, 1.0f, 1.0f};
        float  thickness{1.0f};
    };
    [[nodiscard]] virtual auto get_new_link_style(New_link new_link) const -> New_link_style;

    // Links that only this editor's canvas has, by their ids there: those selected, and the removal of them with nodes and links of
    // the graph as one undo step. The base has none, and removes the items.
    virtual void collect_selected_canvas_links(std::vector<std::uintptr_t>& out);
    virtual void remove_from_canvas(
        const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
        std::span<erhe::graph::Link* const>                    links,
        std::span<const std::uintptr_t>                        canvas_links
    );

    // Makes this window the edit focus while it has the ImGui focus; call inside the window, at the top of imgui().
    void update_edit_focus(App_context& context);
    // Adds the nodes an edit of nodes must take along (an iteration zone's other node); the base adds none.
    virtual void complete_node_set(std::vector<std::shared_ptr<Graph_editor_node>>& nodes);

    // Fills m_palette_categories once (the node set is fixed per editor).
    virtual void build_palette() = 0;
    // Spawns the node type chosen in the palette (the concrete window creates it
    // through its factory + an undoable insert operation). spawn_position is the
    // canvas-space position for the new node, or nullptr to use the window's
    // auto-advancing spawn grid (the background context menu passes the position
    // where the right-click opened the menu; the palette list passes nullptr).
    virtual void add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position) = 0;

    // Spawns one node per given type. The default loops add_node_from_palette(),
    // i.e. one undo entry per node; an editor that can batch overrides this to
    // push a single compound undo entry (adding the whole library one node at a
    // time would otherwise take one Ctrl+Z per node to back out).
    virtual void add_nodes_from_palette(const std::vector<std::string>& type_names);

    // Menus of what only one editor has on its canvas; inside Begin / End. The base has none.
    virtual void extra_context_menus();

    // Extra items appended to the canvas background context menu, after the
    // palette submenus. Empty by default; an editor overrides it to offer
    // actions that only make sense there. Runs inside the open popup, with the
    // node editor suspended (screen space).
    virtual void background_context_menu_extra_items();

    // Selects the nodes, which may not be drawn yet, once the canvas has them.
    void select_when_drawn(std::vector<std::size_t>&& node_ids);

    // Extra items appended to the node context menu; node_id is the right-clicked node. Runs inside the open popup.
    virtual void node_context_menu_extra_items(std::size_t node_id);

    // Where the shown graph lives, the first part of the node context menu's "Copy Path" text.
    [[nodiscard]] virtual auto describe_graph_location() -> std::string = 0;
    [[nodiscard]] auto make_node_path(std::size_t node_id) -> std::string;

    // Fills m_selected_nodes_scratch with the nodes cut / copy / duplicate / group act on.
    void collect_action_nodes();
    // Reused scratch for the context menu / shortcut selection queries (cleared at point of use, capacity kept).
    std::vector<std::shared_ptr<Graph_editor_node>> m_selected_nodes_scratch;

    std::unique_ptr<ax::NodeEditor::EditorContext> m_node_editor;
    std::vector<Palette_category> m_palette_categories; // built lazily by build_palette()
    std::unordered_map<std::string, unsigned int> m_node_header_colors; // factory type name -> title color, built from the palette
    std::string                   m_palette_filter;     // node-palette search text
    int                           m_instance_slot{1};   // primary singletons are slot 1

private:
    void handle_link_create();
    void handle_deletions  ();
    void record_canvas_hover();
    void draw_zoom_overlay (const ImVec2& canvas_position);

    // Clipboard-format JSON for the given nodes (see graph_clipboard.hpp);
    // null when the selection or the edited graph is empty.
    [[nodiscard]] auto serialize_nodes_json(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes) -> nlohmann::json;

    // Node ids to select once they have been drawn (paste / duplicate),
    // applied by apply_canvas_selection().
    std::vector<std::size_t>                        m_pending_canvas_selection;
    // Automatic layout request state (apply_automatic_layout()): the layout
    // waits for every node's measured size to be stable across two frames
    // before applying, then frames the content one frame later. Requests are
    // keyed PER GRAPH (get_current_graph()), not per window: MCP builds
    // several graphs back to back, retargeting the window between requests
    // while it is hidden - a window-level flag would lay out only the graph
    // that happens to be current at the first draw and silently drop the
    // others (they then showed as a stack of overlapping nodes). A pending
    // entry applies whenever its graph becomes the drawn target. Entries of
    // deleted graphs are never dereferenced - the key is only compared
    // against the live current graph.
    enum class Layout_mode : unsigned int { dag = 0, grid = 1 };
    class Pending_layout
    {
    public:
        Layout_mode   mode  {Layout_mode::dag};
        Layout_origin origin{Layout_origin::graph_build};
    };
    std::unordered_map<int, Pending_layout>         m_pending_layouts; // by graph id: a graph may be gone before it is drawn
    void place_node(erhe::graph::Node& node, const ImVec2& position, Layout_origin origin);
    int                                             m_navigate_to_content_frames{0}; // apply_automatic_layout() frames the content when it reaches 0
    int                                             m_layout_size_graph_id{0};
    float                                           m_layout_size_sum{-1.0f};
    // Last graph this window drew: when it changes, a graph whose nodes all
    // sit on one spot in THIS window's canvas AND carry no model positions
    // (legacy files saved before positions were stored on the nodes)
    // self-requests the DAG layout.
    int                                             m_last_drawn_graph_id{0};
    // Per-node canvas position this window last agreed on with the model
    // (sync_canvas_with_model); keyed by canvas node id. Entries for nodes
    // no longer drawn are pruned each sync pass.
    class Synced_position
    {
    public:
        float         x{0.0f};
        float         y{0.0f};
        std::uint64_t pass{0}; // of the last sync that saw the node
    };
    std::unordered_map<std::size_t, Synced_position> m_synced_positions;
    std::uint64_t                                    m_sync_pass{0};
    // Per-link wire routing this window last agreed on with the model.
    class Synced_link_routing
    {
    public:
        std::vector<erhe::graph::Link_mid_point> mid_points;
        erhe::graph::Link_curve_params           curve_params;
    };
    std::unordered_map<const erhe::graph::Link*, Synced_link_routing> m_synced_link_routing;

    // The canvas edit not yet recorded: what each touched node and link was before it.
    class Edited_node
    {
    public:
        std::weak_ptr<Graph_editor_node> node;
        Graph_node_layout                before;
    };
    class Edited_link
    {
    public:
        std::weak_ptr<erhe::graph::Node> source_node;
        std::weak_ptr<erhe::graph::Node> sink_node;
        Graph_pin_record                 source_pin;
        Graph_pin_record                 sink_pin;
        Graph_link_routing               before;
    };
    std::vector<Edited_node> m_edited_nodes;
    std::vector<Edited_link> m_edited_links;
    void note_layout_edit  (Graph_editor_node& node);       // before the model is written
    void note_layout_edit  (erhe::graph::Link& link);
    void record_layout_edit(App_context& context);          // once the gesture has ended
    std::size_t                                     m_context_menu_node_id{0}; // the node the open node context menu was opened on
    std::vector<erhe::graph::Link*>                 m_selected_links_scratch;
    std::vector<std::uintptr_t> m_selected_canvas_links_scratch;
    App_context*                                    m_edit_focus_context{nullptr}; // set by update_edit_focus(), told of the destruction
    bool                                            m_paste_pending{false};
    bool                                            m_focus_requested{false};

    Graph_pin_filter                                m_pin_filter;
    Hidden_nodes                                    m_hidden_nodes; // of m_pin_filter, by update_hidden_nodes()
    std::vector<Pin_kind>                           m_pin_kinds_scratch;

    // Graph hover -> scene highlight: what the canvas hovers, and what update_graph_hover_flags() has flagged for it.
    std::weak_ptr<erhe::scene::Node>                m_canvas_hovered_scene_node;
    bool                                            m_canvas_hover_fresh{false};
    std::weak_ptr<erhe::scene::Node>                m_graph_hover_flagged_node;
    std::vector<std::weak_ptr<erhe::Hierarchy>>     m_graph_hover_flagged_items;
    uint64_t                                        m_graph_hover_flagged_serial{0};
};

} // namespace editor
