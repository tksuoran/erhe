#ifndef IMGUI_DEFINE_MATH_OPERATORS
#   define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "geometry_graph/geometry_graph_window.hpp"
#include "editor_item_bits.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "geometry_graph/geometry_graph_residency.hpp"
#include "geometry_graph/geometry_graph_snapshot.hpp"
#include "geometry_graph/geometry_graph_timing.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/geometry_node_grouping.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_bake_item.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/geometry_output_node.hpp"
#include "geometry_graph/nodes/geometry_source_nodes.hpp"
#include "geometry_graph/nodes/conway_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "brushes/brush.hpp"
#include "app_scenes.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "content_library/content_library.hpp"
#include "graph_editor/graph_clipboard.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "preview/brush_preview.hpp"
#include "preview/preview_texture_pool.hpp"
#include "geometry_graph/nodes/sdf_function_node.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "scene/scene_root.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "tools/selection_tool.hpp"
#include "windows/inventory_slot_payload.hpp"
#include "windows/item_reference.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_file/file.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_task/task.hpp"
#include "erhe_window/window.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>
#include <taskflow/taskflow.hpp>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_dialog.h>
#endif

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <unordered_set>

namespace editor {

namespace {

constexpr std::size_t c_fixed_group_entry_count = 3; // of the palette category "Groups"; those of the graph follow them

// Incremental evaluation: structural edits mark only the directly affected
// nodes dirty; Geometry_graph::evaluate() propagates dirtiness downstream.
void mark_sink_node_dirty(erhe::graph::Pin* sink_pin)
{
    Geometry_graph_node* sink_node = dynamic_cast<Geometry_graph_node*>(sink_pin->get_owner_node());
    if (sink_node != nullptr) {
        sink_node->mark_dirty();
    }
}

// The nodes of the graph and those of its entered groups, which have previews too.
template <typename Visit>
void visit_shown_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, const Visit& visit)
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        visit(*node);
        const Group_node* const group = dynamic_cast<const Group_node*>(node.get());
        if ((group != nullptr) && group->is_open()) {
            visit_shown_nodes(group->get_subgraph_nodes(), visit);
        }
    }
}

auto next_dirty_producer(
    const std::shared_ptr<Graph_mesh>& graph,
    std::unordered_set<const Graph_mesh*>& seen
) -> std::shared_ptr<Graph_mesh>
{
    seen.insert(graph.get());
    std::shared_ptr<Graph_mesh> dirty_producer;
    visit_geometry_graph_nodes(graph->nodes(), [&dirty_producer, &seen](Geometry_graph_node& node) {
        const Scene_mesh_geometry_node* source = dynamic_cast<const Scene_mesh_geometry_node*>(&node);
        if (dirty_producer || (source == nullptr)) {
            return;
        }
        const std::shared_ptr<Graph_mesh> producer = source->get_graph_mesh_producer();
        if (producer && producer->graph().is_evaluation_needed() && !seen.contains(producer.get())) {
            dirty_producer = producer;
        }
    });
    return dirty_producer ? next_dirty_producer(dirty_producer, seen) : graph;
}

}

Geometry_graph_window::Geometry_graph_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    std::string_view             title,
    std::string_view             ini_label
)
    : Graph_editor_window_base{imgui_renderer, imgui_windows, title, ini_label}
    , m_app_context           {app_context}
{
    // The window edits an explicit target Graph_mesh (issue #252); when the
    // target is unset it shows an empty state (see resolve_target).
    m_node_editor = std::make_unique<ax::NodeEditor::EditorContext>(nullptr);

    // Input pins are drawn with PivotAlignment {-0.75, 0.5}, which leaves a
    // gap between the link end and the pin for an arrowhead. The default
    // style has PinArrowSize/Width = 0 (no arrowhead), so match the Graph
    // window's arrow settings or the gap renders empty.
    ax::NodeEditor::Style& style = m_node_editor->GetStyle();
    style.PinArrowSize  = 14.0f;
    style.PinArrowWidth = 14.0f;

    // Node edges / corners get sizing cursors and left-drag resizing; the
    // resulting size is adopted into the node's requested extent each frame
    // (apply_node_resize, after the canvas End()).
    m_node_editor->EnableNodeResize(true);
    // Delete and the clipboard keys are routed by the edit focus (doc/editor/selection.md "Edit focus").
    m_node_editor->EnableEditKeys(false);
    if (m_app_context.app_message_bus != nullptr) {
        m_file_chosen_subscription = m_app_context.app_message_bus->geometry_group_file_chosen.subscribe(
            [this](Geometry_group_file_chosen_message& message) { on_group_file_chosen(message); }
        );
    }
}

Geometry_graph_window::~Geometry_graph_window() noexcept
{
    if (m_announced_level != nullptr) {
        m_app_context.geometry_graph_residency->set_shown_level(*this, {});
    }
    // The worker reaches the run through m_evaluation_run's ownership; it must end before the run does.
    if (m_evaluation_run) {
        std::unique_lock<std::mutex> lock{m_evaluation_run->mutex};
        m_evaluation_run->condition.wait(lock, [this]() { return m_evaluation_run->done; });
    }
}

auto Geometry_graph_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void Geometry_graph_window::hidden()
{
    m_drawn = false;
    announce_shown_level();
    if (!m_entered_levels.empty() && !is_window_visible()) { // closed, not behind another tab
        m_imgui_windows.queue([this]() { leave_all_groups(); });
    }
}

void Geometry_graph_window::announce_shown_level()
{
    const std::shared_ptr<Geometry_graph_level> shown = m_drawn ? m_level : std::shared_ptr<Geometry_graph_level>{};
    if (shown.get() == m_announced_level) {
        return;
    }
    m_announced_level = shown.get();
    m_app_context.geometry_graph_residency->set_shown_level(*this, shown);
    if (!m_app_context.geometry_graph_residency->has_shown_graph() && (m_app_context.brush_preview != nullptr)) {
        m_app_context.brush_preview->release_depth_textures(); // the large sizes only graph previews needed
    }
}

void Geometry_graph_window::resolve_target()
{
    // Issue #252: the window edits an explicit target, not the global
    // selection. Lock the weak_ptr; a deleted asset resolves to null.
    std::shared_ptr<Graph_mesh> target = m_target.lock();
    // Self-healing against the scene-close bug class (see doc/editor/coding_rules.md
    // "Scene-hosted references in editor parts"): weak_ptr expiry can
    // never signal a scene close, because this window's own m_graph_mesh
    // shared_ptr keeps the asset alive. Drop a target whose hosting scene
    // is no longer registered so the window cannot keep showing (and
    // editing) closed-scene content. A host-less asset (library orphan,
    // e.g. removed from the library while an undo entry keeps it alive)
    // stays editable, as before.
    if (target && (m_app_context.app_scenes != nullptr)) {
        erhe::Item_host* const item_host = target->get_item_host();
        if ((item_host != nullptr) && !m_app_context.app_scenes->is_host_registered(item_host)) {
            m_target.reset();
            target.reset();
        }
    }
    if (m_graph_mesh != target) {
        m_graph_mesh = target;
        // Restart the spawn grid for the newly edited graph so new nodes do
        // not continue from another graph's high-water mark.
        m_spawn_count = 0;
    }
    resolve_levels();
}

void Geometry_graph_window::resolve_levels()
{
    std::shared_ptr<Group_node> shown;
    std::size_t                 valid_count = 0;
    for (const Entered_level& level : m_entered_levels) {
        const std::shared_ptr<Group_node> group = level.group.lock();
        if (!m_graph_mesh || !group || !group->is_open()) {
            break;
        }
        const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = shown ? shown->get_subgraph_nodes() : m_graph_mesh->nodes();
        if (std::ranges::find(nodes, std::static_pointer_cast<Geometry_graph_node>(group)) == nodes.end()) {
            break;
        }
        shown = group;
        ++valid_count;
    }
    while (m_entered_levels.size() > valid_count) {
        pop_level();
    }
    if (!m_graph_mesh) {
        if (m_level) {
            m_level.reset();
            note_groups_changed();
        }
    } else if (!m_level || (m_level->get_graph_mesh() != m_graph_mesh) || (m_level->get_group() != shown)) {
        m_level = std::make_shared<Geometry_graph_level>(m_graph_mesh, shown);
        note_groups_changed();
    }
    announce_shown_level();
}

void Geometry_graph_window::pop_level()
{
    const Entered_level level = m_entered_levels.back();
    m_entered_levels.pop_back();
    m_level.reset(); // resolve_levels() makes that of the level around it
    m_level_notice.clear();
    m_node_editor->ClearSelection();
    m_node_editor->SetView(ImVec2{level.parent_view.scroll_x, level.parent_view.scroll_y}, level.parent_view.zoom);
    on_shown_graph_changed(View_after_change::keep);
    if (const std::shared_ptr<Group_node> group = level.group.lock(); group) {
        close_idle_geometry_group(m_app_context, *group);
    }
}

auto Geometry_graph_window::enter_group(const std::shared_ptr<Geometry_graph_node>& node) -> std::string
{
    const std::shared_ptr<Geometry_graph_level> level = get_level();
    const std::shared_ptr<Group_node>           group = std::dynamic_pointer_cast<Group_node>(node);
    if (!level || !group || (std::ranges::find(level->nodes(), node) == level->nodes().end())) {
        return "the node is no group node of the shown graph";
    }
    if (std::string refusal = open_geometry_group(m_app_context, *group); !refusal.empty()) {
        return refusal;
    }
    const ImVec2 scroll = m_node_editor->GetViewScroll();
    m_entered_levels.push_back(
        Entered_level{.group = group, .parent_view = Canvas_view{.scroll_x = scroll.x, .scroll_y = scroll.y, .zoom = m_node_editor->GetCurrentZoom()}}
    );
    m_level_notice.clear();
    m_node_editor->ClearSelection();
    on_shown_graph_changed(View_after_change::content);
    resolve_target();
    show_window(); // a closed window leaves its groups
    m_app_context.geometry_graph_residency->restore_if_resident(*m_graph_mesh);
    return {};
}

auto Geometry_graph_window::leave_groups(const std::size_t depth) -> std::string
{
    resolve_target();
    while (m_entered_levels.size() > depth) {
        const std::shared_ptr<Group_node> group = m_entered_levels.back().group.lock();
        if (const std::string refusal = save_level(*group); !refusal.empty()) {
            return note_refusal("Not saved", refusal);
        }
        pop_level();
        resolve_levels();
        select_when_drawn({group->get_id()}); // shows where the user comes from
    }
    return {};
}

auto Geometry_graph_window::save_group() -> std::string
{
    resolve_target();
    if (m_entered_levels.empty()) {
        return "no group is entered";
    }
    return note_refusal("Not saved", save_level(*m_level->get_group()));
}

auto Geometry_graph_window::save_level(Group_node& group) -> std::string
{
    if (group.holds_unsaved_edits()) { // a play and a running save hold the scene as it is
        const char* const block_reason = m_app_context.operation_stack->get_undo_block_reason();
        if (std::string refusal = (block_reason != nullptr) ? std::string{block_reason} : m_app_context.operation_stack->get_execute_now_refusal(); !refusal.empty()) {
            return refusal;
        }
    }
    return save_geometry_group_edits(m_app_context, group);
}

auto Geometry_graph_window::discard_group() -> std::string
{
    resolve_target();
    if (m_entered_levels.empty()) {
        return "no group is entered";
    }
    const std::shared_ptr<Group_node> group = m_level->get_group();
    if (const std::string refusal = discard_geometry_group_edits(m_app_context, *group); !refusal.empty()) {
        return note_refusal("Not discarded", refusal);
    }
    pop_level();
    resolve_levels();
    select_when_drawn({group->get_id()});
    return {};
}

auto Geometry_graph_window::note_refusal(const std::string_view action, const std::string& refusal) -> std::string
{
    m_level_notice = refusal.empty() ? std::string{} : fmt::format("{}: {}", action, refusal);
    return refusal;
}

void Geometry_graph_window::leave_all_groups()
{
    static_cast<void>(leave_groups(0)); // a refusal is logged, and the group keeps its edits
    while (!m_entered_levels.empty()) {
        pop_level();
    }
    resolve_levels();
}

void Geometry_graph_window::get_entered_groups(std::vector<std::shared_ptr<Group_node>>& out_groups)
{
    resolve_target();
    out_groups.clear();
    for (const Entered_level& level : m_entered_levels) {
        out_groups.push_back(level.group.lock());
    }
}

auto Geometry_graph_window::is_in_group(const Group_node& group) const -> bool
{
    return std::ranges::any_of(m_entered_levels, [&group](const Entered_level& level) { return level.group.lock().get() == &group; });
}

auto Geometry_graph_window::get_level() -> const std::shared_ptr<Geometry_graph_level>&
{
    resolve_target();
    return m_level;
}

void Geometry_graph_window::set_target(const std::shared_ptr<Graph_mesh>& graph_mesh, const Target_change change)
{
    resolve_target();
    if (m_graph_mesh && (m_graph_mesh != graph_mesh)) {
        if (change == Target_change::removed) {
            write_geometry_group_file_edits(m_app_context, m_graph_mesh->nodes());
        } else {
            leave_all_groups();
        }
    }
    m_target = graph_mesh;
    resolve_target();
}

auto Geometry_graph_window::get_target() -> std::shared_ptr<Graph_mesh>
{
    resolve_target();
    return m_graph_mesh;
}

auto Geometry_graph_window::get_current_graph_mesh() -> const std::shared_ptr<Graph_mesh>&
{
    // Keep m_graph_mesh consistent with the live target regardless of call
    // ordering (an MCP mutation may arrive before the frame's update).
    resolve_target();
    return m_graph_mesh;
}

auto Geometry_graph_window::graph() -> Geometry_graph&
{
    return m_level->graph();
}

auto Geometry_graph_window::mutable_nodes() -> std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_level->nodes();
}

auto Geometry_graph_window::get_nodes() -> const std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    // The MCP handlers resolve nodes through this before mutating, so it
    // must agree with the graph the mutation will target (resolve first).
    resolve_target();
    if (!m_graph_mesh) {
        static const std::vector<std::shared_ptr<Geometry_graph_node>> s_empty{};
        return s_empty; // empty state - no target
    }
    return m_level->nodes();
}

void Geometry_graph_window::insert_node(const Geometry_graph_level& level, const std::shared_ptr<Geometry_graph_node>& node)
{
    level.insert_node(node);
    report_graph_mesh_binding_changed();
}

void Geometry_graph_window::erase_node(const Geometry_graph_level& level, const std::shared_ptr<Geometry_graph_node>& node)
{
    level.erase_node(node);
    report_graph_mesh_binding_changed();
}

void Geometry_graph_window::report_graph_mesh_binding_changed()
{
    if (m_app_context.app_message_bus != nullptr) {
        m_app_context.app_message_bus->graph_mesh_binding_changed.queue_message(Graph_mesh_binding_changed_message{});
    }
}

auto Geometry_graph_window::connect_pins(const Geometry_graph_level& level, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    erhe::graph::Link* link = level.graph().connect(source_pin, sink_pin);
    if (link == nullptr) {
        return false;
    }
    mark_sink_node_dirty(sink_pin);
    if (level.get_group()) {
        level.get_group()->on_inner_links_changed();
    }
    return true;
}

auto Geometry_graph_window::disconnect_pins(const Geometry_graph_level& level, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    std::vector<std::unique_ptr<erhe::graph::Link>>& links = level.graph().get_links();
    auto i = std::find_if(
        links.begin(),
        links.end(),
        [source_pin, sink_pin](const std::unique_ptr<erhe::graph::Link>& entry) {
            return (entry->get_source() == source_pin) && (entry->get_sink() == sink_pin);
        }
    );
    if (i == links.end()) {
        return false;
    }
    const std::shared_ptr<erhe::graph::Node> source_node = source_pin->get_owner_node()->node_from_this();
    const std::shared_ptr<erhe::graph::Node> sink_node   = sink_pin  ->get_owner_node()->node_from_this();
    level.graph().disconnect(i->get());
    mark_sink_node_dirty(sink_pin);
    // The link may be what kept an outdated instance from its group. A definition that is taken replaces the pins.
    for (const std::shared_ptr<erhe::graph::Node>& node : {source_node, sink_node}) {
        if (const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(node); group) {
            static_cast<void>(group->retry_definition()); // the node tells why it is still outdated
        }
    }
    if (level.get_group()) {
        level.get_group()->on_inner_links_changed();
    }
    return true;
}

auto Geometry_graph_window::describe_graph_location() -> std::string
{
    const std::shared_ptr<Graph_mesh>& graph_mesh = get_current_graph_mesh();
    if (!graph_mesh) {
        return "geometry graph (no Graph Mesh)";
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(graph_mesh.get());
    std::string location = fmt::format(
        "geometry graph: scene '{}' / Graph Mesh '{}' (id {})",
        scene_root ? scene_root->get_name() : std::string{"(none)"}, graph_mesh->get_reference_path(), graph_mesh->get_id()
    );
    for (const Entered_level& level : m_entered_levels) {
        const std::shared_ptr<Group_node> group = level.group.lock();
        location += fmt::format(" / group '{}' (id {})", group->get_name(), group->get_id());
    }
    return location;
}

auto Geometry_graph_window::get_node_position(const Graph_editor_node& node) -> ImVec2
{
    // The node's own position: this canvas adopts a change made elsewhere when it is next drawn.
    if (node.has_canvas_position()) {
        return ImVec2{node.get_canvas_x(), node.get_canvas_y()};
    }
    return m_node_editor->GetNodePosition(ax::NodeEditor::NodeId{node.get_id()});
}

void Geometry_graph_window::set_node_position(Graph_editor_node& node, const ImVec2& position)
{
    m_node_editor->SetNodePosition(ax::NodeEditor::NodeId{node.get_id()}, position);
    // Write-through to the model (the shared, serialized position store) so
    // positions set while the window is hidden (MCP, spawn grid) reach a
    // scene save even before the first draw / sync pass.
    node.set_canvas_position(position.x, position.y);
}

void Geometry_graph_window::select_canvas_nodes(const std::vector<std::size_t>& node_ids)
{
    m_node_editor->ClearSelection();
    for (const std::size_t node_id : node_ids) {
        m_node_editor->SelectNode(ax::NodeEditor::NodeId{node_id}, true);
    }
}

auto Geometry_graph_window::get_node_size(const Graph_editor_node& node) -> ImVec2
{
    return m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{node.get_id()});
}

void Geometry_graph_window::collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out)
{
    for (const std::shared_ptr<Geometry_graph_node>& node : get_nodes()) {
        if (m_node_editor->IsNodeSelected(ax::NodeEditor::NodeId{node->get_id()})) {
            out.push_back(node);
        }
    }
}

auto Geometry_graph_window::find_graph_editor_node(const std::size_t node_id) -> std::shared_ptr<Graph_editor_node>
{
    for (const std::shared_ptr<Geometry_graph_node>& node : get_nodes()) {
        if (node->get_id() == node_id) {
            return node;
        }
    }
    return {};
}

void Geometry_graph_window::remove_node(const std::shared_ptr<Geometry_graph_node>& node)
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        return; // empty state - no asset selected
    }
    m_app_context.operation_stack->execute_now(
        std::make_shared<Geometry_graph_node_insert_remove_operation>(
            *m_app_context.geometry_graph_window, level, node, Geometry_graph_node_insert_remove_operation::Mode::remove
        )
    );
}

auto Geometry_graph_window::connect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    if ((source_pin == nullptr) || (sink_pin == nullptr) || (source_pin->get_key() != sink_pin->get_key())) {
        return false;
    }
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        return false; // empty state - no asset selected
    }
    // Validate before creating the operation: a refused link must not
    // leave a no-op entry on the undo stack. (The cycle test is unaffected
    // by the sink pin's existing input links, so it can run before the
    // replace handling below.)
    if (level->graph().would_create_cycle(source_pin, sink_pin)) {
        log_graph_editor->warn(
            "Geometry graph: connecting '{}' to '{}' would create a cycle - refusing",
            source_pin->get_owner_node()->get_name(),
            sink_pin  ->get_owner_node()->get_name()
        );
        return false;
    }
    // Connecting to a single-link input pin that already has a link replaces
    // it: the old link(s) are disconnected in the same undo step (Compound),
    // so one undo restores the previous wiring. Multi-input sockets (Join,
    // Instance points, Realize instances - Pin::allows_multiple_links) keep
    // every link and accumulate payloads instead.
    const std::vector<erhe::graph::Link*>& existing_links = sink_pin->get_links();
    if (!sink_pin->allows_multiple_links() && !existing_links.empty()) {
        Compound_operation::Parameters parameters;
        for (erhe::graph::Link* link : existing_links) {
            parameters.operations.push_back(
                std::make_shared<Geometry_graph_link_insert_remove_operation>(
                    *m_app_context.geometry_graph_window, level, link->get_source(), link->get_sink(), Geometry_graph_link_insert_remove_operation::Mode::remove
                )
            );
        }
        parameters.operations.push_back(
            std::make_shared<Geometry_graph_link_insert_remove_operation>(
                *m_app_context.geometry_graph_window, level, source_pin, sink_pin, Geometry_graph_link_insert_remove_operation::Mode::insert
            )
        );
        // Refused while a live edit is open (logged by the stack): not connected.
        return m_app_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters))) != Operation_outcome::refused;
    }
    return m_app_context.operation_stack->execute_now(
        std::make_shared<Geometry_graph_link_insert_remove_operation>(
            *m_app_context.geometry_graph_window, level, source_pin, sink_pin, Geometry_graph_link_insert_remove_operation::Mode::insert
        )
    ) != Operation_outcome::refused;
}

void Geometry_graph_window::disconnect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin)
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        return; // empty state - no asset selected
    }
    m_app_context.operation_stack->execute_now(
        std::make_shared<Geometry_graph_link_insert_remove_operation>(
            *m_app_context.geometry_graph_window, level, source_pin, sink_pin, Geometry_graph_link_insert_remove_operation::Mode::remove
        )
    );
}

auto Geometry_graph_window::set_node_parameters(const std::shared_ptr<Geometry_graph_node>& node, const nlohmann::json& parameters, std::string& out_refusal) -> Operation_outcome
{
    if (!node) {
        out_refusal = "no node";
        return Operation_outcome::refused;
    }
    out_refusal = node->refuse_parameters(parameters);
    if (!out_refusal.empty()) {
        return Operation_outcome::refused;
    }
    std::string before_parameters = node->dump_parameters();
    node->read_parameters(parameters); // marks the node dirty
    std::string after_parameters = node->dump_parameters();
    const std::shared_ptr<Operation> operation = std::make_shared<Geometry_graph_parameter_operation>(
        *m_app_context.geometry_graph_window, node, std::move(before_parameters), std::move(after_parameters)
    );
    // The values are live already; a refused record (a live edit is open) applies the committed ones back (its undo).
    const Operation_outcome outcome = m_app_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        operation->undo(m_app_context);
        out_refusal = operation->get_error();
    }
    return outcome;
}

auto Geometry_graph_window::make_node(const std::string& type_name, std::string& out_refusal) -> std::shared_ptr<Geometry_graph_node>
{
    Embedded_group_table groups;
    out_refusal = m_level->make_groups(Unused_geometry_groups::keep, groups);
    if (!out_refusal.empty()) {
        return {};
    }
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(m_app_context, groups, type_name);
    if (!node) {
        out_refusal = fmt::format("Unknown geometry graph node type: {}", type_name);
        return {};
    }
    out_refusal = m_level->refuse_nodes({node});
    return out_refusal.empty() ? node : std::shared_ptr<Geometry_graph_node>{};
}

namespace {

// Refuses a graph whose groups, with added_types, instantiate too many nodes; empty when it fits.
[[nodiscard]] auto check_instantiated_nodes(const Graph_mesh& graph_mesh, std::vector<std::string>&& added_types, const Embedded_group_table& groups) -> std::string
{
    std::vector<std::string> type_names = std::move(added_types);
    for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh.nodes()) {
        type_names.push_back(node->get_factory_type_name());
    }
    return (count_instantiated_nodes(type_names, groups) > embedded_group_max_instantiated_nodes)
        ? fmt::format("the graph would instantiate more than {} nodes", embedded_group_max_instantiated_nodes)
        : std::string{};
}

} // anonymous namespace

auto Geometry_graph_window::add_group(
    const nlohmann::json& asset,
    const std::string&    name,
    const nlohmann::json& groups,
    std::string&          out_refusal
) -> std::shared_ptr<Geometry_graph_node>
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        out_refusal = "no target graph";
        return {};
    }
    const Geometry_group_lookup& lookup     = get_geometry_group_lookup();
    const std::string            entry_name = name.empty() ? make_embedded_group_name(lookup.get_group_name_prefix(), asset) : name;
    nlohmann::json               added      = groups.is_null() ? nlohmann::json::array() : groups;
    if (!added.is_array()) {
        out_refusal = "'groups' is not an array";
        return {};
    }
    added.push_back(nlohmann::json{{"name", entry_name}, {"asset", asset}});
    Embedded_group_table table;
    out_refusal = level->make_groups(Unused_geometry_groups::drop, table);
    if (out_refusal.empty()) {
        out_refusal = table.read_json(added, lookup);
    }
    if (out_refusal.empty()) {
        Geometry_group_interface group_pins;
        out_refusal = read_geometry_group_interface(asset, group_pins);
    }
    if (out_refusal.empty()) {
        out_refusal = check_instantiated_nodes(*level->get_graph_mesh(), {entry_name}, table);
    }
    const std::shared_ptr<Geometry_graph_node> node = out_refusal.empty() ? make_geometry_graph_node(m_app_context, table, entry_name) : std::shared_ptr<Geometry_graph_node>{};
    if (node) {
        out_refusal = level->refuse_nodes({node});
    }
    if (!out_refusal.empty()) {
        return {};
    }
    const std::shared_ptr<Operation>           operation = std::make_shared<Geometry_graph_node_insert_remove_operation>(
        *m_app_context.geometry_graph_window, level, node, Geometry_graph_node_insert_remove_operation::Mode::insert
    );
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return {};
    }
    level->store_groups(std::move(table));
    set_node_position(*node, next_node_spawn_position());
    node->note_layout_built();
    return node;
}

auto Geometry_graph_window::give_own_entry(const std::shared_ptr<Geometry_graph_node>& node, const Own_entry own_entry, std::string& out_refusal) -> bool
{
    const std::shared_ptr<Group_node>           group = std::dynamic_pointer_cast<Group_node>(node);
    const std::shared_ptr<Geometry_graph_level> level = (group && group->get_owning_graph_mesh()) ? std::make_shared<Geometry_graph_level>(*group) : std::shared_ptr<Geometry_graph_level>{};
    if (!level || (std::ranges::find(level->nodes(), node) == level->nodes().end())) {
        out_refusal = "the node is no group node of the graph of a Graph Mesh";
        return false;
    }
    if (level->get_group() && !level->get_group()->is_open()) {
        out_refusal = "the group the node is in is not entered";
        return false;
    }
    if (group->holds_unsaved_edits()) {
        out_refusal = "the group, or one in it, holds edits that are not saved";
        return false;
    }
    const Geometry_group_definition definition = group->get_definition();
    if (group->is_entry_instance() && (own_entry == Own_entry::embedded)) {
        out_refusal = "the node is an instance of an entry already";
        return false;
    }
    if (!group->is_loaded()) {
        out_refusal = "the node has no group file or entry loaded";
        return false;
    }
    // The entry is built from the files as they are; a nested instance that keeps older content would lose it.
    visit_geometry_graph_nodes(group->get_subgraph_nodes(), [&out_refusal](const Geometry_graph_node& inner) {
        const Group_node* const nested = dynamic_cast<const Group_node*>(&inner);
        if ((nested != nullptr) && !nested->get_outdated_reason().empty()) {
            out_refusal = fmt::format("a nested group is outdated: {}", nested->get_outdated_reason());
        }
    });
    if (!out_refusal.empty()) {
        return false;
    }
    const Geometry_group_lookup&          lookup = get_geometry_group_lookup();
    Embedded_group_table                  table;
    std::shared_ptr<const Embedded_group> entry;
    out_refusal = level->make_groups(Unused_geometry_groups::drop, table);
    if (!out_refusal.empty()) {
        return false;
    }
    // The groups the definition nests are shared with it; the label alone tells two entries of the same content apart.
    nlohmann::json asset = definition.entry ? definition.entry->asset : definition.file->root;
    if (own_entry == Own_entry::unique) {
        const std::string label =
            !group->get_label().empty() ? group->get_label() :
            definition.entry            ? std::string{"Group"} :
                                          std::filesystem::path{definition.path}.stem().string();
        asset["label"] = make_unique_group_label(label, table);
    }
    if (definition.entry) {
        std::vector<std::shared_ptr<const Embedded_group>> closure;
        for (const std::shared_ptr<const Embedded_group>& nested : definition.entry->groups) {
            collect_embedded_group_closure(nested, closure);
        }
        for (const std::shared_ptr<const Embedded_group>& nested : closure) {
            if (out_refusal.empty()) {
                static_cast<void>(table.add(nested, out_refusal)); // an outdated instance may nest what the graph no longer uses
            }
        }
        if (out_refusal.empty()) {
            out_refusal = make_embedded_group_entry(table, asset, lookup, entry);
        }
        if (out_refusal.empty()) {
            entry = table.add(entry, out_refusal);
        }
    } else {
        out_refusal = embed_group_asset(table, asset, lookup, entry);
    }
    if (out_refusal.empty()) {
        out_refusal = check_instantiated_nodes(*level->get_graph_mesh(), {entry->name}, table);
    }
    if (out_refusal.empty() && level->get_group()) {
        const std::shared_ptr<Geometry_graph_node> probe = make_geometry_graph_node(m_app_context, table, entry->name);
        out_refusal = level->refuse_nodes({probe});
    }
    if (!out_refusal.empty()) {
        return false;
    }
    std::string description = (own_entry == Own_entry::embedded)
        ? fmt::format("Geometry graph embed group '{}' of '{}'", definition.path, node->get_name())
        : fmt::format("Geometry graph make group of '{}' unique", node->get_name());
    const std::shared_ptr<Operation> operation = std::make_shared<Geometry_graph_group_definition_operation>(std::move(description), level, group, entry);
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return false;
    }
    level->store_groups(std::move(table));
    note_geometry_groups_changed(m_app_context);
    return true;
}

auto Geometry_graph_window::embed_group(const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool
{
    return give_own_entry(node, Own_entry::embedded, out_refusal);
}

auto Geometry_graph_window::make_group_unique(const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool
{
    return give_own_entry(node, Own_entry::unique, out_refusal);
}

auto Geometry_graph_window::update_group_interface(const std::shared_ptr<Geometry_graph_node>& node, std::string& out_refusal) -> bool
{
    const std::shared_ptr<Group_node>           group = std::dynamic_pointer_cast<Group_node>(node);
    const std::shared_ptr<Geometry_graph_level> level = (group && group->get_owning_graph_mesh()) ? std::make_shared<Geometry_graph_level>(*group) : std::shared_ptr<Geometry_graph_level>{};
    if (!level || (std::ranges::find(level->nodes(), node) == level->nodes().end())) {
        out_refusal = "the node is no group node of the graph of a Graph Mesh";
        return false;
    }
    if (level->get_group() && !level->get_group()->is_open()) {
        out_refusal = "the group the node is in is not entered";
        return false;
    }
    if (group->is_open()) {
        out_refusal = "the group is entered; leave it first";
        return false;
    }
    if (group->get_outdated_reason().empty()) {
        out_refusal = "the node is not outdated";
        return false;
    }
    std::vector<erhe::graph::Link*> links;
    out_refusal = group->find_blocking_links(links);
    if (!out_refusal.empty()) {
        return false;
    }
    if (links.empty()) {
        out_refusal = group->retry_definition(); // no link goes, so there is nothing to undo: as when the file is saved again
        return out_refusal.empty();
    }
    // The node takes the definition when the last of the links goes, and the undo of that link gives the old one back.
    Compound_operation::Parameters parameters;
    for (erhe::graph::Link* const link : links) {
        parameters.operations.push_back(std::make_shared<Geometry_graph_link_insert_remove_operation>(
            *m_app_context.geometry_graph_window, level, link->get_source(), link->get_sink(), Geometry_graph_link_insert_remove_operation::Mode::remove
        ));
    }
    const std::shared_ptr<Compound_operation> operation = std::make_shared<Compound_operation>(std::move(parameters));
    operation->set_description(fmt::format("Geometry graph update interface of '{}'", node->get_name()));
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return false;
    }
    return true;
}

auto Geometry_graph_window::refuse_replacement(const Geometry_graph_level& level, const Geometry_node_replacement& replacement) const -> std::string
{
    std::vector<std::string> added_types;
    for (const std::shared_ptr<Geometry_graph_node>& node : replacement.added) {
        added_types.push_back(node->get_factory_type_name());
    }
    std::string refusal = check_instantiated_nodes(*level.get_graph_mesh(), std::move(added_types), replacement.groups);
    return refusal.empty() ? level.refuse_nodes(replacement.added) : refusal;
}

auto Geometry_graph_window::replace_nodes(const std::shared_ptr<Geometry_graph_level>& level, Geometry_node_replacement&& replacement) -> std::string
{
    std::vector<std::size_t> node_ids;
    for (const std::shared_ptr<Geometry_graph_node>& node : replacement.added) {
        node_ids.push_back(node->get_id());
    }
    const std::shared_ptr<Operation> operation = std::make_shared<Geometry_graph_replace_nodes_operation>(
        std::move(replacement.description), *m_app_context.geometry_graph_window, level, std::move(replacement.removed), std::move(replacement.added), std::move(replacement.links)
    );
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        return operation->get_error();
    }
    level->store_groups(std::move(replacement.groups));
    note_geometry_groups_changed(m_app_context);
    select_when_drawn(std::move(node_ids));
    return {};
}

auto Geometry_graph_window::group_nodes(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::string&                                       label,
    std::vector<std::size_t>&                                out_left_out,
    std::string&                                             out_refusal
) -> std::shared_ptr<Geometry_graph_node>
{
    out_left_out.clear();
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        out_refusal = "no target graph";
        return {};
    }
    Geometry_node_replacement replacement;
    out_refusal = plan_group_selected(m_app_context, *this, *level, nodes, label, replacement);
    if (out_refusal.empty()) {
        out_refusal = refuse_replacement(*level, replacement);
    }
    if (!out_refusal.empty()) {
        return {};
    }
    const std::shared_ptr<Geometry_graph_node> instance = replacement.added.front();
    for (const std::shared_ptr<Geometry_graph_node>& node : replacement.left_out) {
        out_left_out.push_back(node->get_id());
    }
    out_refusal = replace_nodes(level, std::move(replacement));
    return out_refusal.empty() ? instance : std::shared_ptr<Geometry_graph_node>{};
}

auto Geometry_graph_window::ungroup_node(const std::shared_ptr<Geometry_graph_node>& node, std::vector<std::size_t>& out_node_ids, std::string& out_refusal) -> bool
{
    out_node_ids.clear();
    const std::shared_ptr<Group_node>           group = std::dynamic_pointer_cast<Group_node>(node);
    const std::shared_ptr<Geometry_graph_level> level = (group && group->get_owning_graph_mesh()) ? std::make_shared<Geometry_graph_level>(*group) : std::shared_ptr<Geometry_graph_level>{};
    if (!level || (std::ranges::find(level->nodes(), node) == level->nodes().end())) {
        out_refusal = "the node is no group node of the graph of a Graph Mesh";
        return false;
    }
    if (level->get_group() && !level->get_group()->is_open()) {
        out_refusal = "the group the node is in is not entered";
        return false;
    }
    Geometry_node_replacement replacement;
    out_refusal = plan_ungroup(m_app_context, *this, *level, group, replacement);
    if (out_refusal.empty()) {
        out_refusal = refuse_replacement(*level, replacement);
    }
    if (!out_refusal.empty()) {
        return false;
    }
    for (const std::shared_ptr<Geometry_graph_node>& added : replacement.added) {
        out_node_ids.push_back(added->get_id());
    }
    out_refusal = replace_nodes(level, std::move(replacement));
    return out_refusal.empty();
}

auto Geometry_graph_window::group_selected_items() -> bool
{
    collect_action_nodes();
    std::vector<std::shared_ptr<Geometry_graph_node>> nodes;
    for (const std::shared_ptr<Graph_editor_node>& node : m_selected_nodes_scratch) {
        nodes.push_back(std::dynamic_pointer_cast<Geometry_graph_node>(node));
    }
    std::vector<std::size_t> left_out;
    std::string              refusal;
    static_cast<void>(group_nodes(nodes, {}, left_out, refusal));
    if (!refusal.empty()) {
        log_graph_editor->warn("Group Selected: {}", refusal);
    }
    static_cast<void>(note_refusal("Not grouped", refusal));
    return true;
}

void Geometry_graph_window::run_group_action(const std::shared_ptr<Group_node>& node, const Geometry_group_action action)
{
    std::string      refusal;
    std::string_view title;
    switch (action) {
        case Geometry_group_action::enter: {
            title   = "Not entered";
            refusal = enter_group(node);
            break;
        }
        case Geometry_group_action::embed: {
            title = "Not embedded";
            static_cast<void>(embed_group(node, refusal));
            break;
        }
        case Geometry_group_action::make_unique: {
            title = "Not made unique";
            static_cast<void>(make_group_unique(node, refusal));
            break;
        }
        case Geometry_group_action::update_interface: {
            title = "Interface not updated";
            static_cast<void>(update_group_interface(node, refusal));
            break;
        }
        case Geometry_group_action::ungroup: {
            title = "Not ungrouped";
            std::vector<std::size_t> node_ids;
            static_cast<void>(ungroup_node(node, node_ids, refusal));
            break;
        }
    }
    if (!refusal.empty()) {
        log_graph_editor->warn("Group node '{}': {}: {}", node->get_name(), title, refusal);
    }
    if (refusal.empty()) {
        m_level_notice.clear(); // an ungrouped node is in no window
    }
    for_each_geometry_graph_window(m_app_context, [&node, title, &refusal](Geometry_graph_window& window) {
        if (window.shows_node(*node)) {
            static_cast<void>(window.note_refusal(title, refusal));
        }
    });
}

auto Geometry_graph_window::shows_node(const Geometry_graph_node& node) -> bool
{
    const std::shared_ptr<Geometry_graph_level>& level = get_level();
    return level && std::ranges::any_of(level->nodes(), [&node](const std::shared_ptr<Geometry_graph_node>& shown) { return shown.get() == &node; });
}

auto Geometry_graph_window::save_group_as(const std::string& path, std::vector<Geometry_group_reload_result>& out_results) -> std::string
{
    out_results.clear();
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level || !level->get_group()) {
        return "no group is entered";
    }
    if (path.empty()) {
        return "the group file has no path";
    }
    Group_node&       group    = *level->get_group();
    const std::string file_key = make_geometry_group_file_key(path);
    for (const Entered_level& entered : m_entered_levels) {
        const std::shared_ptr<Group_node> entered_group = entered.group.lock();
        if (!entered_group->is_entry_instance() && (make_geometry_group_file_key(entered_group->get_path()) == file_key)) {
            return fmt::format("'{}' is the file of an entered group; Save writes it", path);
        }
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : level->nodes()) {
        const Group_node* const nested = dynamic_cast<const Group_node*>(node.get());
        if ((nested != nullptr) && nested->holds_unsaved_edits()) {
            return fmt::format("the group '{}' in it holds edits that are not saved", nested->get_name());
        }
    }
    nlohmann::json asset = write_graph_asset_json(level->nodes(), level->graph());
    asset.update(*group.get_edit_content()->header); // the label
    std::string    refusal;
    nlohmann::json groups = write_geometry_groups_json(level->nodes(), refusal);
    if (!refusal.empty()) {
        return refusal;
    }
    if (!groups.empty()) {
        asset["groups"] = std::move(groups);
    }
    return save_geometry_group_file(m_app_context, path, asset, out_results);
}

#if defined(ERHE_WINDOW_LIBRARY_SDL)
namespace {

// What the dialog's callback, which runs once and may run on another thread, needs to answer.
class Save_as_request
{
public:
    App_message_bus*             message_bus;
    const Geometry_graph_window* window;
    std::weak_ptr<Group_node>    group;
};

void s_save_as_callback(void* const userdata, const char* const* const filelist, int)
{
    const std::unique_ptr<Save_as_request> request{static_cast<Save_as_request*>(userdata)};
    if ((filelist == nullptr) || (*filelist == nullptr)) {
        return; // an error or nothing chosen
    }
    request->message_bus->geometry_group_file_chosen.queue_message(
        Geometry_group_file_chosen_message{.window = request->window, .group = request->group, .path = std::filesystem::path{*filelist}}
    );
}

} // anonymous namespace
#endif

void Geometry_graph_window::show_save_as_dialog()
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    if ((m_app_context.context_window == nullptr) || m_app_context.context_window->is_headless()) {
        static_cast<void>(note_refusal("Not saved", "a headless run has no native file dialog"));
        return;
    }
    static constexpr SDL_DialogFileFilter c_filters[] = {{"Geometry group assets", "json"}, {"All files", "*"}}; // outlives the dialog
    std::unique_ptr<Save_as_request> request = std::make_unique<Save_as_request>(
        Save_as_request{.message_bus = m_app_context.app_message_bus, .window = this, .group = m_level->get_group()}
    );
    SDL_ShowSaveFileDialog(s_save_as_callback, request.release(), static_cast<SDL_Window*>(m_app_context.context_window->get_sdl_window()), c_filters, 2, nullptr);
#else
    static_cast<void>(note_refusal("Not saved", "this build has no native file dialog"));
#endif
}

void Geometry_graph_window::on_group_file_chosen(const Geometry_group_file_chosen_message& message)
{
    if (message.window != this) {
        return;
    }
    const std::shared_ptr<Geometry_graph_level>& level = get_level();
    const std::shared_ptr<Group_node>            group = message.group.lock();
    if (!group || !level || (level->get_group() != group)) {
        static_cast<void>(note_refusal("Not saved", "the group was left while the file was chosen"));
        return;
    }
    std::vector<Geometry_group_reload_result> results;
    static_cast<void>(note_refusal("Not saved", save_group_as(message.path.string(), results)));
}

auto Geometry_graph_window::next_node_spawn_position() -> ImVec2
{
    constexpr float step_x  = 320.0f; // node width is ~290 (70 + 150 + 70 pin/center columns)
    constexpr float step_y  = 200.0f;
    constexpr int   columns = 4;
    const int index  = m_spawn_count++;
    const int column = index % columns;
    const int row    = index / columns;
    return ImVec2{static_cast<float>(column) * step_x, static_cast<float>(row) * step_y};
}

auto Geometry_graph_window::add_node_of_type(const std::string& type_name, const ImVec2* const position) -> Geometry_graph_node*
{
    std::string refusal;
    Geometry_graph_node* const node = add_node_of_type(type_name, position, refusal);
    if (node == nullptr) {
        log_graph_editor->warn("Geometry graph: no '{}' node was added: {}", type_name, refusal);
    }
    return node;
}

auto Geometry_graph_window::add_node_of_type(const std::string& type_name, const ImVec2* const position, std::string& out_refusal) -> Geometry_graph_node*
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        out_refusal = "no target graph";
        return nullptr;
    }
    const std::shared_ptr<Geometry_graph_node> node = make_node(type_name, out_refusal);
    if (!node) {
        return nullptr;
    }
    const std::shared_ptr<Operation> operation = std::make_shared<Geometry_graph_node_insert_remove_operation>(
        *m_app_context.geometry_graph_window, level, node, Geometry_graph_node_insert_remove_operation::Mode::insert
    );
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return nullptr;
    }
    set_node_position(*node.get(), (position != nullptr) ? *position : next_node_spawn_position());
    node->note_layout_built();
    return node.get();
}

void Geometry_graph_window::add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position)
{
    std::string refusal;
    if (add_node_of_type(type_name, spawn_position, refusal) == nullptr) {
        log_graph_editor->warn("Geometry graph: no '{}' node was added: {}", type_name, refusal);
    }
    static_cast<void>(note_refusal("Not added", refusal));
}

auto Geometry_graph_window::get_palette_type_name(const Graph_editor_node& node) const -> const std::string&
{
    static const std::string s_group{"group"};
    return (dynamic_cast<const Group_node*>(&node) != nullptr) ? s_group : node.get_factory_type_name();
}

void Geometry_graph_window::group_selected_menu_item()
{
    m_selected_nodes_scratch.clear();
    collect_selected_nodes(m_selected_nodes_scratch);
    if (ImGui::MenuItem("Group Selected", "Ctrl+G", false, !m_selected_nodes_scratch.empty())) {
        m_imgui_windows.queue([this]() { static_cast<void>(group_selected_items()); }); // next frame: this one still draws the nodes
    }
}

void Geometry_graph_window::leave_group_menu_item()
{
    if (!m_entered_levels.empty() && ImGui::MenuItem("Leave Group")) {
        queue_leave_group();
    }
}

void Geometry_graph_window::queue_leave_group()
{
    m_imgui_windows.queue([this, depth = m_entered_levels.size() - 1]() { static_cast<void>(leave_groups(depth)); }); // next frame: this one still draws the level
}

void Geometry_graph_window::background_context_menu_extra_items()
{
    ImGui::Separator();
    group_selected_menu_item();
    leave_group_menu_item();
}

void Geometry_graph_window::node_context_menu_extra_items(const std::size_t node_id)
{
    ImGui::Separator();
    group_selected_menu_item();
    leave_group_menu_item();
    const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(find_graph_editor_node(node_id));
    if (!group) {
        return;
    }
    // Next frame: each of them replaces a subgraph or the shown level, which this frame still draws.
    const auto item = [this, &group](const char* const label, const Geometry_group_action action, const bool is_enabled) {
        if (ImGui::MenuItem(label, nullptr, false, is_enabled)) {
            m_imgui_windows.queue([this, group, action]() { run_group_action(group, action); });
        }
    };
    const bool is_outdated = !group->get_outdated_reason().empty();
    item("Ungroup", Geometry_group_action::ungroup, group->is_loaded() && !is_outdated);
    ImGui::Separator();
    item("Enter Group", Geometry_group_action::enter, group->is_loaded() && !is_outdated);
    item("Make Unique", Geometry_group_action::make_unique, group->is_loaded());
    if (!group->is_entry_instance()) {
        item("Embed", Geometry_group_action::embed, group->is_loaded());
    }
    if (is_outdated) {
        item("Update Interface", Geometry_group_action::update_interface, true);
    }
}

void Geometry_graph_window::note_groups_changed()
{
    m_palette_groups_listed = false;
}

void Geometry_graph_window::update_palette_groups()
{
    const std::shared_ptr<Geometry_graph_level>& level = get_level();
    if (m_palette_groups_listed) {
        return;
    }
    m_palette_groups_listed = true;
    std::vector<Palette_entry>& entries = std::ranges::find(m_palette_categories, "Groups", &Palette_category::name)->entries;
    entries.resize(c_fixed_group_entry_count);
    Embedded_group_table used;
    Embedded_group_table table;
    if (!level || !level->make_groups(Unused_geometry_groups::drop, used).empty() || !level->make_groups(Unused_geometry_groups::keep, table).empty()) {
        return;
    }
    const std::set<std::string, std::less<>>           enclosing = level->get_enclosing_entry_names();
    std::vector<std::shared_ptr<const Embedded_group>> closure;
    for (const std::shared_ptr<const Embedded_group>& entry : table.get_entries()) {
        closure.clear();
        collect_embedded_group_closure(entry, closure);
        const bool contains_level = std::ranges::any_of(closure, [&enclosing](const std::shared_ptr<const Embedded_group>& nested) { return enclosing.contains(nested->name); });
        if (contains_level || (!used.find(entry->name) && is_superseded_geometry_group(*level, entry->name))) {
            continue;
        }
        const std::string label = get_embedded_group_label(*entry);
        entries.push_back(Palette_entry{.type_name = entry->name, .label = label.empty() ? entry->name : label});
    }
    // Two groups of one label are told apart by the end of their names.
    std::vector<std::size_t> repeated;
    for (std::size_t i = c_fixed_group_entry_count, end = entries.size(); i < end; ++i) {
        if (std::ranges::count(entries, entries[i].label, &Palette_entry::label) > 1) {
            repeated.push_back(i);
        }
    }
    for (const std::size_t i : repeated) {
        const std::string& name = entries[i].type_name;
        entries[i].label += fmt::format(" ({})", name.substr(name.size() - std::min(name.size(), std::size_t{6})));
    }
}

auto Geometry_graph_window::clipboard_kind() const -> const char*
{
    return "geometry_graph";
}

void Geometry_graph_window::write_clipboard_extras(nlohmann::json& root, const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    std::vector<std::shared_ptr<Geometry_graph_node>> geometry_nodes;
    for (const std::shared_ptr<Graph_editor_node>& node : nodes) {
        if (std::shared_ptr<Geometry_graph_node> geometry_node = std::dynamic_pointer_cast<Geometry_graph_node>(node); geometry_node) {
            geometry_nodes.push_back(std::move(geometry_node));
        }
    }
    std::string    refusal;
    nlohmann::json groups = write_geometry_groups_json(geometry_nodes, refusal);
    if (groups.is_null()) {
        log_graph_editor->error("Geometry graph copy: {}; the copy carries no embedded groups", refusal);
        return;
    }
    if (!groups.empty()) {
        root["groups"] = std::move(groups);
    }
}

void Geometry_graph_window::copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    copy_nodes(nodes);
}

auto Geometry_graph_window::paste_clipboard_nodes(const ImVec2& position) -> std::vector<std::size_t>
{
    return paste_clipboard(position);
}

auto Geometry_graph_window::get_current_graph() -> erhe::graph::Graph*
{
    const std::shared_ptr<Geometry_graph_level>& level = get_level();
    return level ? &level->graph() : nullptr;
}

auto Geometry_graph_window::is_layout_input_settled() -> bool
{
    // Any in-flight background run counts, not just one targeting the
    // edited graph: runs are serialized (one at a time), so a foreign
    // run also delays the edited graph's turn.
    if (m_evaluation_run) {
        return false;
    }
    const std::shared_ptr<Graph_mesh>& graph_mesh = get_current_graph_mesh();
    if (!graph_mesh) {
        return true;
    }
    return !graph_mesh->graph().is_evaluation_needed() && !graph_mesh->is_restore_requested();
}

auto Geometry_graph_window::paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        return {}; // empty state - no asset selected
    }
    // The clipboard carries the embedded groups of its nodes; the graph takes those it lacks when the paste succeeds.
    // A different asset under a name a live node uses refuses the paste.
    Embedded_group_table groups;
    std::string          refusal = level->make_groups(Unused_geometry_groups::drop, groups);
    if (refusal.empty() && clipboard.is_object() && clipboard.contains("groups")) {
        refusal = groups.read_json(clipboard["groups"], get_geometry_group_lookup());
    }
    if (refusal.empty()) {
        refusal = check_instantiated_nodes(*level->get_graph_mesh(), node_type_names(clipboard), groups);
    }
    if (refusal.empty() && level->get_group() && clipboard.is_object()) {
        // The nodes are made once more by the paste; these show what they would bring into the group.
        std::vector<std::shared_ptr<Geometry_graph_node>> probes;
        for (const nlohmann::json& node_json : clipboard.value("nodes", nlohmann::json::array())) {
            const nlohmann::json parameters = node_json.value("parameters", nlohmann::json::object());
            const std::shared_ptr<Geometry_graph_node> probe = make_saved_geometry_graph_node(m_app_context, groups, node_json.value("type", std::string{}), parameters);
            if (probe) {
                probe->read_parameters(parameters);
                probes.push_back(probe);
            }
        }
        refusal = level->refuse_nodes(probes);
    }
    if (!refusal.empty()) {
        log_graph_editor->warn("Geometry graph paste: {}; nothing was pasted", refusal);
        return {};
    }
    const std::vector<std::size_t> pasted = paste_graph_nodes<Geometry_graph_op_traits>(
        *m_app_context.geometry_graph_window, m_app_context, level, clipboard, position,
        [&groups](App_context& context, const std::string& type_name, const nlohmann::json& parameters) {
            return make_saved_geometry_graph_node(context, groups, type_name, parameters);
        }
    );
    if (!pasted.empty()) {
        level->store_groups(std::move(groups));
    }
    return pasted;
}

void Geometry_graph_window::remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, const std::span<erhe::graph::Link* const> links)
{
    const std::shared_ptr<Geometry_graph_level> level = get_level(); // a copy: a refresh replaces the member
    if (!level) {
        return; // empty state - no asset selected
    }
    remove_graph_nodes<Geometry_graph_op_traits>(*m_app_context.geometry_graph_window, m_app_context, level, nodes, links);
}

void Geometry_graph_window::build_palette()
{
    if (!m_palette_categories.empty()) {
        update_palette_groups(); // the rest is fixed at compile time
        return;
    }
    // Mirrors the texture graph palette structure (filter + collapsing
    // headers + selectables); the categories follow the old toolbar rows.
    m_palette_categories = {
        Palette_category{
            .name    = "Mesh Primitives",
            .entries = {
                Palette_entry{.type_name = "mesh_box",    .label = "Mesh Box"},
                Palette_entry{.type_name = "mesh_sphere", .label = "Mesh Sphere"},
                Palette_entry{.type_name = "mesh_torus",  .label = "Mesh Torus"},
                Palette_entry{.type_name = "mesh_cone",   .label = "Mesh Cone"},
                Palette_entry{.type_name = "mesh_disc",   .label = "Mesh Disc"}
            }
        },
        Palette_category{
            .name    = "Sources",
            .entries = {
                Palette_entry{.type_name = "brush",      .label = "Brush"},
                Palette_entry{.type_name = "scene_mesh", .label = "Scene Mesh"}
            }
        },
        Palette_category{
            .name    = "Mesh Operations",
            .entries = {
                Palette_entry{.type_name = "subdivide",   .label = "Subdivide"},
                Palette_entry{.type_name = "transform",   .label = "Transform"},
                Palette_entry{.type_name = "transform_from_node", .label = "Transform From Node"},
                Palette_entry{.type_name = "lattice",     .label = "Lattice"},
                Palette_entry{.type_name = "triangulate", .label = "Triangulate"},
                Palette_entry{.type_name = "normalize",   .label = "Normalize"},
                Palette_entry{.type_name = "smooth_normals", .label = "Smooth Normals"},
                Palette_entry{.type_name = "reverse",     .label = "Reverse"},
                Palette_entry{.type_name = "repair",      .label = "Repair"}
            }
        },
        // The "Conway" category is inserted below, built from the operator
        // table (each operator is its own node type).
        Palette_category{
            .name    = "Points",
            .entries = {
                Palette_entry{.type_name = "distribute", .label = "Distribute Points"},
                Palette_entry{.type_name = "instance",   .label = "Instance on Points"},
                Palette_entry{.type_name = "realize",    .label = "Realize Instances"}
            }
        },
        Palette_category{
            .name    = "Mesh Combine",
            .entries = {
                Palette_entry{.type_name = "join",    .label = "Join"},
                Palette_entry{.type_name = "mesh_boolean", .label = "Mesh Boolean"}
            }
        },
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
        Palette_category{
            .name    = "Grid SDF",
            .entries = {
                Palette_entry{.type_name = "sdf_grid_sphere",  .label = "Grid SDF Sphere"},
                Palette_entry{.type_name = "sdf_grid_capsule", .label = "Grid SDF Capsule"},
                Palette_entry{.type_name = "sdf_grid_boolean", .label = "Grid SDF Boolean"},
                Palette_entry{.type_name = "sdf_grid_offset",  .label = "Grid SDF Offset"},
                Palette_entry{.type_name = "sdf_grid_smooth",  .label = "Grid SDF Smooth"}
            }
        },
        Palette_category{
            .name    = "SDF Conversion",
            .entries = {
                Palette_entry{.type_name = "sdf_grid_from_mesh",     .label = "Mesh to SDF Grid"},
                Palette_entry{.type_name = "sdf_grid_to_mesh",       .label = "SDF Grid to Mesh"},
                Palette_entry{.type_name = "sdf_grid_from_function", .label = "SDF Function to Grid"},
                Palette_entry{.type_name = "sdf_function_from_grid", .label = "SDF Grid to Function"}
            }
        },
#endif
        Palette_category{
            .name    = "Values",
            .entries = {
                Palette_entry{.type_name = "float",   .label = "Float"},
                Palette_entry{.type_name = "integer", .label = "Integer"},
                Palette_entry{.type_name = "vector",  .label = "Vector"},
                Palette_entry{.type_name = "math",    .label = "Math"},
                Palette_entry{.type_name = "material", .label = "Material"}
            }
        },
        Palette_category{
            .name    = "Utility",
            .entries = {
                Palette_entry{.type_name = "passthrough", .label = "Passthrough"}
            }
        },
        Palette_category{
            .name    = "Groups",
            .entries = {
                Palette_entry{.type_name = "group_input",  .label = "Group Input"},
                Palette_entry{.type_name = "group_output", .label = "Group Output"},
                Palette_entry{.type_name = "group",        .label = "Group"}
            }
        },
        Palette_category{
            .name    = "Output",
            .entries = {
                Palette_entry{.type_name = "output",       .label = "Output"},
                Palette_entry{.type_name = "sdf_raymarch", .label = "SDF Raymarch"}
            }
        }
    };

    // "Conway" group right after "Mesh Operations", one entry per operator, built
    // from the operator table so the palette cannot drift from the factory.
    Palette_category conway_category{.name = "Conway", .entries = {}};
    for (const Conway_node::Operation_info& info : Conway_node::c_operation_infos) {
        conway_category.entries.push_back(Palette_entry{.type_name = info.type_name, .label = info.label});
    }
    const std::vector<Palette_category>::iterator operations_it = std::find_if(
        m_palette_categories.begin(), m_palette_categories.end(),
        [](const Palette_category& category) { return category.name == "Mesh Operations"; }
    );
    m_palette_categories.insert(
        (operations_it != m_palette_categories.end()) ? operations_it + 1 : m_palette_categories.end(),
        std::move(conway_category)
    );

    Palette_category sdf_function_category{.name = "SDF Function", .entries = {}};
    for (const erhe::sdf::Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        sdf_function_category.entries.push_back(Palette_entry{
            .type_name  = descriptor.name,
            .label      = Sdf_function_node::make_label(descriptor),
            .menu_group = descriptor.group
        });
    }
    std::ranges::stable_sort(sdf_function_category.entries, {}, &Palette_entry::menu_group);
    sdf_function_category.entries.push_back(Palette_entry{.type_name = "sdf_function_output", .label = "SDF Function Output"});
    const std::vector<Palette_category>::iterator values_it = std::find_if(
        m_palette_categories.begin(), m_palette_categories.end(),
        [](const Palette_category& category) { return category.name == "Values"; }
    );
    m_palette_categories.insert(values_it, std::move(sdf_function_category));
    update_palette_groups();
}

auto Geometry_graph_window::is_evaluation_run_done() -> bool
{
    // pre: m_evaluation_run != nullptr
    std::lock_guard<std::mutex> lock{m_evaluation_run->mutex};
    return m_evaluation_run->done;
}

auto Geometry_graph_window::is_run_needed(Graph_mesh& graph_mesh) -> bool
{
    if (graph_mesh.is_restore_requested() && !m_app_context.geometry_graph_residency->is_resident(graph_mesh)) {
        graph_mesh.set_restore_requested(Restore_request::none); // hidden again before its turn came
    }
    return graph_mesh.graph().is_evaluation_needed() || graph_mesh.is_restore_requested();
}

auto Geometry_graph_window::next_graph_needing_evaluation() -> std::shared_ptr<Graph_mesh>
{
    const auto order_after_producers = [](const std::shared_ptr<Graph_mesh>& graph) {
        std::unordered_set<const Graph_mesh*> seen;
        return next_dirty_producer(graph, seen);
    };
    // The currently edited graph may be an orphan (asset removed from its
    // library by undo/delete while still selected); it is not reachable
    // through the content libraries below, but edits to it must still
    // evaluate or the get_geometry_graph barrier returns stale payloads.
    if (m_graph_mesh && is_run_needed(*m_graph_mesh)) {
        return order_after_producers(m_graph_mesh);
    }
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
                if (is_run_needed(*graph_mesh)) {
                    return order_after_producers(graph_mesh);
                }
            }
        }
    }
    return {};
}

void Geometry_graph_window::launch_evaluation(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes = graph_mesh->nodes();
    Geometry_graph&                                          live_graph = graph_mesh->graph();

    std::shared_ptr<Evaluation_run> run = std::make_shared<Evaluation_run>(m_preview_primitives);
    run->target = graph_mesh;
    const Geometry_graph_residency& residency = *m_app_context.geometry_graph_residency;
    const bool is_resident = residency.is_resident(*graph_mesh);
    run->shadow_graph.set_evaluation_scope(is_resident ? Evaluation_scope::missing : Evaluation_scope::edits);
    graph_mesh->set_restore_requested(Restore_request::none);
    run->live_node_ids.reserve(live_nodes.size());
    for (const std::shared_ptr<Geometry_graph_node>& node : live_nodes) {
        node->prepare_for_evaluation(); // may mark it dirty, so before the snapshot
        run->live_node_ids.push_back(node->get_id());
    }
    run->publishes = live_graph.is_evaluation_needed();
    make_evaluation_snapshot(m_app_context, live_nodes, live_graph, run->shadow_graph, run->shadow_nodes);
    // Display / ghost designation follows the snapshot: shadow nodes carry
    // set_log_source_id(live id), so the live ids resolve unchanged in the
    // shadow graph (raw copy - the snapshot's per-node dirty flags are
    // authoritative and must not be disturbed).
    run->shadow_graph.copy_display_designation_from(live_graph);
    // Per-node previews of a graph that a window shows: the worker builds a
    // preview primitive for every node it evaluates (mesh_memory's buffer writes are worker-safe here -
    // the output node already builds its renderable mesh on this worker).
    if (residency.is_shown(*graph_mesh) && (m_app_context.editor_settings != nullptr) && m_app_context.editor_settings->graph_node_previews.enabled) {
        run->shadow_graph.set_preview_mesh_memory(m_app_context.mesh_memory);
    }
    run->shadow_graph.set_render_geometries(&run->render_geometries);
    run->shadow_graph.set_sdf_raymarch_renderer(m_app_context.sdf_raymarch_renderer);
    if (run->publishes) {
        run->bake_inputs  = capture_graph_mesh_bake_inputs(*graph_mesh);
        run->lookup_store = graph_mesh->take_bake_lookup();
        const std::shared_ptr<Scene_root> scene = get_hosting_scene_root(graph_mesh.get());
        run->prepared_cache = run->lookup_store && scene && scene->is_prepared_run();
    }

    m_evaluation_run = run;
    App_context& context = m_app_context;
    ++context.pending_async_ops;
    // m_evaluation_run owns the run until done is seen, so it and its target are released on the main thread.
    const auto evaluate = [run = run.get(), &context]() {
        ++context.running_async_ops;
        // Geometry operations call into Geogram, whose assertion
        // mechanism throws by default; an exception escaping the task
        // would terminate the process. Catch at the task boundary:
        // the affected nodes simply keep stale payloads (their edits
        // re-mark them dirty).
        try {
            // The evaluation builds renderable meshes (output node,
            // per-node previews): on GL a worker needs a share context
            // for the GPU buffer allocations. No-op on the main thread
            // and on other backends.
            const erhe::graphics::Scoped_worker_context worker_context{*context.graphics_device};
            if (run->bake_inputs.has_value()) {
                run->input_key = run->bake_inputs->finish();
            }
            if (run->lookup_store && run->input_key.has_value()) {
                try {
                    log_graph_editor->trace("Geometry_graph: looking up mesh bake {}", run->input_key->to_hex());
                    Run_phase_collector phase_collector{log_graph_editor->should_log(spdlog::level::trace) ? Phase_collection::on : Phase_collection::off};
                    const Node_timer timer;
                    const std::optional<Graph_mesh_bake_geometry> cached = read_graph_mesh_bake(*run->lookup_store, *run->input_key);
                    const double read_ms = timer.get_milliseconds();
                    if (cached.has_value()) {
                        for (std::size_t i = 0; i < run->shadow_nodes.size(); ++i) {
                            Geometry_output_node* output = dynamic_cast<Geometry_output_node*>(run->shadow_nodes[i].get());
                            if ((output != nullptr) && output->build_baked_products(*cached)) {
                                run->cached_output_index = i;
                                break;
                            }
                        }
                        log_graph_editor->trace(
                            "Geometry_graph: stored mesh bake loaded: read={:.3f} ms total={:.3f} ms phases (ms):{}",
                            read_ms, timer.get_milliseconds(), timer.format_phases()
                        );
                    }
                } catch (const std::exception& e) {
                    log_graph_editor->warn("Geometry graph mesh bake {} could not be restored: {}", run->input_key->to_hex(), e.what());
                }
            }
            if (!run->cached_output_index.has_value()) {
                run->shadow_graph.evaluate_if_dirty();
            }
        } catch (const std::exception& e) {
            log_graph_editor->error("Geometry graph evaluation failed: {}", e.what());
            run->failed = true;
        } catch (...) {
            log_graph_editor->error("Geometry graph evaluation failed: unknown exception");
            run->failed = true;
        }
        run->render_geometries.clear(); // the products keep theirs, and nothing else has them
        --context.running_async_ops;
        --context.pending_async_ops;
        // Notified under the lock: once done is seen, the main thread may free the run.
        std::lock_guard<std::mutex> lock{run->mutex};
        run->done = true;
        run->condition.notify_all();
    };
    if (context.graphics_device->supports_worker_contexts()) {
        erhe::task::spawn(*context.foreground_executor, evaluate);
    } else {
        // No worker contexts (GL, headless / null window): evaluate on the
        // main thread, synchronously - the pre-async behavior for a
        // user-triggered graph edit.
        evaluate();
    }
}

namespace {

// A shadow list may hold null entries (no factory); groups hold their nodes in subgraphs.
void add_run_payload_bytes(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    std::unordered_set<const erhe::geometry::Geometry*>&     counted,
    std::size_t&                                             byte_count
)
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (!node) {
            continue;
        }
        node->add_payload_bytes(counted, byte_count);
        if (const Group_node* const group = dynamic_cast<const Group_node*>(node.get()); group != nullptr) {
            add_run_payload_bytes(group->get_subgraph_nodes(), counted, byte_count);
        }
    }
}

} // anonymous namespace

void Geometry_graph_window::finish_evaluation()
{
    // pre: m_evaluation_run && done. Copy the shadow results back to the
    // target graph's live nodes (matched by id; nodes removed while the
    // run was in flight are skipped) and apply the output nodes'
    // evaluated scene products. Main thread.
    const std::shared_ptr<Evaluation_run> run = std::move(m_evaluation_run);
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes = run->target->nodes();
    const bool same_nodes = (live_nodes.size() == run->live_node_ids.size()) && std::equal(
        live_nodes.begin(), live_nodes.end(), run->live_node_ids.begin(),
        [](const std::shared_ptr<Geometry_graph_node>& node, const std::size_t id) { return node->get_id() == id; }
    );
    const bool superseded = !same_nodes || run->target->graph().is_evaluation_needed();
    const std::optional<erhe::asset_store::Key> input_key =
        (run->publishes && !run->failed && !superseded) ? run->input_key : std::nullopt;
    if (superseded && run->input_key.has_value()) {
        log_graph_editor->trace("Geometry_graph: input key omitted for superseded run of '{}'", run->target->get_name());
    }
    if (run->cached_output_index.has_value()) {
        if (!m_app_context.app_scenes->is_host_registered(run->target->get_item_host())) {
            log_graph_editor->trace("Geometry_graph: discarded restored mesh bake for closed graph '{}'", run->target->get_name());
            return;
        }
        if (superseded) {
            run->target->graph().mark_dirty(); // the run took the dirty state and evaluated nothing
            return;
        }
        const std::size_t index = *run->cached_output_index;
        Geometry_output_node& live_output = static_cast<Geometry_output_node&>(*live_nodes[index]);
        Geometry_output_node& shadow_output = static_cast<Geometry_output_node&>(*run->shadow_nodes[index]);
        for (const std::shared_ptr<Geometry_graph_node>& node : live_nodes) {
            node->start_with_released_intermediates();
        }
        live_output.take_evaluated(shadow_output);
        live_output.apply_evaluated_to_scene(input_key, Mesh_bake_publication::restored);
        apply_baked_products_to_bound_nodes(run->target);
        if (run->prepared_cache && input_key.has_value()) {
            m_app_context.texture_graph_baker->get_bake_store().use_mesh_bake(run->target, *input_key);
        }
        m_app_context.geometry_graph_residency->restore_if_resident(*run->target);
        log_graph_editor->info("Geometry graph '{}' restored from mesh bake cache", run->target->get_name());
        return;
    }
    const std::uint64_t revision_before = run->target->get_baked_revision();
    {
        // Before the hand-over: the shadow and the live graph still hold the geometries of both.
        std::unordered_set<const erhe::geometry::Geometry*> counted;
        std::size_t                                         byte_count = 0;
        add_run_payload_bytes(run->shadow_nodes, counted, byte_count);
        add_run_payload_bytes(live_nodes,        counted, byte_count);
        run->target->set_run_peak_bytes(byte_count);
    }
    for (std::size_t i = 0, end = run->shadow_nodes.size(); i < end; ++i) {
        Geometry_graph_node* const shadow_node = run->shadow_nodes[i].get();
        if (shadow_node == nullptr) {
            continue;
        }
        Geometry_graph_node* const live_node = find_live_node(live_nodes, i, *shadow_node);
        if ((live_node == nullptr) || !take_evaluation_results(*live_node, *shadow_node)) {
            continue;
        }
        live_node->take_preview(*shadow_node);
        if (live_node->get_preview_sdf().input && (live_node->get_preview_sdf_status() == Sdf_raymarch_status::pending)) {
            prepare_sdf_preview(*live_node);
        }
        Sdf_raymarch_node* live_raymarch   = dynamic_cast<Sdf_raymarch_node*>(live_node);
        Sdf_raymarch_node* shadow_raymarch = dynamic_cast<Sdf_raymarch_node*>(shadow_node);
        if ((live_raymarch != nullptr) && (shadow_raymarch != nullptr)) {
            // Compiled and published to the asset here, before the bound nodes take it below.
            live_raymarch->take_evaluated(*shadow_raymarch, m_app_context.sdf_raymarch_renderer);
        }
        Geometry_output_node* live_output   = dynamic_cast<Geometry_output_node*>(live_node);
        Geometry_output_node* shadow_output = dynamic_cast<Geometry_output_node*>(shadow_node);
        if ((live_output != nullptr) && (shadow_output != nullptr)) {
            live_output->take_evaluated(*shadow_output);
            live_output->apply_evaluated_to_scene(input_key);
        }
    }
    // An asset-owned output node just published fresh baked products to
    // the target asset; push them to every bound node. Evaluation
    // finishes are rare, so the scene sweep costs nothing per frame.
    if (run->publishes) {
        apply_baked_products_to_bound_nodes(run->target);
    }
    if (
        run->prepared_cache && input_key.has_value() &&
        (run->target->get_baked_revision() != revision_before) &&
        (run->target->get_baked_input_key() == input_key) &&
        m_app_context.app_scenes->is_host_registered(run->target->get_item_host())
    ) {
        const Graph_mesh_baked_products& products = run->target->get_baked_products();
        m_app_context.texture_graph_baker->get_bake_store().request_mesh_store(
            run->target, *input_key, Graph_mesh_bake_geometry{products.geometry, products.ghost_geometry}
        );
    }
    Geometry_graph_residency& residency = *m_app_context.geometry_graph_residency;
    residency.start_idle_count(run->target);
    run->target->set_restore_requested(Restore_request::none);
    if (!run->failed) { // a failed run would miss the same payloads again
        residency.restore_if_resident(*run->target); // shown while the run was in flight
    }
}

void Geometry_graph_window::apply_baked_products_to_bound_nodes(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    if (m_app_context.app_scenes == nullptr) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        scene_root->get_geometry_graph_mesh_system().apply_for_graph(graph_mesh);
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (!library) {
            continue;
        }
        for (const std::shared_ptr<Graph_mesh>& consumer : library->get_all<Graph_mesh>()) {
            visit_geometry_graph_nodes(consumer->nodes(), [&graph_mesh](Geometry_graph_node& node) {
                Scene_mesh_geometry_node* source = dynamic_cast<Scene_mesh_geometry_node*>(&node);
                if (source != nullptr) {
                    source->on_graph_mesh_published(*graph_mesh);
                }
            });
        }
    }
}

void Geometry_graph_window::update_live_nodes()
{
    const auto update_graph = [](const std::shared_ptr<Graph_mesh>& graph_mesh) {
        for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh->nodes()) {
            node->update_live();
        }
    };
    if (m_graph_mesh) {
        update_graph(m_graph_mesh); // may be a library orphan, unreachable below
    }
    if (m_app_context.app_scenes == nullptr) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
        if (!content_library) {
            continue;
        }
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
            if (graph_mesh != m_graph_mesh) {
                update_graph(graph_mesh);
            }
        }
    }
}

void Geometry_graph_window::update_evaluation()
{
    ERHE_PROFILE_FUNCTION();

    // Once-per-frame refresh (the template's Texture_graph_baker::update()
    // parity): keeps m_graph_mesh tracking the selection even when the
    // window is closed, so MCP reads never see a stale graph.
    resolve_target();

    update_live_nodes();

    update_graph_hover_flags();

    process_node_push_requests();

    // A finished run swaps meshes and collision shapes, which a play keeps as they were.
    const bool held = m_app_context.operation_stack->is_any_scene_playing();
    if (!held && m_evaluation_run) {
        if (is_evaluation_run_done()) {
            finish_evaluation();
            m_preview_primitives.remove_expired();
        }
    }
    if (!held && !m_evaluation_run) {
        const std::shared_ptr<Graph_mesh> next = next_graph_needing_evaluation();
        if (next) {
            launch_evaluation(next);
        }
    }

    m_app_context.geometry_graph_residency->update(m_evaluation_run ? m_evaluation_run->target.get() : nullptr);

    update_node_previews();
}

void Geometry_graph_window::record_canvas_hover()
{
    // Right after the canvas draw: at most one graph node reports
    // is_hovered_in_editor() (ax::NodeEditor has a single hovered node).
    std::shared_ptr<erhe::scene::Node> hovered_scene_node{};
    for (erhe::graph::Node* node : graph().get_nodes()) {
        const Geometry_graph_node* geometry_graph_node = dynamic_cast<const Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && geometry_graph_node->is_hovered_in_editor()) {
            hovered_scene_node = geometry_graph_node->get_referenced_scene_node();
            break;
        }
    }
    m_canvas_hovered_scene_node = hovered_scene_node;
    m_canvas_hover_fresh        = true;
}

void Geometry_graph_window::update_graph_hover_flags()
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
        editor::Editor_item_flags::hovered_in_graph |
        editor::Editor_item_flags::child_hovered_in_graph |
        editor::Editor_item_flags::ancestor_hovered_in_graph;
    for (const std::weak_ptr<erhe::Hierarchy>& flagged_weak : m_graph_hover_flagged_items) {
        const std::shared_ptr<erhe::Hierarchy> flagged = flagged_weak.lock();
        if (flagged) {
            flagged->disable_flag_bits(all_graph_hover_bits);
        }
    }
    m_graph_hover_flagged_items.clear();

    if (hovered) {
        hovered->enable_flag_bits(editor::Editor_item_flags::hovered_in_graph);
        m_graph_hover_flagged_items.push_back(hovered);
        std::shared_ptr<erhe::Hierarchy> ancestor = hovered->get_parent().lock();
        while (ancestor) {
            ancestor->enable_flag_bits(editor::Editor_item_flags::child_hovered_in_graph);
            m_graph_hover_flagged_items.push_back(ancestor);
            ancestor = ancestor->get_parent().lock();
        }
        hovered->for_each_child<erhe::Hierarchy>(
            [this](erhe::Hierarchy& descendant) -> bool {
                descendant.enable_flag_bits(editor::Editor_item_flags::ancestor_hovered_in_graph);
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

void Geometry_graph_window::set_node_previews_enabled(const bool enabled)
{
    if (m_app_context.editor_settings == nullptr) {
        return;
    }
    Graph_node_previews_config& previews = m_app_context.editor_settings->graph_node_previews;
    if (previews.enabled == enabled) {
        return;
    }
    previews.enabled = enabled;
    if (!enabled) {
        return;
    }
    m_app_context.geometry_graph_residency->on_previews_enabled();
}

void Geometry_graph_window::prepare_sdf_preview(Geometry_graph_node& node)
{
    if (m_app_context.sdf_raymarch_renderer == nullptr) {
        return;
    }
    // A lookup: the run built the program (doc/editor/geometry_nodes.md "Node previews").
    node.prepare_preview_sdf(*m_app_context.sdf_raymarch_renderer);
}

void Geometry_graph_window::update_node_previews()
{
    // Renders pending per-node preview thumbnails (armed by
    // finish_evaluation via take_preview) into per-node textures, a few
    // per frame. Reuses Brush_preview's offscreen scene; needs a recording
    // command buffer (present during the normal frame update).
    const erhe::graphics::Command_buffer* const command_buffer = m_app_context.current_command_buffer;
    if ((command_buffer == nullptr) || !command_buffer->is_recording() || (m_app_context.brush_preview == nullptr)) {
        return;
    }
    // Previews are an editor-global setting now (graph_node_previews).
    if ((m_app_context.editor_settings == nullptr) || !m_app_context.editor_settings->graph_node_previews.enabled) {
        return;
    }
    // Previews are cached textures; a change to the edge-line settings must
    // arm a re-render on every existing preview (nodes without a preview
    // primitive skip the flag). First frame just records the snapshot.
    const Preview_edge_lines_config* edge_lines = (m_app_context.editor_settings != nullptr)
        ? &m_app_context.editor_settings->graph_node_preview_edge_lines
        : nullptr;
    if (edge_lines != nullptr) {
        const bool changed =
            (edge_lines->enabled != m_preview_edge_lines_snapshot.enabled) ||
            (edge_lines->width   != m_preview_edge_lines_snapshot.width  ) ||
            (edge_lines->color   != m_preview_edge_lines_snapshot.color  );
        if (changed) {
            if (m_preview_edge_lines_snapshot_valid) {
                const auto arm_graph = [](const std::shared_ptr<Graph_mesh>& graph_mesh) {
                    if (!graph_mesh) {
                        return;
                    }
                    visit_shown_nodes(graph_mesh->nodes(), [](Geometry_graph_node& node) { node.mark_preview_needs_render(); });
                };
                arm_graph(m_graph_mesh);
                if (m_app_context.app_scenes != nullptr) {
                    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
                        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
                        if (!content_library) {
                            continue;
                        }
                        for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
                            if (graph_mesh != m_graph_mesh) {
                                arm_graph(graph_mesh);
                            }
                        }
                    }
                }
            }
            m_preview_edge_lines_snapshot = *edge_lines;
        }
        m_preview_edge_lines_snapshot_valid = true;
    }
    m_preview_candidates.clear();
    collect_preview_candidates(m_graph_mesh); // may be a library orphan, unreachable below
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
                if (graph_mesh != m_graph_mesh) {
                    collect_preview_candidates(graph_mesh);
                }
            }
        }
    }
    if (m_preview_candidates.empty()) {
        return;
    }
    constexpr std::size_t budget = 2;
    const std::size_t render_count = std::min(budget, m_preview_candidates.size());
    std::partial_sort(
        m_preview_candidates.begin(),
        m_preview_candidates.begin() + static_cast<std::ptrdiff_t>(render_count),
        m_preview_candidates.end(),
        [](const Preview_candidate& lhs, const Preview_candidate& rhs) -> bool {
            return (lhs.order != rhs.order) ? (lhs.order < rhs.order) : (lhs.urgency > rhs.urgency);
        }
    );
    for (std::size_t i = 0, end = m_preview_candidates.size(); i < end; ++i) {
        Geometry_graph_node& node = *m_preview_candidates[i].node;
        if (i < render_count) {
            render_node_preview(node, edge_lines);
            node.set_preview_wait_frame_count(0);
        } else {
            node.set_preview_wait_frame_count(node.get_preview_wait_frame_count() + 1);
        }
    }
    m_app_context.brush_preview->release_color_texture(); // or the texture could not return to the pool
}

void Geometry_graph_window::collect_preview_candidates(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    if (!graph_mesh) {
        return;
    }
    // A preview passed over for this long goes before every other but the hovered one, so none starves.
    constexpr int overdue_frame_count = 30;
    visit_shown_nodes(graph_mesh->nodes(), [this](Geometry_graph_node& node) {
        // A raymarched preview that is not ready shows its warning instead.
        const bool can_render =
            node.get_preview_primitive() ||
            (node.has_preview() && (m_app_context.sdf_raymarch_renderer != nullptr) && (node.get_preview_sdf_status() == Sdf_raymarch_status::ready));
        const std::shared_ptr<erhe::graphics::Texture>& texture = node.get_preview_texture();
        const int current_size = texture ? texture->get_width() : 0;
        const int desired_size = node.get_preview_desired_texture_size();
        if (!can_render || (!node.preview_needs_render() && (current_size == desired_size))) {
            node.set_preview_wait_frame_count(0);
            return;
        }
        const int   wait_frame_count = node.get_preview_wait_frame_count();
        const float stretch          = node.get_preview_draw().display_size / static_cast<float>(std::max(current_size, 1));
        if (node.is_hovered_in_editor()) {
            m_preview_candidates.push_back(Preview_candidate{&node, Preview_render_order::hovered, 0.0f});
        } else if (wait_frame_count >= overdue_frame_count) {
            m_preview_candidates.push_back(Preview_candidate{&node, Preview_render_order::overdue, static_cast<float>(wait_frame_count)});
        } else if (desired_size > current_size) {
            m_preview_candidates.push_back(Preview_candidate{&node, Preview_render_order::grow, stretch});
        } else if (desired_size == current_size) {
            m_preview_candidates.push_back(Preview_candidate{&node, Preview_render_order::content, static_cast<float>(wait_frame_count)});
        } else {
            m_preview_candidates.push_back(Preview_candidate{&node, Preview_render_order::shrink, static_cast<float>(wait_frame_count)});
        }
    });
}

void Geometry_graph_window::render_node_preview(Geometry_graph_node& node, const Preview_edge_lines_config* const edge_lines)
{
    const int                                size_pixels = node.get_preview_desired_texture_size();
    std::shared_ptr<erhe::graphics::Texture> target      = node.get_preview_texture();
    if (!target || (target->get_width() != size_pixels)) {
        target = m_app_context.preview_texture_pool->acquire(Preview_texture_key{.size = size_pixels});
    }
    if (node.get_preview_primitive()) {
        // Line width in texels: edge_lines->width displayed pixels from zoom 1 up, thinner below.
        constexpr float min_line_width_texels = 1.0f;
        Preview_edge_lines_config scaled_edge_lines{};
        if (edge_lines != nullptr) {
            scaled_edge_lines = *edge_lines;
            const float texture_size = static_cast<float>(size_pixels);
            const float line_size    = (node.get_preview_line_reference_size() > 0.0f) ? node.get_preview_line_reference_size() : texture_size;
            scaled_edge_lines.width = std::max(min_line_width_texels, edge_lines->width * texture_size / line_size);
        }
        // Headlight shading: N.V-dimmed neutral look (reads curvature better than the brush preview material).
        m_app_context.brush_preview->render_preview(*m_app_context.current_command_buffer, target, 0, node.get_preview_primitive(), {}, node.get_preview_orientation(), true, (edge_lines != nullptr) ? &scaled_edge_lines : nullptr);
    } else {
        m_app_context.sdf_raymarch_renderer->render(*m_app_context.current_command_buffer, target, node.get_preview_sdf(), node.get_preview_orientation());
    }
    node.take_rendered_preview(target);
}

void Geometry_graph_window::process_node_push_requests()
{
    // Out-of-band pushes (no evaluation involved): a bound node re-entered
    // a scene after missing a push, or an output node left an asset graph
    // publishing an empty bake. Steady-state cost is one bool per graph.
    // The currently edited graph is checked directly because it may be a
    // library orphan (asset removed by undo/delete while still selected).
    if (m_graph_mesh && m_graph_mesh->consume_node_push_request()) {
        apply_baked_products_to_bound_nodes(m_graph_mesh);
    }
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
                if (graph_mesh->consume_node_push_request()) {
                    apply_baked_products_to_bound_nodes(graph_mesh);
                }
            }
        }
    }
}

auto Geometry_graph_window::is_evaluation_pending(const Graph_mesh& graph_mesh) const -> bool
{
    return (m_evaluation_run && (m_evaluation_run->target.get() == &graph_mesh)) || graph_mesh.graph().is_evaluation_needed();
}

auto Geometry_graph_window::is_evaluation_pending(const Scene_root& scene_root) const -> bool
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (!library) {
        return false;
    }
    const std::vector<std::shared_ptr<Graph_mesh>> graph_meshes = library->get_all<Graph_mesh>();
    return std::ranges::any_of(graph_meshes, [this](const std::shared_ptr<Graph_mesh>& graph_mesh) { return is_evaluation_pending(*graph_mesh); });
}

void Geometry_graph_window::wait_for_evaluation(const Scene_root& scene_root)
{
    while (is_evaluation_pending(scene_root) && (advance_evaluation() == Evaluation_state::in_flight)) {
        std::unique_lock<std::mutex> lock{m_evaluation_run->mutex};
        m_evaluation_run->condition.wait(lock, [this]() { return m_evaluation_run->done; });
    }
}

auto Geometry_graph_window::advance_evaluation() -> Evaluation_state
{
    // Multi-round: finishing a run can leave a graph dirty again (edits
    // made while it ran), and other graphs wait their turn behind the
    // single in-flight run. Without worker contexts a launch completes
    // inline, so the loop reaches idle within the call.
    if (m_app_context.operation_stack->is_any_scene_playing()) {
        return Evaluation_state::held;
    }
    for (;;) {
        if (m_evaluation_run) {
            if (!is_evaluation_run_done()) {
                return Evaluation_state::in_flight;
            }
            finish_evaluation();
            m_preview_primitives.remove_expired();
        }
        const std::shared_ptr<Graph_mesh> next = next_graph_needing_evaluation();
        if (!next) {
            return Evaluation_state::idle;
        }
        launch_evaluation(next);
    }
}

void Geometry_graph_window::target_selector_imgui()
{
    // Rebuild the picker candidate list: every Graph_mesh asset in every
    // scene's content library. Scratch member reused across frames.
    m_target_candidates.clear();
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
                m_target_candidates.push_back(graph_mesh);
            }
        }
    }
    ImGui::TextUnformatted("Target");
    ImGui::SameLine();
    Item_reference_options options;
    options.candidates                  = m_target_candidates;
    options.none_text                   = "(no target)";
    options.show_select_button          = false; // keep target decoupled from the global selection
    std::weak_ptr<Graph_mesh> target = m_target;
    if (item_reference_imgui<Graph_mesh>(m_app_context, "geometry_graph_target", target, Graph_mesh::get_static_type(), options)) {
        // Next frame: leaving the entered groups of the old target saves their edits.
        m_imgui_windows.queue([this, target]() { set_target(target.lock()); });
    }
}

void Geometry_graph_window::breadcrumb_imgui()
{
    if (!m_level_notice.empty()) {
        if (ImGui::SmallButton("Dismiss")) {
            m_level_notice.clear();
        }
        ImGui::SameLine();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "%s", m_level_notice.c_str());
        ImGui::PopTextWrapPos();
    }
    if (m_entered_levels.empty()) {
        return;
    }
    // Leaving and saving replace subgraphs: they run next frame, outside the canvas.
    const auto part = [this](const std::string& name, const std::size_t depth) {
        ImGui::PushID(static_cast<int>(depth));
        ImGui::BeginDisabled(depth == m_entered_levels.size());
        if (ImGui::SmallButton(name.c_str())) {
            m_imgui_windows.queue([this, depth]() { static_cast<void>(leave_groups(depth)); });
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    };
    if (ImGui::Button("< Back")) {
        queue_leave_group();
    }
    ImGui::SetItemTooltip("%s", "Saves the edits and returns to where the group was entered");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    part(m_graph_mesh->get_name(), 0);
    for (std::size_t i = 0, end = m_entered_levels.size(); i < end; ++i) {
        const std::shared_ptr<Group_node> group = m_entered_levels[i].group.lock();
        ImGui::SameLine();
        ImGui::TextUnformatted(">");
        ImGui::SameLine();
        part(group->get_name(), i + 1);
        if (group->has_unsaved_edits()) {
            ImGui::SameLine(0.0f, 2.0f);
            ImGui::TextColored(ImVec4{1.0f, 0.7f, 0.2f, 1.0f}, "*");
            ImGui::SetItemTooltip("%s", "Edits that are not saved; leaving the group saves them");
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_level->get_group()->holds_unsaved_edits());
    if (ImGui::SmallButton("Save")) {
        m_imgui_windows.queue([this]() { static_cast<void>(save_group()); });
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Discard")) {
        m_imgui_windows.queue([this]() { static_cast<void>(discard_group()); });
    }
    ImGui::SetItemTooltip("%s", "Drops the edits that are not saved and leaves the group; an undo brings them back");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Save As...")) {
        show_save_as_dialog();
    }
    ImGui::SetItemTooltip("%s", "Writes a copy of the group, with the edits that are not saved, to a group file; this instance stays what it is");
}

void Geometry_graph_window::handle_enter()
{
    const ax::NodeEditor::NodeId node_id = m_node_editor->GetDoubleClickedNode();
    if (!node_id) {
        return;
    }
    const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(find_graph_editor_node(static_cast<std::size_t>(node_id.Get())));
    if (!group) {
        return;
    }
    m_imgui_windows.queue([this, group]() { run_group_action(group, Geometry_group_action::enter); });
}

void Geometry_graph_window::controls_imgui()
{
    resolve_target();
    if (!m_graph_mesh) {
        ImGui::TextUnformatted("No target Graph Mesh.");
        ImGui::TextUnformatted("Pick one in the Geometry Graph window's Target selector, or 'Open Editor' on a Graph Mesh in the Content Library.");
        return;
    }
    ImGui::Text("Editing: %s", m_graph_mesh->get_name().c_str());
    if (ImGui::Button("Automatic Layout")) {
        request_automatic_layout(Layout_origin::user_edit);
    }
    // Per-node mesh preview thumbnails on the canvas; editor-global and
    // persistent (Editor_settings_config::graph_node_previews), on by
    // default. Auto-rotate spins a hovered node's preview (paused while
    // drag-rotating it).
    if (m_app_context.editor_settings != nullptr) {
        Graph_node_previews_config& previews = m_app_context.editor_settings->graph_node_previews;
        bool node_previews = previews.enabled;
        if (ImGui::Checkbox("Show node previews", &node_previews)) {
            set_node_previews_enabled(node_previews);
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto-rotate", &previews.auto_rotate);
    }
    ImGui::Separator();
    node_palette();

    if (m_evaluation_run) {
        ImGui::TextUnformatted("Evaluating graph in background...");
    }
}

void Geometry_graph_window::imgui()
{
    m_drawn = true;
    announce_shown_level();

    update_edit_focus(m_app_context);

    // One-shot focus request (set by set_node_editor_zoom): bring this window
    // to the front of its dock tab so headless zoom captures show the graph.
    if (m_focus_requested) {
        ImGui::SetWindowFocus();
        m_focus_requested = false;
    }

    // Issue #252: the target-item selector at the top of the window. Drawn
    // before resolve_target() so a pick / clear takes effect this frame.
    target_selector_imgui();

    // The canvas draws the explicit target graph (issue #252).
    resolve_target();
    if (!m_graph_mesh) {
        ImGui::TextUnformatted("No target Graph Mesh. Pick one above, or 'Open Editor' on a Graph Mesh in the Content Library.");
        return;
    }

    breadcrumb_imgui();

    // Issue #251 (bug a): remember where the canvas starts so the zoom-level
    // overlay can be drawn over its top-left corner after End(). The size is
    // captured too, for the drag-and-drop target rect below.
    const ImVec2 canvas_screen_pos = ImGui::GetCursorScreenPos();
    const ImVec2 canvas_avail_size = ImGui::GetContentRegionAvail();

    m_node_editor->Begin("Geometry Graph", ImVec2{0.0f, 0.0f});

    for (erhe::graph::Node* node : graph().get_nodes()) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if (geometry_graph_node != nullptr) {
            geometry_graph_node->node_editor(m_app_context, *m_node_editor.get(), get_node_header_color(*geometry_graph_node));
        }
    }

    for (const std::unique_ptr<erhe::graph::Link>& link : graph().get_links()) {
        m_node_editor->Link(
            ax::NodeEditor::LinkId{link.get()},
            ax::NodeEditor::PinId{link->get_source()},
            ax::NodeEditor::PinId{link->get_sink()}
        );
    }

    // Selection deferred by last frame's paste / duplicate (the pasted nodes
    // exist on the canvas only after the node draw loop above).
    apply_pending_canvas_selection(*m_node_editor.get());

    handle_link_create();
    handle_deletions();

    // Right-click menus: Cut / Copy / Paste / Duplicate / Delete on a node,
    // Paste + "Add node" on the canvas background (shared with the texture
    // graph via Graph_editor_window_base).
    node_context_menu(*m_node_editor.get());
    node_background_context_menu(*m_node_editor.get());

    m_node_editor->End();

    handle_enter();

    // Graph-hover -> scene highlight: capture which scene node the hovered
    // graph node references (flags applied from update_evaluation()).
    record_canvas_hover();

    // Interactive node resizing (edge / corner drags): adopt the dragged
    // size into the node's requested extent.
    apply_node_resize(*m_node_editor.get());

    // Reconcile this window's canvas with the layout stored in the graph
    // model (node positions, link routing) - local edits flow to the model,
    // model changes from other windows / MCP flow to this canvas.
    sync_canvas_with_model(m_app_context);

    // Pending automatic layout (palette "Automatic Layout" button); waits
    // for stable measured node sizes, then frames the result.
    apply_automatic_layout();

    apply_pending_paste(
        *m_node_editor.get(),
        canvas_screen_pos,
        ImVec2{canvas_screen_pos.x + canvas_avail_size.x, canvas_screen_pos.y + canvas_avail_size.y}
    );

    // Dropping a content-library brush on the canvas creates a Brush source
    // node at the drop position.
    canvas_drag_and_drop_target(
        canvas_screen_pos,
        ImVec2{canvas_screen_pos.x + canvas_avail_size.x, canvas_screen_pos.y + canvas_avail_size.y}
    );

    // Issue #251 (bug a): show the current canvas zoom in the corner so
    // rendering issues that appear only at certain zoom levels are diagnosable
    // at a glance (and correlate with the erhe.imgui.node_editor log traces).
    const float zoom = m_node_editor->GetCurrentZoom();
    char zoom_text[32];
    snprintf(zoom_text, sizeof(zoom_text), "Zoom: %.2f", zoom);
    ImGui::GetWindowDrawList()->AddText(
        ImVec2{canvas_screen_pos.x + 8.0f, canvas_screen_pos.y + 8.0f},
        IM_COL32(220, 220, 220, 220),
        zoom_text
    );
}

void Geometry_graph_window::canvas_drag_and_drop_target(const ImVec2& rect_min, const ImVec2& rect_max)
{
    // Custom target over the whole canvas rect (the ax::NodeEditor canvas is
    // not a single ImGui item, so BeginDragDropTarget() cannot latch onto it).
    // Accepts a content-library brush (the same "Brush" prim payload
    // the item tree sets and the 3D viewport accepts) and creates a Brush
    // source node at the drop position, bound to the dropped brush.
    const ImGuiID drag_target_id = ImGui::GetID(static_cast<const void*>(this));
    const ImRect  rect{rect_min, rect_max};
    if (!ImGui::BeginDragDropTargetCustom(rect, drag_target_id)) {
        return;
    }
    ERHE_DEFER( ImGui::EndDragDropTarget(); );

    // Node types dragged from this editor's palette spawn at the drop
    // position (with their own ghost preview while in flight).
    accept_palette_drop(*m_node_editor.get(), rect_min, rect_max);

    // Peek at the payloads while the drag is still in flight so a ghost of
    // the prospective node can be drawn at the cursor; IsDelivery() below
    // tells the actual drop apart. The default whole-canvas highlight is
    // replaced by that ghost. A brush arrives either as a content-library
    // node (item tree drag) or inside an inventory / hotbar brush slot
    // (Inventory window drag); a scene mesh arrives as a hierarchy drag of
    // the mesh prim ("Mesh") or of a transform prim carrying one ("Xform").
    std::shared_ptr<Brush>             brush{};
    std::shared_ptr<erhe::scene::Mesh> mesh{};
    bool                               delivery = false;
    const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
        Brush::static_type_name.data(),
        ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
    );
    const ImGuiPayload* slot_payload = (payload == nullptr)
        ? ImGui::AcceptDragDropPayload(
            c_inventory_slot_payload_type,
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        )
        : nullptr;
    const ImGuiPayload* item_payload = ((payload == nullptr) && (slot_payload == nullptr))
        ? ImGui::AcceptDragDropPayload(
            erhe::scene::Node::static_type_name.data(),
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        )
        : nullptr;
    if ((payload == nullptr) && (slot_payload == nullptr) && (item_payload == nullptr)) {
        item_payload = ImGui::AcceptDragDropPayload(
            erhe::scene::Mesh::static_type_name.data(),
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        );
    }
    if ((payload == nullptr) && (slot_payload == nullptr) && (item_payload == nullptr)) {
        item_payload = ImGui::AcceptDragDropPayload(
            erhe::scene::Xform::static_type_name.data(),
            ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        );
    }
    if (payload != nullptr) {
        erhe::Item_base* const item_base = *(static_cast<erhe::Item_base**>(payload->Data));
        if (item_base == nullptr) {
            return;
        }
        brush = std::dynamic_pointer_cast<Brush>(item_base->shared_from_this());
        delivery = payload->IsDelivery();
    } else if (slot_payload != nullptr) {
        const Slot_drag_payload& slot = *static_cast<const Slot_drag_payload*>(slot_payload->Data);
        if (slot.brush != nullptr) {
            brush = std::dynamic_pointer_cast<Brush>(slot.brush->shared_from_this());
        }
        delivery = slot_payload->IsDelivery();
    } else if (item_payload != nullptr) {
        // Hierarchy drag: resolve the mesh from the dragged item (a Mesh
        // directly, or a Node's mesh prim).
        erhe::Item_base* const item_base = *(static_cast<erhe::Item_base**>(item_payload->Data));
        mesh = erhe::scene::get_mesh(item_base->shared_from_this());
        delivery = item_payload->IsDelivery();
    } else {
        return; // no spawnable payload dragged over the canvas
    }
    if (!brush && !mesh) {
        return; // only brushes and scene meshes make geometry source nodes
    }

    if (!delivery) {
        // Still dragging: preview where the node would land, as a ghost of
        // the typical source node footprint (pin columns + center column +
        // NodePadding wide; header, picker, preview image and stats tall for
        // a brush, no preview image for a scene mesh - the real node is
        // content-sized on spawn).
        const char*  label     = brush ? brush->get_name().c_str() : mesh->get_name().c_str();
        const ImVec2 footprint = brush ? ImVec2{306.0f, 250.0f} : ImVec2{306.0f, 150.0f};
        draw_canvas_drop_ghost(*m_node_editor.get(), rect_min, rect_max, label, footprint);
        return;
    }

    // The drop happens outside the canvas Begin/End (screen space), so
    // convert through the editor's stored view transform.
    const ImVec2 spawn_position = m_node_editor->ScreenToCanvas(ImGui::GetMousePos());
    if (brush) {
        Geometry_graph_node* node = add_node_of_type("brush", &spawn_position);
        Brush_geometry_node* brush_node = dynamic_cast<Brush_geometry_node*>(node);
        if (brush_node != nullptr) {
            // Undo of the drop removes the node object itself (the insert
            // operation keeps it alive), so the brush binding survives redo.
            brush_node->set_brush(brush);
        }
    } else {
        Geometry_graph_node*      node      = add_node_of_type("scene_mesh", &spawn_position);
        Scene_mesh_geometry_node* mesh_node = dynamic_cast<Scene_mesh_geometry_node*>(node);
        if (mesh_node != nullptr) {
            // Same undo note as the brush binding above.
            mesh_node->set_mesh(mesh);
        }
    }
}

void Geometry_graph_window::set_node_editor_zoom(float zoom)
{
    show_window();            // ensure the window is visible so it renders for a capture
    m_focus_requested = true; // and bring it to the front of its dock tab
    if (m_node_editor) {
        m_node_editor->SetZoom(zoom);
    }
}

void Geometry_graph_window::handle_link_create()
{
    if (m_node_editor->BeginCreate()) {
        ax::NodeEditor::PinId lhs_pin_handle;
        ax::NodeEditor::PinId rhs_pin_handle;
        if (m_node_editor->QueryNewLink(&lhs_pin_handle, &rhs_pin_handle)) {
            bool acceptable = false;
            if (rhs_pin_handle && lhs_pin_handle) {
                erhe::graph::Pin*  lhs_pin     = lhs_pin_handle.AsPointer<erhe::graph::Pin>();
                erhe::graph::Pin*  rhs_pin     = rhs_pin_handle.AsPointer<erhe::graph::Pin>();
                erhe::graph::Pin*  source_pin  = lhs_pin->is_source() ? lhs_pin : rhs_pin->is_source() ? rhs_pin : nullptr;
                erhe::graph::Pin*  sink_pin    = lhs_pin->is_sink  () ? lhs_pin : rhs_pin->is_sink  () ? rhs_pin : nullptr;
                erhe::graph::Node* source_node = (source_pin != nullptr) ? source_pin->get_owner_node() : nullptr;
                erhe::graph::Node* sink_node   = (sink_pin   != nullptr) ? sink_pin  ->get_owner_node() : nullptr;
                if (
                    (source_pin != nullptr) &&
                    (sink_pin != nullptr) &&
                    (source_pin != sink_pin) &&
                    (source_node != sink_node) &&
                    (source_pin->get_key() == sink_pin->get_key()) &&
                    !graph().would_create_cycle(source_pin, sink_pin)
                ) {
                    acceptable = true;
                    if (m_node_editor->AcceptNewItem()) { // mouse released?
                        connect(source_pin, sink_pin);
                    }
                }
            }
            if (!acceptable) {
                m_node_editor->RejectNewItem();
            }
        }
    }
    m_node_editor->EndCreate();
}

void Geometry_graph_window::handle_deletions()
{
    if (m_node_editor->BeginDelete()) {
        ax::NodeEditor::NodeId node_handle = 0;
        while (m_node_editor->QueryDeletedNode(&node_handle)){
            if (m_node_editor->AcceptDeletedItem()) {
                std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = mutable_nodes();
                auto i = std::find_if(nodes.begin(), nodes.end(), [node_handle](const std::shared_ptr<Geometry_graph_node>& entry){
                    ax::NodeEditor::NodeId entry_node_id = ax::NodeEditor::NodeId{entry->get_id()};
                    return entry_node_id == node_handle;
                });
                if (i != nodes.end()) {
                    const std::shared_ptr<Geometry_graph_node> geometry_graph_node = *i; // copy - remove_node() erases from the node vector
                    remove_node(geometry_graph_node);
                }
            }
        }

        ax::NodeEditor::LinkId link_handle;
        while (m_node_editor->QueryDeletedLink(&link_handle)) {
            if (m_node_editor->AcceptDeletedItem()) {
                std::vector<std::unique_ptr<erhe::graph::Link>>& links = graph().get_links();
                auto i = std::find_if(links.begin(), links.end(), [link_handle](const std::unique_ptr<erhe::graph::Link>& entry){
                    ax::NodeEditor::LinkId entry_link_id = ax::NodeEditor::LinkId{entry.get()};
                    return entry_link_id == link_handle;
                });
                if (i != links.end()) {
                    disconnect((*i)->get_source(), (*i)->get_sink());
                }
            }
        }
    }
    m_node_editor->EndDelete();
}

}
