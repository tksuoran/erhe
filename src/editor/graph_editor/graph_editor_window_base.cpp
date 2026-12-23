#include "graph_editor/graph_editor_window_base.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/graph_link_routing.hpp"
#include "graph_editor/graph_node_drag_payload.hpp"
#include "graph_editor/node_edge.hpp"

#include "app_context.hpp"
#include "editor_item_bits.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "schematic/schematic_window.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "operations/operation_stack.hpp"
#include "tools/selection_tool.hpp"
#include "windows/inventory_slot_payload.hpp"

#include "erhe_graph/graph.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // BeginDragDropTargetCustom
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>

namespace editor {

namespace {

// Palette category -> node title color, grouped like Material Maker's library
// (simple / 3D / pattern / filter / color / transform / workflow / misc).
[[nodiscard]] auto category_header_color(const std::string_view category) -> ImU32
{
    class Category_color
    {
    public:
        std::string_view category;
        ImU32            color;
    };
    constexpr ImU32 simple    = IM_COL32( 46,  88, 150, 255);
    constexpr ImU32 sdf       = IM_COL32( 30, 116, 116, 255);
    constexpr ImU32 pattern   = IM_COL32(128, 112,  36, 255);
    constexpr ImU32 filter    = IM_COL32(108,  56, 140, 255);
    constexpr ImU32 color     = IM_COL32(146,  48, 112, 255);
    constexpr ImU32 transform = IM_COL32( 48, 120,  56, 255);
    constexpr ImU32 workflow  = IM_COL32(150,  88,  36, 255);
    constexpr ImU32 misc      = IM_COL32( 82,  82,  94, 255);
    static constexpr Category_color table[] = {
        {"Generators",   simple   }, {"Primitives", simple   }, {"Sources",    simple   },
        {"Gradients",    simple   }, {"Fill",       simple   },
        {"SDF",          sdf      }, {"SDF Function", sdf    },
        {"Grid SDF",     sdf      }, {"SDF Conversion", sdf  },
        {"Mesh Primitives", simple}, {"Mesh Operations", filter}, {"Mesh Combine", workflow},
        {"Patterns",     pattern  }, {"Variations", pattern  },
        {"Filters",      filter   }, {"Channels",   filter   }, {"Operations", filter   }, {"Conway", filter},
        {"Color",        color    },
        {"Transform",    transform}, {"Points",     transform},
        {"Workflow",     workflow }, {"Group",      workflow }, {"Groups",     workflow }, {"Output", workflow},
        {"Combine",      workflow }, {"Library",    workflow },
        {"Utility",      misc     }, {"Values",     misc     }
    };
    for (const Category_color& entry : table) {
        if (entry.category == category) {
            return entry.color;
        }
    }
    return misc;
}

[[nodiscard]] auto to_lower_ascii(std::string text) -> std::string
{
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// The editor-global node clipboard, shared by every graph editor window (main
// thread only). The kind tag (clipboard_kind()) keeps geometry and texture
// content apart; the JSON payload is produced by serialize_nodes_json() and
// consumed by the concrete windows' paste_nodes().
std::string    s_clipboard_kind{};
nlohmann::json s_clipboard{};

// The pins of a dragged link; a side no pin is of stays null.
class Link_ends
{
public:
    Link_ends(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs)
    {
        erhe::graph::Pin* const lhs_pin = lhs.AsPointer<erhe::graph::Pin>();
        erhe::graph::Pin* const rhs_pin = rhs.AsPointer<erhe::graph::Pin>();
        source = lhs_pin->is_source() ? lhs_pin : rhs_pin->is_source() ? rhs_pin : nullptr;
        sink   = lhs_pin->is_sink  () ? lhs_pin : rhs_pin->is_sink  () ? rhs_pin : nullptr;
    }

    erhe::graph::Pin* source{nullptr};
    erhe::graph::Pin* sink  {nullptr};
};

} // namespace

Graph_editor_window_base::Graph_editor_window_base(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    const std::string_view       title,
    const std::string_view       ini_label
)
    : Imgui_window {imgui_renderer, imgui_windows, title, ini_label}
    , m_node_editor{std::make_unique<ax::NodeEditor::EditorContext>(nullptr)}
{
    // The input pins' PivotAlignment leaves a gap between link end and pin for an arrowhead, which the default style lacks.
    ax::NodeEditor::Style& style = m_node_editor->GetStyle();
    style.PinArrowSize  = 14.0f;
    style.PinArrowWidth = 14.0f;

    m_node_editor->EnableNodeResize(true); // adopted by apply_node_resize()
    // Delete and the clipboard keys are routed by the edit focus (doc/editor/selection.md "Edit focus").
    m_node_editor->EnableEditKeys(false);
}

auto Graph_editor_window_base::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void Graph_editor_window_base::draw_canvas(App_context& context, const char* const canvas_name)
{
    erhe::graph::Graph* const graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    pin_filter_imgui();
    update_hidden_nodes();
    const ImVec2 rect_min = ImGui::GetCursorScreenPos();
    const ImVec2 size     = ImGui::GetContentRegionAvail();
    const ImVec2 rect_max{rect_min.x + size.x, rect_min.y + size.y};

    const bool needs_sizes = m_pending_layouts.contains(graph->get_graph_id());
    m_node_editor->Begin(canvas_name, ImVec2{0.0f, 0.0f});
    for (erhe::graph::Node* const graph_node : graph->get_nodes()) {
        Graph_editor_node* const node = dynamic_cast<Graph_editor_node*>(graph_node);
        if ((node == nullptr) || !is_on_canvas(*graph_node)) {
            continue;
        }
        if (node->has_canvas_position() && !m_synced_positions.contains(node->get_id()) && node->get_canvas_content().has_value()) {
            // Whether it is in view is asked before sync_canvas_with_model() gives the canvas its position.
            m_node_editor->SetNodePosition(ax::NodeEditor::NodeId{node->get_id()}, ImVec2{node->get_canvas_x(), node->get_canvas_y()});
        }
        node->set_pin_filter(&m_pin_filter);
        if (needs_sizes || !node->keep_out_of_view(*m_node_editor)) {
            draw_node(context, *node);
        }
        node->set_pin_filter(nullptr);
    }
    draw_links(*graph);
    apply_canvas_selection();
    handle_link_create();
    handle_deletions();
    node_context_menu();
    node_background_context_menu();
    extra_context_menus();
    m_node_editor->End();

    // From here on the graph may be another one: a menu item can turn the window to it.
    const ax::NodeEditor::NodeId double_clicked_node_id = m_node_editor->GetDoubleClickedNode();
    if (double_clicked_node_id) {
        const std::shared_ptr<Graph_editor_node> node = find_graph_editor_node(static_cast<std::size_t>(double_clicked_node_id.Get()));
        if (node) {
            on_node_double_clicked(node);
        }
    }
    record_canvas_hover();
    apply_node_resize();
    sync_canvas_with_model(context);
    apply_automatic_layout();
    apply_pending_paste(rect_min, rect_max);
    canvas_drop_target(rect_min, rect_max);
    draw_zoom_overlay(rect_min);
}

void Graph_editor_window_base::draw_node(App_context& context, Graph_editor_node& node)
{
    node.node_editor(context, *m_node_editor, get_node_header_color(node));
}

void Graph_editor_window_base::draw_links(erhe::graph::Graph& graph)
{
    for (const std::unique_ptr<erhe::graph::Link>& link : graph.get_links()) {
        if (!is_on_canvas(*link)) {
            continue;
        }
        m_node_editor->Link(
            ax::NodeEditor::LinkId{link.get()},
            ax::NodeEditor::PinId{link->get_source()},
            ax::NodeEditor::PinId{link->get_sink()},
            get_link_color(*link)
        );
    }
}

auto Graph_editor_window_base::is_on_canvas(const erhe::graph::Node& node) const -> bool
{
    return takes_node(node) && !m_hidden_nodes.contains(node.get_id());
}

auto Graph_editor_window_base::takes_node(const erhe::graph::Node&) const -> bool
{
    return true;
}

auto Graph_editor_window_base::can_hide_with_pins(const erhe::graph::Node&) const -> bool
{
    return true;
}

void Graph_editor_window_base::collect_canvas_pin_kinds(std::vector<Pin_kind>&) const
{
}

void Graph_editor_window_base::collect_pin_kinds(std::vector<Pin_kind>& out)
{
    out.clear();
    erhe::graph::Graph* const graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    collect_canvas_pin_kinds(out);
    const auto add = [this, &out](const std::size_t key) {
        if (std::ranges::find(out, key, &Pin_kind::key) == out.end()) {
            out.push_back(Pin_kind{.key = key, .name = get_pin_kind_name(key), .color = get_pin_kind_color(key)});
        }
    };
    for (const erhe::graph::Node* const node : graph->get_nodes()) {
        for (const erhe::graph::Pin& pin : node->get_input_pins()) {
            add(pin.get_key());
        }
        for (const erhe::graph::Pin& pin : node->get_output_pins()) {
            add(pin.get_key());
        }
    }
    for (const std::size_t key : m_pin_filter.get_hidden_keys()) {
        add(key);
    }
    std::ranges::sort(out, {}, &Pin_kind::key);
    for (Pin_kind& kind : out) {
        kind.label = kind.name;
        std::ranges::replace(kind.label, '_', ' ');
    }
}

auto Graph_editor_window_base::get_pin_filter() const -> const Graph_pin_filter&
{
    return m_pin_filter;
}

auto Graph_editor_window_base::set_hidden_pin_kinds(const std::vector<std::string>& names) -> std::string
{
    collect_pin_kinds(m_pin_kinds_scratch);
    for (const std::string& name : names) {
        if (std::ranges::find(m_pin_kinds_scratch, name, &Pin_kind::name) == m_pin_kinds_scratch.end()) {
            return fmt::format("the graph has no pins of the kind '{}'", name);
        }
    }
    for (const Pin_kind& kind : m_pin_kinds_scratch) {
        if (std::ranges::find(names, kind.name) != names.end()) {
            m_pin_filter.hide(kind.key);
        } else {
            m_pin_filter.show(kind.key);
        }
    }
    update_hidden_nodes();
    return {};
}

auto Graph_editor_window_base::get_hidden_nodes() -> const std::vector<std::size_t>&
{
    update_hidden_nodes();
    return m_hidden_nodes.get_ids();
}

void Graph_editor_window_base::update_hidden_nodes()
{
    erhe::graph::Graph* const graph = get_current_graph();
    // A layout places every node, so all are on the canvas until it is done.
    const bool shows_all = (graph == nullptr) || m_pending_layouts.contains(graph->get_graph_id());
    if (!m_hidden_nodes.update(shows_all ? nullptr : graph, m_pin_filter, [this](const erhe::graph::Node& node) { return can_hide_with_pins(node); }) || shows_all) {
        return;
    }
    // What is not seen is not deleted or copied.
    for (const erhe::graph::Node* const node : graph->get_nodes()) {
        const ax::NodeEditor::NodeId node_id{get_layout_node_id(*node)};
        if (m_hidden_nodes.contains(node->get_id()) && m_node_editor->IsNodeSelected(node_id)) {
            m_node_editor->DeselectNode(node_id);
        }
    }
    for (const std::unique_ptr<erhe::graph::Link>& link : graph->get_links()) {
        const ax::NodeEditor::LinkId link_id{link.get()};
        if (!is_on_canvas(*link) && m_node_editor->IsLinkSelected(link_id)) {
            m_node_editor->DeselectLink(link_id);
        }
    }
}

void Graph_editor_window_base::pin_filter_imgui()
{
    if (ImGui::Button("Pins...")) {
        ImGui::OpenPopup("graph_editor_pin_kinds");
    }
    ImGui::SetItemTooltip("%s", "Which kinds of pins the graph shows; what is connected through hidden pins alone is hidden too");
    if (!m_pin_filter.is_empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Show All Pins")) {
            m_pin_filter.show_all();
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        const std::size_t kind_count = m_pin_filter.get_hidden_keys().size();
        const std::size_t node_count = m_hidden_nodes.get_ids().size();
        ImGui::Text("Hidden: %zu %s of pins, %zu %s", kind_count, (kind_count == 1) ? "kind" : "kinds", node_count, (node_count == 1) ? "node" : "nodes");
    }
    if (!ImGui::BeginPopup("graph_editor_pin_kinds")) {
        return;
    }
    collect_pin_kinds(m_pin_kinds_scratch);
    for (const Pin_kind& kind : m_pin_kinds_scratch) {
        ImGui::PushID(static_cast<int>(kind.key));
        bool is_shown = !m_pin_filter.is_hidden(kind.key);
        const float  height = ImGui::GetFrameHeight();
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2{corner.x + (0.5f * height), corner.y + (0.5f * height)}, 0.3f * height, kind.color);
        ImGui::Dummy(ImVec2{height, height});
        ImGui::SameLine();
        if (ImGui::Checkbox(kind.label.c_str(), &is_shown)) {
            if (is_shown) {
                m_pin_filter.show(kind.key);
            } else {
                m_pin_filter.hide(kind.key);
            }
        }
        ImGui::PopID();
    }
    ImGui::Separator();
    if (ImGui::Button("All")) {
        m_pin_filter.show_all();
    }
    ImGui::SameLine();
    if (ImGui::Button("None")) {
        for (const Pin_kind& kind : m_pin_kinds_scratch) {
            m_pin_filter.hide(kind.key);
        }
    }
    ImGui::EndPopup();
}

auto Graph_editor_window_base::is_on_canvas(const erhe::graph::Link& link) const -> bool
{
    return !is_link_hidden(link, m_pin_filter) && is_on_canvas(*link.get_source()->get_owner_node()) && is_on_canvas(*link.get_sink()->get_owner_node());
}

auto Graph_editor_window_base::get_link_color(const erhe::graph::Link&) const -> ImVec4
{
    return ImVec4{1.0f, 1.0f, 1.0f, 1.0f};
}

void Graph_editor_window_base::draw_zoom_overlay(const ImVec2& canvas_position)
{
    char zoom_text[32];
    snprintf(zoom_text, sizeof(zoom_text), "Zoom: %.2f", m_node_editor->GetCurrentZoom());
    ImGui::GetWindowDrawList()->AddText(
        ImVec2{canvas_position.x + 8.0f, canvas_position.y + 8.0f},
        IM_COL32(220, 220, 220, 220),
        zoom_text
    );
}

void Graph_editor_window_base::handle_link_create()
{
    if (m_node_editor->BeginCreate()) {
        ax::NodeEditor::PinId lhs;
        ax::NodeEditor::PinId rhs;
        if (m_node_editor->QueryNewLink(&lhs, &rhs)) {
            if (lhs && rhs && is_link_allowed(lhs, rhs)) {
                const New_link_style style = get_new_link_style(New_link::allowed);
                if (m_node_editor->AcceptNewItem(style.color, style.thickness)) { // mouse released?
                    create_link(lhs, rhs);
                }
            } else {
                const New_link_style style = get_new_link_style(New_link::refused);
                m_node_editor->RejectNewItem(style.color, style.thickness);
            }
        }
    }
    m_node_editor->EndCreate();
}

auto Graph_editor_window_base::get_new_link_style(New_link) const -> New_link_style
{
    return {};
}

auto Graph_editor_window_base::is_link_allowed(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs) -> bool
{
    const erhe::graph::Graph* const graph = get_current_graph();
    const Link_ends                 ends{lhs, rhs};
    return
        (graph != nullptr) &&
        (ends.source != nullptr) &&
        (ends.sink != nullptr) &&
        graph->are_keys_compatible(ends.source->get_key(), ends.sink->get_key()) &&
        !graph->would_create_cycle(ends.source, ends.sink); // true for two pins of one node
}

void Graph_editor_window_base::create_link(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs)
{
    const Link_ends ends{lhs, rhs};
    connect(ends.source, ends.sink);
}

// Alt+click on a link and a cut through several; the Delete key goes through delete_selected_items(). What one frame deletes
// is one gesture, and one undo step.
void Graph_editor_window_base::handle_deletions()
{
    m_selected_nodes_scratch       .clear();
    m_selected_links_scratch       .clear();
    m_selected_canvas_links_scratch.clear();
    if (m_node_editor->BeginDelete()) {
        ax::NodeEditor::NodeId node_id;
        while (m_node_editor->QueryDeletedNode(&node_id)) {
            if (m_node_editor->AcceptDeletedItem(false)) { // the links of the node are no items of their own
                if (std::shared_ptr<Graph_editor_node> node = find_graph_editor_node(static_cast<std::size_t>(node_id.Get())); node) {
                    m_selected_nodes_scratch.push_back(std::move(node));
                }
            }
        }
        erhe::graph::Graph* const graph = get_current_graph();
        ax::NodeEditor::LinkId    link_id;
        while (m_node_editor->QueryDeletedLink(&link_id)) {
            if (!m_node_editor->AcceptDeletedItem() || (graph == nullptr)) {
                continue;
            }
            const auto i = std::ranges::find_if(graph->get_links(), [&link_id](const std::unique_ptr<erhe::graph::Link>& link) {
                return ax::NodeEditor::LinkId{link.get()} == link_id;
            });
            if (i != graph->get_links().end()) {
                m_selected_links_scratch.push_back(i->get());
            } else {
                m_selected_canvas_links_scratch.push_back(link_id.Get());
            }
        }
    }
    m_node_editor->EndDelete();
    if (m_selected_nodes_scratch.empty() && m_selected_links_scratch.empty() && m_selected_canvas_links_scratch.empty()) {
        return;
    }
    complete_node_set(m_selected_nodes_scratch);
    remove_from_canvas(m_selected_nodes_scratch, m_selected_links_scratch, m_selected_canvas_links_scratch);
}

auto Graph_editor_window_base::can_copy(const Graph_editor_node&) const -> bool
{
    return true;
}

auto Graph_editor_window_base::lays_out_stacked_nodes() const -> bool
{
    return true;
}

auto Graph_editor_window_base::get_lone_node_columns(std::size_t) const -> std::size_t
{
    return 1;
}

void Graph_editor_window_base::on_node_double_clicked(const std::shared_ptr<Graph_editor_node>&)
{
}

auto Graph_editor_window_base::get_referenced_scene_node(const Graph_editor_node&) const -> std::shared_ptr<erhe::scene::Node>
{
    return {};
}

void Graph_editor_window_base::record_canvas_hover()
{
    m_canvas_hovered_scene_node.reset();
    m_canvas_hover_fresh = true;
    const erhe::graph::Graph* const graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    for (const erhe::graph::Node* const graph_node : graph->get_nodes()) {
        const Graph_editor_node* const node = dynamic_cast<const Graph_editor_node*>(graph_node);
        if ((node != nullptr) && node->is_hovered_in_editor()) { // at most one
            m_canvas_hovered_scene_node = get_referenced_scene_node(*node);
            return;
        }
    }
}

void Graph_editor_window_base::update_graph_hover_flags()
{
    // Once per frame, also when the window is not drawn: a canvas that did
    // not draw since the last update has no hover, so the flags clear when
    // the window closes or the mouse leaves.
    const std::shared_ptr<erhe::scene::Node> hovered =
        m_canvas_hover_fresh ? m_canvas_hovered_scene_node.lock() : std::shared_ptr<erhe::scene::Node>{};
    m_canvas_hover_fresh = false;

    const bool hover_changed     = (hovered != m_graph_hover_flagged_node.lock());
    const bool structure_changed = (m_graph_hover_flagged_serial != erhe::get_item_mutation_serial());
    if (!hover_changed && !structure_changed) {
        return;
    }

    // Clear all three bits from everything previously flagged, then
    // re-derive (Hover_tool's viewport-hover ancestor pattern).
    constexpr uint64_t all_graph_hover_bits =
        Editor_item_flags::hovered_in_graph |
        Editor_item_flags::child_hovered_in_graph |
        Editor_item_flags::ancestor_hovered_in_graph;
    for (const std::weak_ptr<erhe::Hierarchy>& flagged_weak : m_graph_hover_flagged_items) {
        const std::shared_ptr<erhe::Hierarchy> flagged = flagged_weak.lock();
        if (flagged) {
            flagged->disable_flag_bits(all_graph_hover_bits);
        }
    }
    m_graph_hover_flagged_items.clear();

    if (hovered) {
        hovered->enable_flag_bits(Editor_item_flags::hovered_in_graph);
        m_graph_hover_flagged_items.push_back(hovered);
        std::shared_ptr<erhe::Hierarchy> ancestor = hovered->get_parent().lock();
        while (ancestor) {
            ancestor->enable_flag_bits(Editor_item_flags::child_hovered_in_graph);
            m_graph_hover_flagged_items.push_back(ancestor);
            ancestor = ancestor->get_parent().lock();
        }
        hovered->for_each_child<erhe::Hierarchy>(
            [this](erhe::Hierarchy& descendant) -> bool {
                descendant.enable_flag_bits(Editor_item_flags::ancestor_hovered_in_graph);
                m_graph_hover_flagged_items.push_back(
                    std::static_pointer_cast<erhe::Hierarchy>(descendant.shared_from_this())
                );
                return true;
            }
        );
    }
    m_graph_hover_flagged_node   = hovered;
    m_graph_hover_flagged_serial = erhe::get_item_mutation_serial();
}

void Graph_editor_window_base::select_canvas_nodes(const std::vector<std::size_t>& node_ids)
{
    update_hidden_nodes();
    m_node_editor->ClearSelection();
    for (const std::size_t node_id : node_ids) {
        if (!m_hidden_nodes.contains(node_id)) {
            m_node_editor->SelectNode(ax::NodeEditor::NodeId{node_id}, true);
        }
    }
}

void Graph_editor_window_base::add_link_to_canvas_selection(const erhe::graph::Link& link)
{
    update_hidden_nodes();
    if (is_on_canvas(link)) {
        m_node_editor->SelectLink(ax::NodeEditor::LinkId{&link}, true);
    }
}

void Graph_editor_window_base::set_node_editor_zoom(const float zoom)
{
    show_window();
    m_focus_requested = true;
    m_node_editor->SetZoom(zoom);
}

void Graph_editor_window_base::apply_focus_request()
{
    if (m_focus_requested) {
        ImGui::SetWindowFocus();
        m_focus_requested = false;
    }
}

auto Graph_editor_window_base::get_node_position(const Graph_editor_node& node) -> ImVec2
{
    // The node's own position: this canvas adopts a change made elsewhere when it is next drawn.
    if (node.has_canvas_position()) {
        return ImVec2{node.get_canvas_x(), node.get_canvas_y()};
    }
    return m_node_editor->GetNodePosition(ax::NodeEditor::NodeId{node.get_id()});
}

void Graph_editor_window_base::set_node_position(Graph_editor_node& node, const ImVec2& position)
{
    m_node_editor->SetNodePosition(ax::NodeEditor::NodeId{node.get_id()}, position);
    // Also to the model: a position set while the window is hidden reaches a scene save before the next draw.
    node.set_canvas_position(position.x, position.y);
}

auto Graph_editor_window_base::get_node_size(const Graph_editor_node& node) -> ImVec2
{
    return m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{node.get_id()});
}

void Graph_editor_window_base::apply_node_resize()
{
    ax::NodeEditor::NodeId node_id{};
    ImVec2                 position{};
    ImVec2                 size{};
    if (!m_node_editor->GetNodeResize(node_id, position, size)) {
        return;
    }
    const std::shared_ptr<Graph_editor_node> node = find_graph_editor_node(static_cast<std::size_t>(node_id.Get()));
    if (!node) {
        return;
    }
    if ((size.x != node->get_ui_width()) || (size.y != node->get_ui_height())) {
        note_layout_edit(*node);
        node->set_ui_size(size.x, size.y);
    }
    // Left / top edge pivots move the node; right / bottom keep Min in place.
    const ImVec2 current_position = m_node_editor->GetNodePosition(node_id);
    if ((current_position.x != position.x) || (current_position.y != position.y)) {
        m_node_editor->SetNodePosition(node_id, position);
    }
}

auto Graph_editor_window_base::get_layout_node_id(const erhe::graph::Node& node) const -> std::size_t
{
    return node.get_id();
}

void Graph_editor_window_base::request_automatic_layout(const Layout_origin origin)
{
    const erhe::graph::Graph* graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    m_pending_layouts[graph->get_graph_id()] = Pending_layout{.mode = Layout_mode::dag, .origin = origin};
    m_layout_size_sum = -1.0f;
}

auto Graph_editor_window_base::is_layout_pending() -> bool
{
    const erhe::graph::Graph* const graph = get_current_graph();
    return (graph != nullptr) && (m_pending_layouts.contains(graph->get_graph_id()) || (m_navigate_to_content_frames > 0));
}

void Graph_editor_window_base::request_grid_layout()
{
    const erhe::graph::Graph* graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    m_pending_layouts[graph->get_graph_id()] = Pending_layout{.mode = Layout_mode::grid, .origin = Layout_origin::graph_build}; // of nodes just added
    m_layout_size_sum = -1.0f;
}

void Graph_editor_window_base::add_nodes_from_palette(const std::vector<std::string>& type_names)
{
    // Spawn on the window's own auto-advancing grid (nullptr position): the
    // provisional positions only have to be distinct, since the grid layout
    // overwrites them all once the real sizes are known.
    for (const std::string& type_name : type_names) {
        add_node_from_palette(type_name, nullptr);
    }
}

void Graph_editor_window_base::extra_context_menus()
{
}

void Graph_editor_window_base::background_context_menu_extra_items()
{
}

void Graph_editor_window_base::node_context_menu_extra_items(std::size_t)
{
}

auto Graph_editor_window_base::get_palette_categories() -> const std::vector<Palette_category>&
{
    build_palette();
    return m_palette_categories;
}

auto Graph_editor_window_base::get_node_header_color(const Graph_editor_node& node) -> unsigned int
{
    if (m_node_header_colors.empty()) {
        build_palette();
        for (const Palette_category& category : m_palette_categories) {
            const ImU32 color = category_header_color(category.name);
            for (const Palette_entry& entry : category.entries) {
                m_node_header_colors.emplace(entry.type_name, color);
            }
        }
    }
    const auto i = m_node_header_colors.find(get_palette_type_name(node));
    return (i != m_node_header_colors.end()) ? i->second : 0u;
}

auto Graph_editor_window_base::get_palette_type_name(const Graph_editor_node& node) const -> const std::string&
{
    return node.get_factory_type_name();
}

void Graph_editor_window_base::add_all_palette_nodes()
{
    build_palette();
    std::vector<std::string> type_names;
    for (const Palette_category& category : m_palette_categories) {
        for (const Palette_entry& entry : category.entries) {
            type_names.push_back(entry.type_name);
        }
    }
    if (type_names.empty()) {
        return;
    }
    add_nodes_from_palette(type_names);
    request_grid_layout();
}

void Graph_editor_window_base::complete_node_set(std::vector<std::shared_ptr<Graph_editor_node>>&)
{
}

void Graph_editor_window_base::place_node(erhe::graph::Node& node, const ImVec2& position, const Layout_origin origin)
{
    m_node_editor->SetNodePosition(ax::NodeEditor::NodeId{get_layout_node_id(node)}, position);
    // With the model written here, the next sync finds nothing to record.
    Graph_editor_node* const editor_node = dynamic_cast<Graph_editor_node*>(&node);
    if ((origin == Layout_origin::graph_build) && (editor_node != nullptr)) {
        editor_node->set_canvas_position(position.x, position.y);
        editor_node->note_layout_built();
    }
}

void Graph_editor_window_base::note_layout_edit(Graph_editor_node& node)
{
    for (const Edited_node& edited : m_edited_nodes) {
        if (edited.node.lock().get() == &node) {
            return;
        }
    }
    m_edited_nodes.push_back(
        Edited_node{
            .node   = std::dynamic_pointer_cast<Graph_editor_node>(node.node_from_this()),
            .before = get_graph_node_layout(node)
        }
    );
}

void Graph_editor_window_base::note_layout_edit(erhe::graph::Link& link)
{
    const Graph_link_record<erhe::graph::Node> record = make_graph_link_record<erhe::graph::Node>(link.get_source(), link.get_sink());
    for (const Edited_link& edited : m_edited_links) {
        if (
            (edited.source_node.lock() == record.source_node) && (edited.source_pin.slot == record.source_pin.slot) &&
            (edited.sink_node  .lock() == record.sink_node  ) && (edited.sink_pin  .slot == record.sink_pin  .slot)
        ) {
            return;
        }
    }
    m_edited_links.push_back(
        Edited_link{
            .source_node = record.source_node,
            .sink_node   = record.sink_node,
            .source_pin  = record.source_pin,
            .sink_pin    = record.sink_pin,
            .before      = record.routing
        }
    );
}

void Graph_editor_window_base::record_layout_edit(App_context& context)
{
    if (m_edited_nodes.empty() && m_edited_links.empty()) {
        return;
    }
    if (ImGui::IsAnyMouseDown() || ImGui::IsAnyItemActive()) {
        return; // the gesture continues
    }
    std::vector<Graph_layout_operation::Node_change> nodes;
    std::vector<Graph_layout_operation::Link_change> links;
    for (const Edited_node& edited : m_edited_nodes) {
        const std::shared_ptr<Graph_editor_node> node = edited.node.lock();
        if (!node) {
            continue;
        }
        const Graph_node_layout after = get_graph_node_layout(*node);
        if (after != edited.before) {
            nodes.push_back(Graph_layout_operation::Node_change{.node = node, .before = edited.before, .after = after});
        }
    }
    for (const Edited_link& edited : m_edited_links) {
        Graph_link_record<erhe::graph::Node> record;
        record.source_node = edited.source_node.lock();
        record.sink_node   = edited.sink_node.lock();
        record.source_pin  = edited.source_pin;
        record.sink_pin    = edited.sink_pin;
        if (!record.source_node || !record.sink_node) {
            continue;
        }
        erhe::graph::Pin* const source_pin = resolve_graph_pin_record(record.source_node->get_output_pins(), record.source_pin);
        erhe::graph::Pin* const sink_pin   = resolve_graph_pin_record(record.sink_node  ->get_input_pins (), record.sink_pin);
        const erhe::graph::Link* const link = ((source_pin != nullptr) && (sink_pin != nullptr)) ? find_graph_link(source_pin, sink_pin) : nullptr;
        if (link == nullptr) {
            continue; // disconnected during the gesture
        }
        Graph_link_routing after = get_graph_link_routing(*link);
        if (!(after == edited.before)) {
            links.push_back(Graph_layout_operation::Link_change{.link = std::move(record), .before = edited.before, .after = std::move(after)});
        }
    }
    m_edited_nodes.clear();
    m_edited_links.clear();
    if (!nodes.empty() || !links.empty()) {
        context.operation_stack->queue_applied(std::make_shared<Graph_layout_operation>(std::move(nodes), std::move(links)));
    }
}

void Graph_editor_window_base::sync_canvas_with_model(App_context& context)
{
    erhe::graph::Graph* graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    ++m_sync_pass;
    std::size_t node_count = 0;
    for (erhe::graph::Node* graph_node : graph->get_nodes()) {
        Graph_editor_node* node = dynamic_cast<Graph_editor_node*>(graph_node);
        if ((node == nullptr) || !is_on_canvas(*graph_node)) {
            continue;
        }
        const std::size_t            id = get_layout_node_id(*graph_node);
        const ax::NodeEditor::NodeId node_id{id};
        ImVec2 context_position = m_node_editor->GetNodePosition(node_id);
        const auto synced_it = m_synced_positions.find(id);
        if (synced_it == m_synced_positions.end()) {
            // First time this window draws the node: seed the canvas from
            // the model, or adopt the spawn/default position into it.
            if (node->has_canvas_position()) {
                context_position = ImVec2{node->get_canvas_x(), node->get_canvas_y()};
                m_node_editor->SetNodePosition(node_id, context_position);
            } else {
                node->set_canvas_position(context_position.x, context_position.y);
                node->note_layout_built();
            }
        } else if ((context_position.x != synced_it->second.x) || (context_position.y != synced_it->second.y)) {
            // Moved locally since the last agreement (drag, resize adopt,
            // paste, automatic layout): the model follows, live.
            note_layout_edit(*node);
            node->set_canvas_position(context_position.x, context_position.y);
        } else if ((node->get_canvas_x() != context_position.x) || (node->get_canvas_y() != context_position.y)) {
            // Unchanged here but the model moved elsewhere (another window
            // instance, MCP): adopt.
            context_position = ImVec2{node->get_canvas_x(), node->get_canvas_y()};
            m_node_editor->SetNodePosition(node_id, context_position);
        }
        const Synced_position synced{.x = context_position.x, .y = context_position.y, .pass = m_sync_pass};
        if (synced_it != m_synced_positions.end()) {
            synced_it->second = synced;
        } else {
            m_synced_positions.emplace(id, synced);
        }
        ++node_count;
    }
    if (m_synced_positions.size() > node_count) { // of nodes no longer drawn
        std::erase_if(m_synced_positions, [this](const auto& entry) -> bool { return entry.second.pass != m_sync_pass; });
    }

    // Same three-way reconciliation for link wire routing (mid points +
    // curve params), stored on the erhe::graph::Link.
    std::unordered_map<const erhe::graph::Link*, Synced_link_routing> next_synced_links;
    std::vector<erhe::graph::Link_mid_point> canvas_mid_points;
    erhe::graph::Link_curve_params           canvas_curve_params;
    for (const std::unique_ptr<erhe::graph::Link>& link_ptr : graph->get_links()) {
        erhe::graph::Link* link = link_ptr.get();
        if (!is_on_canvas(*link)) {
            continue;
        }
        read_link_routing_from_canvas(*m_node_editor, *link, canvas_mid_points, canvas_curve_params);
        const auto synced_it = m_synced_link_routing.find(link);
        if (synced_it == m_synced_link_routing.end()) {
            // First seen here. The canvas may hold the wire of a deleted link: it knows links by address, which a new one reuses.
            if ((canvas_mid_points != link->get_mid_points()) || !(canvas_curve_params == link->get_curve_params())) {
                apply_link_routing_to_canvas(*m_node_editor, *link);
                canvas_mid_points   = link->get_mid_points();
                canvas_curve_params = link->get_curve_params();
            }
        } else if ((canvas_mid_points != synced_it->second.mid_points) || !(canvas_curve_params == synced_it->second.curve_params)) {
            // Edited locally (pen-tool gestures, Node Properties link rows).
            note_layout_edit(*link);
            link->set_mid_points(canvas_mid_points);
            link->set_curve_params(canvas_curve_params);
            if (Graph_editor_node* const sink_node = dynamic_cast<Graph_editor_node*>(link->get_sink()->get_owner_node()); sink_node != nullptr) {
                sink_node->note_layout_changed();
            }
        } else if ((canvas_mid_points != link->get_mid_points()) || !(canvas_curve_params == link->get_curve_params())) {
            // Changed elsewhere (another window, MCP, load): adopt.
            apply_link_routing_to_canvas(*m_node_editor, *link);
            canvas_mid_points   = link->get_mid_points();
            canvas_curve_params = link->get_curve_params();
        }
        next_synced_links.emplace(
            link,
            Synced_link_routing{
                .mid_points   = canvas_mid_points,
                .curve_params = canvas_curve_params
            }
        );
    }
    m_synced_link_routing.swap(next_synced_links);

    record_layout_edit(context);
}

void Graph_editor_window_base::on_shown_graph_changed(const View_after_change view)
{
    m_edited_nodes.clear(); // the model has the values; the graph that had them is gone from this canvas
    m_edited_links.clear();
    m_pending_canvas_selection.clear();
    // The nodes are drawn once before they have their positions, and once there.
    m_navigate_to_content_frames = (view == View_after_change::content) ? 2 : 0;
}

void Graph_editor_window_base::apply_automatic_layout()
{
    erhe::graph::Graph* graph    = get_current_graph();
    const int           graph_id = (graph != nullptr) ? graph->get_graph_id() : 0;

    // Legacy fallback: a graph saved before canvas positions were stored on
    // the nodes has no arrangement anywhere - every node lands on one spot.
    // Detect it when the drawn target changes (after
    // sync_canvas_positions_with_model has seeded this window's canvas, so
    // graphs WITH stored positions never trip this) and self-request the
    // DAG layout.
    if (graph_id != m_last_drawn_graph_id) {
        m_last_drawn_graph_id = graph_id;
        if ((graph != nullptr) && lays_out_stacked_nodes() && (m_pending_layouts.find(graph_id) == m_pending_layouts.end())) {
            const std::vector<erhe::graph::Node*>& probe_nodes = graph->get_nodes();
            if (probe_nodes.size() > 1) {
                bool   all_on_one_spot = true;
                ImVec2 first_position{};
                for (std::size_t i = 0, end = probe_nodes.size(); i < end; ++i) {
                    const ImVec2 position = m_node_editor->GetNodePosition(ax::NodeEditor::NodeId{get_layout_node_id(*probe_nodes[i])});
                    if (i == 0) {
                        first_position = position;
                    } else if ((position.x != first_position.x) || (position.y != first_position.y)) {
                        all_on_one_spot = false;
                        break;
                    }
                }
                if (all_on_one_spot) {
                    m_pending_layouts[graph->get_graph_id()] = Pending_layout{.mode = Layout_mode::dag, .origin = Layout_origin::graph_build};
                }
            }
        }
    }

    // The layout for the CURRENT graph, if one is pending. Requests for
    // other graphs stay queued until their graph becomes the drawn target.
    const auto pending_it = (graph != nullptr) ? m_pending_layouts.find(graph_id) : m_pending_layouts.end();
    const bool pending = (graph != nullptr) && (pending_it != m_pending_layouts.end());

    // Frame the content the frame after the layout applied: NavigateToContent
    // uses the content bounds End() computed, which reflect the new positions
    // only after the nodes have been drawn there once.
    if ((m_navigate_to_content_frames > 0) && !pending) {
        if (--m_navigate_to_content_frames > 0) {
            return;
        }
        m_node_editor->NavigateToContent(0.0f);
        return;
    }
    if (!pending) {
        return;
    }
    std::vector<erhe::graph::Node*> nodes;
    std::ranges::copy_if(graph->get_nodes(), std::back_inserter(nodes), [this](const erhe::graph::Node* node) { return is_on_canvas(*node); });
    if (nodes.empty()) {
        m_pending_layouts.erase(pending_it);
        return;
    }

    // The size-settle tracking below is for one graph at a time; restart it
    // when the drawn target changed since the last attempt.
    if (graph_id != m_layout_size_graph_id) {
        m_layout_size_graph_id = graph_id;
        m_layout_size_sum      = -1.0f;
    }

    // Node content still in flux (async evaluation / preview thumbnails
    // pending): the measured sizes are about to grow, so a layout now would
    // overlap. Restart the size settle and retry next frame.
    if (!is_layout_input_settled()) {
        m_layout_size_sum = -1.0f;
        return;
    }

    // Wait until every node has been drawn (nonzero measured size) and the
    // sizes are stable across two consecutive frames - a node can grow a
    // frame after it first appears (preview thumbnail arriving).
    float size_sum = 0.0f;
    for (const erhe::graph::Node* node : nodes) {
        const ImVec2 size = m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{get_layout_node_id(*node)});
        if ((size.x <= 0.0f) || (size.y <= 0.0f)) {
            m_layout_size_sum = -1.0f;
            return; // not drawn yet - retry next frame
        }
        size_sum += size.x + size.y;
    }
    if (size_sum != m_layout_size_sum) {
        m_layout_size_sum = size_sum;
        return; // sizes still settling - retry next frame
    }
    const Layout_mode   layout_mode   = pending_it->second.mode;
    const Layout_origin layout_origin = pending_it->second.origin;
    m_pending_layouts.erase(pending_it);

    const auto node_size_for = [this](const erhe::graph::Node& node) -> ImVec2 {
        return m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{get_layout_node_id(node)});
    };

    if (layout_mode == Layout_mode::grid) {
        // Uniform cells sized to the largest node, so the grid stays aligned
        // and nothing overlaps whatever mix of node heights is present (a
        // Gradient node is several times taller than an Invert). Roughly
        // square: as many columns as rows.
        constexpr float cell_gap = 40.0f; // canvas units
        ImVec2 cell{0.0f, 0.0f};
        for (const erhe::graph::Node* node : nodes) {
            const ImVec2 size = node_size_for(*node);
            cell.x = std::max(cell.x, size.x);
            cell.y = std::max(cell.y, size.y);
        }
        const std::size_t columns = static_cast<std::size_t>(
            std::max(1.0, std::ceil(std::sqrt(static_cast<double>(nodes.size()))))
        );
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            const std::size_t column = i % columns;
            const std::size_t row    = i / columns;
            place_node(
                *nodes[i],
                ImVec2{
                    static_cast<float>(column) * (cell.x + cell_gap),
                    static_cast<float>(row)    * (cell.y + cell_gap)
                },
                layout_origin
            );
        }
        m_navigate_to_content_frames = 1;
        return;
    }

    // Rare, request-driven path - local allocations are fine here.
    const std::size_t count = nodes.size();
    std::unordered_map<const erhe::graph::Node*, std::size_t> index_of;
    index_of.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        index_of.emplace(nodes[i], i);
    }

    // Directed successors (link source node -> sink node) and undirected
    // neighbors (for the connected components).
    std::vector<std::vector<std::size_t>> successors(count);
    std::vector<std::vector<std::size_t>> neighbors(count);
    for (const std::unique_ptr<erhe::graph::Link>& link : graph->get_links()) {
        const auto source = index_of.find(link->get_source()->get_owner_node());
        const auto sink   = index_of.find(link->get_sink  ()->get_owner_node());
        if ((source == index_of.end()) || (sink == index_of.end())) {
            continue;
        }
        successors[source->second].push_back(sink->second);
        neighbors [source->second].push_back(sink->second);
        neighbors [sink->second  ].push_back(source->second);
    }

    // Longest link distance from each node to a sink of its subgraph (the
    // deepest node downstream). Iterative DFS; the graphs are acyclic by
    // construction (erhe::graph::Graph::connect refuses cycles), the visit
    // state just keeps an unexpected cycle from hanging the walk.
    std::vector<int>  distance(count, -1);
    std::vector<char> visit_state(count, 0); // 0 = unvisited, 1 = in progress, 2 = done
    for (std::size_t root = 0; root < count; ++root) {
        if (visit_state[root] == 2) {
            continue;
        }
        std::vector<std::size_t> stack{root};
        while (!stack.empty()) {
            const std::size_t node = stack.back();
            if (visit_state[node] == 0) {
                visit_state[node] = 1;
                for (const std::size_t successor : successors[node]) {
                    if (visit_state[successor] == 0) {
                        stack.push_back(successor);
                    }
                }
            } else {
                stack.pop_back();
                if (visit_state[node] == 2) {
                    continue;
                }
                visit_state[node] = 2;
                int longest = 0;
                for (const std::size_t successor : successors[node]) {
                    if (distance[successor] >= 0) {
                        longest = std::max(longest, distance[successor] + 1);
                    }
                }
                distance[node] = longest;
            }
        }
    }

    // Disjoint subgraphs (connected components), in discovery order.
    std::vector<int>                      component_of(count, -1);
    std::vector<std::vector<std::size_t>> components;
    for (std::size_t root = 0; root < count; ++root) {
        if (component_of[root] >= 0) {
            continue;
        }
        const int component_index = static_cast<int>(components.size());
        components.emplace_back();
        std::vector<std::size_t> stack{root};
        component_of[root] = component_index;
        while (!stack.empty()) {
            const std::size_t node = stack.back();
            stack.pop_back();
            components[component_index].push_back(node);
            for (const std::size_t neighbor : neighbors[node]) {
                if (component_of[neighbor] < 0) {
                    component_of[neighbor] = component_index;
                    stack.push_back(neighbor);
                }
            }
        }
    }

    // Largest subgraph first, then smaller ones below it one by one.
    std::stable_sort(
        components.begin(),
        components.end(),
        [](const std::vector<std::size_t>& lhs, const std::vector<std::size_t>& rhs) {
            return lhs.size() > rhs.size();
        }
    );

    constexpr float column_gap    = 150.0f; // canvas units
    constexpr float row_gap       = 100.0f;
    constexpr float component_gap = 200.0f;
    constexpr float lone_gap      = 60.0f;

    const auto node_size_of = [this, &nodes](const std::size_t index) -> ImVec2 {
        return m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{get_layout_node_id(*nodes[index])});
    };

    // Nodes without links fill rows of a grid below the subgraphs; one column is what the loop below makes of them.
    const std::vector<std::vector<std::size_t>>::iterator first_lone =
        std::find_if(components.begin(), components.end(), [](const std::vector<std::size_t>& component) { return component.size() == 1; });
    const std::size_t lone_count   = static_cast<std::size_t>(std::distance(first_lone, components.end()));
    const std::size_t lone_columns = (lone_count > 0) ? get_lone_node_columns(lone_count) : 1;
    std::vector<std::size_t> lone_nodes;
    if (lone_columns > 1) {
        for (std::vector<std::vector<std::size_t>>::const_iterator i = first_lone; i != components.end(); ++i) {
            lone_nodes.push_back(i->front());
        }
        components.erase(first_lone, components.end());
    }

    float component_top = 0.0f;
    for (const std::vector<std::size_t>& component : components) {
        int max_distance = 0;
        for (const std::size_t node : component) {
            max_distance = std::max(max_distance, distance[node]);
        }
        const std::size_t column_count = static_cast<std::size_t>(max_distance) + 1;

        // One (longest) path laid on a single horizontal line: start from a
        // node at the maximum distance and follow successors one distance
        // step at a time. The path visits every distance value once, so
        // every column gets exactly one spine node at the component's top.
        std::vector<char> is_spine(count, 0);
        std::size_t spine_node = component.front();
        for (const std::size_t node : component) {
            if (distance[node] == max_distance) {
                spine_node = node;
                break;
            }
        }
        is_spine[spine_node] = 1;
        while (distance[spine_node] > 0) {
            bool advanced = false;
            for (const std::size_t successor : successors[spine_node]) {
                if (distance[successor] == (distance[spine_node] - 1)) {
                    spine_node = successor;
                    is_spine[spine_node] = 1;
                    advanced = true;
                    break;
                }
            }
            if (!advanced) {
                break; // only possible when the cycle guard degraded distances
            }
        }

        // Column membership: distance to the deepest node, sinks right-aligned.
        // The spine node leads its column; the rest follow in graph order.
        std::vector<std::vector<std::size_t>> columns(column_count);
        for (const std::size_t node : component) {
            const std::size_t column = static_cast<std::size_t>(max_distance - distance[node]);
            if (is_spine[node] != 0) {
                columns[column].insert(columns[column].begin(), node);
            } else {
                columns[column].push_back(node);
            }
        }

        float x = 0.0f;
        float component_bottom = component_top;
        for (const std::vector<std::size_t>& column : columns) {
            float column_width = 0.0f;
            float y = component_top;
            for (const std::size_t node : column) {
                const ImVec2 size = node_size_of(node);
                place_node(*nodes[node], ImVec2{x, y}, layout_origin);
                y += size.y + row_gap;
                column_width = std::max(column_width, size.x);
            }
            component_bottom = std::max(component_bottom, y - row_gap);
            x += column_width + column_gap;
        }
        component_top = component_bottom + component_gap;
    }
    ImVec2 lone_position{0.0f, component_top};
    float  row_height = 0.0f;
    for (std::size_t i = 0, end = lone_nodes.size(); i < end; ++i) {
        const ImVec2 size = node_size_of(lone_nodes[i]);
        place_node(*nodes[lone_nodes[i]], lone_position, layout_origin);
        lone_position.x += size.x + lone_gap;
        row_height = std::max(row_height, size.y);
        if (((i + 1) % lone_columns) == 0) {
            lone_position = ImVec2{0.0f, lone_position.y + row_height + lone_gap};
            row_height    = 0.0f;
        }
    }

    m_navigate_to_content_frames = 1;
}

void Graph_editor_window_base::spawn_node_from_slot(const std::string& type_name)
{
    // Bring the editor window into view so the spawned node is visible; the
    // node lands on the window's auto-advancing spawn grid. No-op in the
    // empty state (add_node_from_palette checks the edited graph).
    show_window();
    add_node_from_palette(type_name, nullptr);
}

auto Graph_editor_window_base::find_window_by_kind(App_context& context, const char* kind) -> Graph_editor_window_base*
{
    if (kind == nullptr) {
        return nullptr;
    }
    Graph_editor_window_base* const windows[] = {
        static_cast<Graph_editor_window_base*>(context.geometry_graph_window),
        static_cast<Graph_editor_window_base*>(context.texture_graph_window),
        static_cast<Graph_editor_window_base*>(context.schematic_window)
    };
    for (Graph_editor_window_base* window : windows) {
        if ((window != nullptr) && (std::strcmp(window->clipboard_kind(), kind) == 0)) {
            return window;
        }
    }
    return nullptr;
}

void Graph_editor_window_base::accept_palette_drop(const ImVec2& rect_min, const ImVec2& rect_max)
{
    // Peek at the payloads while the drag is still in flight so a ghost of
    // the prospective node can be drawn at the cursor; IsDelivery() below
    // tells the actual drop apart. The default whole-canvas highlight is
    // replaced by that ghost. Two payload shapes carry a spawnable node
    // type: a palette entry dragged straight from the node palette, and an
    // inventory / hotbar graph-node slot dragged out of the Inventory window.
    const char* type_name = nullptr;
    const char* label     = nullptr;
    bool        delivery  = false;

    const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
        c_graph_node_payload_type,
        ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
    );
    if (payload != nullptr) {
        const Graph_node_drag_payload& node_payload = *static_cast<const Graph_node_drag_payload*>(payload->Data);
        if (std::strcmp(node_payload.kind, clipboard_kind()) != 0) {
            return; // a palette entry of the other editor kind - not spawnable here
        }
        type_name = node_payload.type_name;
        label     = node_payload.label;
        delivery  = payload->IsDelivery();
    } else {
        const ImGuiPayload* slot_payload = ImGui::AcceptDragDropPayload(
            c_inventory_slot_payload_type,
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        );
        if (slot_payload == nullptr) {
            return; // no spawnable payload dragged over the canvas
        }
        const Slot_drag_payload& slot = *static_cast<const Slot_drag_payload*>(slot_payload->Data);
        if ((slot.graph_node_type[0] == '\0') || (std::strcmp(slot.graph_node_kind, clipboard_kind()) != 0)) {
            return; // not a graph-node slot of this editor kind
        }
        type_name = slot.graph_node_type;
        label     = slot.graph_node_label;
        delivery  = slot_payload->IsDelivery();
    }

    if (!delivery) {
        // Typical plain-node footprint: pin columns + center column +
        // NodePadding wide; the real node is content-sized on spawn.
        draw_canvas_drop_ghost(rect_min, rect_max, label, ImVec2{306.0f, 150.0f});
        return;
    }

    // The drop happens outside the canvas Begin/End (screen space), so
    // convert through the editor's stored view transform.
    const ImVec2 spawn_position = m_node_editor->ScreenToCanvas(ImGui::GetMousePos());
    add_node_from_palette(type_name, &spawn_position);
}

void Graph_editor_window_base::canvas_drop_target(const ImVec2& rect_min, const ImVec2& rect_max)
{
    // Custom target over the whole canvas rect (the ax::NodeEditor canvas is
    // not a single ImGui item, so BeginDragDropTarget() cannot latch onto it).
    const ImGuiID drag_target_id = ImGui::GetID(static_cast<const void*>(this));
    const ImRect  rect{rect_min, rect_max};
    if (!ImGui::BeginDragDropTargetCustom(rect, drag_target_id)) {
        return;
    }
    accept_palette_drop(rect_min, rect_max);
    ImGui::EndDragDropTarget();
}

void Graph_editor_window_base::draw_canvas_drop_ghost(const ImVec2& rect_min, const ImVec2& rect_max, const char* label, const ImVec2& footprint)
{
    // The node spawns with its top-left corner at the cursor, so anchor the
    // ghost there; the footprint is in canvas units, scaled to the zoom.
    const float  zoom      = m_node_editor->GetCurrentZoom();
    const ImVec2 ghost_min = ImGui::GetMousePos();
    const ImVec2 ghost_max{ghost_min.x + (footprint.x * zoom), ghost_min.y + (footprint.y * zoom)};
    const float  rounding  = m_node_editor->GetStyle().NodeRounding * zoom;
    ImDrawList*  draw_list = ImGui::GetWindowDrawList();
    draw_list->PushClipRect(rect_min, rect_max, true);
    draw_list->AddRectFilled(ghost_min, ghost_max, IM_COL32(128, 128, 128, 48), rounding);
    draw_list->AddRect      (ghost_min, ghost_max, IM_COL32(204, 204, 204, 200), rounding, 2.0f * zoom, ImDrawFlags_RoundAll);
    draw_list->AddText(
        ImVec2{ghost_min.x + (8.0f * zoom), ghost_min.y + (8.0f * zoom)},
        IM_COL32(230, 230, 230, 220),
        label
    );
    draw_list->PopClipRect();
}

void Graph_editor_window_base::node_palette()
{
    build_palette();

    ImGui::SetNextItemWidth(240.0f);
    ImGui::InputTextWithHint("##palette_filter", "Filter nodes...", &m_palette_filter);
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        m_palette_filter.clear();
    }

    const std::string filter    = to_lower_ascii(m_palette_filter);
    const bool        filtering = !filter.empty();

    const auto entry_matches = [&filter](const Palette_entry& entry) -> bool {
        return (to_lower_ascii(entry.label).find(filter) != std::string::npos) ||
               (to_lower_ascii(entry.type_name).find(filter) != std::string::npos);
    };

    for (const Palette_category& category : m_palette_categories) {
        bool any_match = !filtering;
        if (filtering) {
            for (const Palette_entry& entry : category.entries) {
                if (entry_matches(entry)) {
                    any_match = true;
                    break;
                }
            }
            if (!any_match) {
                continue; // hide categories with no matching entry while filtering
            }
        }
        const ImGuiTreeNodeFlags flags = filtering ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
        if (ImGui::CollapsingHeader(category.name.c_str(), flags)) {
            for (const Palette_entry& entry : category.entries) {
                if (filtering && !entry_matches(entry)) {
                    continue;
                }
                ImGui::PushID(entry.type_name.c_str());
                if (ImGui::Selectable(entry.label.c_str())) {
                    add_node_from_palette(entry.type_name, nullptr);
                }
                // Palette entries drag onto the canvas (spawn at the drop
                // position) and into inventory / hotbar slots. The payload
                // copies the strings, so it survives the per-frame palette
                // rebuild.
                if (erhe::imgui::begin_drag_drop_source()) {
                    Graph_node_drag_payload payload{};
                    snprintf(payload.kind,      sizeof(payload.kind),      "%s", clipboard_kind());
                    snprintf(payload.type_name, sizeof(payload.type_name), "%s", entry.type_name.c_str());
                    snprintf(payload.label,     sizeof(payload.label),     "%s", entry.label.c_str());
                    ImGui::SetDragDropPayload(c_graph_node_payload_type, &payload, sizeof(payload));
                    ImGui::Text("Add %s node", entry.label.c_str());
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();
            }
        }
    }
}

void Graph_editor_window_base::node_background_context_menu()
{
    // Suspend()/Resume() bracket the popup out of the node-editor's channel
    // splitter; ShowBackgroundContextMenu() reports a right-click on the canvas
    // background (using the editor's own gesture, so it does not conflict with
    // right-drag navigation). The str_id is hashed against the host window's ID
    // stack, so each graph window (incl. the issue-#252 extra instances) gets a
    // distinct popup.
    m_node_editor->Suspend();
    if (m_node_editor->ShowBackgroundContextMenu()) {
        ImGui::OpenPopup("graph_editor_background_menu");
    }
    if (ImGui::BeginPopup("graph_editor_background_menu")) {
        // Spawn the new node where the right-click opened the menu, not on the
        // auto-advancing grid. The popup outlives the click (the mouse is over
        // a menu item by the time one is chosen), so resolve the canvas
        // position from where the popup was opened. The popup runs suspended
        // (screen space), hence the ScreenToCanvas conversion.
        const ImVec2 spawn_position = m_node_editor->ScreenToCanvas(ImGui::GetMousePosOnOpeningCurrentPopup());
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, can_paste())) {
            paste_clipboard(spawn_position);
        }
        if (ImGui::MenuItem("Automatic Layout", nullptr, false, get_current_graph() != nullptr)) {
            request_automatic_layout(Layout_origin::user_edit);
        }
        ImGui::Separator();
        build_palette();
        const auto draw_entry = [this, &spawn_position](const Palette_entry& entry) {
            ImGui::PushID(entry.type_name.c_str());
            if (ImGui::MenuItem(entry.label.c_str())) {
                add_node_from_palette(entry.type_name, &spawn_position);
            }
            ImGui::PopID();
        };
        for (const Palette_category& category : m_palette_categories) {
            if (!ImGui::BeginMenu(category.name.c_str())) {
                continue;
            }
            std::vector<Palette_entry>::const_iterator entry = category.entries.begin();
            while (entry != category.entries.end()) {
                if (entry->menu_group.empty()) {
                    draw_entry(*entry++);
                    continue;
                }
                const std::string& group = entry->menu_group;
                const std::vector<Palette_entry>::const_iterator group_end = std::find_if(
                    entry, category.entries.end(),
                    [&group](const Palette_entry& candidate) { return candidate.menu_group != group; }
                );
                if (ImGui::BeginMenu(group.c_str())) {
                    std::for_each(entry, group_end, draw_entry);
                    ImGui::EndMenu();
                }
                entry = group_end;
            }
            ImGui::EndMenu();
        }
        background_context_menu_extra_items();
        ImGui::EndPopup();
    }
    m_node_editor->Resume();
}

void Graph_editor_window_base::node_context_menu()
{
    // Same Suspend()/Resume() bracketing as the background menu.
    // ShowNodeContextMenu() reports a right-click on a node; a node outside
    // the current selection retargets the selection to it first, so the menu
    // always acts on the selection.
    m_node_editor->Suspend();
    ax::NodeEditor::NodeId context_node_id{};
    if (m_node_editor->ShowNodeContextMenu(&context_node_id)) {
        if (!m_node_editor->IsNodeSelected(context_node_id)) {
            m_node_editor->SelectNode(context_node_id, false);
        }
        m_context_menu_node_id = static_cast<std::size_t>(context_node_id.Get());
        ImGui::OpenPopup("graph_editor_node_menu");
    }
    if (ImGui::BeginPopup("graph_editor_node_menu")) {
        // Paste where the right-click opened the menu (see the background
        // menu's spawn_position note; the popup runs suspended, screen space).
        const ImVec2 paste_position = m_node_editor->ScreenToCanvas(ImGui::GetMousePosOnOpeningCurrentPopup());
        m_selected_nodes_scratch.clear();
        collect_selected_nodes(m_selected_nodes_scratch);
        complete_node_set(m_selected_nodes_scratch);
        const bool has_nodes = !m_selected_nodes_scratch.empty();
        const bool has_copy  = std::ranges::any_of(m_selected_nodes_scratch, [this](const std::shared_ptr<Graph_editor_node>& node) { return can_copy(*node); });
        if (ImGui::MenuItem("Cut", "Ctrl+X", false, has_copy)) {
            cut_selected_items();
        }
        if (ImGui::MenuItem("Copy", "Ctrl+C", false, has_copy)) {
            copy_selected_items();
        }
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, can_paste())) {
            paste_clipboard(paste_position);
        }
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has_copy)) {
            duplicate_selected_items();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del", false, has_nodes)) {
            remove_items(m_selected_nodes_scratch, {});
            m_node_editor->ClearSelection();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Copy Path")) {
            const std::string path = make_node_path(m_context_menu_node_id);
            ImGui::SetClipboardText(path.c_str());
        }
        node_context_menu_extra_items(m_context_menu_node_id);
        ImGui::EndPopup();
    }
    m_node_editor->Resume();
}

auto Graph_editor_window_base::make_node_path(const std::size_t node_id) -> std::string
{
    const std::shared_ptr<Graph_editor_node> node = find_graph_editor_node(node_id);
    if (!node) {
        return fmt::format("{} / node {} (not found)", describe_graph_location(), node_id);
    }
    const std::string path = fmt::format("{} / node {} '{}' ({})", describe_graph_location(), node_id, node->get_name(), node->get_factory_type_name());
    const Graph_node_source& source = node->get_source();
    return source.node.empty() ? path : fmt::format("{} from '{}' ({})", path, source.node, source.type);
}

void Graph_editor_window_base::collect_action_nodes()
{
    m_selected_nodes_scratch.clear();
    collect_selected_nodes(m_selected_nodes_scratch);
    if (m_selected_nodes_scratch.empty()) {
        const ax::NodeEditor::NodeId hovered = m_node_editor->GetHoveredNode();
        if (hovered) {
            const std::shared_ptr<Graph_editor_node> node = find_graph_editor_node(static_cast<std::size_t>(hovered.Get()));
            if (node) {
                m_selected_nodes_scratch.push_back(node);
            }
        }
    }
    complete_node_set(m_selected_nodes_scratch);
    std::erase_if(m_selected_nodes_scratch, [this](const std::shared_ptr<Graph_editor_node>& node) -> bool { return !can_copy(*node); });
}

auto Graph_editor_window_base::cut_selected_items() -> bool
{
    collect_action_nodes();
    if (m_selected_nodes_scratch.empty()) {
        return false;
    }
    copy_nodes(m_selected_nodes_scratch);
    remove_items(m_selected_nodes_scratch, {});
    m_node_editor->ClearSelection();
    return true;
}

auto Graph_editor_window_base::copy_selected_items() -> bool
{
    collect_action_nodes();
    if (m_selected_nodes_scratch.empty()) {
        return false;
    }
    copy_nodes(m_selected_nodes_scratch);
    return true;
}

auto Graph_editor_window_base::duplicate_selected_items() -> bool
{
    collect_action_nodes();
    if (m_selected_nodes_scratch.empty()) {
        return false;
    }
    duplicate_nodes(m_selected_nodes_scratch);
    return true;
}

auto Graph_editor_window_base::request_paste() -> bool
{
    if ((get_current_graph() == nullptr) || !can_paste()) {
        return false;
    }
    m_paste_pending = true;
    return true;
}

void Graph_editor_window_base::apply_pending_paste(const ImVec2& rect_min, const ImVec2& rect_max)
{
    if (!m_paste_pending) {
        return;
    }
    m_paste_pending = false;
    const ImVec2 mouse = ImGui::GetMousePos();
    const bool   over  = (mouse.x >= rect_min.x) && (mouse.y >= rect_min.y) && (mouse.x < rect_max.x) && (mouse.y < rect_max.y);
    const ImVec2 screen_position = over ? mouse : ImVec2{0.5f * (rect_min.x + rect_max.x), 0.5f * (rect_min.y + rect_max.y)};
    paste_clipboard(m_node_editor->ScreenToCanvas(screen_position));
}

void Graph_editor_window_base::select_when_drawn(std::vector<std::size_t>&& node_ids)
{
    m_pending_canvas_selection = std::move(node_ids);
}

auto Graph_editor_window_base::group_selected_items() -> bool
{
    return false;
}

void Graph_editor_window_base::apply_canvas_selection()
{
    // Pasted nodes exist on the canvas only after their first draw; the paste
    // deferred this selection to the frame after it created them.
    if (m_pending_canvas_selection.empty()) {
        return;
    }
    m_node_editor->ClearSelection();
    for (const std::size_t node_id : m_pending_canvas_selection) {
        if (!m_hidden_nodes.contains(node_id)) {
            m_node_editor->SelectNode(ax::NodeEditor::NodeId{node_id}, true);
        }
    }
    m_pending_canvas_selection.clear();
}

Graph_editor_window_base::~Graph_editor_window_base() noexcept
{
    if (m_edit_focus_context != nullptr) {
        m_edit_focus_context->selection->on_graph_editor_destroyed(*this);
    }
}

void Graph_editor_window_base::update_edit_focus(App_context& context)
{
    m_edit_focus_context = &context;
    // Level, not edge: a window drawn only while its dock tab is in front would miss the focus gain of a tab switch.
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && (context.selection->get_edit_focus_graph_editor() != this)) {
        context.selection->set_edit_focus_graph_editor(*this);
    }
}

void Graph_editor_window_base::collect_selected_canvas_links(std::vector<std::uintptr_t>&)
{
}

void Graph_editor_window_base::remove_from_canvas(
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links,
    const std::span<const std::uintptr_t>
)
{
    remove_items(nodes, links);
}

auto Graph_editor_window_base::delete_selected_items() -> bool
{
    if (get_current_graph() == nullptr) {
        return false;
    }
    m_selected_nodes_scratch.clear();
    collect_selected_nodes(m_selected_nodes_scratch);
    complete_node_set(m_selected_nodes_scratch);
    m_selected_links_scratch.clear();
    collect_selected_links(m_selected_links_scratch);
    m_selected_canvas_links_scratch.clear();
    collect_selected_canvas_links(m_selected_canvas_links_scratch);
    if (m_selected_nodes_scratch.empty() && m_selected_links_scratch.empty() && m_selected_canvas_links_scratch.empty()) {
        return false;
    }
    remove_from_canvas(m_selected_nodes_scratch, m_selected_links_scratch, m_selected_canvas_links_scratch);
    m_node_editor->ClearSelection();
    return true;
}

void Graph_editor_window_base::collect_selected_links(std::vector<erhe::graph::Link*>& out)
{
    erhe::graph::Graph* graph = get_current_graph();
    if (graph == nullptr) {
        return;
    }
    for (const std::unique_ptr<erhe::graph::Link>& link : graph->get_links()) {
        if (m_node_editor->IsLinkSelected(ax::NodeEditor::LinkId{link.get()})) {
            out.push_back(link.get());
        }
    }
}

auto Graph_editor_window_base::serialize_nodes_json(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes) -> nlohmann::json
{
    // The clipboard format is the asset serialization format (see
    // graph_serialization.hpp) plus a kind tag and per-node canvas positions;
    // links reference node indices + pin slots, links reaching outside the
    // copied set are dropped.
    erhe::graph::Graph* graph = get_current_graph();
    if ((graph == nullptr) || nodes.empty()) {
        return nlohmann::json{};
    }
    nlohmann::json root;
    root["kind"]    = clipboard_kind();
    root["version"] = 1;

    nlohmann::json nodes_json = nlohmann::json::array();
    for (const std::shared_ptr<Graph_editor_node>& node : nodes) {
        nlohmann::json node_json;
        node_json["type"] = node->get_factory_type_name();
        nlohmann::json parameters = nlohmann::json::object();
        node->write_parameters(parameters);
        node_json["parameters"] = parameters;
        if (node->get_ui_width() > 0.0f) {
            node_json["width"] = node->get_ui_width();
        }
        if (node->get_ui_height() > 0.0f) {
            node_json["height"] = node->get_ui_height();
        }
        if (node->get_pin_label_width() != Graph_editor_node::default_pin_label_width) {
            node_json["pin_label_width"] = node->get_pin_label_width();
        }
        if (node->get_input_pin_edge() != Node_edge::left) {
            node_json["input_edge"] = node->get_input_pin_edge();
        }
        if (node->get_output_pin_edge() != Node_edge::right) {
            node_json["output_edge"] = node->get_output_pin_edge();
        }
        const ImVec2 position = get_node_position(*node.get());
        node_json["x"] = position.x;
        node_json["y"] = position.y;
        nodes_json.push_back(node_json);
    }
    root["nodes"] = nodes_json;

    const auto index_of = [&nodes](const erhe::graph::Node* owner) -> int {
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            if (nodes[i].get() == owner) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    nlohmann::json links_json = nlohmann::json::array();
    for (const std::unique_ptr<erhe::graph::Link>& link : graph->get_links()) {
        const int source_node = index_of(link->get_source()->get_owner_node());
        const int sink_node   = index_of(link->get_sink  ()->get_owner_node());
        if ((source_node < 0) || (sink_node < 0)) {
            continue; // link reaches outside the copied set
        }
        nlohmann::json link_json{
            {"source_node", source_node},
            {"source_slot", link->get_source()->get_slot()},
            {"sink_node",   sink_node},
            {"sink_slot",   link->get_sink()->get_slot()}
        };
        // Link routing mid points (absolute canvas positions, like the node
        // "x" / "y" above - paste translates them with the block; pen-tool
        // tangents ride along as offsets). Shared form: graph_link_routing.hpp.
        const ax::NodeEditor::LinkId link_id{link.get()};
        nlohmann::json mid_points_json = write_link_mid_points_json(*m_node_editor, link_id);
        if (!mid_points_json.empty()) {
            link_json["mid_points"] = std::move(mid_points_json);
        }
        // Per-link curve shape (tension / continuity / bias); omitted at the
        // all-zero default.
        float tension    = 0.0f;
        float continuity = 0.0f;
        float bias       = 0.0f;
        m_node_editor->GetLinkCurveParams(link_id, &tension, &continuity, &bias);
        if ((tension != 0.0f) || (continuity != 0.0f) || (bias != 0.0f)) {
            link_json["curve"] = {tension, continuity, bias};
        }
        links_json.push_back(link_json);
    }
    root["links"] = links_json;
    write_clipboard_extras(root, nodes);
    return root;
}

void Graph_editor_window_base::copy_nodes(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    nlohmann::json data = serialize_nodes_json(nodes);
    if (data.is_null()) {
        return; // empty selection / empty state - keep the clipboard intact
    }
    s_clipboard      = std::move(data);
    s_clipboard_kind = clipboard_kind();
}

auto Graph_editor_window_base::can_paste() const -> bool
{
    return !s_clipboard_kind.empty() && (s_clipboard_kind == clipboard_kind());
}

auto Graph_editor_window_base::paste_clipboard(const ImVec2& canvas_position) -> std::vector<std::size_t>
{
    if (!can_paste()) {
        return {};
    }
    std::vector<std::size_t> pasted = paste_nodes(s_clipboard, canvas_position);
    if (!pasted.empty()) {
        m_pending_canvas_selection = pasted;
    }
    return pasted;
}

void Graph_editor_window_base::write_clipboard_extras(nlohmann::json&, const std::vector<std::shared_ptr<Graph_editor_node>>&)
{
}

void Graph_editor_window_base::duplicate_nodes(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    const nlohmann::json data = serialize_nodes_json(nodes);
    if (data.is_null()) {
        return;
    }
    // Offset the duplicate block slightly down-right from the original so it
    // is visibly a copy and grabbable without deselecting.
    constexpr float duplicate_offset = 40.0f; // canvas units
    ImVec2 top_left{FLT_MAX, FLT_MAX};
    for (const std::shared_ptr<Graph_editor_node>& node : nodes) {
        const ImVec2 position = get_node_position(*node.get());
        top_left.x = std::min(top_left.x, position.x);
        top_left.y = std::min(top_left.y, position.y);
    }
    std::vector<std::size_t> pasted = paste_nodes(data, ImVec2{top_left.x + duplicate_offset, top_left.y + duplicate_offset});
    if (!pasted.empty()) {
        m_pending_canvas_selection = std::move(pasted);
    }
}

} // namespace editor
