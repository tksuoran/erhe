#ifndef IMGUI_DEFINE_MATH_OPERATORS
#   define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/texture_graph_operations.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "content_library/content_library.hpp"
#include "graph_editor/graph_clipboard.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "tools/selection_tool.hpp"
#include "windows/item_reference.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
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
    if (!m_renderer && (m_app_context.graphics_device != nullptr)) {
        m_renderer = std::make_unique<Texture_renderer>(*m_app_context.graphics_device);
    }

    resolve_target();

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
                evaluate_and_render(*graph_texture);
            }
        }
    }
}

void Texture_graph_window::evaluate_and_render(Graph_texture& graph_texture)
{
    graph_texture.graph().evaluate_if_dirty();

    if (!m_renderer) {
        return;
    }
    erhe::graphics::Command_buffer* command_buffer = m_app_context.current_command_buffer;
    if ((command_buffer == nullptr) || !command_buffer->is_recording()) {
        return; // window hidden / no swapchain image this frame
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
            node->render_products(m_app_context, *m_renderer);
        }
    }
}

void Texture_graph_window::insert_node(Graph_texture& graph_texture, const std::shared_ptr<Texture_graph_node>& node)
{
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
        remove_graph_nodes<Texture_graph_op_traits>(*this, m_app_context, graph_texture, {node, partner});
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

auto Texture_graph_window::make_node(const std::string& type_name) -> std::shared_ptr<Texture_graph_node>
{
    return make_texture_graph_node(m_app_context, type_name);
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

auto Texture_graph_window::paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>
{
    const std::shared_ptr<Graph_texture> graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return {}; // empty state - no asset selected
    }
    const std::vector<std::size_t> pasted = paste_graph_nodes<Texture_graph_op_traits>(*this, m_app_context, graph_texture, clipboard, position, &make_texture_graph_node);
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

void Texture_graph_window::remove_nodes(const std::vector<std::shared_ptr<Graph_editor_node>>& nodes)
{
    const std::shared_ptr<Graph_texture> graph_texture = get_current_graph_texture();
    if (!graph_texture) {
        return; // empty state - no asset selected
    }
    std::vector<std::shared_ptr<Graph_editor_node>> zone_complete_nodes = nodes;
    complete_node_set(zone_complete_nodes);
    remove_graph_nodes<Texture_graph_op_traits>(*this, m_app_context, graph_texture, zone_complete_nodes);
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
        m_renderer = std::make_unique<Texture_renderer>(*m_app_context.graphics_device);
    }
    return m_renderer.get();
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
    const char* const category_order[] = { "Generators", "Gradients", "Patterns", "Filters", "Color", "Transform", "Channels", "Utility" };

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
    // The image, buffer and iteration zone nodes are descriptor-less sampler sources.
    find_or_add_category("Generators").entries.push_back(Palette_entry{.type_name = "image", .label = "Image"});
    find_or_add_category("Utility").entries.push_back(Palette_entry{.type_name = "buffer", .label = "Buffer"});
    find_or_add_category("Utility").entries.push_back(Palette_entry{.type_name = std::string{texture_iterate_palette_type}, .label = "Iterate"});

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
    ImGui::Text("Editing: %s", m_graph_texture->get_name().c_str());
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
    // One-shot focus request (set by set_node_editor_zoom): bring this window
    // to the front of its dock tab so headless zoom captures show the graph.
    if (m_focus_requested) {
        ImGui::SetWindowFocus();
        m_focus_requested = false;
    }

    // Issue #252: the target-item selector at the top of the window. Drawn
    // before resolve_target() so a pick / clear takes effect this frame.
    target_selector_imgui();

    // Draw the explicit target graph (issue #252). update() also resolves
    // this, but imgui() may run in a frame where it has not yet.
    resolve_target();
    if (!m_graph_texture) {
        ImGui::TextUnformatted("No target Graph Texture. Pick one above, or 'Open Editor' on a Graph Texture in the Content Library.");
        return;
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
            texture_graph_node->node_editor(m_app_context, *m_node_editor.get());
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

    // Ctrl+X / Ctrl+C / Ctrl+V / Ctrl+D on the focused canvas (shared with
    // the geometry graph via Graph_editor_window_base).
    handle_clipboard_shortcuts(*m_node_editor.get());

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

} // namespace editor
