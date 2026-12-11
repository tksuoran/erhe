#ifndef IMGUI_DEFINE_MATH_OPERATORS
#   define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/embedded_group.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/material_maker_import_window.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/texture_graph_operations.hpp"
#include "texture_graph/texture_graph_ungroup.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_group_library.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "content_library/content_library.hpp"
#include "graph_editor/graph_clipboard.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/property_set_operation.hpp"
#include "scene/scene_root.hpp"
#include "tools/selection_tool.hpp"
#include "windows/item_reference.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_window/window.hpp"

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_dialog.h>
#endif

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <optional>
#include <utility>
#include <cctype>
#include <fstream>
#include <string>

namespace editor {

namespace {

// Incremental evaluation: structural edits mark only the directly affected
// nodes dirty; Texture_graph::evaluate() propagates dirtiness downstream.
void mark_sink_node_dirty(erhe::graph::Pin* sink_pin)
{
    Texture_graph_node* sink_node = dynamic_cast<Texture_graph_node*>(sink_pin->get_owner_node());
    if (sink_node != nullptr) {
        sink_node->mark_dirty();
    }
}

} // namespace

Texture_graph_window::Texture_graph_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    std::string_view             title,
    std::string_view             ini_label
)
    : Graph_editor_window_base{imgui_renderer, imgui_windows, title, ini_label}
    , m_app_context           {app_context}
{
    // The window edits an explicit target Graph_texture (issue #252); when the
    // target is unset it shows an empty state (see resolve_target).
    m_node_editor = std::make_unique<ax::NodeEditor::EditorContext>(nullptr);

    // Match the arrowhead settings used for the input pin pivot (the pins are
    // drawn with PivotAlignment {-0.75, 0.5}, which leaves a gap for an
    // arrowhead); the default style has zero arrow size so the gap would
    // otherwise render empty.
    ax::NodeEditor::Style& style = m_node_editor->GetStyle();
    style.PinArrowSize  = 14.0f;
    style.PinArrowWidth = 14.0f;

    // Node edges / corners get sizing cursors and left-drag resizing; the
    // resulting size is adopted into the node's requested extent each frame
    // (apply_node_resize, after the canvas End()).
    m_node_editor->EnableNodeResize(true);
    // Delete and the clipboard keys are routed by the edit focus (doc/editor/selection.md "Edit focus").
    m_node_editor->EnableEditKeys(false);

    // Self-consistency check for the ported node descriptors: the editor has no
    // gtest target, so compose every MVP descriptor standalone once at startup
    // and log any that fail to assemble (see the descriptor self-check in
    // doc/editor/texture_graph.md). Pin <-> descriptor consistency is already
    // guaranteed by construction (build_pins_from_descriptor).
    const std::vector<std::string> descriptor_failures = check_texture_node_descriptors();
    if (descriptor_failures.empty()) {
        log_graph_editor->info("Texture graph: all {} node descriptors compose cleanly", all_texture_node_descriptors().size());
    } else {
        for (const std::string& failure : descriptor_failures) {
            log_graph_editor->error("Texture graph: descriptor compose error - {}", failure);
        }
    }
    // Lists the library groups at startup, on the main thread.
    static_cast<void>(texture_group_library_entries());
}

Texture_graph_window::~Texture_graph_window() noexcept
{
}

auto Texture_graph_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void Texture_graph_window::resolve_target()
{
    // Issue #252: the window edits an explicit target, not the global
    // selection. Lock the weak_ptr; a deleted asset resolves to null.
    if (m_group_document) {
        // An open group asset is edited instead of the scene's target.
        if (m_graph_texture != m_group_document->graph) {
            m_graph_texture = m_group_document->graph;
            m_spawn_count   = 0;
        }
        return;
    }
    std::shared_ptr<Graph_texture> target = m_target.lock();
    // Self-healing against the scene-close bug class (see doc/editor/coding_rules.md
    // "Scene-hosted references in editor parts"): weak_ptr expiry can
    // never signal a scene close, because this window's own
    // m_graph_texture shared_ptr keeps the asset alive. Drop a target
    // whose hosting scene is no longer registered; a host-less asset
    // (library orphan) stays editable, as before.
    if (target && (m_app_context.app_scenes != nullptr)) {
        erhe::Item_host* const item_host = target->get_item_host();
        if ((item_host != nullptr) && !m_app_context.app_scenes->is_host_registered(item_host)) {
            m_target.reset();
            target.reset();
        }
    }
    if (m_graph_texture != target) {
        m_graph_texture = target;
        // Restart the spawn grid for the newly edited graph so new nodes do
        // not continue from another graph's high-water mark.
        m_spawn_count = 0;
    }
}

void Texture_graph_window::set_target(const std::shared_ptr<Graph_texture>& graph_texture)
{
    // Picking a scene graph leaves the open group asset (unsaved edits are dropped).
    m_group_document.reset();
    m_target = graph_texture;
    resolve_target();
}

auto Texture_graph_window::get_target() -> std::shared_ptr<Graph_texture>
{
    resolve_target();
    return m_graph_texture;
}

void Texture_graph_window::update()
{
    ERHE_PROFILE_FUNCTION();

    // The graphics device does not exist during construction (the part ctor
    // must not touch App_context), so create the render helper on first use.
    static_cast<void>(get_renderer());

    resolve_target();

    // The hand-off of finished compile tasks: a new generation wakes the nodes waiting for a program.
    Texture_program_wake wake = Texture_program_wake::none;
    erhe::graphics::Command_buffer* command_buffer = m_app_context.current_command_buffer;
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) {
        const std::uint64_t generation = m_renderer->take_finished_programs();
        if (generation != m_woken_program_generation) {
            m_woken_program_generation = generation;
            wake = Texture_program_wake::waiting_nodes;
        }
    }

    // Evaluate + bake every Graph_texture asset in every scene, so a material
    // sampling a non-selected graph still sees a baked texture (notably right
    // after a scene load).
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
                evaluate_and_render(*graph_texture, wake);
            }
        }
    }
    if (m_group_document) {
        evaluate_and_render(*m_group_document->graph, wake);
    }
    // Only a frame that rendered tells which runs continue; another keeps the last count.
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) {
        m_iteration_run_count = m_renderer->take_continuing_iteration_runs();
    }
}

auto Texture_graph_window::get_pending_program_count() const -> std::size_t
{
    return m_renderer ? m_renderer->get_pending_program_count() : 0u;
}

auto Texture_graph_window::get_iteration_run_count() const -> std::size_t
{
    return m_iteration_run_count;
}

void Texture_graph_window::evaluate_and_render(Graph_texture& graph_texture, const Texture_program_wake wake)
{
    graph_texture.graph().evaluate_if_dirty();

    bool rendered = false;
    erhe::graphics::Command_buffer* command_buffer = m_app_context.current_command_buffer;
    if (m_renderer && (command_buffer != nullptr) && command_buffer->is_recording()) { // else window hidden / no swapchain image
        // Before the render pass, so no node reads a waiting mark of a node woken later in the order.
        if (wake == Texture_program_wake::waiting_nodes) {
            for (erhe::graph::Node* graph_node : graph_texture.graph().get_nodes()) {
                Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
                if ((node != nullptr) && node->is_waiting_for_program()) {
                    node->request_preview_render();
                }
            }
        }

        m_renderer->begin_frame();
        // Render in topological order (the graph is sorted by evaluate_if_dirty()),
        // so a buffer node renders its texture before any downstream consumer that
        // samples it - including a buffer feeding another buffer.
        for (erhe::graph::Node* graph_node : graph_texture.graph().get_nodes()) {
            Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(graph_node);
            // preview_render_pending: composition changed, or (display-scaled
            // thumbnails) the on-canvas display size outgrew the texture (zoom).
            // Cleared first: a render that requests another one (a group's inner zone) keeps the request for the next frame.
            if ((node != nullptr) && node->preview_render_pending()) {
                node->clear_preview_needs_render();
                const std::uint64_t deferred_before = m_renderer->get_deferred_render_count();
                node->render_products(m_app_context, *m_renderer);
                if (m_renderer->get_deferred_render_count() != deferred_before) {
                    node->mark_program_wait();
                }
                rendered = true;
            }
        }
    }

    // After the bakes: a bake binds materials, which registers users too.
    if (graph_texture.take_users_changed()) {
        graph_texture.on_users_changed();
    }

    // The load request is compressed once a bake's frame is submitted: the
    // queue runs at the start of the next frame.
    if (rendered && graph_texture.has_compression_request() && (m_app_context.imgui_windows != nullptr)) {
        const std::weak_ptr<Graph_texture> weak_graph_texture = std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this());
        m_app_context.imgui_windows->queue(
            [this, weak_graph_texture]() {
                const std::shared_ptr<Graph_texture> target = weak_graph_texture.lock();
                if (!target || !m_app_context.app_scenes->is_host_registered(target->get_item_host())) {
                    return; // removed or its scene closed since the bake
                }
                if (!target->has_compression_request()) {
                    return; // compressed already, or a user edit cancelled the request
                }
                Bake_compression_report report{};
                compress_graph_texture(*target, report);
                if (report.bake_pending) {
                    log_textures->warn("Texture graph compression after load: '{}': {}; the request waits for the next bake", target->get_name(), report.error);
                    return;
                }
                target->clear_compression_request();
                if (!report.error.empty()) {
                    log_textures->warn("Texture graph compression after load: '{}': {}", target->get_name(), report.error);
                }
            }
        );
    }
}

void Texture_graph_op_traits::on_parameters_edited(Texture_graph_node& node)
{
    const std::shared_ptr<Graph_texture> owning = node.get_owning_graph_texture();
    if (owning) {
        owning->clear_compression_request();
    }
}

void Texture_graph_window::insert_node(Graph_texture& graph_texture, const std::shared_ptr<Texture_graph_node>& node)
{
    graph_texture.clear_compression_request(); // an edit bake stays uncompressed (D3)
    constexpr uint64_t flags = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;
    node->enable_flag_bits(flags);
    node->set_owning_graph_texture(std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this()));
    graph_texture.nodes().push_back(node);
    graph_texture.graph().register_node(node.get());
    node->mark_dirty();
}

void Texture_graph_window::erase_node(Graph_texture& graph_texture, const std::shared_ptr<Texture_graph_node>& node)
{
    std::vector<std::shared_ptr<Texture_graph_node>>& nodes = graph_texture.nodes();
    auto i = std::find(nodes.begin(), nodes.end(), node);
    if (i == nodes.end()) {
        return;
    }
    graph_texture.clear_compression_request(); // an edit bake stays uncompressed (D3)
    // Issue #252: canvas nodes are no longer pushed into the global
    // selection, so there is nothing to remove from it here.
    // Downstream nodes lose an input; capture them before unregister_node()
    // disconnects the links.
    for (erhe::graph::Pin& pin : node->get_output_pins()) {
        for (erhe::graph::Link* link : pin.get_links()) {
            mark_sink_node_dirty(link->get_sink());
        }
    }
    graph_texture.graph().unregister_node(node.get());
    nodes.erase(i);
    node->on_removed_from_graph();
    // The node lives on in the undo stack; drop the host so it cannot
    // dangle after the scene closes. Undo of the erase re-inserts through
    // insert_node -> set_owning_graph_texture, which restores the host.
    node->set_item_host(nullptr);
}

auto Texture_graph_window::connect_pins(Graph_texture& graph_texture, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    erhe::graph::Link* link = graph_texture.graph().connect(source_pin, sink_pin);
    if (link == nullptr) {
        return false;
    }
    graph_texture.clear_compression_request(); // an edit bake stays uncompressed (D3)
    mark_sink_node_dirty(sink_pin);
    return true;
}

auto Texture_graph_window::disconnect_pins(Graph_texture& graph_texture, erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    std::vector<std::unique_ptr<erhe::graph::Link>>& links = graph_texture.graph().get_links();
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
    graph_texture.graph().disconnect(i->get());
    graph_texture.clear_compression_request(); // an edit bake stays uncompressed (D3)
    mark_sink_node_dirty(sink_pin);
    return true;
}

auto Texture_graph_window::get_node_position(const Graph_editor_node& node) -> ImVec2
{
    return m_node_editor->GetNodePosition(ax::NodeEditor::NodeId{node.get_id()});
}

void Texture_graph_window::set_node_position(Graph_editor_node& node, const ImVec2& position)
{
    m_node_editor->SetNodePosition(ax::NodeEditor::NodeId{node.get_id()}, position);
    // Write-through to the model (the shared, serialized position store) so
    // positions set while the window is hidden (MCP, spawn grid) reach a
    // scene save even before the first draw / sync pass.
    node.set_canvas_position(position.x, position.y);
}

void Texture_graph_window::select_canvas_nodes(const std::vector<std::size_t>& node_ids)
{
    m_node_editor->ClearSelection();
    for (const std::size_t node_id : node_ids) {
        m_node_editor->SelectNode(ax::NodeEditor::NodeId{node_id}, true);
    }
}

auto Texture_graph_window::get_node_size(const Graph_editor_node& node) -> ImVec2
{
    return m_node_editor->GetNodeSize(ax::NodeEditor::NodeId{node.get_id()});
}

void Texture_graph_window::collect_selected_nodes(std::vector<std::shared_ptr<Graph_editor_node>>& out)
{
    for (const std::shared_ptr<Texture_graph_node>& node : get_nodes()) {
        if (m_node_editor->IsNodeSelected(ax::NodeEditor::NodeId{node->get_id()})) {
            out.push_back(node);
        }
    }
}

auto Texture_graph_window::find_graph_editor_node(const std::size_t node_id) -> std::shared_ptr<Graph_editor_node>
{
    for (const std::shared_ptr<Texture_graph_node>& node : get_nodes()) {
        if (node->get_id() == node_id) {
            return node;
        }
    }
    return {};
}

void Texture_graph_window::remove_node(const std::shared_ptr<Texture_graph_node>& node)
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return; // empty state - no asset selected
    }
    const std::shared_ptr<Texture_graph_node> partner = get_texture_iteration_partner(*node);
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = graph_texture->nodes();
    if (partner && (std::find(nodes.begin(), nodes.end(), partner) != nodes.end())) {
        // Either node of an iteration zone removes the zone, in one undo step.
        remove_graph_nodes<Texture_graph_op_traits>(*this, m_app_context, graph_texture, {node, partner}, {});
        return;
    }
    m_app_context.operation_stack->execute_now(
        std::make_shared<Texture_graph_node_insert_remove_operation>(
            *this, graph_texture, node, Texture_graph_node_insert_remove_operation::Mode::remove
        )
    );
}

auto Texture_graph_window::connect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin) -> bool
{
    if ((source_pin == nullptr) || (sink_pin == nullptr)) {
        return false;
    }
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return false; // empty state - no asset selected
    }
    if (!graph_texture->graph().are_keys_compatible(source_pin->get_key(), sink_pin->get_key())) {
        return false;
    }
    // Validate before creating the operation: a refused link must not leave a
    // no-op entry on the undo stack. (The cycle test is unaffected by the sink
    // pin's existing input links, so it can run before the replace handling.)
    if (graph_texture->graph().would_create_cycle(source_pin, sink_pin)) {
        log_graph_editor->warn(
            "Texture graph: connecting '{}' to '{}' would create a cycle - refusing",
            source_pin->get_owner_node()->get_name(),
            sink_pin  ->get_owner_node()->get_name()
        );
        return false;
    }
    // Connecting to a single-link input pin that already has a link replaces
    // it: the old link(s) are disconnected in the same undo step (Compound),
    // so one undo restores the previous wiring (mirrors the geometry graph).
    // No texture node marks its pins multi-link today, but honor the flag.
    const std::vector<erhe::graph::Link*>& existing_links = sink_pin->get_links();
    if (!sink_pin->allows_multiple_links() && !existing_links.empty()) {
        Compound_operation::Parameters parameters;
        for (erhe::graph::Link* link : existing_links) {
            parameters.operations.push_back(
                std::make_shared<Texture_graph_link_insert_remove_operation>(
                    *this, graph_texture, link->get_source(), link->get_sink(), Texture_graph_link_insert_remove_operation::Mode::remove
                )
            );
        }
        parameters.operations.push_back(
            std::make_shared<Texture_graph_link_insert_remove_operation>(
                *this, graph_texture, source_pin, sink_pin, Texture_graph_link_insert_remove_operation::Mode::insert
            )
        );
        // Refused while a live edit is open (logged by the stack): not connected.
        return m_app_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters))) != Operation_outcome::refused;
    }
    return m_app_context.operation_stack->execute_now(
        std::make_shared<Texture_graph_link_insert_remove_operation>(
            *this, graph_texture, source_pin, sink_pin, Texture_graph_link_insert_remove_operation::Mode::insert
        )
    ) != Operation_outcome::refused;
}

void Texture_graph_window::disconnect(erhe::graph::Pin* source_pin, erhe::graph::Pin* sink_pin)
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return; // empty state - no asset selected
    }
    m_app_context.operation_stack->execute_now(
        std::make_shared<Texture_graph_link_insert_remove_operation>(
            *this, graph_texture, source_pin, sink_pin, Texture_graph_link_insert_remove_operation::Mode::remove
        )
    );
}

auto Texture_graph_window::set_node_parameters(const std::shared_ptr<Texture_graph_node>& node, const nlohmann::json& parameters, std::string& out_refusal) -> Operation_outcome
{
    if (!node) {
        out_refusal = "no node";
        return Operation_outcome::refused;
    }
    const std::string refusal = node->refuse_parameters(parameters);
    if (!refusal.empty()) {
        out_refusal = refusal;
        return Operation_outcome::refused;
    }
    std::string before_parameters = node->dump_parameters();
    node->read_parameters(parameters); // marks the node dirty
    std::string after_parameters = node->dump_parameters();
    const std::shared_ptr<Operation> operation = std::make_shared<Texture_graph_parameter_operation>(
        *this, node, std::move(before_parameters), std::move(after_parameters)
    );
    // The values are live already; a refused record (a live edit is open) applies the committed ones back (its undo).
    const Operation_outcome outcome = m_app_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        operation->undo(m_app_context);
        out_refusal = operation->get_error();
    }
    return outcome;
}

auto Texture_graph_window::set_node_arity(const std::shared_ptr<Texture_graph_node>& node, const std::size_t arity, std::string& out_refusal) -> Operation_outcome
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        out_refusal = "no target graph";
        return Operation_outcome::refused;
    }
    const std::shared_ptr<Texture_descriptor_node> descriptor_node = std::dynamic_pointer_cast<Texture_descriptor_node>(node);
    if (!descriptor_node || (descriptor_node->get_max_arity() == 1)) {
        out_refusal = fmt::format("node '{}' has no ports that grow", node ? node->get_name() : std::string{});
        return Operation_outcome::refused;
    }
    if ((arity < 1) || (arity > descriptor_node->get_max_arity())) {
        out_refusal = fmt::format("node '{}' takes an arity of 1 to {}, not {}", node->get_name(), descriptor_node->get_max_arity(), arity);
        return Operation_outcome::refused;
    }
    const std::shared_ptr<Operation> operation = std::make_shared<Texture_graph_arity_operation>(*this, graph_texture, descriptor_node, arity);
    const Operation_outcome outcome = m_app_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        out_refusal = operation->get_error();
    }
    return outcome;
}

auto Texture_graph_window::make_node(const std::string& type_name) -> std::shared_ptr<Texture_graph_node>
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return make_texture_graph_node(m_app_context, type_name);
    }
    Embedded_descriptor_table embedded;
    Embedded_group_table      groups;
    std::string               refusal;
    if (
        !make_live_embedded_descriptors(*graph_texture, Unused_embedded_descriptors::keep, embedded, refusal) ||
        !make_live_embedded_groups     (*graph_texture, Unused_embedded_descriptors::keep, groups,   refusal)
    ) {
        log_graph_editor->error("Texture graph: no node of type '{}': {}", type_name, refusal);
        return {};
    }
    return make_texture_graph_node(m_app_context, embedded, groups, type_name);
}

void Texture_graph_window::write_clipboard_extras(nlohmann::json& root, const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    std::vector<std::shared_ptr<Texture_graph_node>> texture_nodes;
    for (const std::shared_ptr<Graph_editor_node>& node : nodes) {
        if (std::shared_ptr<Texture_graph_node> texture_node = std::dynamic_pointer_cast<Texture_graph_node>(node); texture_node) {
            texture_nodes.push_back(std::move(texture_node));
        }
    }
    std::string    refusal;
    nlohmann::json descriptors = write_embedded_descriptors_json(texture_nodes, refusal);
    nlohmann::json groups      = descriptors.is_null() ? nlohmann::json{} : write_embedded_groups_json(texture_nodes, refusal);
    if (descriptors.is_null() || groups.is_null()) {
        log_graph_editor->error("Texture graph copy: {}; the copy carries no embedded entries, so a paste refuses their nodes", refusal);
        return;
    }
    if (!descriptors.empty()) {
        root["descriptors"] = std::move(descriptors);
    }
    if (!groups.empty()) {
        root["groups"] = std::move(groups);
    }
}

void Texture_graph_window::copy_nodes_to_clipboard(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    copy_nodes(nodes);
}

auto Texture_graph_window::paste_clipboard_nodes(const ImVec2& position) -> std::vector<std::size_t>
{
    return paste_clipboard(position);
}

auto Texture_graph_window::clipboard_kind() const -> const char*
{
    return "texture_graph";
}

auto Texture_graph_window::get_current_graph() -> erhe::graph::Graph*
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    return graph_texture ? &graph_texture->graph() : nullptr;
}

namespace {

// The tables of the target's live nodes merged with the embedded descriptors and groups a clipboard (or an ungrouped
// subgraph) carries; returns the refusal. Entries no live node uses are dropped (nodes in the undo history hold their own).
[[nodiscard]] auto merge_carried_tables(
    const Graph_texture&       graph_texture,
    const nlohmann::json&      carried,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string
{
    std::string refusal;
    if (
        !make_live_embedded_descriptors(graph_texture, Unused_embedded_descriptors::drop, out_descriptors, refusal) ||
        !make_live_embedded_groups     (graph_texture, Unused_embedded_descriptors::drop, out_groups,      refusal)
    ) {
        return refusal;
    }
    if (carried.is_object() && carried.contains("descriptors")) {
        Embedded_descriptor_table carried_descriptors;
        refusal = carried_descriptors.read_json(carried["descriptors"]);
        for (const std::shared_ptr<const Embedded_descriptor>& entry : carried_descriptors.get_entries()) {
            if (!refusal.empty()) {
                break;
            }
            static_cast<void>(out_descriptors.add(entry, refusal));
        }
        if (!refusal.empty()) {
            return refusal;
        }
    }
    if (carried.is_object() && carried.contains("groups")) {
        // The carried entries resolve the names their assets use in the merged descriptors and the target's groups.
        Embedded_group_table carried_groups = out_groups;
        refusal = carried_groups.read_json(carried["groups"], out_descriptors);
        if (refusal.empty()) {
            for (const std::shared_ptr<const Embedded_group>& entry : carried_groups.get_entries()) {
                if (out_descriptors.find(entry->name)) {
                    return fmt::format("embedded group '{}' takes the name of a descriptor of the graph", entry->name);
                }
            }
        }
        if (!refusal.empty()) {
            return refusal;
        }
        out_groups = std::move(carried_groups);
    }
    return {};
}

} // anonymous namespace

auto Texture_graph_window::paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>
{
    const std::shared_ptr<Graph_texture> graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return {}; // empty state - no asset selected
    }
    // The clipboard carries the embedded descriptors and groups of its nodes; the target graph takes those it lacks
    // when the paste succeeds. A different entry under a name a live node of the target uses refuses the paste.
    Embedded_descriptor_table embedded;
    Embedded_group_table      groups;
    if (const std::string refusal = merge_carried_tables(*graph_texture, clipboard, embedded, groups); !refusal.empty()) {
        log_graph_editor->warn("Texture graph paste: {}; nothing was pasted", refusal);
        return {};
    }
    std::vector<std::string> type_names = node_type_names(clipboard);
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        type_names.push_back(node->get_factory_type_name());
    }
    if (count_instantiated_nodes(type_names, groups) > texture_graph_max_instantiated_nodes) {
        log_graph_editor->warn("Texture graph paste: the graph would instantiate more than {} nodes; nothing was pasted", texture_graph_max_instantiated_nodes);
        return {};
    }
    const std::vector<std::size_t> pasted = paste_graph_nodes<Texture_graph_op_traits>(
        *this, m_app_context, graph_texture, clipboard, position,
        [&embedded, &groups](App_context& context, const std::string& type_name) {
            return make_texture_graph_node(context, embedded, groups, type_name);
        }
    );
    if (!pasted.empty()) {
        graph_texture->set_embedded_descriptors(std::move(embedded));
        graph_texture->set_embedded_groups(std::move(groups));
        keep_owner_tables(*graph_texture);
    }
    // The pasted iteration zones pair among the pasted nodes, by the zone ids the clipboard carries.
    std::vector<std::shared_ptr<Texture_graph_node>> pasted_nodes;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        if (std::find(pasted.begin(), pasted.end(), node->get_id()) != pasted.end()) {
            pasted_nodes.push_back(node);
        }
    }
    pair_texture_iteration_zones(pasted_nodes);
    return pasted;
}

namespace {

enum class Ungroup_pin_side : unsigned int
{
    input  = 0,
    output = 1
};

// One end of a link Ungroup makes: a pin of the enclosing graph, or a pin of the copy of an inner node.
class Ungroup_endpoint
{
public:
    erhe::graph::Pin* outer_pin {nullptr};
    std::size_t       inner_node{0};
    std::size_t       slot      {0};
};

// A link through the group's interface, made direct; conversion keeps what the interface nodes it crossed composed.
class Ungroup_link
{
public:
    Ungroup_endpoint                        source;
    Ungroup_endpoint                        sink;
    std::optional<erhe::texgen::Value_type> conversion{};
};

[[nodiscard]] auto pin_value_type(const erhe::graph::Pin& pin) -> erhe::texgen::Value_type
{
    return pin_key_to_value_type(pin.get_key());
}

[[nodiscard]] auto inner_index_of(const std::vector<std::shared_ptr<Texture_graph_node>>& inner_nodes, const erhe::graph::Node* node) -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = inner_nodes.size(); i < end; ++i) {
        if (inner_nodes[i].get() == node) {
            return i;
        }
    }
    return std::nullopt;
}

} // anonymous namespace

auto Texture_graph_window::ungroup_node(const std::size_t node_id, std::vector<std::size_t>& out_node_ids) -> std::string
{
    using Node_op = Texture_graph_node_insert_remove_operation;
    using Link_op = Texture_graph_link_insert_remove_operation;

    out_node_ids.clear();
    const std::shared_ptr<Graph_texture> graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return "no target graph";
    }
    std::shared_ptr<Texture_group_node> group;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        if (node->get_id() == node_id) {
            group = std::dynamic_pointer_cast<Texture_group_node>(node);
            break;
        }
    }
    if (!group) {
        return fmt::format("node {} is no group node of the current graph", node_id);
    }
    const std::shared_ptr<Graph_texture>& subgraph = group->get_subgraph();
    if ((group->get_state() != Texture_group_state::loaded) || !subgraph) {
        return group->get_error().empty()
            ? fmt::format("group '{}' has no subgraph to ungroup", group->get_name())
            : fmt::format("group '{}' has no subgraph to ungroup: {}", group->get_name(), group->get_error());
    }

    // The inner nodes without the interface, carried as a clipboard carries them: their current parameters hold the
    // group's exposed parameter values, already written to their targets through each target's map.
    std::vector<std::shared_ptr<Texture_graph_node>> inner_nodes;
    for (const std::shared_ptr<Texture_graph_node>& node : subgraph->nodes()) {
        if (dynamic_cast<const Texture_group_interface_node*>(node.get()) == nullptr) {
            inner_nodes.push_back(node);
        }
    }
    nlohmann::json carried = write_graph_asset_json(inner_nodes, subgraph->graph());
    // The group is gone after the ungroup: a reference to its parameter becomes the parameter's value.
    {
        nlohmann::json group_values = nlohmann::json::object();
        for (const Texture_group_parameter& parameter : group->get_parameters()) {
            group_values[parameter.name] = parameter.value;
        }
        for (nlohmann::json& node_json : carried["nodes"]) {
            if (node_json.contains("parameters")) {
                bake_enclosing_group_references(node_json["parameters"], group_values);
            }
        }
    }
    {
        std::string    refusal;
        nlohmann::json descriptors = write_embedded_descriptors_json(inner_nodes, refusal);
        nlohmann::json groups_json = descriptors.is_null() ? nlohmann::json{} : write_embedded_groups_json(inner_nodes, refusal);
        if (descriptors.is_null() || groups_json.is_null()) {
            return refusal;
        }
        if (!descriptors.empty()) {
            carried["descriptors"] = std::move(descriptors);
        }
        if (!groups_json.empty()) {
            carried["groups"] = std::move(groups_json);
        }
    }
    Embedded_descriptor_table embedded;
    Embedded_group_table      groups;
    if (const std::string refusal = merge_carried_tables(*graph_texture, carried, embedded, groups); !refusal.empty()) {
        return refusal;
    }

    // Each link into input pin i reaches every inner consumer of that group_input; each link out of output pin j
    // leaves the inner producer of that group_output; a group_input feeding a group_output joins the two outer ends.
    const std::vector<Texture_group_input_node*>&  input_nodes  = group->get_input_nodes();
    const std::vector<Texture_group_output_node*>& output_nodes = group->get_output_nodes();
    etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& group_inputs  = group->get_input_pins();
    etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& group_outputs = group->get_output_pins();
    std::vector<Ungroup_link> boundary_links;
    const auto add_boundary_link = [&boundary_links](
        const Ungroup_endpoint& source, const erhe::graph::Pin& source_pin, const std::vector<erhe::texgen::Value_type>& crossed,
        const Ungroup_endpoint& sink,   const erhe::graph::Pin& sink_pin
    ) {
        boundary_links.push_back(
            Ungroup_link{
                .source     = source,
                .sink       = sink,
                .conversion = texture_ungroup_conversion(pin_value_type(source_pin), crossed, pin_value_type(sink_pin))
            }
        );
    };
    const auto output_index_of = [&output_nodes](const erhe::graph::Node* node) -> std::optional<std::size_t> {
        for (std::size_t k = 0, end = output_nodes.size(); k < end; ++k) {
            if (output_nodes[k] == node) {
                return k;
            }
        }
        return std::nullopt;
    };
    for (std::size_t i = 0, end = std::min(input_nodes.size(), group_inputs.size()); i < end; ++i) {
        if (group_inputs[i].get_links().empty() || input_nodes[i]->get_output_pins().empty()) {
            continue; // an unlinked group input leaves its inner consumers unlinked
        }
        erhe::graph::Pin* outer_source = group_inputs[i].get_links().front()->get_source();
        const erhe::texgen::Value_type input_type = input_nodes[i]->get_value_type();
        for (erhe::graph::Link* link : input_nodes[i]->get_output_pins().front().get_links()) {
            erhe::graph::Pin* inner_sink = link->get_sink();
            if (const std::optional<std::size_t> k = output_index_of(inner_sink->get_owner_node()); k.has_value()) {
                if (k.value() >= group_outputs.size()) {
                    continue;
                }
                for (erhe::graph::Link* outer_link : group_outputs[k.value()].get_links()) {
                    add_boundary_link(
                        Ungroup_endpoint{.outer_pin = outer_source}, *outer_source, {input_type, output_nodes[k.value()]->get_value_type()},
                        Ungroup_endpoint{.outer_pin = outer_link->get_sink()}, *outer_link->get_sink()
                    );
                }
                continue;
            }
            const std::optional<std::size_t> inner = inner_index_of(inner_nodes, inner_sink->get_owner_node());
            if (inner.has_value()) {
                add_boundary_link(
                    Ungroup_endpoint{.outer_pin = outer_source}, *outer_source, {input_type},
                    Ungroup_endpoint{.inner_node = inner.value(), .slot = inner_sink->get_slot()}, *inner_sink
                );
            }
        }
    }
    for (std::size_t k = 0, end = std::min(output_nodes.size(), group_outputs.size()); k < end; ++k) {
        if (group_outputs[k].get_links().empty() || output_nodes[k]->get_input_pins().empty() || output_nodes[k]->get_input_pins().front().get_links().empty()) {
            continue;
        }
        erhe::graph::Pin* inner_source = output_nodes[k]->get_input_pins().front().get_links().front()->get_source();
        const std::optional<std::size_t> inner = inner_index_of(inner_nodes, inner_source->get_owner_node());
        if (!inner.has_value()) {
            continue; // a group_input feeding this output: joined above
        }
        for (erhe::graph::Link* outer_link : group_outputs[k].get_links()) {
            add_boundary_link(
                Ungroup_endpoint{.inner_node = inner.value(), .slot = inner_source->get_slot()}, *inner_source, {output_nodes[k]->get_value_type()},
                Ungroup_endpoint{.outer_pin = outer_link->get_sink()}, *outer_link->get_sink()
            );
        }
    }

    std::vector<std::string> type_names = node_type_names(carried);
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
        if (node != group) {
            type_names.push_back(node->get_factory_type_name());
        }
    }
    for (const Ungroup_link& link : boundary_links) {
        if (link.conversion.has_value()) {
            type_names.emplace_back(texture_ungroup_conversion_type_name(link.conversion.value()));
        }
    }
    if (count_instantiated_nodes(type_names, groups) > texture_graph_max_instantiated_nodes) {
        return fmt::format("the graph would instantiate more than {} nodes", texture_graph_max_instantiated_nodes);
    }

    // The copies, built before the graph changes, as a paste builds them.
    std::vector<std::shared_ptr<Texture_graph_node>> new_nodes;
    std::vector<ImVec2>                              positions;
    const nlohmann::json& nodes_json = carried["nodes"];
    for (std::size_t i = 0, end = nodes_json.size(); i < end; ++i) {
        const nlohmann::json& node_json = nodes_json[i];
        const std::string type_name = node_json.value("type", "");
        const std::shared_ptr<Texture_graph_node> node = make_texture_graph_node(m_app_context, embedded, groups, type_name);
        if (!node) {
            return fmt::format("inner node type '{}' does not resolve in the graph", type_name);
        }
        node->read_parameters(node_json["parameters"]);
        node->set_ui_size(node_json.value("width", 0.0f), node_json.value("height", 0.0f));
        node->set_pin_label_width(node_json.value("pin_label_width", Graph_editor_node::default_pin_label_width));
        node->set_input_pin_edge (node_json.value("input_edge",  Node_edge::left));
        node->set_output_pin_edge(node_json.value("output_edge", Node_edge::right));
        // An inner node never placed takes a grid cell.
        positions.push_back(
            (node_json.contains("x") && node_json.contains("y"))
                ? ImVec2{node_json["x"].get<float>(), node_json["y"].get<float>()}
                : ImVec2{static_cast<float>(i % 4) * 320.0f, static_cast<float>(i / 4) * 200.0f}
        );
        new_nodes.push_back(node);
    }
    pair_texture_iteration_zones(new_nodes);
    const nlohmann::json& links_json = carried["links"];
    for (const nlohmann::json& link_json : links_json) {
        const std::size_t source_node = link_json.value("source_node", std::size_t{0});
        const std::size_t source_slot = link_json.value("source_slot", std::size_t{0});
        const std::size_t sink_node   = link_json.value("sink_node",   std::size_t{0});
        const std::size_t sink_slot   = link_json.value("sink_slot",   std::size_t{0});
        if (
            (source_slot >= new_nodes[source_node]->get_output_pins().size()) ||
            (sink_slot   >= new_nodes[sink_node  ]->get_input_pins ().size())
        ) {
            return fmt::format("the copy of inner node '{}' or '{}' has other pins than the inner node", new_nodes[source_node]->get_name(), new_nodes[sink_node]->get_name());
        }
    }
    const auto resolve_endpoint = [&new_nodes](const Ungroup_endpoint& endpoint, const Ungroup_pin_side direction) -> erhe::graph::Pin* {
        if (endpoint.outer_pin != nullptr) {
            return endpoint.outer_pin;
        }
        etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins = (direction == Ungroup_pin_side::output) ? new_nodes[endpoint.inner_node]->get_output_pins() : new_nodes[endpoint.inner_node]->get_input_pins();
        return (endpoint.slot < pins.size()) ? &pins[endpoint.slot] : nullptr;
    };

    Compound_operation::Parameters parameters;
    parameters.operations.push_back(std::make_shared<Node_op>(*this, graph_texture, group, Node_op::Mode::remove));
    for (const std::shared_ptr<Texture_graph_node>& node : new_nodes) {
        parameters.operations.push_back(std::make_shared<Node_op>(*this, graph_texture, node, Node_op::Mode::insert));
    }
    for (const nlohmann::json& link_json : links_json) {
        parameters.operations.push_back(
            std::make_shared<Link_op>(
                *this, graph_texture,
                &new_nodes[link_json.value("source_node", std::size_t{0})]->get_output_pins().at(link_json.value("source_slot", std::size_t{0})),
                &new_nodes[link_json.value("sink_node",   std::size_t{0})]->get_input_pins ().at(link_json.value("sink_slot",   std::size_t{0})),
                Link_op::Mode::insert
            )
        );
    }
    std::vector<std::shared_ptr<Texture_graph_node>> conversion_nodes;
    std::vector<std::pair<erhe::graph::Pin*, erhe::graph::Pin*>> conversion_ends;
    for (const Ungroup_link& link : boundary_links) {
        erhe::graph::Pin* source_pin = resolve_endpoint(link.source, Ungroup_pin_side::output);
        erhe::graph::Pin* sink_pin   = resolve_endpoint(link.sink,   Ungroup_pin_side::input);
        if ((source_pin == nullptr) || (sink_pin == nullptr)) {
            return "the copy of an inner node has other pins than the inner node";
        }
        if (!link.conversion.has_value()) {
            parameters.operations.push_back(std::make_shared<Link_op>(*this, graph_texture, source_pin, sink_pin, Link_op::Mode::insert));
            continue;
        }
        const std::shared_ptr<Texture_graph_node> conversion = make_texture_graph_node(
            m_app_context, embedded, groups, std::string{texture_ungroup_conversion_type_name(link.conversion.value())}
        );
        if (!conversion || conversion->get_input_pins().empty() || conversion->get_output_pins().empty()) {
            return fmt::format("no conversion node of type '{}'", texture_ungroup_conversion_type_name(link.conversion.value()));
        }
        parameters.operations.push_back(std::make_shared<Node_op>(*this, graph_texture, conversion, Node_op::Mode::insert));
        parameters.operations.push_back(std::make_shared<Link_op>(*this, graph_texture, source_pin, &conversion->get_input_pins().front(), Link_op::Mode::insert));
        parameters.operations.push_back(std::make_shared<Link_op>(*this, graph_texture, &conversion->get_output_pins().front(), sink_pin, Link_op::Mode::insert));
        conversion_nodes.push_back(conversion);
        conversion_ends.emplace_back(source_pin, sink_pin);
    }

    // The block keeps its layout, centered on the group node.
    const ImVec2 anchor = get_node_position(*group);
    ImVec2 low {FLT_MAX, FLT_MAX};
    ImVec2 high{-FLT_MAX, -FLT_MAX};
    for (const ImVec2& position : positions) {
        low  = ImVec2{std::min(low.x,  position.x), std::min(low.y,  position.y)};
        high = ImVec2{std::max(high.x, position.x), std::max(high.y, position.y)};
    }
    const ImVec2 center = positions.empty() ? anchor : ImVec2{0.5f * (low.x + high.x), 0.5f * (low.y + high.y)};

    const std::shared_ptr<Operation> operation = std::make_shared<Compound_operation>(std::move(parameters));
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        return operation->get_error();
    }
    graph_texture->set_embedded_descriptors(std::move(embedded));
    graph_texture->set_embedded_groups(std::move(groups));
    keep_owner_tables(*graph_texture);

    for (std::size_t i = 0, end = new_nodes.size(); i < end; ++i) {
        set_node_position(*new_nodes[i], ImVec2{anchor.x + (positions[i].x - center.x), anchor.y + (positions[i].y - center.y)});
        out_node_ids.push_back(new_nodes[i]->get_id());
    }
    // A conversion node sits halfway between the ends it joins.
    const auto position_of = [this](const erhe::graph::Pin* pin) -> ImVec2 {
        const Graph_editor_node* node = dynamic_cast<const Graph_editor_node*>(pin->get_owner_node());
        return (node != nullptr) ? get_node_position(*node) : ImVec2{0.0f, 0.0f};
    };
    for (std::size_t i = 0, end = conversion_nodes.size(); i < end; ++i) {
        const ImVec2 source_position = position_of(conversion_ends[i].first);
        const ImVec2 sink_position   = position_of(conversion_ends[i].second);
        set_node_position(*conversion_nodes[i], ImVec2{0.5f * (source_position.x + sink_position.x), 0.5f * (source_position.y + sink_position.y)});
        out_node_ids.push_back(conversion_nodes[i]->get_id());
    }
    log_graph_editor->info(
        "Texture graph: ungrouped '{}' into {} nodes ({} conversions), {} links through its interface",
        group->get_name(), new_nodes.size(), conversion_nodes.size(), boundary_links.size()
    );
    return {};
}

void Texture_graph_window::remove_items(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes, const std::span<erhe::graph::Link* const> links)
{
    const std::shared_ptr<Graph_texture> graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return; // empty state - no asset selected
    }
    std::vector<std::shared_ptr<Graph_editor_node>> zone_complete_nodes = nodes;
    complete_node_set(zone_complete_nodes);
    remove_graph_nodes<Texture_graph_op_traits>(*this, m_app_context, graph_texture, zone_complete_nodes, links);
}

void Texture_graph_window::complete_node_set(std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return;
    }
    const std::vector<std::shared_ptr<Texture_graph_node>>& graph_nodes = graph_texture->nodes();
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(nodes[i].get());
        if (node == nullptr) {
            continue;
        }
        const std::shared_ptr<Texture_graph_node> partner = get_texture_iteration_partner(*node);
        if (
            partner &&
            (std::find(graph_nodes.begin(), graph_nodes.end(), partner) != graph_nodes.end()) &&
            (std::find(nodes.begin(), nodes.end(), partner) == nodes.end())
        ) {
            nodes.push_back(partner);
        }
    }
}

void Texture_graph_window::make_iteration_zone(std::vector<std::shared_ptr<Texture_graph_node>>& out)
{
    const std::shared_ptr<Texture_graph_node> begin = make_node(std::string{texture_iterate_begin_type});
    const std::shared_ptr<Texture_graph_node> end   = make_node(std::string{texture_iterate_end_type});
    std::static_pointer_cast<Texture_iterate_end_node>(end)->set_begin(std::static_pointer_cast<Texture_iterate_begin_node>(begin));
    out.push_back(begin);
    out.push_back(end);
}

auto Texture_graph_window::next_node_spawn_position() -> ImVec2
{
    constexpr float step_x  = 320.0f; // node width is ~290 (70 + 150 + 70 pin/center columns)
    constexpr float step_y  = 200.0f;
    constexpr int   columns = 4;
    const int index  = m_spawn_count++;
    const int column = index % columns;
    const int row    = index / columns;
    return ImVec2{static_cast<float>(column) * step_x, static_cast<float>(row) * step_y};
}

auto Texture_graph_window::add_node_of_type(const std::string& type_name, const ImVec2* position) -> Texture_graph_node*
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return nullptr; // empty state - no asset selected
    }
    if (type_name == texture_iterate_palette_type) {
        return add_iteration_zone(*graph_texture, position);
    }
    const std::shared_ptr<Texture_graph_node> node = make_node(type_name);
    if (!node) {
        return nullptr;
    }
    if (m_app_context.operation_stack->execute_now(
        std::make_shared<Texture_graph_node_insert_remove_operation>(
            *this, graph_texture, node, Texture_graph_node_insert_remove_operation::Mode::insert
        )
    ) == Operation_outcome::refused) {
        return nullptr; // a live edit is open (logged by the stack)
    }
    set_node_position(*node.get(), (position != nullptr) ? *position : next_node_spawn_position());
    return node.get();
}

auto Texture_graph_window::add_iteration_zone(Graph_texture& graph_texture, const ImVec2* position) -> Texture_graph_node*
{
    std::vector<std::shared_ptr<Texture_graph_node>> zone;
    make_iteration_zone(zone);
    const std::shared_ptr<Graph_texture> asset = std::dynamic_pointer_cast<Graph_texture>(graph_texture.shared_from_this());
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<Texture_graph_node>& node : zone) {
        parameters.operations.push_back(
            std::make_shared<Texture_graph_node_insert_remove_operation>(
                *this, asset, node, Texture_graph_node_insert_remove_operation::Mode::insert
            )
        );
    }
    if (m_app_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters))) == Operation_outcome::refused) {
        return nullptr; // a live edit is open (logged by the stack)
    }
    const ImVec2 begin_position = (position != nullptr) ? *position : next_node_spawn_position();
    set_node_position(*zone[0].get(), begin_position);
    set_node_position(*zone[1].get(), ImVec2{begin_position.x + 640.0f, begin_position.y});
    return zone[1].get();
}

auto Texture_graph_window::get_current_graph_texture() -> const std::shared_ptr<Graph_texture>&
{
    // Keep m_graph_texture consistent with the live target regardless of call
    // ordering (an MCP mutation may arrive before the frame's update()).
    resolve_target();
    return m_graph_texture;
}

auto Texture_graph_window::graph() -> Texture_graph&
{
    return m_graph_texture->graph();
}

auto Texture_graph_window::mutable_nodes() -> std::vector<std::shared_ptr<Texture_graph_node>>&
{
    return m_graph_texture->nodes();
}

auto Texture_graph_window::get_nodes() const -> const std::vector<std::shared_ptr<Texture_graph_node>>&
{
    if (!m_graph_texture) {
        static const std::vector<std::shared_ptr<Texture_graph_node>> s_empty{};
        return s_empty; // empty state - no target
    }
    return m_graph_texture->nodes();
}

auto Texture_graph_window::get_renderer() -> Texture_renderer*
{
    // Mirror update()'s lazy creation so an MCP export issued before the first
    // frame's update() still has a renderer.
    if (!m_renderer && (m_app_context.graphics_device != nullptr)) {
        m_renderer = std::make_unique<Texture_renderer>(*m_app_context.graphics_device, m_app_context.foreground_executor);
    }
    return m_renderer.get();
}

auto Texture_graph_window::get_block_compressor() -> erhe::graphics::Block_compressor*
{
    return m_app_context.block_compressor;
}

auto Texture_graph_window::has_pending_bakes() const -> bool
{
    if (m_app_context.app_scenes == nullptr) {
        return false;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
        if (!content_library) {
            continue;
        }
        for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
            if (graph_texture->has_pending_bake()) {
                return true;
            }
        }
    }
    return false;
}

void Texture_graph_window::compress_graph_texture(Graph_texture& graph_texture, Bake_compression_report& report)
{
    erhe::utility::Thread_roles::assert_main_thread();
    Texture_renderer* renderer = get_renderer();
    if (renderer == nullptr) {
        report.error = "no graphics device";
        return;
    }
    if (graph_texture.has_pending_bake()) {
        report.error        = "bake pending: the graph has not baked its last change yet; compress once it has";
        report.bake_pending = true;
        return;
    }
    erhe::graphics::Block_compressor* const block_compressor = get_block_compressor();
    if ((block_compressor == nullptr) || !block_compressor->is_available()) {
        report.error = "the GPU block compressor is unavailable on this graphics backend; the bakes stay uncompressed";
        return;
    }
    const std::optional<Block_family> family = get_block_family(*m_app_context.graphics_device);
    if (!family.has_value()) {
        report.error = "the device samples neither the BC nor the ASTC 4x4 formats of the bake policy; the bakes stay uncompressed";
        return;
    }
    report.family = family.value();

    // The bakes rendered in a frame whose render phase may still be in flight (frame pipelining).
    if (m_app_context.join_render_phase) {
        m_app_context.join_render_phase();
    }

    Bake_compressor compressor{*renderer, *block_compressor, family.value(), report};
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (Texture_output_node* output = dynamic_cast<Texture_output_node*>(node.get()); output != nullptr) {
            output->compress(compressor);
        } else if (Texture_material_output_node* material_output = dynamic_cast<Texture_material_output_node*>(node.get()); material_output != nullptr) {
            material_output->compress(compressor);
        }
    }
    if (!report.compressed.empty()) {
        graph_texture.clear_compression_request();
    } else {
        report.error = "no bake was compressed (no output node has a bake bound to a material slot, or every encode failed; see the log)";
    }
    log_textures->info(
        "Texture graph compression: '{}' {} bake(s) compressed ({})",
        graph_texture.get_name(), report.compressed.size(), c_str(report.family)
    );
}

void Texture_graph_window::reseed_all()
{
    if (!get_current_graph_texture()) {
        return; // empty state - no asset selected
    }
    // Give every seeded node a fresh pattern. Each node's reseed is an
    // individually undoable parameter change (partial {"seed": value} update).
    for (const std::shared_ptr<Texture_graph_node>& node : mutable_nodes()) {
        Texture_descriptor_node* descriptor_node = dynamic_cast<Texture_descriptor_node*>(node.get());
        if ((descriptor_node != nullptr) && descriptor_node->is_seeded()) {
            nlohmann::json parameters = nlohmann::json::object();
            parameters["seed"] = texture_graph_next_reseed_value(node->get_id());
            std::string refusal;
            if (set_node_parameters(node, parameters, refusal) == Operation_outcome::refused) {
                log_graph_editor->warn("Reseed all refused: {}", refusal);
                return; // the next nodes would be refused for the same reason
            }
        }
    }
}

void Texture_graph_window::add_node_from_palette(const std::string& type_name, const ImVec2* spawn_position)
{
    add_node_of_type(type_name, spawn_position);
}

void Texture_graph_window::add_nodes_from_palette(const std::vector<std::string>& type_names)
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return; // empty state - no asset selected
    }
    // One Compound_operation, so the whole batch backs out with a single undo
    // instead of one per node. The nodes are created first (make_node has no
    // side effect on the graph); the compound's execute() inserts them all.
    std::vector<std::shared_ptr<Operation>>          operations;
    std::vector<std::shared_ptr<Texture_graph_node>> new_nodes;
    operations.reserve(type_names.size());
    new_nodes.reserve(type_names.size());
    for (const std::string& type_name : type_names) {
        const std::size_t first_new = new_nodes.size();
        if (type_name == texture_iterate_palette_type) {
            make_iteration_zone(new_nodes);
        } else {
            const std::shared_ptr<Texture_graph_node> node = make_node(type_name);
            if (!node) {
                continue; // unknown type - skip rather than abort the batch
            }
            new_nodes.push_back(node);
        }
        for (std::size_t i = first_new, end = new_nodes.size(); i < end; ++i) {
            operations.push_back(
                std::make_shared<Texture_graph_node_insert_remove_operation>(
                    *this, graph_texture, new_nodes[i], Texture_graph_node_insert_remove_operation::Mode::insert
                )
            );
        }
    }
    if (operations.empty()) {
        return;
    }
    if (m_app_context.operation_stack->execute_now(
        std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)})
    ) == Operation_outcome::refused) {
        return; // a live edit is open (logged by the stack)
    }
    // Provisional distinct positions; the pending grid layout replaces them
    // once the canvas has measured every node.
    for (const std::shared_ptr<Texture_graph_node>& node : new_nodes) {
        set_node_position(*node.get(), next_node_spawn_position());
    }
}

void Texture_graph_window::background_context_menu_extra_items()
{
    ImGui::Separator();
    if (ImGui::MenuItem("Add all", nullptr, false, get_current_graph_texture() != nullptr)) {
        add_all_palette_nodes();
    }
    ImGui::SetItemTooltip("Add one node of every type, laid out in a grid (for visual verification)");
}

void Texture_graph_window::build_palette()
{
    if (!m_palette_categories.empty()) {
        return; // built once - the descriptor registry is immutable
    }
    // Fixed display order; any descriptor whose category is not in this list is
    // appended under its own header (or "Other" when the category is empty), so
    // a newly registered node type always appears without touching this code.
    const char* const category_order[] = { "Generators", "Gradients", "Patterns", "Filters", "Color", "Transform", "Channels", "Values", "Utility" };

    const auto find_or_add_category = [this](const std::string& name) -> Palette_category& {
        for (Palette_category& category : m_palette_categories) {
            if (category.name == name) {
                return category;
            }
        }
        m_palette_categories.push_back(Palette_category{.name = name, .entries = {}});
        return m_palette_categories.back();
    };

    // Seed the fixed categories in order (kept only if non-empty, dropped below).
    for (const char* name : category_order) {
        find_or_add_category(name);
    }
    for (const erhe::texgen::Node_descriptor* descriptor : palette_texture_node_descriptors()) {
        const std::string category_name = descriptor->category.empty() ? std::string{"Other"} : descriptor->category;
        Palette_category& category = find_or_add_category(category_name);
        const std::string label = descriptor->label.empty() ? descriptor->name : descriptor->label;
        category.entries.push_back(Palette_entry{.type_name = descriptor->name, .label = label});
    }
    for (const Texture_group_library_entry& entry : texture_group_library_entries()) {
        if (entry.visibility == Palette_visibility::hidden) {
            continue; // still created by its type name, as a hidden descriptor is
        }
        find_or_add_category(entry.category.empty() ? std::string{"Other"} : entry.category).entries.push_back(
            Palette_entry{.type_name = entry.name, .label = entry.label}
        );
    }
    // The image, buffer and iteration zone nodes are descriptor-less sampler sources.
    find_or_add_category("Generators").entries.push_back(Palette_entry{.type_name = "image", .label = "Image"});
    find_or_add_category("Utility").entries.push_back(Palette_entry{.type_name = "buffer", .label = "Buffer"});
    find_or_add_category("Utility").entries.push_back(Palette_entry{.type_name = std::string{texture_iterate_palette_type}, .label = "Iterate"});
    // Renders a function a Graph Mesh publishes (doc/editor/texture_graph.md "SDF render node").
    find_or_add_category("SDF").entries.push_back(Palette_entry{.type_name = "sdf_render", .label = "SDF Render"});

    // Node groups (doc/editor/texture_graph.md "Groups").
    find_or_add_category("Group").entries.push_back(Palette_entry{.type_name = std::string{texture_group_type},        .label = "Group"});
    find_or_add_category("Group").entries.push_back(Palette_entry{.type_name = std::string{texture_group_input_type},  .label = "Group Input"});
    find_or_add_category("Group").entries.push_back(Palette_entry{.type_name = std::string{texture_group_output_type}, .label = "Group Output"});

    // The sink nodes have no descriptor; list them in their own category last.
    find_or_add_category("Output").entries.push_back(Palette_entry{.type_name = "output",          .label = "Output"});
    find_or_add_category("Output").entries.push_back(Palette_entry{.type_name = "material_output", .label = "Material Output"});

    // Drop any seeded-but-empty categories.
    m_palette_categories.erase(
        std::remove_if(
            m_palette_categories.begin(),
            m_palette_categories.end(),
            [](const Palette_category& category) { return category.entries.empty(); }
        ),
        m_palette_categories.end()
    );
}

void Texture_graph_window::target_selector_imgui()
{
    // Rebuild the picker candidate list: every Graph_texture asset in every
    // scene's content library. Scratch member reused across frames.
    m_target_candidates.clear();
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
                m_target_candidates.push_back(graph_texture);
            }
        }
    }
    ImGui::TextUnformatted("Target");
    ImGui::SameLine();
    Item_reference_options options;
    options.candidates                  = m_target_candidates;
    options.none_text                   = "(no target)";
    options.show_select_button          = false; // keep target decoupled from the global selection
    if (item_reference_imgui<Graph_texture>(m_app_context, "texture_graph_target", m_target, Graph_texture::get_static_type(), options)) {
        // Target changed via the selector; resolve now so the canvas reflects it this frame.
        resolve_target();
    }
}

void Texture_graph_window::controls_imgui()
{
    resolve_target();
    if (!m_graph_texture) {
        ImGui::TextUnformatted("No target Graph Texture.");
        ImGui::TextUnformatted("Pick one in the Texture Graph window's Target selector, or 'Open Editor' on a Graph Texture in the Content Library.");
        return;
    }
    if (m_group_document && m_group_document->embedded) {
        const std::shared_ptr<Graph_texture> owner = m_group_document->owner.lock();
        ImGui::Text(
            "Editing embedded group: %s (%s) of %s",
            m_group_document->label.c_str(), m_group_document->embedded->name.c_str(), owner ? owner->get_name().c_str() : "(gone)"
        );
    } else if (m_group_document) {
        ImGui::Text("Editing group asset: %s", m_group_document->path.empty() ? "(not saved)" : m_group_document->path.c_str());
    } else {
        ImGui::Text("Editing: %s", m_graph_texture->get_name().c_str());
        graph_time_imgui();
    }
    if (ImGui::Button("Reseed all")) {
        reseed_all();
    }
    ImGui::SameLine();
    if (ImGui::Button("Automatic Layout")) {
        request_automatic_layout();
    }
    ImGui::Separator();
    node_palette();
}

void Texture_graph_window::graph_time_imgui()
{
    const float before = m_graph_texture->get_time();
    float       time   = before;
    const bool  edited = ImGui::DragFloat("Time", &time, 0.01f);
    if (ImGui::IsItemActivated() || (edited && !m_time_edit_before.has_value())) {
        m_time_edit_before = before;
    }
    if (edited) {
        m_graph_texture->set_time(time); // live: the graphs reading $time render again
    }
    if (ImGui::IsItemDeactivatedAfterEdit() && m_time_edit_before.has_value()) {
        m_app_context.operation_stack->execute_now(
            std::make_shared<Property_set_operation>(
                m_graph_texture,
                Graph_texture::time_property.get(),
                std::optional<erhe::property::Property_value>{m_time_edit_before.value()},
                std::optional<erhe::property::Property_value>{m_graph_texture->get_time()}
            )
        );
    }
    if (!ImGui::IsItemActive()) {
        m_time_edit_before.reset();
    }
}

void Texture_graph_window::set_node_editor_zoom(const float zoom)
{
    show_window();            // ensure the window is visible so it renders for a capture
    m_focus_requested = true; // and bring it to the front of its dock tab
    if (m_node_editor) {
        m_node_editor->SetZoom(zoom);
    }
}

void Texture_graph_window::imgui()
{
    update_edit_focus(m_app_context);

    // One-shot focus request (set by set_node_editor_zoom): bring this window
    // to the front of its dock tab so headless zoom captures show the graph.
    if (m_focus_requested) {
        ImGui::SetWindowFocus();
        m_focus_requested = false;
    }

    // Issue #252: the target-item selector and the group asset toolbar at the
    // top of the window. Drawn before resolve_target() so a pick takes effect this frame.
    group_toolbar_imgui();

    // Draw the explicit target graph (issue #252). update() also resolves
    // this, but imgui() may run in a frame where it has not yet.
    resolve_target();
    if (!m_graph_texture) {
        ImGui::TextUnformatted("No target Graph Texture. Pick one above, or 'Open Editor' on a Graph Texture in the Content Library.");
        return;
    }
    if (const Graph_attribution& attribution = m_graph_texture->get_attribution(); !attribution.is_empty()) {
        ImGui::Text(
            "Attribution: %s by %s, %s %s",
            attribution.name.c_str(), attribution.author.c_str(), attribution.license.c_str(), attribution.url.c_str()
        );
    }

    if (m_group_document) {
        if (ImGui::BeginChild("group_panel", ImVec2{22.0f * ImGui::GetFontSize(), 0.0f}, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX)) {
            group_panel_imgui();
        }
        ImGui::EndChild();
        ImGui::SameLine();
    }

    // Issue #251 (bug a): remember where the canvas starts so the zoom-level
    // overlay can be drawn over its top-left corner after End(). The size is
    // captured too, for the palette drop target rect below.
    const ImVec2 canvas_screen_pos = ImGui::GetCursorScreenPos();
    const ImVec2 canvas_avail_size = ImGui::GetContentRegionAvail();

    m_node_editor->Begin("Texture Graph", ImVec2{0.0f, 0.0f});

    for (erhe::graph::Node* node : graph().get_nodes()) {
        Texture_graph_node* texture_graph_node = dynamic_cast<Texture_graph_node*>(node);
        if (texture_graph_node != nullptr) {
            texture_graph_node->node_editor(m_app_context, *m_node_editor.get(), get_node_header_color(*texture_graph_node));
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
    // Paste + "Add node" on the canvas background (shared with the geometry
    // graph via Graph_editor_window_base).
    node_context_menu(*m_node_editor.get());
    node_background_context_menu(*m_node_editor.get());

    m_node_editor->End();

    // Interactive node resizing (edge / corner drags): adopt the dragged
    // size into the node's requested extent.
    apply_node_resize(*m_node_editor.get());

    // Reconcile this window's canvas with the layout stored in the graph
    // model (node positions, link routing) - local edits flow to the model,
    // model changes from other windows / MCP flow to this canvas.
    sync_canvas_with_model();

    // Pending automatic layout (palette "Automatic Layout" button); waits
    // for stable measured node sizes, then frames the result.
    apply_automatic_layout();

    apply_pending_paste(
        *m_node_editor.get(),
        canvas_screen_pos,
        ImVec2{canvas_screen_pos.x + canvas_avail_size.x, canvas_screen_pos.y + canvas_avail_size.y}
    );

    // Node types dragged from this editor's palette spawn at the drop
    // position (with a ghost preview while the drag is in flight).
    palette_drop_target(
        *m_node_editor.get(),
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

void Texture_graph_window::handle_link_create()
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
                    graph().are_keys_compatible(source_pin->get_key(), sink_pin->get_key()) &&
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

void Texture_graph_window::handle_deletions()
{
    if (m_node_editor->BeginDelete()) {
        ax::NodeEditor::NodeId node_handle = 0;
        while (m_node_editor->QueryDeletedNode(&node_handle)) {
            if (m_node_editor->AcceptDeletedItem()) {
                auto i = std::find_if(mutable_nodes().begin(), mutable_nodes().end(), [node_handle](const std::shared_ptr<Texture_graph_node>& entry){
                    ax::NodeEditor::NodeId entry_node_id = ax::NodeEditor::NodeId{entry->get_id()};
                    return entry_node_id == node_handle;
                });
                if (i != mutable_nodes().end()) {
                    const std::shared_ptr<Texture_graph_node> texture_graph_node = *i; // copy - remove_node() erases from mutable_nodes()
                    remove_node(texture_graph_node);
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


// Group asset editing (doc/editor/texture_graph.md "Groups")

namespace {

[[nodiscard]] auto is_reserved_group_parameter_name(const std::string& name) -> bool
{
    return name.empty() || (name == "path") || (name == "interface");
}

// The descriptor's label of a node parameter, else the parameter key.
[[nodiscard]] auto node_parameter_label(const Texture_graph_node& node, const std::string& parameter) -> std::string
{
    const erhe::texgen::Node_descriptor* descriptor = node.descriptor();
    if ((dynamic_cast<const Texture_descriptor_node*>(&node) != nullptr) && (descriptor != nullptr)) {
        for (const erhe::texgen::Parameter_descriptor& entry : descriptor->parameters) {
            if ((entry.name == parameter) && !entry.label.empty()) {
                return entry.label;
            }
        }
    }
    return parameter;
}

#if defined(ERHE_WINDOW_LIBRARY_SDL)
void queue_group_file(void* userdata, const char* const* filelist, const Texture_group_file_action action)
{
    if ((filelist == nullptr) || (*filelist == nullptr)) {
        return; // an error or nothing chosen
    }
    App_message_bus* app_message_bus = static_cast<App_message_bus*>(userdata);
    app_message_bus->texture_group_file_chosen.queue_message(
        Texture_group_file_chosen_message{.path = std::filesystem::path{*filelist}, .action = action}
    );
}

void s_group_open_callback(void* userdata, const char* const* filelist, int)
{
    queue_group_file(userdata, filelist, Texture_group_file_action::open);
}

void s_group_save_callback(void* userdata, const char* const* filelist, int)
{
    queue_group_file(userdata, filelist, Texture_group_file_action::save_as);
}
#endif

constexpr const char* c_interface_type_names[] = {"f", "rgb", "rgba", "sdf2d", "fill"};

} // namespace

void Texture_graph_window::new_group_asset()
{
    m_group_document = make_texture_group_document(m_app_context);
    m_group_path_edit.clear();
    m_reload_results.clear();
    m_group_status = "New group asset; Save writes it to the path above";
    resolve_target();
}

void Texture_graph_window::close_group_asset()
{
    m_group_document.reset();
    m_group_status.clear();
    resolve_target();
}

auto Texture_graph_window::open_group_asset(const std::string& path) -> std::string
{
    if (path.empty()) {
        m_group_status = "Open: type the asset path first";
        return "no path";
    }
    std::string error;
    std::shared_ptr<Texture_group_document> document = open_texture_group_document(path, m_app_context, error);
    if (!document) {
        m_group_status = fmt::format("Open failed: {}", error);
        log_graph_editor->warn("Texture group asset: open of '{}' failed: {}", path, error);
        return error;
    }
    m_group_document  = std::move(document);
    m_group_path_edit = path;
    m_reload_results.clear();
    m_group_status = fmt::format("Opened '{}'", path);
    resolve_target();
    request_automatic_layout();
    return {};
}

auto Texture_graph_window::save_group_asset(const std::string& path) -> std::string
{
    if (!m_group_document) {
        return "no group asset is open";
    }
    if (path.empty() && m_group_document->embedded) {
        return save_embedded_group_asset();
    }
    const std::string target_path = path.empty() ? m_group_document->path : path;
    if (target_path.empty()) {
        m_group_status = "Save: type the asset path first";
        return "the asset has no path; give one";
    }
    if (is_texture_group_library_path(target_path)) {
        m_group_status = fmt::format("Save refused: '{}' is a library group, read-only; Save As writes a copy elsewhere", target_path);
        return fmt::format("'{}' is in the library directory {}, which the editor does not write; save a copy elsewhere", target_path, texture_group_library_directory);
    }
    std::string error;
    const nlohmann::json root = write_texture_group_document(*m_group_document, error);
    if (!error.empty()) {
        m_group_status = fmt::format("Save refused: {}", error);
        return error;
    }
    {
        std::ofstream stream{target_path};
        if (stream) {
            stream << root.dump(4) << '\n';
        }
        if (!stream) {
            m_group_status = fmt::format("Save failed: cannot write '{}'", target_path);
            return fmt::format("cannot write '{}'", target_path);
        }
    }
    m_group_document->path = target_path;
    m_group_path_edit      = target_path;
    // Save As of an embedded asset: the document is the file's from now on.
    m_group_document->owner.reset();
    m_group_document->embedded.reset();

    // Every group node using the asset, in every scene's graphs and nested in their groups, loads it again.
    m_reload_results.clear();
    const std::string asset_key = texture_group_asset_key(target_path);
    if (m_app_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (!content_library) {
                continue;
            }
            for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
                reload_group_instances(*graph_texture, root, asset_key);
            }
        }
    }
    std::size_t refused = 0;
    for (const Texture_group_reload_result& result : m_reload_results) {
        if (!result.error.empty()) {
            ++refused;
        }
    }
    m_group_status = fmt::format("Saved '{}'; {} group nodes reloaded, {} refused", target_path, m_reload_results.size() - refused, refused);
    log_graph_editor->info("Texture group asset: {}", m_group_status);
    return {};
}

auto Texture_graph_window::save_embedded_group_asset() -> std::string
{
    Texture_group_document& document = *m_group_document;
    const std::shared_ptr<Graph_texture> owner = document.owner.lock();
    if (!owner) {
        m_group_status = "Save refused: the Graph Texture owning the embedded group is gone";
        return "the Graph Texture owning the embedded group is gone";
    }
    // The document edits the entry it opened; one another Save replaced (or a rebuild dropped) has no instances to reload.
    if (owner->get_embedded_groups().find(document.embedded->name) != document.embedded) {
        const std::string refusal = fmt::format(
            "embedded group '{}' is no longer in the table of '{}' (another Save replaced it, or no node uses it); "
            "reopen it from its group node, or Save As... to a file",
            document.embedded->name, owner->get_name()
        );
        m_group_status = fmt::format("Save refused: {}", refusal);
        log_graph_editor->warn("Texture group asset: {}", m_group_status);
        return refusal;
    }
    std::string error;
    nlohmann::json asset = write_texture_group_document(document, error);
    if (!error.empty()) {
        m_group_status = fmt::format("Save refused: {}", error);
        return error;
    }
    // The nested groups and the owner's descriptors resolve in the owner's tables; the asset keeps only its own descriptors.
    asset.erase("groups");
    const Embedded_descriptor_table& owner_descriptors = owner->get_embedded_descriptors();
    if (asset.contains("descriptors")) {
        nlohmann::json own_descriptors = nlohmann::json::array();
        for (const nlohmann::json& descriptor : asset["descriptors"]) {
            const std::shared_ptr<const Embedded_descriptor> held = owner_descriptors.find(descriptor.value("name", std::string{}));
            if (!held || (embedded_descriptor_json(*held) != descriptor)) {
                own_descriptors.push_back(descriptor);
            }
        }
        if (own_descriptors.empty()) {
            asset.erase("descriptors");
        } else {
            asset["descriptors"] = std::move(own_descriptors);
        }
    }

    const std::shared_ptr<const Embedded_group> before = document.embedded;
    std::shared_ptr<const Embedded_group>       after;
    error = make_embedded_group_entry(owner->get_embedded_groups(), asset, owner_descriptors, after);
    if (error.empty() && (after == before)) {
        m_reload_results.clear();
        m_group_status = fmt::format("Saved embedded group '{}': unchanged", before->name);
        return {};
    }
    Embedded_group_table                    table;
    std::vector<Embedded_group_replacement> replacements;
    if (error.empty()) {
        error = replace_embedded_group(owner->get_embedded_groups(), before, after, owner_descriptors, table, replacements);
    }
    if (error.empty()) {
        std::vector<std::string> type_names;
        for (const std::shared_ptr<Texture_graph_node>& node : owner->nodes()) {
            std::string type_name = node->get_factory_type_name();
            for (const Embedded_group_replacement& replacement : replacements) {
                if (replacement.before->name == type_name) {
                    type_name = replacement.after->name;
                }
            }
            type_names.push_back(std::move(type_name));
        }
        if (count_instantiated_nodes(type_names, table) > texture_graph_max_instantiated_nodes) {
            error = fmt::format("the graph would instantiate more than {} nodes", texture_graph_max_instantiated_nodes);
        }
    }
    if (!error.empty()) {
        m_group_status = fmt::format("Save refused: {}", error);
        log_graph_editor->warn("Texture group asset: save of embedded group '{}' refused: {}", before->name, error);
        return error;
    }
    owner->set_embedded_groups(std::move(table));

    // Only the owner's instances: an entry name is unique within one graph's table.
    m_reload_results.clear();
    for (const std::shared_ptr<Texture_graph_node>& node : owner->nodes()) {
        Texture_group_node* group = dynamic_cast<Texture_group_node*>(node.get());
        if ((group == nullptr) || !group->get_embedded_group()) {
            continue;
        }
        for (const Embedded_group_replacement& replacement : replacements) {
            if (group->get_embedded_group() == replacement.before) {
                std::string reload_error = group->replace_embedded_group(replacement.after);
                m_reload_results.push_back(
                    Texture_group_reload_result{.graph = owner->get_name(), .node_id = group->get_id(), .error = std::move(reload_error)}
                );
                break;
            }
        }
    }
    document.embedded = after;
    share_owner_tables(document, *owner);

    std::size_t refused = 0;
    for (const Texture_group_reload_result& result : m_reload_results) {
        if (!result.error.empty()) {
            ++refused;
        }
    }
    m_group_status = fmt::format(
        "Saved embedded group '{}' as '{}' into '{}'; {} group nodes reloaded, {} refused",
        before->name, after->name, owner->get_name(), m_reload_results.size() - refused, refused
    );
    log_graph_editor->info("Texture group asset: {}", m_group_status);
    return {};
}

auto Texture_graph_window::open_group_asset_of_node(const std::size_t node_id) -> std::string
{
    resolve_target();
    const Texture_group_node* group = nullptr;
    if (m_graph_texture) {
        for (const std::shared_ptr<Texture_graph_node>& node : m_graph_texture->nodes()) {
            if (node->get_id() == node_id) {
                group = dynamic_cast<const Texture_group_node*>(node.get());
                break;
            }
        }
    }
    if (group == nullptr) {
        return fmt::format("node {} is no group node of the current graph", node_id);
    }
    if (const std::shared_ptr<const Embedded_group>& entry = group->get_embedded_group(); entry) {
        // A nested group of an open embedded asset is an entry of the same owner.
        std::shared_ptr<Graph_texture> owner = m_graph_texture;
        if (m_group_document) {
            if (!m_group_document->embedded) {
                return fmt::format("group '{}' is embedded in the open group asset file; it is edited with that file", entry->name);
            }
            owner = m_group_document->owner.lock();
        }
        if (!owner) {
            return "the Graph Texture owning the embedded group is gone";
        }
        return open_embedded_group_asset(owner, entry);
    }
    if (group->get_path().empty()) {
        return fmt::format("group node {} has no asset", node_id);
    }
    return open_group_asset(group->get_path());
}

auto Texture_graph_window::open_embedded_group_asset(const std::shared_ptr<Graph_texture>& owner, const std::shared_ptr<const Embedded_group>& entry) -> std::string
{
    std::string error;
    std::shared_ptr<Texture_group_document> document = open_embedded_texture_group_document(owner, entry, m_app_context, error);
    if (!document) {
        m_group_status = fmt::format("Open failed: {}", error);
        log_graph_editor->warn("Texture group asset: open of embedded group '{}' failed: {}", entry->name, error);
        return error;
    }
    m_group_document = std::move(document);
    m_group_path_edit.clear();
    m_reload_results.clear();
    m_group_status = fmt::format("Opened embedded group '{}' of '{}'; Save writes it back into the graph", entry->name, owner->get_name());
    resolve_target();
    request_automatic_layout();
    return {};
}

auto Texture_graph_window::get_group_document_owner() const -> std::shared_ptr<Graph_texture>
{
    return m_group_document ? m_group_document->owner.lock() : std::shared_ptr<Graph_texture>{};
}

void Texture_graph_window::keep_owner_tables(const Graph_texture& graph_texture)
{
    if (!m_group_document || (m_group_document->graph.get() != &graph_texture)) {
        return;
    }
    const std::shared_ptr<Graph_texture> owner = m_group_document->owner.lock();
    if (owner) {
        share_owner_tables(*m_group_document, *owner);
    }
}

void Texture_graph_window::reload_group_instances(Graph_texture& graph_texture, const nlohmann::json& root, const std::string& asset_key)
{
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        Texture_group_node* group = dynamic_cast<Texture_group_node*>(node.get());
        if (group == nullptr) {
            continue;
        }
        if (group->get_asset_key() == asset_key) {
            std::string error = group->reload_asset(root, asset_key);
            m_reload_results.push_back(
                Texture_group_reload_result{.graph = graph_texture.get_name(), .node_id = group->get_id(), .error = std::move(error)}
            );
        } else if (group->get_subgraph()) {
            reload_group_instances(*group->get_subgraph(), root, asset_key);
        }
    }
}

auto Texture_graph_window::unique_group_parameter_name(const std::string& base) const -> std::string
{
    const auto is_taken = [this](const std::string& name) -> bool {
        if (is_reserved_group_parameter_name(name)) {
            return true;
        }
        for (const Texture_group_document_parameter& parameter : m_group_document->parameters) {
            if (parameter.name == name) {
                return true;
            }
        }
        return false;
    };
    std::string name = base;
    for (int suffix = 2; is_taken(name); ++suffix) {
        name = fmt::format("{}_{}", base, suffix);
    }
    return name;
}

auto Texture_graph_window::expose_parameter(const std::size_t node_id, const std::string& parameter, const std::string& into) -> std::string
{
    if (!m_group_document) {
        return "no group asset is open";
    }
    const std::shared_ptr<Texture_graph_node> node = find_texture_group_document_node(*m_group_document, node_id);
    if (!node) {
        return fmt::format("node {} is not in the open group asset", node_id);
    }
    nlohmann::json node_parameters = nlohmann::json::object();
    node->write_parameters(node_parameters);
    if (!node_parameters.contains(parameter)) {
        return fmt::format("node {} has no parameter '{}'", node_id, parameter);
    }
    std::vector<Texture_group_document_parameter> parameters = m_group_document->parameters;
    if (into.empty()) {
        Texture_group_document_parameter exposed{};
        exposed.name  = unique_group_parameter_name(parameter);
        exposed.label = node_parameter_label(*node, parameter);
        exposed.kind  = Texture_group_parameter_kind::linked;
        exposed.targets.push_back(Texture_group_document_target{.node_id = node_id, .parameter = parameter});
        parameters.push_back(std::move(exposed));
    } else {
        std::vector<Texture_group_document_parameter>::iterator i = std::find_if(parameters.begin(), parameters.end(), [&into](const Texture_group_document_parameter& entry) {
            return (entry.name == into) && (entry.kind == Texture_group_parameter_kind::linked);
        });
        if (i == parameters.end()) {
            return fmt::format("the asset has no linked parameter '{}'", into);
        }
        for (const Texture_group_document_target& target : i->targets) {
            if ((target.node_id == node_id) && (target.parameter == parameter)) {
                return fmt::format("node {} '{}' is already a target of '{}'", node_id, parameter, into);
            }
        }
        i->targets.push_back(Texture_group_document_target{.node_id = node_id, .parameter = parameter});
    }
    set_group_parameters(std::move(parameters));
    return {};
}

auto Texture_graph_window::add_configuration_value(const std::size_t node_id, const std::string& parameter, const std::string& into, const std::size_t configuration) -> std::string
{
    if (!m_group_document) {
        return "no group asset is open";
    }
    const std::shared_ptr<Texture_graph_node> node = find_texture_group_document_node(*m_group_document, node_id);
    if (!node) {
        return fmt::format("node {} is not in the open group asset", node_id);
    }
    nlohmann::json node_parameters = nlohmann::json::object();
    node->write_parameters(node_parameters);
    if (!node_parameters.contains(parameter)) {
        return fmt::format("node {} has no parameter '{}'", node_id, parameter);
    }
    std::vector<Texture_group_document_parameter> parameters = m_group_document->parameters;
    std::vector<Texture_group_document_parameter>::iterator i = std::find_if(parameters.begin(), parameters.end(), [&into](const Texture_group_document_parameter& entry) {
        return (entry.name == into) && (entry.kind == Texture_group_parameter_kind::configuration);
    });
    if (i == parameters.end()) {
        return fmt::format("the asset has no configuration parameter '{}'", into);
    }
    if (configuration >= i->configurations.size()) {
        return fmt::format("'{}' has no configuration {}", into, configuration);
    }
    std::vector<Texture_group_document_value>& values = i->configurations[configuration].values;
    std::vector<Texture_group_document_value>::iterator existing = std::find_if(values.begin(), values.end(), [node_id, &parameter](const Texture_group_document_value& entry) {
        return (entry.node_id == node_id) && (entry.parameter == parameter);
    });
    if (existing != values.end()) {
        existing->value = node_parameters[parameter];
    } else {
        values.push_back(Texture_group_document_value{.node_id = node_id, .parameter = parameter, .value = node_parameters[parameter]});
    }
    set_group_parameters(std::move(parameters));
    return {};
}

auto Texture_graph_window::new_configuration_parameter() -> std::string
{
    if (!m_group_document) {
        return "no group asset is open";
    }
    std::vector<Texture_group_document_parameter> parameters = m_group_document->parameters;
    Texture_group_document_parameter parameter{};
    parameter.name  = unique_group_parameter_name("configuration");
    parameter.label = "Configuration";
    parameter.kind  = Texture_group_parameter_kind::configuration;
    parameter.configurations.push_back(Texture_group_document_configuration{.label = "Configuration 1", .values = {}});
    parameters.push_back(std::move(parameter));
    set_group_parameters(std::move(parameters));
    return {};
}

void Texture_graph_window::set_group_parameters(std::vector<Texture_group_document_parameter>&& parameters)
{
    if (!m_group_document) {
        return;
    }
    std::vector<Texture_group_document_parameter> before = m_group_document->parameters;
    const std::shared_ptr<Operation> operation = std::make_shared<Texture_group_parameters_operation>(m_group_document, std::move(before), std::move(parameters));
    if (m_app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        m_group_status = fmt::format("Parameter edit refused: {}", operation->get_error());
    }
}

auto Texture_graph_window::get_group_document() const -> const std::shared_ptr<Texture_group_document>&
{
    return m_group_document;
}

auto Texture_graph_window::get_last_reload_results() const -> const std::vector<Texture_group_reload_result>&
{
    return m_reload_results;
}

void Texture_graph_window::show_group_file_dialog(const Texture_group_file_action action)
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    if (m_app_context.app_message_bus == nullptr) {
        return;
    }
    if (!m_file_chosen_subscribed) {
        m_file_chosen_subscription = m_app_context.app_message_bus->texture_group_file_chosen.subscribe(
            [this](Texture_group_file_chosen_message& message) {
                on_group_file_chosen(message);
            }
        );
        m_file_chosen_subscribed = true;
    }
    SDL_DialogFileFilter filters[2];
    filters[0].name    = "Texture group assets";
    filters[0].pattern = "json";
    filters[1].name    = "All files";
    filters[1].pattern = "*";
    SDL_Window* window = (m_app_context.context_window != nullptr) ? static_cast<SDL_Window*>(m_app_context.context_window->get_sdl_window()) : nullptr;
    if (action == Texture_group_file_action::open) {
        SDL_ShowOpenFileDialog(s_group_open_callback, m_app_context.app_message_bus, window, filters, 2, nullptr, false);
    } else {
        SDL_ShowSaveFileDialog(s_group_save_callback, m_app_context.app_message_bus, window, filters, 2, nullptr);
    }
#else
    static_cast<void>(action);
    m_group_status = "This build has no native file dialog; type the path";
#endif
}

void Texture_graph_window::on_group_file_chosen(const Texture_group_file_chosen_message& message)
{
    const std::string path = message.path.string();
    if (message.action == Texture_group_file_action::open) {
        static_cast<void>(open_group_asset(path)); // the status line reports the outcome
    } else {
        static_cast<void>(save_group_asset(path));
    }
}

void Texture_graph_window::group_toolbar_imgui()
{
    if (!m_group_document) {
        target_selector_imgui();
        if (m_app_context.material_maker_import_window != nullptr) {
            ImGui::SameLine();
            if (ImGui::Button("Import Material Maker Graph...")) {
                m_app_context.material_maker_import_window->show_file_dialog();
            }
            ImGui::SetItemTooltip("Import a Material Maker .ptex into a new Graph Texture of the active scene");
        }
    }
    ImGui::TextUnformatted("Group asset");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(18.0f * ImGui::GetFontSize());
    ImGui::InputText("##group_asset_path", &m_group_path_edit);
    ImGui::SameLine();
    if (ImGui::Button("Open")) {
        static_cast<void>(open_group_asset(m_group_path_edit));
    }
    ImGui::SetItemTooltip("Open the group asset at the path");
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        show_group_file_dialog(Texture_group_file_action::open);
    }
    ImGui::SameLine();
    if (ImGui::Button("New")) {
        new_group_asset();
    }
    ImGui::SetItemTooltip("Edit a new, empty group asset");
    if (m_group_document) {
        ImGui::SameLine();
        if (m_group_document->embedded) {
            if (ImGui::Button("Save")) {
                static_cast<void>(save_group_asset({}));
            }
            ImGui::SetItemTooltip("Write the asset back into its Graph Texture and reload the group nodes that use it");
        } else {
            if (ImGui::Button("Save")) {
                static_cast<void>(save_group_asset(m_group_path_edit));
            }
            ImGui::SetItemTooltip("Write the asset to the path and reload the group nodes that use it");
        }
        ImGui::SameLine();
        if (ImGui::Button("Save As...")) {
            show_group_file_dialog(Texture_group_file_action::save_as);
        }
        ImGui::SameLine();
        if (ImGui::Button("Scene Graph")) {
            close_group_asset();
        }
        ImGui::SetItemTooltip("Close the group asset (unsaved edits are dropped) and edit the target Graph Texture again");
    }
    if (!m_group_status.empty()) {
        ImGui::TextUnformatted(m_group_status.c_str());
    }
}

auto Texture_graph_window::panel_text_edit(const char* label, const std::string& value, std::string& out_value) -> bool
{
    // One field is edited at a time: it keeps its text in m_panel_edit_text until it is deactivated.
    const ImGuiID id = ImGui::GetID(label);
    std::string* buffer = &m_panel_edit_text;
    if (m_panel_edit_id != id) {
        m_panel_edit_scratch = value;
        buffer = &m_panel_edit_scratch;
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText(label, buffer);
    if (ImGui::IsItemActivated()) {
        m_panel_edit_text = *buffer;
        m_panel_edit_id   = id;
    }
    if (ImGui::IsItemDeactivated() && (m_panel_edit_id == id)) {
        m_panel_edit_id = 0;
        if (ImGui::IsItemDeactivatedAfterEdit() && (m_panel_edit_text != value)) {
            out_value = m_panel_edit_text;
            return true;
        }
    }
    return false;
}

auto Texture_graph_window::group_parameter_imgui(const std::size_t index) -> bool
{
    const Texture_group_document_parameter& parameter = m_group_document->parameters[index];
    const bool linked = (parameter.kind == Texture_group_parameter_kind::linked);
    ImGui::PushID(static_cast<int>(index));
    ImGui::Text("%s (%s)", parameter.name.c_str(), linked ? "linked" : "configuration");
    std::vector<Texture_group_document_parameter> edited;
    bool changed = false;
    std::string text;
    ImGui::TextUnformatted("Name");
    if (panel_text_edit("##name", parameter.name, text)) {
        if (is_reserved_group_parameter_name(text) || (unique_group_parameter_name(text) != text)) {
            m_group_status = fmt::format("Parameter name '{}' is empty, reserved or taken", text);
        } else {
            edited = m_group_document->parameters;
            edited[index].name = text;
            changed = true;
        }
    }
    ImGui::TextUnformatted("Label");
    if (!changed && panel_text_edit("##label", parameter.label, text)) {
        edited = m_group_document->parameters;
        edited[index].label = text;
        changed = true;
    }
    if (linked) {
        if (parameter.statement.is_object()) {
            ImGui::TextDisabled("Own kind: %s", parameter.statement.dump().c_str());
        }
        for (std::size_t i = 0, end = parameter.targets.size(); !changed && (i < end); ++i) {
            const Texture_group_document_target& target = parameter.targets[i];
            const std::shared_ptr<Texture_graph_node> node = find_texture_group_document_node(*m_group_document, target.node_id);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("x")) {
                edited = m_group_document->parameters;
                edited[index].targets.erase(edited[index].targets.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
            }
            ImGui::SetItemTooltip("Remove the target");
            ImGui::SameLine();
            ImGui::Text("%s #%zu . %s", node ? node->get_factory_type_name().c_str() : "(removed node)", target.node_id, target.parameter.c_str());
            if (target.map != Texture_group_target_map::none) {
                ImGui::SameLine();
                ImGui::TextDisabled("map %s", texture_group_target_map_name(target.map));
            }
            ImGui::PopID();
        }
    } else {
        m_combo_items_scratch.clear();
        for (const Texture_group_document_configuration& configuration : parameter.configurations) {
            m_combo_items_scratch.push_back(configuration.label.c_str());
        }
        int default_index = parameter.default_index;
        ImGui::SetNextItemWidth(-1.0f);
        if (!changed && ImGui::Combo("##default", &default_index, m_combo_items_scratch.data(), static_cast<int>(m_combo_items_scratch.size()))) {
            edited = m_group_document->parameters;
            edited[index].default_index = default_index;
            changed = true;
        }
        ImGui::SetItemTooltip("The default configuration");
        for (std::size_t c = 0, c_end = parameter.configurations.size(); !changed && (c < c_end); ++c) {
            const Texture_group_document_configuration& configuration = parameter.configurations[c];
            ImGui::PushID(static_cast<int>(c));
            if (panel_text_edit("##configuration_label", configuration.label, text)) {
                edited = m_group_document->parameters;
                edited[index].configurations[c].label = text;
                changed = true;
            }
            for (std::size_t v = 0, v_end = configuration.values.size(); !changed && (v < v_end); ++v) {
                const Texture_group_document_value& value = configuration.values[v];
                ImGui::PushID(static_cast<int>(v));
                if (ImGui::SmallButton("x")) {
                    edited = m_group_document->parameters;
                    std::vector<Texture_group_document_value>& values = edited[index].configurations[c].values;
                    values.erase(values.begin() + static_cast<std::ptrdiff_t>(v));
                    changed = true;
                }
                ImGui::SameLine();
                ImGui::Text("#%zu . %s = %s", value.node_id, value.parameter.c_str(), value.value.dump().c_str());
                ImGui::PopID();
            }
            if (!changed && (c_end > 1) && ImGui::SmallButton("Remove configuration")) {
                edited = m_group_document->parameters;
                edited[index].configurations.erase(edited[index].configurations.begin() + static_cast<std::ptrdiff_t>(c));
                edited[index].default_index = std::min(edited[index].default_index, static_cast<int>(edited[index].configurations.size()) - 1);
                changed = true;
            }
            ImGui::PopID();
        }
        if (!changed && ImGui::SmallButton("Add configuration")) {
            edited = m_group_document->parameters;
            edited[index].configurations.push_back(
                Texture_group_document_configuration{.label = fmt::format("Configuration {}", parameter.configurations.size() + 1), .values = {}}
            );
            changed = true;
        }
        ImGui::SetItemTooltip("Values are added from a node's context menu, Add to Configuration");
    }
    if (!changed && ImGui::SmallButton("Remove parameter")) {
        edited = m_group_document->parameters;
        edited.erase(edited.begin() + static_cast<std::ptrdiff_t>(index));
        changed = true;
    }
    ImGui::Separator();
    ImGui::PopID();
    if (changed) {
        set_group_parameters(std::move(edited));
    }
    return changed;
}

void Texture_graph_window::group_panel_imgui()
{
    ImGui::SeparatorText("Interface");
    ImGui::TextWrapped("A Group Input forwards nothing while the asset is open on its own.");
    if (ImGui::BeginTable("group_interface", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Pin");
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Type");
        ImGui::TableSetupColumn("Order");
        ImGui::TableHeadersRow();
        // The rows are the open graph's own interface nodes; an edit goes through set_node_parameters (undoable).
        const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = m_group_document->graph->nodes();
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            const std::shared_ptr<Texture_graph_node>& node = nodes[i];
            const Texture_group_interface_node* interface_node = dynamic_cast<const Texture_group_interface_node*>(node.get());
            if (interface_node == nullptr) {
                continue;
            }
            const bool input = (dynamic_cast<const Texture_group_input_node*>(interface_node) != nullptr);
            nlohmann::json edit = nlohmann::json::object();
            ImGui::PushID(static_cast<int>(node->get_id()));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(input ? "in" : "out");
            ImGui::TableNextColumn();
            std::string text;
            if (panel_text_edit("##interface_name", interface_node->get_interface_name(), text)) {
                edit["name"] = text;
            }
            ImGui::TableNextColumn();
            int type_index = static_cast<int>(interface_node->get_value_type());
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo("##type", &type_index, c_interface_type_names, static_cast<int>(std::size(c_interface_type_names)))) {
                edit["type"] = c_interface_type_names[type_index];
            }
            ImGui::TableNextColumn();
            ImGui::Text("%d", interface_node->get_order());
            ImGui::SameLine();
            if (ImGui::SmallButton("-")) {
                edit["order"] = interface_node->get_order() - 1;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("+")) {
                edit["order"] = interface_node->get_order() + 1;
            }
            ImGui::PopID();
            if (!edit.empty()) {
                std::string refusal;
                if (set_node_parameters(node, edit, refusal) == Operation_outcome::refused) {
                    m_group_status = fmt::format("Interface edit refused: {}", refusal);
                }
                break; // the node list may have changed under the loop
            }
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Parameters");
    if (m_group_document->parameters.empty()) {
        ImGui::TextWrapped("None. Right-click a node, Expose Parameter.");
    }
    for (std::size_t i = 0; i < m_group_document->parameters.size(); ++i) {
        if (group_parameter_imgui(i)) {
            break; // the list was replaced
        }
    }
    if (ImGui::Button("New Configuration Parameter")) {
        static_cast<void>(new_configuration_parameter());
    }

    if (!m_reload_results.empty()) {
        ImGui::SeparatorText("Last save");
        for (const Texture_group_reload_result& result : m_reload_results) {
            if (result.error.empty()) {
                ImGui::Text("%s #%zu: reloaded", result.graph.c_str(), result.node_id);
            } else {
                ImGui::TextColored(ImVec4{1.0f, 0.4f, 0.3f, 1.0f}, "%s #%zu: kept its previous asset: %s", result.graph.c_str(), result.node_id, result.error.c_str());
            }
        }
    }
}

auto Texture_graph_window::describe_graph_location() -> std::string
{
    const std::shared_ptr<Graph_texture>& graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return "texture graph (no Graph Texture)";
    }
    if (m_group_document && (m_group_document->graph == graph_texture)) {
        if (!m_group_document->path.empty()) {
            return fmt::format("texture graph: group asset '{}'", m_group_document->path);
        }
        const std::shared_ptr<Graph_texture> owner = m_group_document->owner.lock();
        if (owner) {
            const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(owner.get());
            return fmt::format(
                "texture graph: scene '{}' / Graph Texture '{}' (id {}) / embedded group '{}'",
                scene_root ? scene_root->get_name() : std::string{"(none)"}, owner->get_reference_path(), owner->get_id(), m_group_document->label
            );
        }
        return fmt::format("texture graph: unsaved group asset '{}'", m_group_document->label);
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(graph_texture.get());
    return fmt::format(
        "texture graph: scene '{}' / Graph Texture '{}' (id {})",
        scene_root ? scene_root->get_name() : std::string{"(none)"}, graph_texture->get_reference_path(), graph_texture->get_id()
    );
}

void Texture_graph_window::node_context_menu_extra_items(const std::size_t node_id)
{
    const std::shared_ptr<Graph_editor_node> editor_node = find_graph_editor_node(node_id);
    Texture_graph_node* node = dynamic_cast<Texture_graph_node*>(editor_node.get());
    if (node == nullptr) {
        return;
    }
    if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node); (group != nullptr) && (!group->get_path().empty() || group->get_embedded_group())) {
        ImGui::Separator();
        if (ImGui::MenuItem("Open Group Asset")) {
            static_cast<void>(open_group_asset_of_node(node_id)); // the status line reports the outcome
            return;
        }
    }
    if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node); group != nullptr) {
        ImGui::Separator();
        if (ImGui::MenuItem("Ungroup", nullptr, false, group->get_state() == Texture_group_state::loaded)) {
            std::vector<std::size_t> node_ids;
            const std::string error = ungroup_node(node_id, node_ids);
            if (!error.empty()) {
                log_graph_editor->warn("Texture graph: Ungroup refused: {}", error);
                m_group_status = error;
            }
            return;
        }
    }
    if (!m_group_document) {
        return;
    }
    m_context_parameter_keys.clear();
    nlohmann::json node_parameters = nlohmann::json::object();
    node->write_parameters(node_parameters);
    for (const auto& [key, value] : node_parameters.items()) {
        m_context_parameter_keys.push_back(key);
    }
    if (m_context_parameter_keys.empty()) {
        return;
    }
    bool has_linked        = false;
    bool has_configuration = false;
    for (const Texture_group_document_parameter& parameter : m_group_document->parameters) {
        has_linked        = has_linked        || (parameter.kind == Texture_group_parameter_kind::linked);
        has_configuration = has_configuration || (parameter.kind == Texture_group_parameter_kind::configuration);
    }
    // The chosen item applies after the menus, since it replaces the parameter list they walk.
    std::string chosen_key;
    std::string chosen_into;
    std::size_t chosen_configuration = 0;
    bool        chosen_is_configuration = false;
    ImGui::Separator();
    if (ImGui::BeginMenu("Expose Parameter")) {
        for (const std::string& key : m_context_parameter_keys) {
            if (ImGui::MenuItem(key.c_str())) {
                chosen_key = key;
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Add as Target of", has_linked)) {
        for (const Texture_group_document_parameter& parameter : m_group_document->parameters) {
            if ((parameter.kind != Texture_group_parameter_kind::linked) || !ImGui::BeginMenu(parameter.name.c_str())) {
                continue;
            }
            for (const std::string& key : m_context_parameter_keys) {
                if (ImGui::MenuItem(key.c_str())) {
                    chosen_key  = key;
                    chosen_into = parameter.name;
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Add to Configuration", has_configuration)) {
        for (const Texture_group_document_parameter& parameter : m_group_document->parameters) {
            if ((parameter.kind != Texture_group_parameter_kind::configuration) || !ImGui::BeginMenu(parameter.name.c_str())) {
                continue;
            }
            for (std::size_t c = 0, c_end = parameter.configurations.size(); c < c_end; ++c) {
                ImGui::PushID(static_cast<int>(c));
                if (ImGui::BeginMenu(parameter.configurations[c].label.c_str())) {
                    for (const std::string& key : m_context_parameter_keys) {
                        if (ImGui::MenuItem(key.c_str())) {
                            chosen_key              = key;
                            chosen_into             = parameter.name;
                            chosen_configuration    = c;
                            chosen_is_configuration = true;
                        }
                    }
                    ImGui::EndMenu();
                }
                ImGui::PopID();
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (chosen_key.empty()) {
        return;
    }
    const std::string error = chosen_is_configuration
        ? add_configuration_value(node_id, chosen_key, chosen_into, chosen_configuration)
        : expose_parameter(node_id, chosen_key, chosen_into);
    if (!error.empty()) {
        m_group_status = error;
    }
}

} // namespace editor
