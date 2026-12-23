#include "schematic/schematic_window.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "operations/property_set_operation.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "schematic/schematic_piece_node.hpp"
#include "schematic/schematic_properties.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // ImRect

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace editor {

Schematic_window::Schematic_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus
)
    : Graph_editor_window_base{imgui_renderer, imgui_windows, "Schematic", "schematic"}
    , m_app_context           {app_context}
{
    set_default_visibility(erhe::imgui::Window_visibility::hidden);
    m_node_editor->EnableMixedSelection(true);
    // The default is almost the color of the connector joins; no link, pin or border of this window is violet.
    constexpr ImVec4 selection_color{0.86f, 0.38f, 1.0f, 1.0f};
    ax::NodeEditor::Style& style = m_node_editor->GetStyle();
    style.Colors[ax::NodeEditor::StyleColor_SelLinkBorder] = selection_color;
    style.Colors[ax::NodeEditor::StyleColor_SelNodeBorder] = selection_color;
    m_selection_subscription = app_message_bus.selection.subscribe(
        [this](Selection_message&) { m_scene_selection_changed = true; }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            if (m_scene_root.lock() == message.scene_root) {
                show_scene({});
            }
            if (Scene_schematic* const schematic = message.scene_root->find_schematic(); schematic != nullptr) {
                m_views.erase(schematic->graph().get_graph_id());
            }
        }
    );
}

auto Schematic_window::get_schematic() const -> std::shared_ptr<Scene_schematic>
{
    return m_schematic.lock();
}

auto Schematic_window::get_current_graph() -> erhe::graph::Graph*
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    return schematic ? &schematic->graph() : nullptr;
}

void Schematic_window::show_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    if (const erhe::graph::Graph* const graph = get_current_graph(); graph != nullptr) {
        const ImVec2 scroll = m_node_editor->GetViewScroll();
        m_views.insert_or_assign(graph->get_graph_id(), Canvas_view{.scroll_x = scroll.x, .scroll_y = scroll.y, .zoom = m_node_editor->GetCurrentZoom()});
    }
    m_scene_root = scene_root;
    m_schematic.reset();
    m_node_editor->ClearSelection();
    m_scene_selection_changed = true;
    if (!scene_root) {
        return;
    }
    m_schematic = std::dynamic_pointer_cast<Scene_schematic>(scene_root->get_schematic(m_app_context).shared_from_this());
    const auto view = m_views.find(get_current_graph()->get_graph_id());
    on_shown_graph_changed((view == m_views.end()) ? View_after_change::content : View_after_change::keep);
    if (view != m_views.end()) {
        m_node_editor->SetView(ImVec2{view->second.scroll_x, view->second.scroll_y}, view->second.zoom);
    }
}

void Schematic_window::imgui()
{
    update_edit_focus(m_app_context);
    apply_focus_request();

    const std::shared_ptr<Scene_root> scene_root = m_app_context.selection->get_active_scene_root();
    if ((scene_root != m_scene_root.lock()) || (scene_root && m_schematic.expired())) {
        show_scene(scene_root);
    }
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    if (!schematic) {
        ImGui::TextUnformatted("No active scene. Click a scene's viewport or hierarchy.");
        return;
    }
    if (schematic->update()) {
        m_scene_selection_changed = true; // a node that is new on the canvas may be selected
    }
    schematic->update_connections();
    if (schematic->get_nodes().empty()) {
        m_is_empty = true;
    } else if (std::exchange(m_is_empty, false)) {
        on_shown_graph_changed(View_after_change::content); // there was nothing to frame
    }
    m_play_hold = m_app_context.operation_stack->get_play_hold(); // asked once per frame
    toolbar_imgui();
    const bool selects_from_scene = m_scene_selection_changed;
    update_connector_drag();
    draw_canvas(m_app_context, "Schematic");
    if (!selects_from_scene && !m_scene_selection_changed && m_node_editor->HasSelectionChanged()) {
        select_in_scene(ImGui::GetIO().KeyCtrl ? Unshown_items::keep_selected : Unshown_items::deselect);
    }
    reveal_node();
    refusal_tooltip();
    if (!m_connect_tip.empty()) {
        ImGui::SetTooltip("%s", m_connect_tip.c_str());
    }
}

void Schematic_window::toolbar_imgui()
{
    ImGui::Text("Scene: %s", m_scene_root.lock()->get_name().c_str());
    ImGui::SameLine();
    const Operation_stack& operation_stack = *m_app_context.operation_stack;
    if (gated_button("Show All Kit Pieces", operation_stack, m_play_hold, "Show All Kit Pieces")) {
        show_all_kit_pieces();
    }
    ImGui::SameLine();
    if (gated_button("Automatic Layout", operation_stack, m_play_hold, "Automatic Layout")) {
        request_automatic_layout(Layout_origin::user_edit);
    }
    if (m_play_hold == Play_hold::playing) {
        ImGui::SameLine();
        ImGui::TextDisabled("A scene plays: the schematic is read only");
    }
}

void Schematic_window::controls_imgui()
{
    if (get_current_graph() == nullptr) {
        ImGui::TextUnformatted("The Schematic window shows no scene.");
        return;
    }
    const Play_gate_scope play_gate{*m_app_context.operation_stack, m_app_context.operation_stack->get_play_hold(), "Add node", Play_gate_extent::group};
    node_palette();
}

void Schematic_window::draw_node(App_context& context, Graph_editor_node& node)
{
    const Schematic_piece_node* const piece      = dynamic_cast<const Schematic_piece_node*>(&node);
    const bool                        is_dormant = (piece != nullptr) && piece->is_dormant();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (is_dormant ? 0.45f : 1.0f));
    ImGui::BeginDisabled(m_play_hold == Play_hold::playing);
    Graph_editor_window_base::draw_node(context, node);
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
}

auto Schematic_window::is_link_allowed(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs) -> bool
{
    if (is_connector_id(lhs.Get()) || is_connector_id(rhs.Get())) {
        if (lhs == rhs) {
            return false; // the drag has not left its pin
        }
        make_connector_join(lhs.Get(), rhs.Get());
        const std::shared_ptr<erhe::scene::Node> moved  = m_connector_join.moved.lock();
        const std::shared_ptr<erhe::scene::Node> target = m_connector_join.target.lock();
        const bool                               allows = m_connector_join.refusal.empty() && moved && target;
        m_connect_tip = allows
            ? fmt::format("Moves '{}': its '{}' to '{}' of '{}'", moved->get_name(), m_connector_join.connector, m_connector_join.target_connector, target->get_name())
            : m_connector_join.refusal;
        return allows;
    }
    return (m_play_hold != Play_hold::playing) && Graph_editor_window_base::is_link_allowed(lhs, rhs);
}

auto Schematic_window::connect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    return schematic && schematic->connect(source_pin, sink_pin);
}

void Schematic_window::disconnect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin)
{
    if (const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock(); schematic) {
        schematic->disconnect(source_pin, sink_pin);
    }
}

void Schematic_window::collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out)
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    if (!schematic) {
        return;
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic->get_nodes()) {
        if (is_on_canvas(*node) && m_node_editor->IsNodeSelected(ax::NodeEditor::NodeId{node->get_id()})) {
            out.push_back(node);
        }
    }
}

auto Schematic_window::find_graph_editor_node(const std::size_t node_id) -> std::shared_ptr<Graph_editor_node>
{
    if (const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock(); schematic) {
        for (const std::shared_ptr<Geometry_graph_node>& node : schematic->get_nodes()) {
            if (node->get_id() == node_id) {
                return node;
            }
        }
    }
    return {};
}

auto Schematic_window::get_referenced_scene_node(const Graph_editor_node& node) const -> std::shared_ptr<erhe::scene::Node>
{
    const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(&node);
    if (const Schematic_handle_node* const handle = dynamic_cast<const Schematic_handle_node*>(&node); handle != nullptr) {
        return handle->get_anchor();
    }
    return (piece != nullptr) ? piece->get_referenced_scene_node() : std::shared_ptr<erhe::scene::Node>{};
}

auto Schematic_window::takes_node(const erhe::graph::Node& node) const -> bool
{
    const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(&node);
    return (piece == nullptr) || !piece->is_hidden();
}

namespace {

// Why the parameter at the pin does not have its link's value; null when it has.
[[nodiscard]] auto get_pin_refusal(const erhe::graph::Pin& pin) -> const char*
{
    const Schematic_piece_node* const piece = pin.is_source() ? nullptr : dynamic_cast<const Schematic_piece_node*>(pin.get_owner_node());
    return ((piece != nullptr) && !piece->get_refusal(pin.get_slot()).empty()) ? piece->get_refusal(pin.get_slot()).c_str() : nullptr;
}

} // anonymous namespace

auto Schematic_window::is_connection_hidden(const Schematic_connection& connection) const -> bool
{
    return get_pin_filter().is_hidden((connection.kind == Schematic_connection_kind::surface) ? c_surface_pin_key : c_join_pin_key);
}

void Schematic_window::draw_links(erhe::graph::Graph& graph)
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    // Below the links of parameters.
    for (const auto& [owner_id, owner] : schematic->get_connections().get_owners()) {
        const Schematic_piece_node* const piece = schematic->find_canvas_piece(owner_id);
        if (piece == nullptr) {
            continue;
        }
        for (const Schematic_connection& connection : owner.records) {
            if (is_connection_hidden(connection)) {
                continue;
            }
            if (const Schematic_piece_node* const target = schematic->find_canvas_piece(connection.target_id); target != nullptr) {
                draw_connection(*piece, *target, connection);
            } // else the owner's row has a stub
        }
    }
    Graph_editor_window_base::draw_links(graph);
}

void Schematic_window::draw_connection(const Schematic_piece_node& owner, const Schematic_piece_node& target, const Schematic_connection& connection)
{
    const Schematic_side owner_side    = get_connection_side(owner.get_canvas_x(),   target.get_canvas_x());
    const Schematic_side target_side   = get_connection_side(target.get_canvas_x(), owner.get_canvas_x());
    const bool           is_surface    = connection.kind == Schematic_connection_kind::surface;
    const bool           is_dormant    = connection.state == Schematic_connection_state::dormant;
    ImVec4 color = ImGui::ColorConvertU32ToFloat4(is_surface ? c_surface_color : c_connector_color);
    color.w = is_dormant ? 0.55f : 0.9f;
    m_node_editor->Link(
        ax::NodeEditor::LinkId{connection.link_id},
        ax::NodeEditor::PinId{connection.owner_pin_ids [static_cast<std::size_t>(owner_side)]},
        ax::NodeEditor::PinId{connection.target_pin_ids[static_cast<std::size_t>(target_side)]},
        color, 2.5f,
        static_cast<ax::NodeEditor::LinkFlags>(ax::NodeEditor::LinkFlags_FixedRoute | (is_dormant ? ax::NodeEditor::LinkFlags_Dashed : 0))
    );
}

void Schematic_window::extra_context_menus()
{
    m_node_editor->Suspend();
    ax::NodeEditor::PinId pin_id{};
    if (m_node_editor->ShowPinContextMenu(&pin_id) && is_connector_id(pin_id.Get())) {
        m_menu_pin_id = pin_id.Get();
        ImGui::OpenPopup("schematic_connector_menu");
    }
    if (ImGui::BeginPopup("schematic_connector_menu")) {
        connector_menu();
        ImGui::EndPopup();
    }
    m_node_editor->Resume();
}

void Schematic_window::connector_menu()
{
    const Connector_pin pin      = find_connector_pin(m_menu_pin_id);
    bool                has_item = false;
    if (pin.piece != nullptr) {
        const std::size_t scene_node_id = get_connector_scene_node_id(m_menu_pin_id);
        for (const Schematic_connection_end& end : pin.piece->get_connector_rows().get_ends()) {
            if (get_pin_name(end) != pin.connector) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Node> other      = end.other.lock();
            const std::string                        other_name = other ? other->get_name() : std::string{"(missing)"};
            has_item = true;
            const bool        is_owner = end.role == Schematic_connection_role::owner;
            const std::string remove   = fmt::format("Remove Connection to '{}'###remove {}", other_name, end.other_id);
            if (ImGui::MenuItem(remove.c_str(), nullptr, false, m_play_hold != Play_hold::playing)) {
                const std::uintptr_t link_id = (end.kind == Schematic_connection_kind::surface)
                    ? make_connector_link_id(is_owner ? scene_node_id : end.other_id, get_surface_pin_name(Schematic_connection_role::owner))
                    : make_connector_link_id(is_owner ? scene_node_id : end.other_id, is_owner ? end.connector : end.other_connector);
                queue_removal({}, {}, std::span<const std::uintptr_t>{&link_id, 1});
            }
            if (!other) {
                continue;
            }
            if (ImGui::MenuItem(fmt::format("Show '{}'###show {}", other->get_name(), end.other_id).c_str())) {
                m_app_context.imgui_windows->queue([this, weak_other = end.other]() {
                    const std::shared_ptr<erhe::scene::Node> node = weak_other.lock();
                    if (node && m_app_context.app_scenes->is_host_registered(node->get_item_host())) {
                        show_node(node);
                    }
                });
            }
        }
    }
    if (!has_item) {
        ImGui::TextDisabled("Not connected");
    }
}

auto Schematic_window::get_connect_tip() const -> const std::string&
{
    return m_connect_tip;
}

auto Schematic_window::get_new_link_style(const New_link new_link) const -> New_link_style
{
    if (m_connect_tip.empty()) {
        return Graph_editor_window_base::get_new_link_style(new_link);
    }
    return New_link_style{.color = ImGui::ColorConvertU32ToFloat4((new_link == New_link::allowed) ? c_connector_color : c_refused_color), .thickness = 2.5f};
}

auto Schematic_window::find_connector_pin(const std::uintptr_t pin_id) const -> Connector_pin
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    if (!schematic || !is_connector_id(pin_id)) {
        return {};
    }
    const std::size_t                 scene_node_id = get_connector_scene_node_id(pin_id);
    const Schematic_piece_node* const piece         = schematic->find_canvas_piece(scene_node_id);
    if (piece != nullptr) {
        for (const std::string& name : piece->get_connector_rows().get_pin_names()) {
            if ((make_connector_pin_id(scene_node_id, name, Schematic_side::left) == pin_id) || (make_connector_pin_id(scene_node_id, name, Schematic_side::right) == pin_id)) {
                return Connector_pin{.piece = piece, .connector = name};
            }
        }
    }
    return {};
}

void Schematic_window::update_connector_drag()
{
    m_connect_tip.clear();
    const std::uintptr_t dragged    = m_node_editor->GetDraggedPin().Get();
    const std::uintptr_t dragged_id = is_connector_id(dragged) ? dragged : 0;
    if (dragged_id == m_dragged_pin_id) {
        return;
    }
    m_dragged_pin_id = dragged_id;
    m_connector_join = Connector_join{};
    // At the begin and the end of a drag only.
    const Connector_pin pin = find_connector_pin(dragged_id);
    std::optional<Kit_connector_types> types;
    if ((pin.piece != nullptr) && !pin.piece->get_connector_rows().is_connected(pin.connector)) {
        if (const Schematic_connector* const connector = pin.piece->get_connector_rows().find_connector(pin.connector); connector != nullptr) {
            types = connector->types;
        }
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.lock()->get_nodes()) {
        if (Schematic_piece_node* const piece = dynamic_cast<Schematic_piece_node*>(node.get()); piece != nullptr) {
            piece->set_connector_drag((piece == pin.piece) ? std::optional<Kit_connector_types>{} : types);
        }
    }
}

void Schematic_window::make_connector_join(const std::uintptr_t start_pin_id, const std::uintptr_t end_pin_id)
{
    if ((m_connector_join.start_pin_id == start_pin_id) && (m_connector_join.end_pin_id == end_pin_id)) {
        return;
    }
    m_connector_join = Connector_join{.start_pin_id = start_pin_id, .end_pin_id = end_pin_id};
    m_connector_join.refusal = refuse_connector_join();
}

auto Schematic_window::refuse_connector_join() -> std::string
{
    if (m_play_hold == Play_hold::playing) {
        return "A scene plays: the schematic is read only";
    }
    Connector_pin start = find_connector_pin(m_connector_join.start_pin_id);
    Connector_pin end   = find_connector_pin(m_connector_join.end_pin_id);
    if ((start.piece == nullptr) || (end.piece == nullptr)) {
        return "A connector joins a connector, not a parameter";
    }
    for (const Connector_pin& pin : {start, end}) {
        if ((pin.connector == get_surface_pin_name(Schematic_connection_role::owner)) || (pin.connector == get_surface_pin_name(Schematic_connection_role::target))) {
            return "Snap a piece to a surface to make it rest there";
        }
    }
    if (start.piece == end.piece) {
        return fmt::format("'{}' cannot connect to itself", start.piece->get_title());
    }
    for (const Connector_pin& pin : {start, end}) {
        if (pin.piece->get_connector_rows().is_connected(pin.connector)) {
            return fmt::format("'{}' of '{}' is connected already: remove that connection first", pin.connector, pin.piece->get_title());
        }
    }
    // The piece the drag starts at moves; a floor layout stays, and the piece at the other end moves instead.
    if (!carries_kit_piece(*start.piece->get_referenced_scene_node())) {
        std::swap(start, end);
    }
    const std::shared_ptr<erhe::scene::Node> moved  = start.piece->get_referenced_scene_node();
    const std::shared_ptr<erhe::scene::Node> target = end.piece->get_referenced_scene_node();
    if (!carries_kit_piece(*moved)) {
        return "Neither end is a kit piece, which the join could move";
    }
    m_connector_join.moved            = moved;
    m_connector_join.target           = target;
    m_connector_join.connector        = start.connector;
    m_connector_join.target_connector = end.connector;
    const Kit_attach_check attach = m_app_context.level_kits->check_attach(*moved, *target);
    if (attach.refusal != Kit_attach_refusal::none) {
        return attach.message; // the join would leave no connection to show
    }
    return m_app_context.level_kits->check_connect(
        *m_scene_root.lock(), moved, Kit_connect{.connector = m_connector_join.connector, .target = target, .target_connector = m_connector_join.target_connector}
    );
}

void Schematic_window::create_link(const ax::NodeEditor::PinId& lhs, const ax::NodeEditor::PinId& rhs)
{
    if (!is_connector_id(lhs.Get())) {
        Graph_editor_window_base::create_link(lhs, rhs);
        return;
    }
    m_app_context.imgui_windows->queue([this, join = m_connector_join]() {
        const std::shared_ptr<erhe::scene::Node> moved  = join.moved.lock();
        const std::shared_ptr<erhe::scene::Node> target = join.target.lock();
        if (!moved || !target || !m_app_context.app_scenes->is_host_registered(moved->get_item_host())) {
            return;
        }
        Scene_root&              scene_root = *static_cast<Scene_root*>(moved->get_item_host()); // Scene items are hosted by their Scene_root.
        const Kit_connect_result result     = m_app_context.level_kits->connect_piece(
            scene_root, moved, Kit_connect{.connector = join.connector, .target = target, .target_connector = join.target_connector}
        );
        if (!result.error.empty()) {
            m_app_context.operation_stack->note_refusal(result.error); // logs it
        }
    });
}

void Schematic_window::collect_selected_canvas_links(std::vector<std::uintptr_t>& out)
{
    if (const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock(); schematic) {
        for (const auto& [owner_id, owner] : schematic->get_connections().get_owners()) {
            for (const Schematic_connection& connection : owner.records) {
                if (!is_connection_hidden(connection) && m_node_editor->IsLinkSelected(ax::NodeEditor::LinkId{connection.link_id})) {
                    out.push_back(connection.link_id);
                }
            }
        }
    }
}

void Schematic_window::remove_from_canvas(
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links,
    const std::span<const std::uintptr_t>                  canvas_links
)
{
    if (canvas_links.empty()) {
        remove_items(nodes, links);
    } else if (m_play_hold != Play_hold::playing) {
        queue_removal(nodes, links, canvas_links);
    }
}

void Schematic_window::queue_removal(
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links,
    const std::span<const std::uintptr_t>                  connection_link_ids
)
{
    std::vector<Graph_link_record<Geometry_graph_node>> link_records;
    for (const erhe::graph::Link* const link : links) {
        link_records.push_back(make_graph_link_record<Geometry_graph_node>(link->get_source(), link->get_sink()));
    }
    m_app_context.imgui_windows->queue(
        [this, weak_schematic = m_schematic, nodes, link_records = std::move(link_records), ids = std::vector<std::uintptr_t>{connection_link_ids.begin(), connection_link_ids.end()}]() {
            const std::shared_ptr<Scene_schematic> schematic = weak_schematic.lock();
            if (!schematic || !m_app_context.app_scenes->is_host_registered(schematic->get_item_host())) {
                return;
            }
            schematic->update();
            schematic->update_connections();
            std::vector<erhe::graph::Link*> found_links;
            for (const Graph_link_record<Geometry_graph_node>& record : link_records) {
                erhe::graph::Pin* const source_pin = resolve_graph_pin_record(record.source_node->get_output_pins(), record.source_pin);
                erhe::graph::Pin* const sink_pin   = resolve_graph_pin_record(record.sink_node  ->get_input_pins (), record.sink_pin);
                erhe::graph::Link* const link      = ((source_pin != nullptr) && (sink_pin != nullptr)) ? find_graph_link(source_pin, sink_pin) : nullptr;
                if (link != nullptr) {
                    found_links.push_back(link);
                }
            }
            std::vector<Kit_connection_record> records;
            for (const std::uintptr_t id : ids) {
                const Schematic_connections::Owner* const owner = schematic->get_connections().find_owner(get_connector_scene_node_id(id));
                const std::shared_ptr<erhe::scene::Node>  node  = (owner != nullptr) ? owner->node.lock() : std::shared_ptr<erhe::scene::Node>{};
                if (!node) {
                    continue;
                }
                for (const Schematic_connection& connection : owner->records) {
                    if (connection.link_id == id) {
                        const bool is_surface = connection.kind == Schematic_connection_kind::surface;
                        records.push_back(Kit_connection_record{.node = node, .connector = is_surface ? std::optional<std::string>{} : std::optional<std::string>{connection.connector}});
                    }
                }
            }
            schematic->remove_items(nodes, found_links, records);
            m_scene_selection_changed = true;
        }
    );
}

auto Schematic_window::get_link_color(const erhe::graph::Link& link) const -> ImVec4
{
    return (get_pin_refusal(*link.get_sink()) != nullptr) ? ImGui::ColorConvertU32ToFloat4(c_refused_color) : Graph_editor_window_base::get_link_color(link);
}

void Schematic_window::refusal_tooltip()
{
    const ax::NodeEditor::PinId  pin_id  = m_node_editor->GetHoveredPin();
    const ax::NodeEditor::LinkId link_id = m_node_editor->GetHoveredLink();
    if (!pin_id && !link_id) {
        return;
    }
    for (const std::unique_ptr<erhe::graph::Link>& link : m_schematic.lock()->graph().get_links()) {
        if ((ax::NodeEditor::PinId{link->get_sink()} != pin_id) && (ax::NodeEditor::LinkId{link.get()} != link_id)) {
            continue;
        }
        if (const char* const refusal = get_pin_refusal(*link->get_sink()); refusal != nullptr) {
            ImGui::SetTooltip("The piece keeps its last value: %s", refusal);
            return;
        }
    }
}

auto Schematic_window::can_copy(const Graph_editor_node& node) const -> bool
{
    return dynamic_cast<const Schematic_piece_node*>(&node) == nullptr;
}

auto Schematic_window::lays_out_stacked_nodes() const -> bool
{
    return false; // the places are the plan of the level
}

auto Schematic_window::get_lone_node_columns(const std::size_t lone_node_count) const -> std::size_t
{
    return static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(lone_node_count))));
}

auto Schematic_window::get_pin_kind_name(const std::size_t key) const -> std::string
{
    return (key == c_join_pin_key) ? "joins" : ((key == c_surface_pin_key) ? "rests on" : geometry_pin_type_name(key));
}

auto Schematic_window::get_pin_kind_color(const std::size_t key) const -> ImU32
{
    return (key == c_join_pin_key) ? c_connector_color : ((key == c_surface_pin_key) ? c_surface_color : get_geometry_pin_color(key));
}

void Schematic_window::collect_canvas_pin_kinds(std::vector<Pin_kind>& out) const
{
    for (const std::size_t key : {c_join_pin_key, c_surface_pin_key}) {
        out.push_back(Pin_kind{.key = key, .name = get_pin_kind_name(key), .color = get_pin_kind_color(key)});
    }
}

auto Schematic_window::can_hide_with_pins(const erhe::graph::Node& node) const -> bool
{
    return dynamic_cast<const Schematic_piece_node*>(&node) == nullptr;
}

auto Schematic_window::clipboard_kind() const -> const char*
{
    return "schematic";
}

auto Schematic_window::paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    return schematic ? schematic->paste_nodes(clipboard, position) : std::vector<std::size_t>{};
}

void Schematic_window::copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    copy_nodes(nodes);
}

auto Schematic_window::paste_clipboard_nodes(const ImVec2& position) -> std::vector<std::size_t>
{
    return paste_clipboard(position);
}

void Schematic_window::remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, const std::span<erhe::graph::Link* const> links)
{
    if (const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock(); schematic) {
        schematic->remove_items(nodes, links);
        m_scene_selection_changed = true; // the caller clears the canvas selection, that of pieces which stay too
    }
}

void Schematic_window::show_all_kit_pieces()
{
    if (const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock(); schematic) {
        log_graph_editor->info("Schematic: {} hidden kit pieces show again", schematic->show_all_kit_pieces());
    }
}

void Schematic_window::background_context_menu_extra_items()
{
    ImGui::Separator();
    if (ImGui::MenuItem("Show All Kit Pieces", nullptr, false, m_play_hold != Play_hold::playing)) {
        show_all_kit_pieces();
    }
}

void Schematic_window::build_palette()
{
    if (!m_palette_categories.empty()) {
        return;
    }
    m_palette_categories = {
        Palette_category{
            .name    = "Values",
            .entries = {
                Palette_entry{.type_name = "float",   .label = "Float"},
                Palette_entry{.type_name = "integer", .label = "Integer"},
                Palette_entry{.type_name = "bool",    .label = "Bool"},
                Palette_entry{.type_name = "vector",  .label = "Vector"},
                Palette_entry{.type_name = "components", .label = "Components"},
                Palette_entry{.type_name = "math",    .label = "Math"},
                Palette_entry{.type_name = "expression", .label = "Expression"},
                Palette_entry{.type_name = "compare", .label = "Compare"},
                Palette_entry{.type_name = "random",  .label = "Random"},
                Palette_entry{.type_name = "frame",   .label = "Frame"}
            }
        },
        Palette_category{
            .name    = "Handles",
            .entries = {
                Palette_entry{.type_name = std::string{c_handle_distance_type_name}, .label = "Distance Handle"},
                Palette_entry{.type_name = std::string{c_handle_angle_type_name},    .label = "Angle Handle"},
                Palette_entry{.type_name = std::string{c_handle_point_type_name},    .label = "Point Handle"}
            }
        },
        Palette_category{
            .name    = "Switch",
            .entries = {
                Palette_entry{.type_name = "switch_float", .label = "Switch Float"},
                Palette_entry{.type_name = "switch_int",   .label = "Switch Integer"},
                Palette_entry{.type_name = "switch_vec3",  .label = "Switch Vector"}
            }
        }
    };
    for (const Palette_category& category : m_palette_categories) {
        for (const Palette_entry& entry : category.entries) {
            ERHE_VERIFY(get_schematic_kind().offers(entry.type_name));
        }
    }
}

auto Schematic_window::find_free_place(const Scene_schematic& schematic) -> ImVec2
{
    constexpr float  step  = 40.0f; // canvas units
    constexpr int    count = 8;
    constexpr ImVec2 footprint{225.0f, 290.0f}; // of a node with many rows, the space around it included
    ImVec2           view_min{};
    ImVec2           view_max{};
    m_node_editor->GetCanvasScreenRect(view_min, view_max);
    const ImVec2 first = m_node_editor->ScreenToCanvas(view_min);
    const ImVec2 last  = m_node_editor->ScreenToCanvas(view_max);

    std::vector<ImRect> taken;
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic.get_nodes()) {
        if (is_on_canvas(*node)) {
            const ImVec2 position = get_node_position(*node);
            const ImVec2 size     = get_node_size(*node); // zero until it is drawn
            taken.emplace_back(position, position + ImVec2{(size.x > 0.0f) ? size.x : footprint.x, (size.y > 0.0f) ? size.y : footprint.y});
        }
    }
    for (float y = first.y + step; (y + footprint.y) <= last.y; y += step) {
        for (float x = first.x + step; (x + footprint.x) <= last.x; x += step) {
            const ImRect place{ImVec2{x, y}, ImVec2{x, y} + footprint};
            if (std::ranges::none_of(taken, [&place](const ImRect& rect) { return rect.Overlaps(place); })) {
                return ImVec2{x, y};
            }
        }
    }
    // The view is full: in its corner, each a little further down than the last.
    const float offset = step * static_cast<float>(1 + (m_spawn_count++ % count));
    return ImVec2{first.x + offset, first.y + offset};
}

void Schematic_window::add_node_from_palette(const std::string& type_name, const ImVec2* const spawn_position)
{
    const std::shared_ptr<Scene_schematic> schematic = m_schematic.lock();
    if (!schematic) {
        return;
    }
    const ImVec2 position = (spawn_position != nullptr) ? *spawn_position : find_free_place(*schematic);
    std::string refusal;
    if (schematic->add_node_of_type(type_name, &position, refusal) == nullptr) {
        log_graph_editor->warn("Schematic: no '{}' node was added: {}", type_name, refusal);
    }
}

auto Schematic_window::describe_graph_location() -> std::string
{
    const std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    return scene_root ? fmt::format("schematic: scene '{}'", scene_root->get_name()) : std::string{"schematic (no scene)"};
}

void Schematic_window::apply_canvas_selection()
{
    Graph_editor_window_base::apply_canvas_selection();
    if (m_scene_selection_changed) {
        select_from_scene();
    }
}

void Schematic_window::select_from_scene()
{
    m_scene_selection_changed = false;
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.lock()->get_nodes()) {
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(node.get());
        if (piece == nullptr) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> scene_node  = piece->get_shown_scene_node();
        const bool                               is_selected = scene_node && scene_node->is_selected();
        const ax::NodeEditor::NodeId             node_id{node->get_id()};
        if (is_selected == m_node_editor->IsNodeSelected(node_id)) {
            continue;
        }
        if (is_selected) {
            m_node_editor->SelectNode(node_id, true);
        } else {
            m_node_editor->DeselectNode(node_id);
        }
    }
}

void Schematic_window::select_nodes(const std::vector<std::size_t>& node_ids)
{
    select_canvas_nodes(node_ids);
    select_in_scene(Unshown_items::deselect);
}

void Schematic_window::select_in_scene(const Unshown_items unshown_items)
{
    {
        const Scoped_selection_change selection_change{*m_app_context.selection}; // one message
        write_scene_selection(unshown_items);
    }
    m_scene_selection_changed = false; // the message told of what the canvas has
}

void Schematic_window::write_scene_selection(const Unshown_items unshown_items)
{
    Selection& selection     = *m_app_context.selection;
    bool       selects_piece = false;
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.lock()->get_nodes()) {
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(node.get());
        const std::shared_ptr<erhe::scene::Node> scene_node = (piece != nullptr) ? piece->get_shown_scene_node() : std::shared_ptr<erhe::scene::Node>{};
        if (!scene_node) {
            continue;
        }
        const bool is_selected = m_node_editor->IsNodeSelected(ax::NodeEditor::NodeId{node->get_id()});
        selects_piece = selects_piece || is_selected;
        if (is_selected && !scene_node->is_selected()) {
            selection.add_to_selection(scene_node);
        } else if (!is_selected && scene_node->is_selected()) {
            selection.remove_from_selection(scene_node);
        }
    }
    if (!selects_piece || (unshown_items == Unshown_items::keep_selected)) {
        return;
    }
    // A plain click on a piece replaces the scene's selection, as in a viewport: what the canvas does not show goes too.
    const std::shared_ptr<Scene_root>                   scene_root = m_scene_root.lock();
    const std::vector<std::shared_ptr<erhe::Item_base>> hosted     = selection.get_hosted_selection(scene_root.get()); // a copy: it changes
    for (const std::shared_ptr<erhe::Item_base>& item : hosted) {
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node || !m_schematic.lock()->find_piece_node(*node)) {
            selection.remove_from_selection(item);
        }
    }
}

void Schematic_window::open(const std::shared_ptr<Scene_root>& scene_root)
{
    m_app_context.selection->set_active_scene_root(scene_root);
    request_window_focus(); // also from behind another dock tab
}

void Schematic_window::show_node(const std::shared_ptr<erhe::scene::Node>& node)
{
    const std::shared_ptr<Scene_root> scene_root = static_cast<Scene_root*>(node->get_item_host())->shared_from_this(); // Scene items are hosted by their Scene_root.
    if (!node->get_value(Schematic::shown_property)) {
        const erhe::property::Dependency_property& property = Schematic::shown_property.get();
        const Operation_outcome outcome = m_app_context.operation_stack->execute_now(
            std::make_shared<Property_set_operation>(
                node, property, node->read_local_state(property), erhe::property::Local_state{erhe::property::Property_value{true}}
            )
        );
        if (outcome == Operation_outcome::refused) {
            return; // logged by the stack
        }
    }
    open(scene_root);
    m_app_context.selection->clear_selection(scene_root.get());
    m_app_context.selection->add_to_selection(node);
    m_revealed_node = node;
}

void Schematic_window::show_driver(const std::shared_ptr<erhe::scene::Node>& piece, const Kit_parameter& parameter)
{
    const std::shared_ptr<Scene_root> scene_root = static_cast<Scene_root*>(piece->get_item_host())->shared_from_this(); // Scene items are hosted by their Scene_root.
    Scene_schematic* const            schematic  = scene_root->find_schematic();
    const erhe::graph::Pin* const     driver     = (schematic != nullptr) ? schematic->find_driver(*piece, parameter) : nullptr;
    if (driver == nullptr) {
        return;
    }
    const std::shared_ptr<Geometry_graph_node>  driver_node  = std::static_pointer_cast<Geometry_graph_node>(driver->get_owner_node()->node_from_this());
    const std::shared_ptr<Schematic_piece_node> driver_piece = std::dynamic_pointer_cast<Schematic_piece_node>(driver_node);
    if (driver_piece) {
        show_node(driver_piece->get_referenced_scene_node()); // a dormant one drives nothing
        return;
    }
    open(scene_root);
    m_revealed_value_node = driver_node;
}

void Schematic_window::reveal_node()
{
    if (const std::shared_ptr<Geometry_graph_node> value_node = m_revealed_value_node.lock(); value_node && !m_scene_selection_changed && find_graph_editor_node(value_node->get_id())) {
        m_revealed_value_node.reset();
        select_nodes({value_node->get_id()});
        on_shown_graph_changed(View_after_change::keep);
        m_node_editor->NavigateToSelection(false, 0.0f);
        return;
    }
    const std::shared_ptr<erhe::scene::Node> node = m_revealed_node.lock();
    if (!node) {
        return;
    }
    const std::shared_ptr<Schematic_piece_node> piece = m_schematic.lock()->find_piece_node(*node);
    if (!piece || m_scene_selection_changed) {
        return; // not on the canvas yet
    }
    m_revealed_node.reset();
    select_canvas_nodes({piece->get_id()}); // value nodes selected before go
    on_shown_graph_changed(View_after_change::keep); // no pending framing of the whole graph moves the view again
    m_node_editor->NavigateToSelection(false, 0.0f);
}

} // namespace editor
