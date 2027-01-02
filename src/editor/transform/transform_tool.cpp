#include "transform/transform_tool.hpp"

#include "brushes/brush_tool.hpp"
#include "transform/channel_locks.hpp"
#include "editor_item_bits.hpp"
#include "transform/move_tool.hpp"
#include "transform/rotate_tool.hpp"
#include "transform/scale_tool.hpp"

#include "animation/animation_keying.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "editor_log.hpp"
#include "input_state.hpp"
#include "level/kit_layout_region_tool.hpp"
#include "level/level_kits.hpp"
#include "level/level_queries.hpp"
#include "level/surface_settings_ui.hpp"
#include "operations/compound_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp" // need to be able to pass to visualization
#include "renderers/render_context.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_play.hpp"
#include "scene/node_raytrace.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/curve_tool.hpp"
#include "tools/lattice_tool.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"
#include "transform/handle_enums.hpp"
#include "transform/subtool.hpp"
#include "transform/transform_snap_toolbar.hpp"
#include "windows/item_reference.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/transform_tool_config.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_math/euler_angles.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/ray.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_utility/bit_helpers.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/xr_action.hpp"
#   include "erhe_xr/headset.hpp"
#endif

#include <glm/gtc/constants.hpp>

#include <imgui/imgui.h>

#include <fmt/format.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>

namespace editor {

using glm::normalize;
using glm::cross;
using glm::dot;
using glm::distance;
using glm::mat3_cast;
using glm::mat4_cast;
using glm::quat_cast;
using mat3 = glm::mat3;
using mat4 = glm::mat4;
using quat = glm::quat;
using vec2 = glm::vec2;
using vec3 = glm::vec3;
using vec4 = glm::vec4;

using Trs_transform = erhe::scene::Trs_transform;

namespace {

// The next radio button goes to the next line when the cell ends before it
void same_line_if_radio_button_fits(const char* const label)
{
    const ImGuiStyle& style      = ImGui::GetStyle();
    const float       width      = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
    const float       line_start = ImGui::GetCursorScreenPos().x;
    const float       line_end   = line_start + ImGui::GetContentRegionAvail().x;
    if ((ImGui::GetItemRectMax().x + style.ItemSpacing.x + width) <= line_end) {
        ImGui::SameLine();
    }
}

// U50: Rotate turns about the surface normal only with Orient To Surface; without it Rotate and Full act alike.
[[nodiscard]] auto get_effective_orientation(const Connector_snap_orientation orientation, const Surface_orient orient) -> Connector_snap_orientation
{
    if ((orientation == Connector_snap_orientation::rotate) && (orient != Surface_orient::on)) {
        return Connector_snap_orientation::full;
    }
    return orientation;
}

// All transform-handle line rendering (the handles themselves, the hover
// previews, the rotate protractor) uses the x-ray bucket: the occluded pass
// blends at full strength instead of the dim hidden-pass constant, so the
// gizmo lines stay readable inside content meshes.
constexpr erhe::renderer::Debug_renderer_config handle_line_config{
    .primitive_type    = erhe::graphics::Primitive_type::line,
    .stencil_reference = 2,
    .draw_visible      = true,
    .draw_hidden       = true,
    .xray              = true
};

// Off-screen gizmo indicator (render_offscreen_indicator): filled triangle,
// x-ray so scene geometry near the view edge cannot occlude it.
constexpr erhe::renderer::Debug_renderer_config offscreen_indicator_fill_config{
    .primitive_type    = erhe::graphics::Primitive_type::triangle,
    .stencil_reference = 2,
    .draw_visible      = true,
    .draw_hidden       = true,
    .xray              = true
};

// Transform setters update only the set node's own cached world transform; this refreshes the ancestor chain too.
void refresh_world_from_root(erhe::scene::Node* const node)
{
    if (node == nullptr) {
        return;
    }
    refresh_world_from_root(node->get_parent_node().get());
    node->update_world_from_node();
}

}

#pragma region Commands

Transform_tool_drag_command::Transform_tool_drag_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Transform_tool.drag"}
    , m_context{app_context}
{
}

void Transform_tool_drag_command::try_ready()
{
    if (m_context.transform_tool->on_drag_ready()) {
        set_ready();
    }
}

auto Transform_tool_drag_command::try_call() -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        set_active();
    }

    if (get_command_state() != erhe::commands::State::Active) {
        return false; // We might be ready, but not consuming event yet
    }

    const bool still_active = m_context.transform_tool->on_drag();
    if (!still_active) {
        set_inactive();
    }
    return still_active;
}

void Transform_tool_drag_command::on_inactive()
{
    log_trs_tool->trace("TRS on_inactive");

    if (get_command_state() != erhe::commands::State::Inactive) {
        m_context.transform_tool->end_drag();
    }
}

Transform_tool_cancel_drag_command::Transform_tool_cancel_drag_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Transform_tool.cancel_drag"}
    , m_context{app_context}
{
}

auto Transform_tool_cancel_drag_command::try_call() -> bool
{
    // A drag_selection drag is MCP's to end (cancel_transform_drag); Escape cancels the pointer drag only.
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return false;
    }
    if (transform_tool->is_component_mode()) {
        return transform_tool->is_transform_tool_active() && transform_tool->cancel_component_edit(); // with the snap key held too
    }
    return transform_tool->is_node_pointer_drag_active() && transform_tool->cancel_node_drag();
}

Transform_tool_suspend_connector_snap_command::Transform_tool_suspend_connector_snap_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Transform_tool.suspend_connector_snap"}
    , m_context{app_context}
{
}

auto Transform_tool_suspend_connector_snap_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    static_cast<void>(input);
    if (m_context.transform_tool != nullptr) {
        m_context.transform_tool->on_connector_snap_suspend_key_edge();
    }
    // The Brush tool's kit mode connector join (step 40) follows the same key.
    if (m_context.brush_tool != nullptr) {
        m_context.brush_tool->on_connector_snap_suspend_key_edge();
    }
    // Not consumed: the key keeps its other meanings.
    return false;
}

auto Transform_tool_suspend_connector_snap_command::accepts_binding(const erhe::commands::Binding_desc& binding, std::string& out_reason) const -> bool
{
    if (binding.kind == erhe::commands::Binding_kind::key) {
        return true;
    }
    out_reason = "the connector snap suspend takes a key, whose held state the editor tracks";
    return false;
}

Create_frame_node_command::Create_frame_node_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Transform_tool.create_frame_node"}
    , m_context{app_context}
{
}

auto Create_frame_node_command::try_call() -> bool
{
    m_context.transform_tool->create_node_from_anchor();
    return true;
}

#pragma endregion Commands

Transform_tool::Transform_tool(
    const Transform_tool_config&       transform_tool_config,
    tf::Executor&                      executor,
    erhe::commands::Commands&          commands,
    erhe::imgui::Imgui_renderer&       imgui_renderer,
    erhe::imgui::Imgui_windows&        imgui_windows,
    App_context&                       app_context,
    App_message_bus&                   app_message_bus,
    Headset_view&                      headset_view,
    erhe::scene_renderer::Mesh_memory& mesh_memory,
    Tools&                             tools,
    Move_tool&                         move_tool,
    Rotate_tool&                       rotate_tool,
    Scale_tool&                        scale_tool
)
    : Tool                          {app_context, tools}
    , m_window                      {imgui_renderer, imgui_windows, "Transform", "transform", [this]() { window_imgui(); }}
    , m_drag_command                {commands, app_context}
    , m_cancel_drag_command         {commands, app_context}
    , m_suspend_connector_snap_command{commands, app_context}
    , m_drag_redirect_update_command{commands, m_drag_command}
    , m_drag_enable_command         {commands, m_drag_redirect_update_command}
    , m_create_frame_node_command   {commands, app_context}
{
    ERHE_PROFILE_FUNCTION();

    auto& settings = shared.settings;
    settings.show_translate = transform_tool_config.show_translate;
    settings.show_rotate    = transform_tool_config.show_rotate;
    settings.show_scale     = transform_tool_config.show_scale;

    static_cast<void>(executor);
    static_cast<void>(mesh_memory); // handles are debug-rendered, no meshes
    shared.visualizations = std::make_unique<Handle_visualizations>(app_context);
    shared.visualizations_ready.store(true);

    set_base_priority(c_priority);
    set_description  ("Transform");

    commands.register_command(&m_drag_command);
    commands.bind_command_to_mouse_drag(&m_drag_command, erhe::window::Mouse_button_left, true);
    // Any modifiers, so held suspend or grid snap keys do not block it; the drag's host takes its keys first
    // (Commands::on_key_event()), and it consumes the key only while it cancels.
    commands.register_command(&m_cancel_drag_command);
    commands.bind_command_to_key(&m_cancel_drag_command, erhe::window::Key_escape, erhe::commands::Button_trigger::Button_pressed);
    m_cancel_drag_command.set_host(this);
    commands.register_command(&m_suspend_connector_snap_command);
    commands.bind_command_to_key(&m_suspend_connector_snap_command, erhe::window::Key_left_shift,  erhe::commands::Button_trigger::Any);
    commands.bind_command_to_key(&m_suspend_connector_snap_command, erhe::window::Key_right_shift, erhe::commands::Button_trigger::Any);
    commands.add_bindings_changed_callback(
        [this, &commands]() {
            commands.get_effective_bindings(m_suspend_connector_snap_command, m_suspend_bindings);
        }
    );

    commands.register_command(&m_create_frame_node_command);
    commands.bind_command_to_key(&m_create_frame_node_command, erhe::window::Key_n);
    m_create_frame_node_command.set_host(this);

#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::xr::Headset*    headset  = headset_view.get_headset();
    erhe::xr::Xr_actions* xr_right = (headset != nullptr) ? headset->get_actions_right() : nullptr;
    if (xr_right != nullptr) {
        commands.bind_command_to_xr_boolean_action(&m_drag_enable_command, xr_right->trigger_click, erhe::commands::Button_trigger::Any);
        commands.bind_command_to_xr_boolean_action(&m_drag_enable_command, xr_right->a_click,       erhe::commands::Button_trigger::Any);
        commands.bind_command_to_update           (&m_drag_redirect_update_command);
    }
#else
    static_cast<void>(headset_view);
#endif

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [&](Hover_scene_view_message& message) {
            on_hover_scene_view(message);
        }
    );
    m_selection_subscription = app_message_bus.selection.subscribe(
        [&](Selection_message& message) {
            on_selection(message);
        }
    );
    m_active_scene_subscription = app_message_bus.active_scene.subscribe(
        [&](Active_scene_changed_message& message) {
            on_active_scene(message);
        }
    );
    m_active_item_subscription = app_message_bus.active_item.subscribe(
        [&](Active_item_changed_message& message) {
            on_active_item(message);
        }
    );
    m_animation_update_subscription = app_message_bus.animation_update.subscribe(
        [&](Animation_update_message& message) {
            on_animation_update(message);
        }
    );
    m_node_touched_subscription = app_message_bus.node_touched.subscribe(
        [&](Node_touched_message& message) {
            on_node_touched(message);
        }
    );
    m_render_scene_view_subscription = app_message_bus.render_scene_view.subscribe(
        [&](Render_scene_view_message& message) {
            on_render_scene_view(message);
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(message);
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(message);
        }
    );
    m_mesh_component_mode_subscription = app_message_bus.mesh_component_mode_changed.subscribe(
        [this](Mesh_component_mode_changed_message&) {
            on_component_transform_mode_changed();
        }
    );
    m_mesh_component_selection_subscription = app_message_bus.mesh_component_selection_changed.subscribe(
        [this](Mesh_component_selection_changed_message&) {
            on_mesh_component_selection_changed();
        }
    );
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message&) {
            m_frame_transform.mark_anchor_stale();
            if (m_component_transform.is_geometry_replaced() || m_frame_transform.is_geometry_replaced()) {
                // Later: the sender can hold the scene's mutex, which a cancel locks.
                m_context.imgui_windows->queue([this]() { cancel_replaced_component_edit(); });
            }
        }
    );

    m_drag_command.set_host(this);

    m_rotate_subtool = &rotate_tool;
    m_scale_subtool  = &scale_tool;

    auto record_fn = [this]() { static_cast<void>(record_transform_operation()); };
    move_tool.set_transform_shared(shared, record_fn);
    rotate_tool.set_transform_shared(shared, record_fn);
    scale_tool.set_transform_shared(shared, record_fn);
}

void Transform_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    // The pointer moved to another view (or to none): the kept hover state
    // describes a view that no longer picks, so it must not arm a drag or
    // keep a handle highlighted. The new view's next pick refills it.
    if (message.scene_view != m_hover_state_scene_view) {
        clear_hover_state();
    }
    if ((message.destroyed_scene_view != nullptr) && (message.destroyed_scene_view == m_drag_scene_view)) {
        m_drag_scene_view = nullptr;
    }
}

void Transform_tool::on_selection(Selection_message&)
{
    // In component mode the gizmo tracks the mesh component selection, not the node
    // selection; the anchor is recomputed each idle frame in update_for_view().
    if (!is_node_selection_driving()) {
        return;
    }
    update_target_nodes(nullptr);
}

void Transform_tool::on_active_scene(Active_scene_changed_message&)
{
    // Rebind the gizmo to the new active scene's selection (window-focus
    // activation changes the active scene without a selection change).
    if (!is_node_selection_driving()) {
        return;
    }
    update_target_nodes(nullptr);
    update_visibility();
}

void Transform_tool::on_active_item(Active_item_changed_message&)
{
    // The active node is the gizmo's local reference frame (see
    // update_target_nodes), so a Ctrl-click that only changes the active item
    // must re-anchor the gizmo. Same guard as on_selection(): in component mode
    // the gizmo tracks the mesh component selection instead.
    if (!is_node_selection_driving()) {
        return;
    }
    // Entries are captured at drag start (world_from_node_before) and consumed
    // by adjust(); reordering them mid-drag would apply the delta against the
    // wrong baselines.
    if ((m_active_handle != Handle::e_handle_none) || m_scripted_drag_active) {
        return;
    }
    update_target_nodes(nullptr);
}

void Transform_tool::on_animation_update(Animation_update_message&)
{
    if (!is_node_selection_driving()) {
        return;
    }
    if (m_node_edit_active) {
        return; // the edit keeps the start its record compares with
    }
    update_target_nodes(nullptr);
}

void Transform_tool::on_node_touched(Node_touched_message& message)
{
    if (!is_node_selection_driving()) {
        return;
    }
    // K9.1: this edit's own flow preview moves a dragged node and takes it back; the edit keeps its start.
    if (m_layout_preview_begun && (m_context.level_kits != nullptr) && m_context.level_kits->is_move_flow_previewing()) {
        return;
    }
    update_target_nodes(message.node);
}

void Transform_tool::on_render_scene_view(Render_scene_view_message& message)
{
    update_for_view(message.scene_view);
}

void Transform_tool::on_close_scene(Close_scene_message& message)
{
    // A drag in progress must not keep a spring or a kinematic hold on the
    // bodies of a closing scene (doc/editor/coding_rules.md "Scene-hosted references in
    // editor parts"): the physics world goes away with the scene.
    m_physics_drag.on_close_scene(static_cast<erhe::Item_host*>(message.scene_root.get()));

    // A mesh component edit of the closing scene's meshes ends without an
    // operation (doc/editor/coding_rules.md "Scene-hosted references").
    const erhe::Item_host* const item_host = static_cast<erhe::Item_host*>(message.scene_root.get());
    if (m_component_transform.references_item_host(item_host) || m_frame_transform.references_item_host(item_host)) {
        cancel_component_edit();
    }
}

void Transform_tool::on_items_removed(Items_removed_message& message)
{
    m_physics_drag.on_items_removed(*message.removed.get());
    if (m_component_transform.references_any(message.removed->lookup) || m_frame_transform.references_any(message.removed->lookup)) {
        cancel_component_edit();
    }
}

void Transform_tool::viewport_toolbar()
{
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations == nullptr) {
        return;
    }
    visualizations->viewport_toolbar();
    ImFont* const icon_font = m_context.imgui_renderer->material_design_font();
    const float   font_size = m_context.imgui_renderer->get_imgui_settings().scale_factor * m_context.imgui_renderer->get_imgui_settings().material_design_font_size;
    ImGui::SameLine();
    transform_snap_toolbar(m_context, shared.settings, icon_font, font_size);
    if (m_context.level_kits != nullptr) {
        ImGui::SameLine();
        surface_settings_toolbar_buttons(*m_context.level_kits, icon_font, font_size);
    }
}

auto Transform_tool::is_transform_tool_active() const -> bool
{
    return (m_active_tool == nullptr)
        ? false
        : m_active_tool->is_active();
}

void Transform_tool::window_imgui()
{
    auto& settings = shared.settings;
    const ImVec2 button_size{ImGui::GetContentRegionAvail().x / 2, 0.0f};

    // The note is produced by the node-selection path; in component mode the
    // gizmo is driven by the mesh component selection and the note is stale.
    if (!shared.component_mode && !m_transform_target_note.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.8f, 0.4f, 1.0f});
        ImGui::TextWrapped("%s", m_transform_target_note.c_str());
        ImGui::PopStyleColor();
    }

    {
        Property_editor& p = m_property_editor;
        p.reset();
        p.add_entry(Property_row_id::transform_coordinate_system, "Coordinate System", [this, &settings]() {
            int mode = static_cast<int>(settings.reference_mode);
            bool changed = false;
            for (int i = 0, end = IM_ARRAYSIZE(c_transform_reference_mode_strings); i < end; ++i) {
                if (i > 0) {
                    same_line_if_radio_button_fits(c_transform_reference_mode_strings[i]);
                }
                changed = ImGui::RadioButton(c_transform_reference_mode_strings[i], &mode, i) || changed;
            }
            if (changed) {
                const Transform_reference_mode new_mode = static_cast<Transform_reference_mode>(mode);
                if (settings.reference_mode != new_mode) {
                    settings.reference_mode = new_mode;
                    on_reference_settings_changed();
                }
            }
        });
        p.show_entries();
    }

    if (settings.reference_mode == Transform_reference_mode::reference) {
        // Build the picker candidate list (reused scratch, capacity retained).
        m_reference_candidates.clear();
        Scene_root* scene_root = m_context.scene_commands->get_scene_root(static_cast<erhe::scene::Node*>(nullptr));
        if (scene_root != nullptr) {
            scene_root->get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
                if (node) {
                    m_reference_candidates.push_back(node);
                }
                return true;
            });
        }
        Item_reference_options options;
        options.candidates = m_reference_candidates;
        ImGui::TextUnformatted("Reference node");
        ImGui::SameLine();
        // Reference node: drag a node from the scene tree onto the field (shows the drop-target
        // highlight), drag the field out to use the node elsewhere, pick from the list, or add it
        // to the selection to inspect it in the Properties window.
        if (
            item_reference_imgui<erhe::scene::Node>(
                m_context, "##reference_node", shared.reference_node, erhe::scene::Node::get_static_type(), options
            )
        ) {
            on_reference_settings_changed();
        }
    }

    if (settings.reference_mode == Transform_reference_mode::selection) {
        ImGui::SliderFloat("Edge normal blend", &settings.edge_normal_blend, 0.0f, 1.0f);
    }

    if (settings.reference_mode == Transform_reference_mode::selection) {
        {
            const Play_gate_scope play_gate{*m_context.operation_stack, m_context.operation_stack->get_play_hold(), "Create node from frame"};
            if (erhe::imgui::make_button("Create node from frame", erhe::imgui::Item_mode::normal, button_size)) {
                create_node_from_anchor();
            }
        }
    }

    {
        Property_editor& p = m_property_editor;
        p.reset();
        p.add_entry(Property_row_id::transform_scale_gizmo, "Scale Gizmo", [this, &settings]() {
            int  mode    = static_cast<int>(settings.scale_gizmo_mode);
            bool changed = false;
            for (int i = 0, end = IM_ARRAYSIZE(c_scale_gizmo_mode_strings); i < end; ++i) {
                if (i > 0) {
                    same_line_if_radio_button_fits(c_scale_gizmo_mode_strings[i]);
                }
                changed = ImGui::RadioButton(c_scale_gizmo_mode_strings[i], &mode, i) || changed;
            }
            if (changed && (static_cast<Scale_gizmo_mode>(mode) != settings.scale_gizmo_mode)) {
                settings.scale_gizmo_mode = static_cast<Scale_gizmo_mode>(mode);
                update_visibility();
            }
        });
        p.show_entries();
    }

    // Persistent gizmo preferences (Negative Translate Handles, Hover
    // Preview, Visible Ring Arcs Only, Active Rotate Ring Size, Rotation
    // Sector Anchoring) are edited in the Settings window's Transform Tool
    // section; they are read live each frame so edits there take effect
    // immediately.

    // ImGui::TextUnformatted(is_transform_tool_active() ? "Active" : "Inactive");

    //const bool show_translate = settings.show_translate;
    //const bool show_rotate    = settings.show_rotate;
    //const bool show_scale     = settings.show_scale;
    //ImGui::Checkbox("Translate Tool", &settings.show_translate);
    //ImGui::Checkbox("Rotate Tool",    &settings.show_rotate);
    //ImGui::Checkbox("Scale Tool",     &settings.show_scale);
    //ImGui::Checkbox("Hide Inactive",  &settings.hide_inactive);

    // if (
    //     (show_translate != settings.show_translate) ||
    //     (show_rotate    != settings.show_rotate   ) ||
    //     (show_scale     != settings.show_scale    )
    // ) {
    //     shared.visualization->update_visibility();
    // }

    transform_properties();

    // Every subtool's parameter group is shown from startup, so its
    // settings (Move tool: Bone IK, Effector Orientation) can be set
    // before the first drag. Rotate and scale have no group.
    ImGui::Separator();
    m_context.move_tool->imgui(m_property_editor);

    ImGui::Separator();

    ImGui::Text("Hover handle: %s", c_str(m_hover_handle));
    ImGui::Text("Active handle: %s", c_str(m_active_handle));

    ImGui::Separator();
}

void Transform_tool_shared::apply_reference_frame()
{
    if (settings.get_reference_mode() == Transform_reference_mode::reference) {
        const std::shared_ptr<erhe::scene::Node> node = reference_node.lock();
        if (node) {
            world_from_anchor_initial_state = node->world_from_node_transform();
            anchor_from_origin              = erhe::scene::Trs_transform{};
        }
    }
    world_from_anchor = world_from_anchor_initial_state;
}

namespace {

// The frame moved by an offset in its own space. Its rotation is kept as a quaternion: a matrix
// product would lose the quaternion's sign, which the Euler angles of the Transform window show.
[[nodiscard]] auto offset_frame(const erhe::scene::Trs_transform& frame, const glm::vec3 offset) -> erhe::scene::Trs_transform
{
    if (offset == glm::vec3{0.0f}) {
        return frame;
    }
    erhe::scene::Trs_transform result = frame;
    result.set_translation(glm::vec3{frame.get_matrix() * glm::vec4{offset, 1.0f}});
    return result;
}

} // anonymous namespace

auto Transform_tool_shared::get_world_from_origin() const -> erhe::scene::Trs_transform
{
    return component_mode ? world_from_anchor : offset_frame(world_from_anchor, anchor_from_origin.get_translation());
}

auto Transform_tool_shared::get_world_from_origin_initial_state() const -> erhe::scene::Trs_transform
{
    return component_mode ? world_from_anchor_initial_state : offset_frame(world_from_anchor_initial_state, anchor_from_origin.get_translation());
}

auto Transform_tool_shared::has_origin_offset() const -> bool
{
    return !component_mode && (anchor_from_origin.get_translation() != glm::vec3{0.0f});
}

void Transform_tool_shared::set_anchor_from_origin(const erhe::scene::Trs_transform& updated_world_from_origin)
{
    world_from_anchor = offset_frame(updated_world_from_origin, -anchor_from_origin.get_translation());
}

void Transform_tool::on_reference_settings_changed()
{
    // The mesh-component path re-derives the anchor every idle frame (see
    // update_for_view -> Mesh_component_transform::update_anchor), so only the
    // node-selection path needs an explicit refresh when the mode or reference
    // node changes.
    if (!is_node_selection_driving()) {
        return;
    }
    update_target_nodes(nullptr);
}

auto Transform_tool::resolve_transform_target(
    const std::shared_ptr<erhe::scene::Node>& node
) -> std::shared_ptr<erhe::scene::Node>
{
    // The node's own mesh only: get_mesh() also returns a child mesh.
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
    if (!mesh || !mesh->skin) {
        return node;
    }

    // Skinning ignores the mesh node's transform (glTF 2.0 Specification
    // "Joint Hierarchy": "Only the joint transforms are applied to the skinned
    // mesh; the transform of the skinned mesh node MUST be ignored"). erhe
    // implements exactly that - Joint_buffer builds world_from_bind from the
    // joint nodes and standard.vert substitutes it for world_from_node - so
    // dragging the host node would move the gizmo and leave the mesh in place.
    // Drive the skin's transform root instead: it is an ancestor of every
    // joint, so moving it moves the posed result rigidly.
    const std::shared_ptr<erhe::scene::Node> skin_root = erhe::scene::get_skin_transform_root(*mesh->skin);
    if (!skin_root) {
        return node; // no joints, or joints in disjoint trees - nothing better to offer
    }

    // Joints inside the mesh node's own subtree are the one case where the host
    // node does drive the skinned result (it transforms the joints with it), so
    // leave those alone.
    if ((skin_root == node) || skin_root->is_ancestor(node.get())) {
        return node;
    }

    return skin_root;
}

void Transform_tool::update_target_nodes(erhe::scene::Node* node_filter)
{
    // The gizmo operates on one scene at a time: the ACTIVE scene
    // (Selection::get_active_scene_root - follows selection changes and
    // viewport / hierarchy window focus). Selection in other scenes persists
    // but never feeds the gizmo, so the anchor is always an average within
    // one world space and a drag can only ever move one scene's nodes.
    static const std::vector<std::shared_ptr<erhe::Item_base>> s_no_selection{};
    const std::shared_ptr<Scene_root> active_scene_root = m_context.selection->get_active_scene_root();
    const auto& selection = active_scene_root
        ? m_context.selection->get_hosted_selection(static_cast<erhe::Item_host*>(active_scene_root.get()))
        : s_no_selection;

    vec3 cumulative_world_translation{0.0f, 0.0f, 0.0f};
    vec3 cumulative_origin_translation{0.0f, 0.0f, 0.0f};
    quat cumulative_world_rotation   {1.0f, 0.0f, 0.0f, 0.0f};
    vec3 cumulative_world_scale      {0.0f, 0.0f, 0.0f};
    std::size_t node_count{0};

    // Resolve the selection to the nodes the gizmo actually drives. This is
    // identity for everything except skinned meshes, which redirect to their
    // skin transform root (see resolve_transform_target). Duplicates must be
    // collapsed: several skinned meshes sharing one skin resolve to the same
    // root, and a drag would otherwise apply its delta once per mesh. The same
    // resolution runs on both the rebuild and the node_filter refresh path, so
    // shared.entries stays index-aligned between them.
    m_target_nodes.clear();
    m_transform_target_note.clear();
    std::size_t redirect_count{0};
    for (const auto& item : selection) {
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node) {
            continue;
        }
        std::shared_ptr<erhe::scene::Node> target = resolve_transform_target(node);
        if (!target) {
            continue;
        }
        if (target != node) {
            // A redirected gizmo sits somewhere other than the selected node,
            // which reads as a bug unless it is explained. Report the first
            // redirection (and how many more there are) in the Transform window.
            if (redirect_count == 0) {
                m_transform_target_note = fmt::format(
                    "Gizmo drives '{}': skinning ignores the transform of skinned mesh node '{}'.",
                    target->get_name(), node->get_name()
                );
            }
            ++redirect_count;
        }
        if (std::find(m_target_nodes.begin(), m_target_nodes.end(), target) != m_target_nodes.end()) {
            continue;
        }
        m_target_nodes.push_back(std::move(target));
    }
    if (redirect_count > 1) {
        m_transform_target_note += fmt::format(" (+{} more)", redirect_count - 1);
    }

    // D6 of doc/editor/active_item.md: the representative target - the local
    // reference frame (Edit_state::m_first_node), the single-entry numeric edit
    // and the IK effector - is the active node when the active node is one of
    // the targets. Rotating that target to the front of m_target_nodes gives
    // every shared.entries.front() site the active node without introducing a
    // second notion of "first". Both build paths run this, so the rebuild and
    // the node_filter refresh stay index-aligned.
    const std::shared_ptr<erhe::scene::Node> active_node = m_context.selection->get_active_item_as<erhe::scene::Node>();
    if (active_node) {
        const std::shared_ptr<erhe::scene::Node> active_target = resolve_transform_target(active_node);
        if (active_target) {
            const std::vector<std::shared_ptr<erhe::scene::Node>>::iterator i = std::find(
                m_target_nodes.begin(), m_target_nodes.end(), active_target
            );
            if ((i != m_target_nodes.end()) && (i != m_target_nodes.begin())) {
                std::rotate(m_target_nodes.begin(), i, i + 1);
            }
        }
    }

    if (node_filter == nullptr) {
        give_up_adopted_poses();
        shared.entries.clear();
    }
    std::size_t i = 0;

    // Refresh each target's world transform through its ancestor chain before
    // reading: transform setters update only the set node's own cached world
    // transform, so when an operation (an IK drag undo, an animation step)
    // changes a target's ANCESTORS, the target's cache is stale until the
    // scene's next update_node_transforms() pass - and the anchor would be
    // computed from the old position, leaving the gizmo behind.
    for (const std::shared_ptr<erhe::scene::Node>& node : m_target_nodes) {
        refresh_world_from_root(node.get());
    }

    const bool use_bounding_box_center = shared.settings.is_bbox();
    for (const std::shared_ptr<erhe::scene::Node>& node : m_target_nodes) {
        const Trs_transform& world_from_node = node->world_from_node_transform();

        // The gizmo position of this target (BBox mode): the
        // world bounding box center of its mesh, else its origin.
        glm::vec3 position = world_from_node.get_translation();
        if (use_bounding_box_center) {
            // The node's own mesh only: get_mesh() also returns a child mesh.
            const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
            if (mesh) {
                const erhe::math::Aabb aabb = mesh->get_aabb_world();
                if (aabb.is_valid_3d()) {
                    position = aabb.center();
                }
            }
        }
        cumulative_world_translation  += position;
        cumulative_origin_translation += world_from_node.get_translation();
        cumulative_world_scale       += world_from_node.get_scale();
        // Rotations do not average: the anchor orientation is one target's
        // orientation, and that target is the representative one (the active
        // node when it is among the targets, see the rotate above), so the
        // local-mode gizmo axes and the local-mode numeric edits agree on
        // which node they belong to.
        if (node_count == 0) {
            cumulative_world_rotation = world_from_node.get_rotation();
        }

        ++node_count;
        if (node_filter == nullptr) {
            Transform_entry& entry = shared.entries.emplace_back();
            capture_node_edit(node, entry);
            entry.world_from_node_before = node->world_from_node_transform();
        } else {
            // A touched ancestor moves the target too (a parent bone edited
            // while its child is selected), so its baselines are stale as well.
            if ((node.get() == node_filter) || node->is_ancestor(node_filter)) {
                Transform_entry& entry = shared.entries.at(i);
                if (!entry.has_adopted) { // an edit that adopted a pose keeps its start until it ends
                    capture_node_edit(node, entry);
                }
                entry.world_from_node_before = node->world_from_node_transform();
            }
            ++i;
        }
    }

    shared.anchor_from_origin = erhe::scene::Trs_transform{};
    if (node_count == 0) {
        shared.world_from_anchor_initial_state = erhe::scene::Trs_transform{};
        // The Transform window's numeric-edit state is rebuilt from the
        // selection each draw (transform_properties), but not when the
        // selection is empty - the stale state would keep the previous first
        // node (possibly of a closed scene) alive through its shared_ptr.
        // Drop it here, on the same selection / active-scene update that
        // emptied the entries, independent of window visibility.
        if (node_filter == nullptr) {
            m_edit_state = Edit_state{};
        }
    } else {
        const float count = static_cast<float>(node_count);
        shared.world_from_anchor_initial_state.set_trs(
            cumulative_world_translation / count,
            cumulative_world_rotation,
            cumulative_world_scale / count
        );
        // The origin frame differs from the anchor by translation only; a zero
        // scale axis cannot express the offset, so the gizmo stays at the origin.
        const vec3 anchor_scale = cumulative_world_scale / count;
        const vec3 offset       = (cumulative_origin_translation - cumulative_world_translation) / count;
        if ((offset != vec3{0.0f}) && (anchor_scale.x != 0.0f) && (anchor_scale.y != 0.0f) && (anchor_scale.z != 0.0f)) {
            shared.anchor_from_origin.set_translation((glm::conjugate(cumulative_world_rotation) * offset) / anchor_scale);
        } else if (offset != vec3{0.0f}) {
            shared.world_from_anchor_initial_state.set_translation(cumulative_origin_translation / count);
        }
    }

    // Finalize the reference frame: in Reference mode the chosen reference node
    // replaces the frame entirely; otherwise the selection-derived frame stands.
    // The same finalizer runs for node and mesh-component selections, so
    // consumers read world_from_anchor without caring which origin produced it.
    shared.apply_reference_frame();

    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        visualizations->set_anchor(shared.world_from_anchor);
    }
}

// Per-component transform channel locks (doc/plans/rigging/ik_settings.md
// section 2): masks locked LOCAL components of the node's parent-from-node
// transform back to their reference (drag-start / pre-edit) values, after a
// delta application. Rotation masking is per Euler XYZ component of the
// local rotation - approximate for large deltas, exact in the locked
// component. No-op when the node has no channel-lock flags (zero cost on
// the common path). Non-static: the MCP direct set-transform path calls
// this too, so programmatic edits cannot bypass the locks.
void enforce_channel_locks(erhe::scene::Node& node, const erhe::scene::Trs_transform& parent_from_node_before)
{
    const uint64_t locks = node.get_flag_bits() & erhe::Item_flags::lock_channel_mask;
    if (locks == 0) {
        return;
    }
    node.set_parent_from_node(apply_channel_locks(parent_from_node_before, node.authored_parent_from_node_transform(), locks));
}

void Transform_tool::adjust(const mat4& updated_world_from_anchor)
{
    using namespace erhe::utility;

    if (updated_world_from_anchor == shared.world_from_anchor_initial_state.get_matrix()) {
        restore_start_pose();
        return;
    }
    for (auto& entry : shared.entries) {
        const auto& node = entry.node;
        if (!node) {
            continue;
        }
        const bool node_lock_viewport_transform = test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform);
        if (node_lock_viewport_transform) {
            continue;
        }

        const mat4 world_from_node           = entry.world_from_node_before.get_matrix();
        const mat4 anchor_from_world         = shared.world_from_anchor_initial_state.get_inverse_matrix();
        const mat4 previous_anchor_from_node = anchor_from_world         * world_from_node;
        const mat4 updated_world_from_node   = updated_world_from_anchor * previous_anchor_from_node;
        if (m_physics_drag.drive(node.get(), updated_world_from_node)) {
            continue; // pulled through physics; the simulation writes the node
        }

        const auto& parent = node->get_parent_node();
        const mat4 parent_from_world = [&]() -> mat4 {
            if (parent) {
                return parent->node_from_world() * updated_world_from_node;
            } else {
                return updated_world_from_node;
            }
        }();
        node->set_parent_from_node(parent_from_world);
        enforce_channel_locks(*node, entry.parent_from_node_before);
    }

    shared.world_from_anchor.set(updated_world_from_anchor);
    apply_drag_connector_step();
    follow_layout_preview();
}

void Transform_tool::adjust_from_origin(const Trs_transform& updated_world_from_origin)
{
    // The anchor rides along with the origin frame at its fixed offset.
    adjust(updated_world_from_origin.get_matrix() * shared.anchor_from_origin.get_inverse_matrix());
}

void Transform_tool::adjust_translation(const glm::vec3 translation)
{
    using namespace erhe::utility;
    if (shared.component_mode) {
        apply_component_transform(
            erhe::scene::translate(shared.world_from_anchor_initial_state, translation).get_matrix()
        );
        return;
    }
    m_last_drag_translation = translation;
    // Under Solve From 'Previous Step' the pose back at the start depends on the path (R26): IK solves it.
    const bool ik_solves_from_previous_step =
        m_ik_drag.is_active() && (m_ik_drag.get_options().solve_from == Ik_solve_from::previous_step);
    if ((translation == glm::vec3{0.0f}) && !ik_solves_from_previous_step) {
        // The step's pose is the start pose exactly; the surface options snap it as any step.
        restore_start_entries();
        apply_drag_surface_step();
        apply_drag_connector_step();
        follow_layout_preview();
        update_transforms();
        return;
    }
    if (try_translate_ik(translation)) {
        return;
    }
    for (auto& entry : shared.entries) {
        auto& node = entry.node;
        if (!node) {
            continue;
        }
        const bool node_lock_viewport_transform = test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform);
        if (node_lock_viewport_transform || has_moved_ancestor_entry(*node)) {
            continue; // locked, or carried rigidly by a moved ancestor
        }

        const Trs_transform updated_world_from_node = erhe::scene::translate(entry.world_from_node_before, translation);
        if (m_physics_drag.drive(node.get(), updated_world_from_node.get_matrix())) {
            continue; // pulled through physics; the simulation writes the node
        }
        node->set_world_from_node(updated_world_from_node);
        enforce_channel_locks(*node, entry.parent_from_node_before);
    }
    shared.world_from_anchor = erhe::scene::translate(shared.world_from_anchor_initial_state, translation);
    apply_drag_surface_step();
    apply_drag_connector_step();
    follow_layout_preview();
    update_transforms();
}

void Transform_tool::apply_drag_surface_step()
{
    if (!any_surface_option(m_drag_surface)) {
        return;
    }
    Surface_options options = m_drag_surface;
    if (m_drag_surface_direction == Surface_drag_direction::camera_ray) {
        // Recomputed every step: the anchor and the camera can move during the drag.
        if (!get_camera_ray_through(shared.world_from_anchor.get_translation(), options.direction)) {
            clear_surface_found();
            return;
        }
    }
    if (is_surface_axis_drag(options.direction)) {
        clear_surface_found();
        return;
    }
    if ((options.orient == Surface_orient::on) && !m_drag_orient_half_turn.has_value()) {
        m_drag_orient_half_turn = get_drag_start_half_turn(options.direction);
    }
    static_cast<void>(snap_anchor_to_surface(options, m_drag_orient_half_turn.value_or(Orient_half_turn::off)));
}

void Transform_tool::clear_surface_found()
{
    for (Transform_entry& entry : shared.entries) {
        entry.surface_found = false;
    }
}

auto Transform_tool::get_drag_start_half_turn(const glm::vec3& step_direction) const -> Orient_half_turn
{
    const Transform_entry* const lead = get_lead_entry();
    if (lead == nullptr) {
        return Orient_half_turn::off;
    }
    // The direction through the anchor where the drag started; a camera ray that has none there takes the step's.
    glm::vec3 direction = step_direction;
    if (m_drag_surface_direction == Surface_drag_direction::camera_ray) {
        glm::vec3 start_direction{0.0f};
        if (get_camera_ray_through(shared.world_from_anchor_initial_state.get_translation(), start_direction)) {
            direction = start_direction;
        }
    }
    const Trs_transform& start = lead->world_from_node_before;
    return get_orient_half_turn(start.get_rotation(), get_orient_base_frame(start.get_scale()), direction);
}

auto Transform_tool::get_camera_ray_scene_view() const -> std::shared_ptr<Viewport_scene_view>
{
    // A scripted drag: the last hovered viewport when it shows the drag's scene, else the first viewport that does.
    if (m_context.scene_views == nullptr) {
        return {};
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return {};
    }
    std::shared_ptr<Viewport_scene_view> last = m_context.scene_views->last_scene_view();
    if (last && (last->get_scene_root() == scene_root)) {
        return last;
    }
    for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_context.scene_views->get_viewport_scene_views()) {
        if (scene_view && (scene_view->get_scene_root() == scene_root)) {
            return scene_view;
        }
    }
    return {};
}

auto Transform_tool::get_camera_ray_through(const glm::vec3& anchor, glm::vec3& out_direction) const -> bool
{
    std::shared_ptr<erhe::scene::Camera> camera;
    if (m_drag_scene_view != nullptr) {
        camera = m_drag_scene_view->get_camera();
    } else {
        const std::shared_ptr<Viewport_scene_view> scene_view = get_camera_ray_scene_view();
        if (scene_view) {
            camera = scene_view->get_camera();
        }
    }
    if (!camera) {
        return false;
    }
    const erhe::scene::Projection* const projection = camera->projection();
    const Camera_ray_projection kind =
        ((projection != nullptr) && projection->is_orthographic()) ? Camera_ray_projection::orthographic : Camera_ray_projection::perspective;
    return get_camera_ray_direction(
        kind,
        glm::vec3{camera->position_in_world()},
        -glm::vec3{camera->direction_in_world()}, // a camera looks along its -Z
        anchor,
        out_direction
    );
}

void Transform_tool::begin_connector_snap(const float distance, const Connector_snap_orientation orientation)
{
    using namespace erhe::utility;
    m_connector_snap.clear();
    m_connector_snap_orientation    = orientation;
    m_connector_snap_motion         = false;
    m_connector_snap_step_suspended = false;
    if (!(distance > 0.0f) || shared.component_mode || shared.entries.empty() || (m_context.level_kits == nullptr)) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return;
    }
    const bool timed = log_trs_tool->should_log(spdlog::level::trace);
    const std::chrono::steady_clock::time_point start_time = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    m_moved_nodes.clear();
    m_connector_roots.clear();
    for (const Transform_entry& entry : shared.entries) {
        if (!entry.node) {
            continue;
        }
        m_moved_nodes.push_back(entry.node);
        if (test_bit_set(entry.node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) || has_moved_ancestor_entry(*entry.node)) {
            continue; // not moved, or carried rigidly by a moved ancestor
        }
        if (m_physics_drag.is_spring_driven(entry.node.get())) {
            // The simulation writes a pulled body's node, so the set could not move by one offset.
            m_moved_nodes.clear();
            m_connector_roots.clear();
            return;
        }
        m_connector_roots.push_back(entry.node);
    }
    m_connector_snap.begin(*m_context.level_kits, *scene_root, m_connector_roots, m_moved_nodes, distance);
    m_moved_nodes.clear();
    m_connector_roots.clear();
    if (timed) {
        log_trs_tool->trace(
            "connector snap begin: {} moved connectors, {} target connectors: {:.3f} ms",
            m_connector_snap.get_moved_count(), m_connector_snap.get_target_count(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count()
        );
    }
}

void Transform_tool::apply_drag_connector_step()
{
    using namespace erhe::utility;
    if (!m_connector_snap.is_active()) {
        return;
    }
    // U27: a press without motion changes nothing; the suspend key holds back pointer drags only (scripted drags read no input).
    if (!m_connector_snap_motion) {
        m_connector_snap.skip_step(Kit_connector_snap_skip::before_motion);
        return;
    }
    m_connector_snap_step_suspended = !m_scripted_drag_active && is_connector_snap_suspend_held();
    if (m_connector_snap_step_suspended) {
        m_connector_snap.skip_step(Kit_connector_snap_skip::suspended);
        return;
    }
    const bool timed = log_trs_tool->should_log(spdlog::level::trace);
    const std::chrono::steady_clock::time_point start_time = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::optional<glm::vec3> offset = m_connector_snap.step(get_connector_snap_constraint(), get_connector_snap_turn());
    if (offset.has_value() && (m_connector_snap.get_state().alignment == Kit_connector_snap_alignment::aligned)) {
        const Kit_connector_snap_alignment check = check_aligned_motion(m_connector_snap.get_state().motion);
        if (check != Kit_connector_snap_alignment::aligned) {
            m_connector_snap.drop_alignment(check); // U44: the snap translates only
        }
    }
    const bool aligned = offset.has_value() && (m_connector_snap.get_state().alignment == Kit_connector_snap_alignment::aligned);
    // A snap that cannot co-locate is not a snap: a root whose locked translate channel the offset needs keeps the step unsnapped.
    if (offset.has_value() && !aligned && !can_translate_moved_roots(offset.value())) {
        m_connector_snap.reject_step();
        offset.reset();
    }
    if (timed) {
        log_trs_tool->trace(
            "connector snap step: {} moved connectors, {} target connectors, snapped {}, aligned {}: {:.4f} ms",
            m_connector_snap.get_moved_count(), m_connector_snap.get_target_count(), offset.has_value(), aligned,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count()
        );
    }
    if (aligned) {
        apply_aligned_motion(m_connector_snap.get_state().motion);
        return;
    }
    if (!offset.has_value() || (offset.value() == glm::vec3{0.0f})) {
        return;
    }
    // No root is spring-driven here: begin_connector_snap() does not start the snap for such a drag.
    for (const Transform_entry& entry : shared.entries) {
        const std::shared_ptr<erhe::scene::Node>& node = entry.node;
        if (!node || test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) || has_moved_ancestor_entry(*node)) {
            continue;
        }
        node->set_world_from_node(erhe::scene::translate(node->world_from_node_transform(), offset.value()));
        enforce_channel_locks(*node, entry.parent_from_node_before);
    }
    shared.world_from_anchor = erhe::scene::translate(shared.world_from_anchor, offset.value());
}

auto Transform_tool::get_connector_snap_turn() const -> Kit_connector_snap_turn
{
    switch (m_connector_snap_orientation) {
        case Connector_snap_orientation::off:  return Kit_connector_snap_turn{};
        case Connector_snap_orientation::full: return Kit_connector_snap_turn{.kind = Kit_connector_snap_turn_kind::full};
        case Connector_snap_orientation::rotate: {
            // U50: the lead's up axis of this step, the surface normal when the step's surface snap oriented the set.
            const Transform_entry* const lead = get_lead_entry();
            if (lead == nullptr) {
                return Kit_connector_snap_turn{.kind = Kit_connector_snap_turn_kind::full};
            }
            const Trs_transform lead_world = lead->node->world_from_node_transform();
            const glm::vec3     up         = lead_world.get_rotation() * get_orient_base_frame(lead_world.get_scale()).up_local;
            return Kit_connector_snap_turn{.kind = Kit_connector_snap_turn_kind::about_axis, .axis = glm::normalize(up)};
        }
    }
    return Kit_connector_snap_turn{};
}

auto Transform_tool::check_aligned_motion(const Kit_join_pose& motion) const -> Kit_connector_snap_alignment
{
    using namespace erhe::utility;
    constexpr float c_locked_component_tolerance = 1.0e-5f;
    constexpr float c_turn_tolerance             = 1.0e-6f;
    const glm::vec3 turn_axis{motion.rotation.x, motion.rotation.y, motion.rotation.z};
    const bool      turns = (glm::length(turn_axis) > c_turn_tolerance);
    constexpr std::array<uint64_t, 3> c_axis_locks{
        erhe::Item_flags::lock_translation_x, erhe::Item_flags::lock_translation_y, erhe::Item_flags::lock_translation_z
    };
    for (const Transform_entry& entry : shared.entries) {
        const std::shared_ptr<erhe::scene::Node>& node = entry.node;
        if (!node || test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) || has_moved_ancestor_entry(*node)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> parent = node->get_parent_node();
        const std::optional<glm::mat4> parent_from_node = moved_parent_from_node(
            motion, node->world_from_node(), parent ? parent->node_from_world() : glm::mat4{1.0f}
        );
        if (!parent_from_node.has_value()) {
            return Kit_connector_snap_alignment::shear;
        }
        const uint64_t locks = node->get_flag_bits();
        if (turns && ((locks & erhe::Item_flags::lock_rotation_mask) != 0)) {
            return Kit_connector_snap_alignment::locked;
        }
        // Channel locks hold local components: the moved local translation keeps every locked one.
        const glm::vec3 before = node->parent_from_node_transform().get_translation();
        const glm::vec3 after  = glm::vec3{parent_from_node.value()[3]};
        for (int axis = 0; axis < 3; ++axis) {
            if (((locks & c_axis_locks[axis]) != 0) && (std::abs(after[axis] - before[axis]) > c_locked_component_tolerance)) {
                return Kit_connector_snap_alignment::locked;
            }
        }
    }
    return Kit_connector_snap_alignment::aligned;
}

void Transform_tool::apply_aligned_motion(const Kit_join_pose& motion)
{
    using namespace erhe::utility;
    // check_aligned_motion() accepted every root, so each moved local transform is free of shear.
    for (const Transform_entry& entry : shared.entries) {
        const std::shared_ptr<erhe::scene::Node>& node = entry.node;
        if (!node || test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) || has_moved_ancestor_entry(*node)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> parent = node->get_parent_node();
        const std::optional<glm::mat4> parent_from_node = moved_parent_from_node(
            motion, node->world_from_node(), parent ? parent->node_from_world() : glm::mat4{1.0f}
        );
        // As a connector join writes it (D3.12): the node keeps its stored scale, a mirror included.
        node->set_parent_from_node(make_joined_local_transform(parent_from_node.value(), node->parent_from_node_transform().get_scale()));
        enforce_channel_locks(*node, entry.parent_from_node_before);
    }
    shared.world_from_anchor.set(apply_motion(motion, shared.world_from_anchor.get_matrix()));
}

auto Transform_tool::get_connector_snap_constraint() const -> Kit_connector_snap_constraint
{
    // A scripted drag has no handle, and only the Move tool's handles translate.
    if (
        (m_connector_snap_axis_mode != Connector_snap_axis_mode::stay_on_axis) ||
        (m_active_handle == Handle::e_handle_none) ||
        (m_active_tool == nullptr) ||
        (m_active_tool == m_rotate_subtool) ||
        (m_active_tool == m_scale_subtool)
    ) {
        return Kit_connector_snap_constraint{};
    }
    const unsigned int mask       = m_active_tool->get_axis_mask() & Axis_mask::xyz;
    const int          axis_count = std::popcount(mask);
    if ((axis_count != 1) && (axis_count != 2)) {
        return Kit_connector_snap_constraint{};
    }
    // The axis (one axis) or the plane normal (two axes) in the basis the Move tool drags in (global, local, reference or selection).
    const unsigned int axis_bit = (axis_count == 1) ? mask : (Axis_mask::xyz & ~mask);
    const int          column   = (axis_bit == Axis_mask::x) ? 0 : (axis_bit == Axis_mask::y) ? 1 : 2;
    return Kit_connector_snap_constraint{
        .kind      = (axis_count == 1) ? Kit_connector_snap_constraint_kind::axis : Kit_connector_snap_constraint_kind::plane,
        .direction = m_active_tool->get_basis()[column]
    };
}

auto Transform_tool::is_connector_snap_suspend_held() const -> bool
{
    const Input_state* const input_state = m_context.input_state;
    if (input_state == nullptr) {
        return false;
    }
    for (const erhe::commands::Binding_desc& binding : m_suspend_bindings) {
        if ((binding.kind != erhe::commands::Binding_kind::key) || (binding.code < 0) || (binding.code > erhe::window::Key_last)) {
            continue;
        }
        const bool modifiers_match = !binding.modifier_mask.has_value() || (binding.modifier_mask.value() == input_state->modifier_mask);
        if (input_state->key_down[binding.code] && modifiers_match) {
            return true;
        }
    }
    return false;
}

void Transform_tool::on_connector_snap_suspend_key_edge()
{
    log_trs_tool->trace("connector snap suspend key edge");
    // The pose follows the key at its edge, without waiting for the pointer; a key repeat changes nothing.
    if (
        !is_node_pointer_drag_active() || !m_connector_snap.is_active() || !m_connector_snap_motion ||
        (is_connector_snap_suspend_held() == m_connector_snap_step_suspended)
    ) {
        return;
    }
    if ((m_active_tool == m_rotate_subtool) || (m_active_tool == m_scale_subtool)) {
        // The subtool evaluates its step again from the unchanged pointer: the same unsnapped pose.
        if (m_drag_scene_view != nullptr) {
            evaluate_handles_for(*m_drag_scene_view);
            static_cast<void>(m_active_tool->update(m_drag_scene_view));
        }
        return;
    }
    adjust_translation(m_last_drag_translation);
}

void Transform_tool::note_translate_drag_motion(const glm::vec3& motion)
{
    if (motion != glm::vec3{0.0f}) {
        m_connector_snap_motion = true;
    }
}

void Transform_tool::note_node_drag_motion()
{
    m_connector_snap_motion = true;
}

namespace {

// Channel locks hold local components, so a world offset is taken into the parent's space.
[[nodiscard]] auto is_translation_locked_against(const erhe::scene::Node& node, const glm::vec3& offset) -> bool
{
    constexpr float c_locked_component_tolerance = 1.0e-5f;
    constexpr std::array<uint64_t, 3> c_axis_locks{
        erhe::Item_flags::lock_translation_x, erhe::Item_flags::lock_translation_y, erhe::Item_flags::lock_translation_z
    };
    const uint64_t locks = node.get_flag_bits() & erhe::Item_flags::lock_translation_mask;
    if (locks == 0) {
        return false;
    }
    const std::shared_ptr<erhe::scene::Node> parent = node.get_parent_node();
    const glm::vec3 local_offset = parent ? glm::vec3{parent->node_from_world() * glm::vec4{offset, 0.0f}} : offset;
    for (int axis = 0; axis < 3; ++axis) {
        if (((locks & c_axis_locks[axis]) != 0) && (std::abs(local_offset[axis]) > c_locked_component_tolerance)) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto Transform_tool::can_translate_moved_roots(const glm::vec3& offset) const -> bool
{
    using namespace erhe::utility;
    for (const Transform_entry& entry : shared.entries) {
        const std::shared_ptr<erhe::scene::Node>& node = entry.node;
        if (!node || test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) || has_moved_ancestor_entry(*node)) {
            continue;
        }
        if (is_translation_locked_against(*node, offset)) {
            return false;
        }
    }
    return true;
}

auto Transform_tool::snap_to_connectors(const float distance, const Connector_snap_orientation orientation, const Surface_orient orient) -> bool
{
    begin_connector_snap(distance, get_effective_orientation(orientation, orient));
    m_connector_snap_motion = true; // the call's edits are its motion
    apply_drag_connector_step();
    const bool snapped = m_connector_snap.get_state().snapped;
    m_connector_snap.end();
    if (snapped) {
        update_transforms();
    }
    return snapped;
}

auto Transform_tool::get_connector_snap() const -> const Kit_connector_drag_snap&
{
    return m_connector_snap;
}

void Transform_tool::follow_layout_preview()
{
    if (m_context.level_kits == nullptr) {
        return;
    }
    // Begun at the first step of an edit, ended where the edit records (record_transform_operation()).
    if (!m_layout_preview_begun) {
        m_layout_preview_begun = true;
        const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
        if (!scene_root) {
            return;
        }
        m_moved_nodes.clear();
        for (const Transform_entry& entry : shared.entries) {
            m_moved_nodes.push_back(entry.node);
        }
        m_context.level_kits->begin_layout_move_preview(*scene_root, m_moved_nodes);
        m_moved_nodes.clear();
    }
    // K9.1: the step's snap pair is a new connection of the previewed flow, as the release's (record_transform_operation()).
    const Kit_connector_snap_state& snap_state = m_connector_snap.get_state();
    const Kit_snap_pair* snap = nullptr;
    if (snap_state.snapped) {
        m_preview_snap.piece            = snap_state.piece.lock();
        m_preview_snap.connector        = snap_state.connector;
        m_preview_snap.target           = snap_state.target.lock();
        m_preview_snap.target_connector = snap_state.target_connector;
        snap = &m_preview_snap;
    }
    static_cast<void>(m_context.level_kits->step_layout_preview(snap));
    // The preview keeps its own copy of the pair: the tool holds no node between steps.
    m_preview_snap.piece.reset();
    m_preview_snap.target.reset();
}

void Transform_tool::end_layout_preview()
{
    if (!m_layout_preview_begun) {
        return;
    }
    // Still begun while the preview's run is taken back (on_node_touched()).
    if (m_context.level_kits != nullptr) {
        m_context.level_kits->end_layout_preview();
    }
    m_layout_preview_begun = false;
}

auto Transform_tool::has_moved_ancestor_entry(const erhe::scene::Node& node) const -> bool
{
    for (const Transform_entry& other : shared.entries) {
        if (
            other.node &&
            (other.node.get() != &node) &&
            !erhe::utility::test_bit_set(other.node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) &&
            node.is_ancestor(other.node.get())
        ) {
            return true;
        }
    }
    return false;
}

auto Transform_tool::is_surface_axis_drag(const glm::vec3& direction) const -> bool
{
    // A scripted drag has no handle constraint.
    if ((m_active_handle == Handle::e_handle_none) || (m_active_tool == nullptr)) {
        return false;
    }
    const unsigned int mask = m_active_tool->get_axis_mask() & Axis_mask::xyz;
    if (std::popcount(mask) != 1) {
        return false;
    }
    const int       axis   = (mask == Axis_mask::x) ? 0 : (mask == Axis_mask::y) ? 1 : 2;
    const glm::mat3 basis  = m_active_tool->get_basis();
    return is_axis_along_direction(basis[axis], direction);
}

void Transform_tool::gather_surface_excluded()
{
    m_surface_excluded.clear();
    for (const Transform_entry& entry : shared.entries) {
        if (!entry.node) {
            continue;
        }
        static_cast<void>(
            entry.node->for_each_const<erhe::scene::Mesh>(
                [this](const erhe::scene::Mesh& mesh) -> bool {
                    m_surface_excluded.push_back(&mesh);
                    return true;
                }
            )
        );
    }
}

auto Transform_tool::is_surface_moved_root(const Transform_entry& entry) const -> bool
{
    const erhe::scene::Node* const node = entry.node.get();
    return
        (node != nullptr) &&
        !erhe::utility::test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) &&
        !m_physics_drag.is_spring_driven(node) &&
        !has_moved_ancestor_entry(*node); // a node below a moved one rides rigidly with it
}

auto Transform_tool::get_lead_entry() const -> const Transform_entry*
{
    for (const Transform_entry& entry : shared.entries) {
        if (is_surface_moved_root(entry)) {
            return &entry;
        }
    }
    return nullptr;
}

auto Transform_tool::find_lead_face_rest(erhe::raytrace::IScene& committed_rt_scene, const glm::vec3& anchor, const Surface_options& options) const -> Point_surface
{
    // U60 leading_face: the lead (the first moved root, as orient's lead) rests by the meshes of its whole subtree, their
    // bounds in its own frame, as a placed piece rests; the anchor (and the set) moves by its displacement.
    const Transform_entry* const lead = get_lead_entry();
    if (lead == nullptr) {
        return Point_surface{};
    }
    const erhe::scene::Node& root      = *lead->node;
    const Trs_transform      world     = root.world_from_node_transform();
    erhe::math::Aabb         subtree_bounds{};
    static_cast<void>(
        root.for_each_const<erhe::scene::Mesh>(
            [&subtree_bounds, &root](const erhe::scene::Mesh& mesh) -> bool {
                const erhe::math::Aabb mesh_bounds = mesh_local_bounds(mesh);
                if (!mesh_bounds.is_valid_3d()) {
                    return true;
                }
                // From the local transforms: a step writes the moved roots' world matrices, not their descendants'.
                glm::mat4 root_from_mesh{1.0f};
                for (const erhe::scene::Node* i = &mesh; (i != nullptr) && (i != &root); i = i->get_parent_node().get()) {
                    root_from_mesh = i->parent_from_node() * root_from_mesh;
                }
                for (int corner = 0; corner < 8; ++corner) {
                    const glm::vec3 local{
                        ((corner & 1) != 0) ? mesh_bounds.max.x : mesh_bounds.min.x,
                        ((corner & 2) != 0) ? mesh_bounds.max.y : mesh_bounds.min.y,
                        ((corner & 4) != 0) ? mesh_bounds.max.z : mesh_bounds.min.z
                    };
                    subtree_bounds.include(glm::vec3{root_from_mesh * glm::vec4{local, 1.0f}});
                }
                return true;
            }
        )
    );
    if (!subtree_bounds.is_valid_3d()) {
        return Point_surface{};
    }
    const Surface_placement placement = find_surface_placement(
        committed_rt_scene,
        subtree_bounds,
        Surface_pose{.position = world.get_translation(), .rotation = world.get_rotation(), .scale = world.get_scale()},
        options,
        m_surface_excluded
    );
    if (!placement.surface_found) {
        return Point_surface{};
    }
    // A lead at rest keeps the anchor bit for bit.
    const glm::vec3 displacement = placement.pose.position - glm::vec3{world.get_translation()};
    return Point_surface{
        .found    = true,
        .position = (displacement == glm::vec3{0.0f}) ? anchor : (anchor + displacement),
        .normal   = -options.direction,
        .distance = placement.distance
    };
}

auto Transform_tool::snap_anchor_to_surface(const Surface_options& options, const Orient_half_turn half_turn) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    clear_surface_found();
    m_surface_snapped_options.reset();
    if (!any_surface_option(options) || shared.component_mode || shared.entries.empty()) {
        return 0;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return 0;
    }
    // Moved meshes (and what moves with them) are no surface; a set without a mesh (lights, cameras) is not snapped.
    gather_surface_excluded();
    const Transform_entry* const lead = get_lead_entry();
    if (m_surface_excluded.empty() || (lead == nullptr)) {
        return 0;
    }
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    erhe::raytrace::IScene& rt_scene = scene_root->get_raytrace_scene();
    rt_scene.commit();

    const glm::vec3     anchor = shared.world_from_anchor.get_translation();
    const Point_surface rest   = (options.rest == Surface_snap_rest::leading_face) && (options.orient != Surface_orient::on)
        ? find_lead_face_rest(rt_scene, anchor, options)
        : find_point_surface(rt_scene, anchor, options, m_surface_excluded);
    const glm::quat     identity{1.0f, 0.0f, 0.0f, 0.0f};
    glm::quat           turn = identity;
    if (rest.found && (options.orient == Surface_orient::on)) {
        // The lead's up axis (local +Y, the scale's sign folded in) takes the normal; the set turns rigidly about the anchor.
        const Trs_transform lead_world = lead->node->world_from_node_transform();
        turn = get_orient_turn(lead_world.get_rotation(), get_orient_base_frame(lead_world.get_scale()), half_turn, rest.normal);
    }
    // Without a turn the set moves by the displacement itself, so a rested set keeps its transforms bit for bit.
    const auto get_rested = [&](const Trs_transform& world) -> Trs_transform {
        Trs_transform rested = world;
        if (turn == identity) {
            rested.set_translation(glm::vec3{world.get_translation()} + (rest.position - anchor));
        } else {
            rested.set_translation_and_rotation(
                rest.position + (turn * (glm::vec3{world.get_translation()} - anchor)),
                glm::normalize(turn * world.get_rotation())
            );
        }
        return rested;
    };
    // A rest that a moved root's channel locks would refuse leaves the step as the tool computed it, the gizmo with it.
    bool blocked = !rest.found;
    for (const Transform_entry& entry : shared.entries) {
        if (blocked) {
            break;
        }
        if (!is_surface_moved_root(entry)) {
            continue;
        }
        const erhe::scene::Node& node  = *entry.node;
        const Trs_transform      world = node.world_from_node_transform();
        const uint64_t           rotation_locks = node.get_flag_bits() & erhe::Item_flags::lock_rotation_mask;
        blocked =
            is_translation_locked_against(node, glm::vec3{get_rested(world).get_translation()} - glm::vec3{world.get_translation()}) ||
            ((turn != identity) && (rotation_locks != 0));
    }
    std::size_t moved_count = 0;
    if (!blocked) {
        for (Transform_entry& entry : shared.entries) {
            if (!is_surface_moved_root(entry)) {
                continue;
            }
            erhe::scene::Node&  node    = *entry.node;
            const Trs_transform world   = node.world_from_node_transform();
            const Trs_transform rested  = get_rested(world);
            // A set already at rest keeps its transforms: the world-to-parent round trip is not exact.
            if ((rested.get_translation() != world.get_translation()) || (rested.get_rotation() != world.get_rotation())) {
                node.set_world_from_node(rested);
                enforce_channel_locks(node, entry.parent_from_node_before);
            }
            entry.surface_found = true;
            ++moved_count;
        }
        m_surface_snapped_options = options;
        // The anchor turns with the set: Local-mode handle axes and the BBox origin indicator follow.
        if (turn == identity) {
            shared.world_from_anchor.set_translation(rest.position);
        } else {
            shared.world_from_anchor.set_translation_and_rotation(rest.position, glm::normalize(turn * shared.world_from_anchor.get_rotation()));
        }
    }
    log_trs_tool->trace(
        "surface step: {} entries, {} snapped{}: {:.3f} ms", shared.entries.size(), moved_count, (rest.found && blocked) ? " (refused by channel locks)" : "",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count()
    );
    return moved_count;
}

auto Transform_tool::snap_to_surface(const Surface_options& options) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    for (Transform_entry& entry : shared.entries) {
        entry.surface_found = false;
    }
    m_surface_snapped_options.reset();
    if (!any_surface_option(options) || shared.component_mode || shared.entries.empty()) {
        return 0;
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (!scene_root) {
        return 0;
    }
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();

    // Moved meshes (and what moves with them) are no surface for each other.
    gather_surface_excluded();
    erhe::raytrace::IScene& rt_scene = scene_root->get_raytrace_scene();
    rt_scene.commit();

    m_surface_deltas.clear();
    m_surface_deltas.resize(shared.entries.size(), glm::vec3{0.0f});
    std::size_t found_count = 0;
    for (std::size_t i = 0, end = shared.entries.size(); i < end; ++i) {
        Transform_entry& entry = shared.entries[i];
        erhe::scene::Node* const node = entry.node.get();
        if (
            (node == nullptr) ||
            !erhe::utility::test_all_rhs_bits_set(node->get_type(), erhe::scene::Mesh::get_static_type()) ||
            erhe::utility::test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform) ||
            m_physics_drag.is_spring_driven(node) ||
            has_moved_ancestor_entry(*node) // moves rigidly with its ancestor
        ) {
            continue;
        }
        const erhe::scene::Mesh&   mesh  = static_cast<const erhe::scene::Mesh&>(*node);
        const Trs_transform        world = node->world_from_node_transform();
        const Surface_placement    placement = find_surface_placement(
            rt_scene,
            mesh_local_bounds(mesh),
            Surface_pose{.position = world.get_translation(), .rotation = world.get_rotation(), .scale = world.get_scale()},
            options,
            m_surface_excluded
        );
        if (!placement.surface_found) {
            continue;
        }
        // A piece already at rest keeps its transform: the world-to-parent round trip is not exact.
        const bool at_rest =
            (placement.pose.position == glm::vec3{world.get_translation()}) &&
            (placement.pose.rotation == world.get_rotation());
        if (!at_rest) {
            Trs_transform rested = world;
            rested.set_translation_and_rotation(placement.pose.position, placement.pose.rotation);
            node->set_world_from_node(rested);
            enforce_channel_locks(*node, entry.parent_from_node_before);
        }
        m_surface_deltas[i] = glm::vec3{node->world_from_node_transform().get_translation()} - glm::vec3{world.get_translation()};
        entry.surface_found = true;
        ++found_count;
    }
    log_trs_tool->trace(
        "surface step: {} entries, {} snapped: {:.3f} ms", shared.entries.size(), found_count,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count()
    );
    if (found_count == 0) {
        return 0;
    }
    m_surface_snapped_options = options;

    // The anchor is an average over the entries: it moves by their average move, an entry below a
    // rested one moving with it.
    glm::vec3 delta_sum{0.0f};
    for (std::size_t i = 0, end = shared.entries.size(); i < end; ++i) {
        const Transform_entry& entry = shared.entries[i];
        if (entry.surface_found || !entry.node) {
            delta_sum += m_surface_deltas[i];
            continue;
        }
        for (std::size_t j = 0; j < end; ++j) {
            const Transform_entry& other = shared.entries[j];
            if (other.surface_found && entry.node->is_ancestor(other.node.get())) {
                delta_sum += m_surface_deltas[j];
                break;
            }
        }
    }
    shared.world_from_anchor.set_translation(
        glm::vec3{shared.world_from_anchor.get_translation()} + (delta_sum / static_cast<float>(shared.entries.size()))
    );
    return found_count;
}

auto Transform_tool::try_translate_ik(const glm::vec3 translation) -> bool
{
    // IK applies only to an interactive translate drag (m_active_tool is set
    // for the duration of a subtool drag, pointer or scripted; numeric edits
    // never set it), with
    // the setting on and exactly one selected node - a bone with a valid
    // ancestor chain. Everything else falls through to plain FK translation.
    if ((m_active_tool == nullptr) || !shared.settings.translate_ik_enable) {
        return false;
    }
    // A bone pulled through physics is moved by the simulation, not by IK.
    if (!shared.entries.empty() && m_physics_drag.is_spring_driven(shared.entries.front().node.get())) {
        return false;
    }
    if (!m_ik_drag_attempted) {
        // Chain discovery once per drag gesture, on the first update, while
        // every node still sits at its drag-start transform.
        m_ik_drag_attempted = true;
        if (shared.entries.size() == 1) {
            const std::shared_ptr<erhe::scene::Node>& effector = shared.entries.front().node;
            const bool effector_locked =
                effector &&
                erhe::utility::test_bit_set(effector->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform);
            if (effector && !effector_locked && m_ik_drag.begin(effector, shared.settings.ik_drag_options)) {
                // Append the ancestor joints and, under Pin Chain End, the
                // lower chain's joints below the effector, so
                // record_transform_operation() (undo, autokey) covers every
                // node the solve changes (ik_drag_options.md R24). The
                // effector is entries[0] already.
                const std::vector<std::shared_ptr<erhe::scene::Node>>& upper_joints = m_ik_drag.get_upper_joints();
                const std::vector<std::shared_ptr<erhe::scene::Node>>& lower_joints = m_ik_drag.get_lower_joints();
                const auto append_joint_entry = [this](const std::shared_ptr<erhe::scene::Node>& joint) {
                    Transform_entry& entry = shared.entries.emplace_back();
                    capture_node_edit(joint, entry);
                    entry.world_from_node_before = joint->world_from_node_transform();
                };
                for (std::size_t i = 0; i + 1 < upper_joints.size(); ++i) {
                    append_joint_entry(upper_joints[i]);
                }
                for (std::size_t i = 1; i < lower_joints.size(); ++i) {
                    append_joint_entry(lower_joints[i]);
                }
                m_ik_entries_appended = shared.entries.size() > 1;
                begin_node_edit(); // the joints are edited from here on
            }
        }
    }
    if (!m_ik_drag.is_active()) {
        return false;
    }

    // The target is absolute: the effector's drag-start position plus the
    // drag delta. The anchor mirrors the FK path, so the gizmo follows the
    // drag target even when the target is out of the chain's reach and the
    // effector rests at the closest reachable point.
    const glm::vec3 target = glm::vec3{shared.entries.front().world_from_node_before.get_translation()} + translation;
    m_ik_drag.apply(target);
    shared.world_from_anchor = erhe::scene::translate(shared.world_from_anchor_initial_state, translation);
    update_transforms();
    return true;
}

void Transform_tool::adjust_rotation(const vec3 center_of_rotation, const quat rotation)
{
    using namespace erhe::utility;
    if (shared.component_mode) {
        const mat4 translate   = erhe::math::create_translation<float>(vec3{-center_of_rotation});
        const mat4 untranslate = erhe::math::create_translation<float>(vec3{ center_of_rotation});
        apply_component_transform(
            untranslate * mat4_cast(rotation) * translate * shared.world_from_anchor_initial_state.get_matrix()
        );
        return;
    }
    if (rotation == glm::identity<glm::quat>()) {
        restore_start_pose();
        return;
    }
    if (shared.settings.is_local() && shared.entries.size() == 1) {
        for (auto& entry : shared.entries) {
            auto& node = entry.node;
            if (!node) {
                continue;
            }
            const bool node_lock_viewport_transform = test_all_rhs_bits_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform);
            if (node_lock_viewport_transform) {
                continue;
            }

            const Trs_transform updated_world_from_node = erhe::scene::rotate(entry.world_from_node_before, rotation);
            if (m_physics_drag.drive(node.get(), updated_world_from_node.get_matrix())) {
                continue; // pulled through physics; the simulation writes the node
            }
            node->set_world_from_node(updated_world_from_node);
            enforce_channel_locks(*node, entry.parent_from_node_before);
        }
        shared.world_from_anchor = erhe::scene::rotate(shared.world_from_anchor_initial_state, rotation);
        apply_drag_connector_step();
        follow_layout_preview();
    } else {
        const mat4 translate   = erhe::math::create_translation<float>(vec3{-center_of_rotation});
        const mat4 untranslate = erhe::math::create_translation<float>(vec3{ center_of_rotation});
        adjust(
            untranslate * mat4_cast(rotation) * translate * shared.world_from_anchor_initial_state.get_matrix()
        );
    }
    update_transforms();
}

void Transform_tool::adjust_scale(const vec3 center_of_scale, const vec3 scale)
{
    using namespace erhe::utility;
    if (shared.component_mode) {
        const mat4 translate   = erhe::math::create_translation<float>(vec3{-center_of_scale});
        const mat4 untranslate = erhe::math::create_translation<float>(vec3{ center_of_scale});
        apply_component_transform(
            untranslate * glm::scale(mat4{1.0f}, scale) * translate * shared.world_from_anchor_initial_state.get_matrix()
        );
        return;
    }
    if (scale == glm::vec3{1.0f}) {
        restore_start_pose();
        return;
    }
    if (shared.settings.is_local() && shared.entries.size() == 1) {
        for (auto& entry : shared.entries) {
            auto& node = entry.node;
            if (!node) {
                continue;
            }
            const bool node_lock_viewport_transform = test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform);
            if (node_lock_viewport_transform) {
                continue;
            }

            node->set_world_from_node(erhe::scene::scale(entry.world_from_node_before, scale));
            enforce_channel_locks(*node, entry.parent_from_node_before);
        }
        shared.world_from_anchor = erhe::scene::scale(shared.world_from_anchor_initial_state, scale);
        apply_drag_connector_step();
        follow_layout_preview();
    } else {
        const mat4 translate   = erhe::math::create_translation<float>(vec3{-center_of_scale});
        const mat4 untranslate = erhe::math::create_translation<float>(vec3{ center_of_scale});
        adjust(
            untranslate * glm::scale(mat4{1.0f}, scale) * translate * shared.world_from_anchor_initial_state.get_matrix()
        );
    }
    update_transforms();
}

void Transform_tool::apply_translation_edit(const glm::vec3 translation, const bool local)
{
    if (m_context.operation_stack->refuse_gesture("Transform")) { // numeric fields change nothing while a scene plays or a save runs
        return;
    }
    if (is_frame_rotation_gizmo()) {
        return; // a frame has a rotation only
    }
    if (shared.component_mode) {
        if (!is_component_edit_active()) {
            begin_component_edit(Component_edit_origin::value);
        }
        Trs_transform updated_world_from_anchor = shared.world_from_anchor_initial_state;
        updated_world_from_anchor.set_translation(translation);
        apply_component_transform(updated_world_from_anchor.get_matrix());
        return;
    }
    begin_node_edit();
    if (shared.entries.empty()) {
        return;
    }
    if (!local || (shared.entries.size() > 1)) {
        adjust_translation(translation - shared.get_world_from_origin_initial_state().get_translation());
        return;
    }
    // In local mode the edited value is in parent space; apply it directly
    // to parent_from_node instead of treating it as a world space value.
    Transform_entry& entry = shared.entries.front();
    if (!entry.node) {
        return;
    }
    if (translation == entry.parent_from_node_before.get_translation()) {
        restore_start_pose();
        return;
    }
    Trs_transform parent_from_node = entry.parent_from_node_before;
    parent_from_node.set_translation(translation);
    entry.node->set_parent_from_node(parent_from_node);
    enforce_channel_locks(*entry.node, entry.parent_from_node_before);
    shared.set_anchor_from_origin(entry.node->world_from_node_transform());
    follow_layout_preview();
    update_transforms();
}

void Transform_tool::apply_rotation_edit(const glm::quat rotation, const bool local)
{
    if (m_context.operation_stack->refuse_gesture("Transform")) { // numeric fields change nothing while a scene plays or a save runs
        return;
    }
    if (shared.component_mode) {
        if (!is_component_edit_active()) {
            begin_component_edit(Component_edit_origin::value);
        }
        Trs_transform updated_world_from_anchor = shared.world_from_anchor_initial_state;
        updated_world_from_anchor.set_rotation(rotation);
        apply_component_transform(updated_world_from_anchor.get_matrix());
        return;
    }
    begin_node_edit();
    if (shared.entries.empty()) {
        return;
    }
    if (!local || (shared.entries.size() > 1)) {
        for (auto& entry : shared.entries) {
            auto& node = entry.node;
            if (!node) {
                return;
            }
            if (rotation == entry.world_from_node_before.get_rotation()) {
                node->restore_local_transform(entry.parent_from_node_before, entry.xform_op_stack_before);
                continue;
            }
            Trs_transform world_from_node = entry.world_from_node_before;
            world_from_node.set_rotation(rotation);
            node->set_world_from_node(world_from_node);
            enforce_channel_locks(*node, entry.parent_from_node_before);
        }
        // Each node turns about its own origin, so the origin frame stays put.
        Trs_transform world_from_origin = shared.get_world_from_origin_initial_state();
        world_from_origin.set_rotation(rotation);
        shared.set_anchor_from_origin(world_from_origin);
    } else {
        for (auto& entry : shared.entries) {
            auto& node = entry.node;
            if (!node) {
                return;
            }
            if (rotation == entry.parent_from_node_before.get_rotation()) {
                node->restore_local_transform(entry.parent_from_node_before, entry.xform_op_stack_before);
            } else {
                Trs_transform parent_from_node = entry.parent_from_node_before;
                parent_from_node.set_rotation(rotation);
                node->set_parent_from_node(parent_from_node);
                enforce_channel_locks(*node, entry.parent_from_node_before);
            }
            shared.set_anchor_from_origin(node->world_from_node_transform());
        }
    }
    follow_layout_preview();
    update_transforms();
}

void Transform_tool::apply_scale_edit(const glm::vec3 scale, const bool local)
{
    if (m_context.operation_stack->refuse_gesture("Transform")) { // numeric fields change nothing while a scene plays or a save runs
        return;
    }
    if (is_frame_rotation_gizmo()) {
        return; // a frame has a rotation only
    }
    if (shared.component_mode) {
        if (!is_component_edit_active()) {
            begin_component_edit(Component_edit_origin::value);
        }
        Trs_transform updated_world_from_anchor = shared.world_from_anchor_initial_state;
        updated_world_from_anchor.set_scale(scale);
        apply_component_transform(updated_world_from_anchor.get_matrix());
        return;
    }
    begin_node_edit();
    if (shared.entries.empty()) {
        return;
    }
    if (!local || (shared.entries.size() > 1)) {
        Trs_transform updated_world_from_origin = shared.get_world_from_origin_initial_state();
        if (scale == updated_world_from_origin.get_scale()) {
            restore_start_pose();
            return;
        }
        updated_world_from_origin.set_scale(scale);
        adjust_from_origin(updated_world_from_origin);
        return;
    }
    // In local mode the edited value is in parent space; apply it directly
    // to parent_from_node instead of treating it as a world space value.
    Transform_entry& entry = shared.entries.front();
    if (!entry.node) {
        return;
    }
    if (scale == entry.parent_from_node_before.get_scale()) {
        restore_start_pose();
        return;
    }
    Trs_transform parent_from_node = entry.parent_from_node_before;
    parent_from_node.set_scale(scale);
    entry.node->set_parent_from_node(parent_from_node);
    enforce_channel_locks(*entry.node, entry.parent_from_node_before);
    shared.set_anchor_from_origin(entry.node->world_from_node_transform());
    follow_layout_preview();
    update_transforms();
}

void Transform_tool::apply_skew_edit(const glm::vec3 skew, const bool local)
{
    if (m_context.operation_stack->refuse_gesture("Transform")) { // numeric fields change nothing while a scene plays or a save runs
        return;
    }
    if (is_frame_rotation_gizmo()) {
        return; // a frame has a rotation only
    }
    if (shared.component_mode) {
        if (!is_component_edit_active()) {
            begin_component_edit(Component_edit_origin::value);
        }
        Trs_transform updated_world_from_anchor = shared.world_from_anchor_initial_state;
        updated_world_from_anchor.set_skew(skew);
        apply_component_transform(updated_world_from_anchor.get_matrix());
        return;
    }
    begin_node_edit();
    if (shared.entries.empty()) {
        return;
    }
    if (!local || (shared.entries.size() > 1)) {
        Trs_transform updated_world_from_origin = shared.get_world_from_origin_initial_state();
        if (skew == updated_world_from_origin.get_skew()) {
            restore_start_pose();
            return;
        }
        updated_world_from_origin.set_skew(skew);
        adjust_from_origin(updated_world_from_origin);
        return;
    }
    // In local mode the edited value is in parent space; apply it directly
    // to parent_from_node instead of treating it as a world space value.
    Transform_entry& entry = shared.entries.front();
    if (!entry.node) {
        return;
    }
    if (skew == entry.parent_from_node_before.get_skew()) {
        restore_start_pose();
        return;
    }
    Trs_transform parent_from_node = entry.parent_from_node_before;
    parent_from_node.set_skew(skew);
    entry.node->set_parent_from_node(parent_from_node);
    shared.set_anchor_from_origin(entry.node->world_from_node_transform());
    follow_layout_preview();
    update_transforms();
}

auto Transform_tool::get_analytic_hover_name() const -> const std::string&
{
    static const std::string name{"Transform gizmo"};
    return name;
}

auto Transform_tool::pick_analytic_hover(
    Scene_view&     scene_view,
    const glm::vec3 ray_origin,
    const glm::vec3 ray_direction
) -> std::optional<Hover_entry>
{
    update_hover(scene_view, ray_origin, ray_direction);

    // During a drag the gizmo owns the pointer in the view the drag runs in,
    // whether or not the ray still meets the dragged handle's pick shape.
    // Report the grab point as carried by the anchor's motion so far,
    // projected onto the ray so the entry lies on it like every other hit.
    if ((m_active_handle != Handle::e_handle_none) && (m_drag_scene_view == &scene_view)) {
        const glm::vec3 grab_point_initial = shared.get_initial_drag_position_in_world();
        const glm::mat4 anchor_motion      = shared.world_from_anchor.get_matrix() * shared.world_from_anchor_initial_state.get_inverse_matrix();
        const glm::vec3 grab_point         = glm::vec3{anchor_motion * glm::vec4{grab_point_initial, 1.0f}};
        const float     t                  = std::max(0.0f, glm::dot(grab_point - ray_origin, ray_direction));
        return Hover_entry{
            .valid    = true,
            .position = ray_origin + (t * ray_direction),
            .normal   = -ray_direction
        };
    }

    if (m_hover_handle == Handle::e_handle_none) {
        return std::nullopt;
    }
    return Hover_entry{
        .valid          = true,
        .position       = m_box_face_hover_active ? m_box_face_hover_position : m_pick_position,
        .normal         = -ray_direction,
        .front_distance = m_box_face_hover_active ? std::nullopt : std::optional<float>{m_pick_front_t}
    };
}

auto Transform_tool::is_analytic_drag_held(const Scene_view& scene_view) const -> bool
{
    return (m_active_handle != Handle::e_handle_none) && (m_drag_scene_view == &scene_view);
}

void Transform_tool::clear_analytic_hover(Scene_view& scene_view)
{
    if (m_hover_state_scene_view == &scene_view) {
        clear_hover_state();
    }
}

auto Transform_tool::yield_area_hover(Scene_view& scene_view) -> bool
{
    if (m_active_handle != Handle::e_handle_none) {
        return false;
    }
    if ((m_hover_state_scene_view != &scene_view) || (m_hover_handle == Handle::e_handle_none)) {
        return true;
    }
    if (!is_hover_in_sphere() && !m_box_face_hover_active) {
        return false;
    }
    clear_hover_state();
    return true;
}

void Transform_tool::debug_set_hover_handle(const Handle handle)
{
    m_hover_handle = handle;
}

void Transform_tool::clear_hover_state()
{
    m_hover_state_scene_view = nullptr;
    m_hover_handle           = Handle::e_handle_none;
    m_box_face_hover_active  = false;
    m_pick_active            = false;
    m_hover_tool             = nullptr;
    m_drag_ray_stop.reset();
    m_ray_sphere_entry.reset();
    m_ray_sphere_exit.reset();
    m_ray_sphere_plane_crossing.reset();
}

void Transform_tool::update_hover(Scene_view& scene_view, const glm::vec3 ray_origin, const glm::vec3 ray_direction)
{
    // The gizmo targets the active scene only: in views of other scenes the
    // handles are hidden and must not arm.
    if (!is_scene_view_of_active_scene(&scene_view)) {
        clear_hover_state();
        m_hover_state_scene_view = &scene_view;
        return;
    }

    // m_hover_handle keeps the previous pick until the end: pick() reads it
    // back through get_hover_handle() for its hover-driven handle exemptions.
    m_hover_state_scene_view = &scene_view;
    m_box_face_hover_active  = false;
    m_pick_active            = false;
    m_drag_ray_stop.reset();
    m_ray_sphere_entry.reset();
    m_ray_sphere_exit.reset();
    m_ray_sphere_plane_crossing.reset();

    // All handles are hit tested analytically against the control ray
    // (Handle_visualizations::pick) - there are no gizmo meshes.
    Handle new_handle = Handle::e_handle_none;
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        evaluate_handles_for(scene_view);
        // View-dependent shown/hidden choices are made from the camera
        // (in XR the head - one mono decision both eyes share), matching
        // render(); only the intersection uses the control ray, which in
        // XR originates at the controller.
        glm::vec3 eye_position = ray_origin;
        const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
        if (camera) {
            eye_position = visualizations->get_eye(*camera.get());
        }
        // A handle that is dragged stays picked behind a Hud or Hotbar that the ray crosses.
        const float max_front_t = (m_active_handle == Handle::e_handle_none)
            ? scene_view.get_ui_quad_distance().value_or(std::numeric_limits<float>::max())
            : std::numeric_limits<float>::max();
        const Hover_entry&         content   = scene_view.get_hover(Hover_entry::content_slot);
        const std::optional<float> content_t = (content.valid && content.position.has_value())
            ? std::optional<float>{glm::dot(content.position.value() - ray_origin, glm::normalize(ray_direction))}
            : std::nullopt;
        const std::optional<Handle_pick> pick = visualizations->pick(eye_position, ray_origin, ray_direction, max_front_t, content_t);
        if (pick.has_value()) {
            new_handle      = pick->handle;
            m_pick_position = pick->position;
            m_pick_front_t  = pick->front_t;
            m_pick_active   = true;
        }
        // Rotation-sphere crossing for the XR controller ray stop:
        // computed regardless of the pick result - a ray can hit a
        // visible handle AND cross the sphere, or cross only the
        // (invisible) sphere interior.
        const std::optional<Handle_visualizations::Rotate_sphere_intersection> sphere =
            visualizations->intersect_rotate_sphere(ray_origin, ray_direction);
        if (shared.settings.uses_selection_frame) {
            // The normals' gizmo is opaque to the ray. Off the sphere a drag ends it beside the center.
            if (m_active_handle != Handle::e_handle_none) {
                const glm::vec3 direction = glm::normalize(ray_direction);
                const glm::vec3 center    = shared.world_from_anchor.get_translation();
                m_drag_ray_stop = sphere.has_value() ? sphere->entry : (ray_origin + (glm::dot(center - ray_origin, direction) * direction));
            }
        } else if (sphere.has_value()) {
            m_ray_sphere_entry          = sphere->entry;
            m_ray_sphere_exit           = sphere->exit;
            m_ray_sphere_plane_crossing = sphere->first_plane_crossing;
        }
    }

    // When no handle is picked, fall back to the ray vs bounding-box-face test
    // so every box face is draggable, not only the face-center cones.
    // Nothing is drawn on a face, so it takes no press from a Hud or Hotbar.
    const bool is_on_quad = (m_active_handle == Handle::e_handle_none) && m_context.OpenXR && scene_view.get_hover(Hover_entry::rendertarget_slot).valid;
    if ((new_handle == Handle::e_handle_none) && !is_on_quad && update_box_face_hover(&scene_view)) {
        new_handle              = m_box_face_hover_handle;
        m_box_face_hover_active = true;
    }

    m_hover_handle = new_handle;

    m_hover_tool = [&]() -> Subtool* {
        switch (get_handle_tool(m_hover_handle)) {
            case Handle_tool::e_handle_tool_none     : return nullptr;
            case Handle_tool::e_handle_tool_translate: return m_context.move_tool;
            case Handle_tool::e_handle_tool_rotate   : return m_context.rotate_tool;
            case Handle_tool::e_handle_tool_scale    : return m_context.scale_tool;
            default                                  : return nullptr;
        }
    }();
}

auto Transform_tool::update_box_face_hover(Scene_view* scene_view) -> bool
{
    if (
        !get_shown_handle_tools().scale ||
        (shared.settings.scale_gizmo_mode != Scale_gizmo_mode::bounding_box)
    ) {
        return false;
    }
    Handle_visualizations* visualizations = shared.get_visualizations();
    if ((visualizations == nullptr) || !visualizations->is_box_valid()) {
        return false;
    }

    const std::optional<glm::vec3> origin_opt    = scene_view->get_control_ray_origin_in_world();
    const std::optional<glm::vec3> direction_opt = scene_view->get_control_ray_direction_in_world();
    if (!origin_opt.has_value() || !direction_opt.has_value()) {
        return false;
    }

    const glm::mat4         box_frame = visualizations->get_box_frame();
    const glm::mat4         box_inv   = glm::inverse(box_frame);
    const erhe::math::Aabb& aabb      = visualizations->get_box_aabb();
    const glm::vec3         o_box     = glm::vec3{box_inv * glm::vec4{origin_opt.value(),    1.0f}};
    const glm::vec3         d_box     = glm::vec3{box_inv * glm::vec4{direction_opt.value(), 0.0f}};

    const Handle pos_handles[3] = {
        Handle::e_handle_box_scale_pos_x,
        Handle::e_handle_box_scale_pos_y,
        Handle::e_handle_box_scale_pos_z
    };
    const Handle neg_handles[3] = {
        Handle::e_handle_box_scale_neg_x,
        Handle::e_handle_box_scale_neg_y,
        Handle::e_handle_box_scale_neg_z
    };

    float  best_t     {std::numeric_limits<float>::max()};
    Handle best_handle{Handle::e_handle_none};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(d_box[axis]) < 1e-6f) {
            continue;
        }
        const int axis_b = (axis + 1) % 3;
        const int axis_c = (axis + 2) % 3;
        for (int sign = 0; sign < 2; ++sign) {
            const float face_coord = (sign == 0) ? aabb.max[axis] : aabb.min[axis];
            const float t          = (face_coord - o_box[axis]) / d_box[axis];
            if (t <= 0.0f) {
                continue;
            }
            const glm::vec3 hit_box = o_box + (t * d_box);
            if (
                (hit_box[axis_b] < aabb.min[axis_b]) || (hit_box[axis_b] > aabb.max[axis_b]) ||
                (hit_box[axis_c] < aabb.min[axis_c]) || (hit_box[axis_c] > aabb.max[axis_c])
            ) {
                continue;
            }
            if (t < best_t) {
                best_t      = t;
                best_handle = (sign == 0) ? pos_handles[axis] : neg_handles[axis];
                m_box_face_hover_position = glm::vec3{box_frame * glm::vec4{hit_box, 1.0f}};
            }
        }
    }

    if (best_handle == Handle::e_handle_none) {
        return false;
    }
    m_box_face_hover_handle = best_handle;
    return true;
}

auto Transform_tool::on_drag() -> bool
{
    auto* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        log_trs_tool->trace("TRS no scene view");
        end_drag();
        return false;
    }

    if (m_active_tool == nullptr) {
        return false;
    }

    evaluate_handles_for(*scene_view);
    return m_active_tool->update(scene_view);
}

auto Transform_tool::on_drag_ready() -> bool
{
    log_trs_tool->trace("TRS on_drag_ready");

    if (m_scripted_drag_active) {
        log_trs_tool->trace("Transform tool cannot start drag - a scripted drag is held");
        return false;
    }
    if (m_scalar_drag.active || m_component_transform.is_scalar_active()) {
        log_trs_tool->trace("Transform tool cannot start drag - a scalar component edit is active");
        return false;
    }
    if (
        (m_context.mesh_component_selection_tool != nullptr) &&
        (m_context.mesh_component_selection_tool->is_loop_cut_active() || m_context.mesh_component_selection_tool->is_knife_active())
    ) {
        log_trs_tool->trace("Transform tool cannot start drag - the loop cut or knife mode owns the clicks");
        return false;
    }

    auto* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        log_trs_tool->trace("Transform tool cannot start drag - Hover scene is not set");
        return false;
    }
    if (!is_scene_view_of_active_scene(scene_view)) {
        log_trs_tool->trace("Transform tool cannot start drag - Hovered view does not show the active scene");
        return false;
    }
    const auto camera = scene_view->get_camera();
    if (!camera) {
        log_trs_tool->trace("Transform tool cannot start drag - Scene view Camera is missing");
        return false;
    }
    const auto* camera_node = camera.get();
    if (camera_node == nullptr) {
        log_trs_tool->trace("Transform tool cannot start drag - Scene view Camera node is missing");
        return false;
    }

    if (m_hover_state_scene_view != scene_view) {
        log_trs_tool->trace("Transform tool cannot start drag - Hover state belongs to another view");
        return false;
    }

    m_active_handle = m_hover_handle;
    m_active_tool   = m_hover_tool;
    if (
        (m_active_handle == Handle::e_handle_none) ||
        (m_active_tool == nullptr)
    ) {
        log_trs_tool->trace("Transform tool cannot start drag - Pointer is not hovering over tool handle");
        return false;
    }

    glm::vec3 initial_drag_position_in_world{0.0f};
    if (m_box_face_hover_active) {
        // Drag started on a bounding-box face picked via ray-face intersection;
        // use the stored face hit position.
        initial_drag_position_in_world = m_box_face_hover_position;
    } else if (m_pick_active) {
        // Drag started on an analytically picked handle; use the stored grab point.
        initial_drag_position_in_world = m_pick_position;
    } else {
        log_trs_tool->trace("Transform tool cannot start drag - Pointer is not hovering over tool handle");
        return false;
    }

    shared.set_initial_drag_position_in_world(initial_drag_position_in_world);
    shared.initial_drag_position_distance_to_camera = distance(
        vec3{camera_node->position_in_world()},
        initial_drag_position_in_world
    );

    if (shared.entries.empty() && !shared.component_mode) {
        log_trs_tool->trace("drag not possible - no selection");
        return false;
    }

    const Transform_drag_kind drag_kind =
        (m_active_tool == m_scale_subtool)  ? Transform_drag_kind::scale  :
        (m_active_tool == m_rotate_subtool) ? Transform_drag_kind::rotate :
                                              Transform_drag_kind::translate;
    if (!get_drag_refusal(drag_kind).empty()) {
        static_cast<void>(m_context.operation_stack->refuse_gesture("Transform"));
        m_active_handle = Handle::e_handle_none;
        m_active_tool   = nullptr;
        return false;
    }

    const unsigned int axis_mask = get_axis_mask(m_active_handle);
    // Begin the component edit only once the subtool drag has actually started: a
    // subtool begin() can fail (e.g. the rotate ring hit edge-on), in which case
    // end_drag() never runs and a prematurely-begun component edit would be left
    // stuck active, freezing the gizmo anchor.
    evaluate_handles_for(*scene_view);
    const bool started = m_active_tool->begin_drag(axis_mask, scene_view);
    if (started) {
        m_drag_scene_view = scene_view;
    }
    if (started && !shared.component_mode) {
        begin_node_edit();
        m_physics_drag.begin(shared.entries, drag_kind);
        m_drag_surface = Surface_options{};
        m_drag_surface_direction = Surface_drag_direction::explicit_vector;
        m_drag_orient_half_turn.reset();
        if ((drag_kind == Transform_drag_kind::translate) && (m_context.level_kits != nullptr)) {
            m_drag_surface           = m_context.level_kits->get_surface_settings();
            m_drag_surface.direction = glm::normalize(m_context.level_kits->get_surface_drag_direction()); // the setting is finite and not zero
            m_drag_surface.rest      = m_context.level_kits->get_surface_rest();
            m_drag_surface_direction = m_context.level_kits->get_surface_drag_direction_mode();
        }
        m_connector_snap_axis_mode =
            (m_context.level_kits != nullptr) ? m_context.level_kits->get_connector_snap_axis_mode() : Connector_snap_axis_mode::full_offset;
        // U50: every drag kind takes the orientation; Rotate needs Orient To Surface, read here for rotate and scale drags too.
        const Connector_snap_orientation orientation = (m_context.level_kits != nullptr)
            ? get_effective_orientation(m_context.level_kits->get_connector_snap_orientation(), m_context.level_kits->get_surface_settings().orient)
            : Connector_snap_orientation::off;
        begin_connector_snap((m_context.level_kits != nullptr) ? m_context.level_kits->get_connector_snap_distance() : 0.0f, orientation);
    }
    if (started && shared.component_mode) {
        begin_component_edit(Component_edit_origin::pointer_drag);
    }
    return started;
}

void Transform_tool::end_drag()
{
    log_trs_tool->trace("ending drag");

    if (m_active_tool != nullptr) {
        m_active_tool->end();
    }
    // After the record above: the operation captured the release pose. The
    // released bodies keep their velocity.
    m_physics_drag.end();
    end_layout_preview();
    m_connector_snap.end();

    // In component mode the node record path (record_transform_operation, called via
    // Subtool::end above) is a no-op because shared.entries is empty; queue the mesh
    // vertex operation instead.
    if (shared.component_mode && is_component_edit_active()) {
        commit_component_edit();
    }

    m_active_handle   = Handle::e_handle_none;
    m_active_tool     = nullptr;
    m_drag_scene_view = nullptr;
    m_drag_surface    = Surface_options{};
    m_drag_surface_direction = Surface_drag_direction::explicit_vector;
    m_drag_orient_half_turn.reset();
    shared.initial_drag_position_distance_to_camera = 0.0;

    end_ik_drag();

    log_trs_tool->trace("drag ended");
}

void Transform_tool::end_ik_drag()
{
    // record_transform_operation() already ran and captured the IK chain
    // entries. Rebuild entries from the selection so later edits (numeric
    // fields, next drag) do not treat the appended chain joints as selected
    // nodes.
    m_ik_drag.reset();
    m_ik_drag_attempted = false;
    if (m_ik_entries_appended) {
        m_ik_entries_appended = false;
        update_target_nodes(nullptr);
    }
}

auto Transform_tool::get_active_handle() const -> Handle
{
    return m_active_handle;
}

auto Transform_tool::get_hover_handle() const -> Handle
{
    return m_hover_handle;
}

auto Transform_tool::get_hover_handle_position_in_world() const -> std::optional<glm::vec3>
{
    if (m_drag_ray_stop.has_value()) {
        return m_drag_ray_stop;
    }
    // Visible handle first: the ray stops at its first intersection point
    // (arrows, rings, quads, center cube, view ring). The arcball region
    // (e_handle_rotate_free) is the INVISIBLE rotation sphere interior, so
    // it falls through to the sphere-exit rule below. Box-face hover is
    // deliberately excluded: the box hugs the selection's surface, so for
    // the XR ray it reads as the mesh surface, not as a distinct handle.
    if (
        (m_hover_handle != Handle::e_handle_none) &&
        !is_hover_in_sphere()                     &&
        m_pick_active                             &&
        !m_box_face_hover_active
    ) {
        return m_pick_position;
    }
    // Rotation sphere crossed without a visible handle in front: the ray
    // stops at the FARTHEST intersection with the sphere, so entering the
    // gizmo region anywhere - including its invisible parts - reads as
    // "pointing at the tool".
    return m_ray_sphere_exit;
}

auto Transform_tool::get_ray_sphere_entry_position_in_world() const -> std::optional<glm::vec3>
{
    return m_ray_sphere_entry;
}

auto Transform_tool::get_ray_sphere_plane_crossing_position_in_world() const -> std::optional<glm::vec3>
{
    return m_ray_sphere_plane_crossing;
}

#pragma region Render

auto Transform_tool::get_cast_ray_style() const -> Ray_hit_style
{
    // Translate Drag Cast Rays settings (Settings window). draw_ray_hit()
    // halves the thicknesses; a negative thickness is a fixed screen-space
    // pixel width, a positive one scales with distance.
    const Transform_tool_config& config = m_context.editor_settings->transform_tool;
    const float width_sign = config.translate_cast_rays_screen_space_widths ? -1.0f : 1.0f;
    return Ray_hit_style{
        .ray_color     = config.translate_cast_rays_ray_color,
        .ray_thickness = width_sign * 2.0f * config.translate_cast_rays_ray_width,
        .ray_length    = 0.5f,
        .hit_color     = config.translate_cast_rays_hit_color,
        .hit_thickness = width_sign * 2.0f * config.translate_cast_rays_hit_width,
        .hit_size      = 0.10f,
        .draw_ray      = config.translate_cast_rays_ray_lines,
        .draw_hit      = config.translate_cast_rays_hit_markers
    };
}

void Transform_tool::render_rays(erhe::scene::Node& node)
{
    ERHE_PROFILE_FUNCTION();

    std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(&node);
    if (!mesh) {
        return;
    }
    auto* scene_root = static_cast<Scene_root*>(node.node_data.host);
    if (scene_root == nullptr) {
        return;
    }
    vec3 directions[] = {
        { 0.0f,  1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
        { 1.0f,  0.0f,  0.0f},
        {-1.0f,  0.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f},
        { 0.0f,  0.0f, -1.0f}
    };

    // X-ray bucket like the gizmo handles: the occluded pass blends at full
    // strength, so the ray / hit lines stay in front of mesh surface detail
    // (edge lines in particular) instead of dropping to the dim hidden pass
    // wherever the coplanar edge lines win the depth test.
    erhe::renderer::Primitive_renderer line_renderer = m_context.debug_renderer->get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );
    // The ray lines get a higher stencil reference so they alpha-blend over
    // the hit markers where they overlap (ray antiparallel to the surface
    // normal) - see draw_ray_hit().
    erhe::renderer::Primitive_renderer ray_line_renderer = m_context.debug_renderer->get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 3,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );

    auto& raytrace_scene = scene_root->get_raytrace_scene();

    for (auto& d : directions) {
        erhe::raytrace::Ray ray{
            .origin    = glm::vec3{node.position_in_world()},
            .t_near    = 0.0f,
            .direction = d,
            .time      = 0.0f,
            .t_far     = 9999.0f,
            .mask      = Raytrace_node_mask::content,
            .id        = 0,
            .flags     = 0
        };

        erhe::raytrace::Hit hit;
        if (project_ray(&raytrace_scene, mesh.get(), ray, hit)) {
            const Ray_hit_style ray_hit_style = get_cast_ray_style();
            draw_ray_hit(line_renderer, ray, hit, ray_hit_style, &ray_line_renderer);
        }
    }
}

void Transform_tool::render_initial_position_ray()
{
    // One extra ray during translate drags: from the anchor's drag-start
    // position straight down (world -Y), showing where the travel began
    // relative to whatever lies below. The first dragged mesh is excluded
    // from the trace so a barely-moved node does not shadow its own start
    // point.
    if (shared.entries.empty()) {
        return;
    }
    const Transform_entry& entry = shared.entries.front();
    if (!entry.node) {
        return;
    }
    std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(entry.node.get());
    auto* scene_root = static_cast<Scene_root*>(entry.node->node_data.host);
    if (scene_root == nullptr) {
        return;
    }

    // Same buckets as render_rays(): markers at stencil reference 2, ray
    // lines at 3 so they alpha-blend over the markers (see draw_ray_hit()).
    erhe::renderer::Primitive_renderer line_renderer = m_context.debug_renderer->get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );
    erhe::renderer::Primitive_renderer ray_line_renderer = m_context.debug_renderer->get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 3,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );

    erhe::raytrace::Ray ray{
        .origin    = shared.world_from_anchor_initial_state.get_translation(),
        .t_near    = 0.0f,
        .direction = vec3{0.0f, -1.0f, 0.0f},
        .time      = 0.0f,
        .t_far     = 9999.0f,
        .mask      = Raytrace_node_mask::content,
        .id        = 0,
        .flags     = 0
    };
    erhe::raytrace::Hit hit;
    if (project_ray(&scene_root->get_raytrace_scene(), mesh.get(), ray, hit)) {
        const Ray_hit_style ray_hit_style = get_cast_ray_style();
        draw_ray_hit(line_renderer, ray, hit, ray_hit_style, &ray_line_renderer);
    }
}

void Transform_tool::tool_render(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    // The gizmo (and its debug lines: cast rays, bounding-box cube) targets
    // the active scene; draw nothing into views of other scenes.
    if (!is_scene_view_of_active_scene(&context.scene_view)) {
        return;
    }

    // Optional translate-drag debug visualization (Settings window): cast
    // rays from each dragged node along the world axes and mark the nearest
    // hits with purple lines, like the physics tool's drag visualization.
    const Handle_type active_type = get_handle_type(m_active_handle);
    const bool translate_drag_active =
        (active_type == Handle_type::e_handle_type_translate_axis) ||
        (active_type == Handle_type::e_handle_type_translate_plane);
    const Transform_tool_config& cast_rays_config = m_context.editor_settings->transform_tool;
    if (cast_rays_config.translate_cast_rays && translate_drag_active) {
        if (cast_rays_config.translate_cast_rays_node_rays) {
            for (auto& entry : shared.entries) {
                auto& node = entry.node;
                if (!node) {
                    continue;
                }
                render_rays(*node.get());
            }
        }
        if (cast_rays_config.translate_cast_rays_start_ray) {
            render_initial_position_ray();
        }
    }

    // All gizmo handles are drawn with the debug primitive renderer
    // (x-ray lines and filled triangles) - there are no handle meshes.
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        visualizations->render(context, m_hover_handle, m_active_handle);
        if (shared.has_origin_offset() && !shared.entries.empty()) {
            visualizations->render_origin_indicator(context, shared.get_world_from_origin());
        }
    }

    if (m_context.editor_settings->transform_tool.hover_preview) {
        render_hover_preview(context);
    }
    render_translate_drag_guides(context);
    render_drag_readout(context);
    render_offscreen_indicator(context);
    render_ik_drag(context);

    m_context.rotate_tool->render(context);
}

void Transform_tool::render_ik_drag(const Render_context& context)
{
    // Drawn exactly while one IK drag gesture is running: try_translate_ik()
    // starts it through Ik_drag::begin() on the drag's first update and
    // end_drag() clears it through Ik_drag::reset(), so this one flag is the
    // whole visibility rule (doc/plans/rigging/ik_drag_options.md R13).
    if (!m_ik_drag.is_active()) {
        return;
    }

    // One scratch vector holds root .. effector .. end joint; the upper and
    // lower chain spans share the effector's position.
    const std::vector<std::shared_ptr<erhe::scene::Node>>& upper_joints = m_ik_drag.get_upper_joints();
    const std::vector<std::shared_ptr<erhe::scene::Node>>& lower_joints = m_ik_drag.get_lower_joints();
    m_ik_drag_positions.clear(); // capacity kept
    for (const std::shared_ptr<erhe::scene::Node>& joint : upper_joints) {
        m_ik_drag_positions.push_back(vec3{joint->position_in_world()});
    }
    const std::size_t upper_count = m_ik_drag_positions.size();
    for (std::size_t i = 1; i < lower_joints.size(); ++i) {
        m_ik_drag_positions.push_back(vec3{lower_joints[i]->position_in_world()});
    }
    const std::span<const glm::vec3> all_positions{m_ik_drag_positions};

    const Debug_visualizations_style& style = m_context.editor_settings->debug_visualizations_style;
    const Ik_drag_line_input input{
        .joint_positions       = all_positions.first(upper_count),
        .lower_joint_positions = lower_joints.empty()
            ? std::span<const glm::vec3>{}
            : all_positions.subspan(upper_count - 1),
        .pole_position   = m_ik_drag.has_pole()
            ? std::optional<glm::vec3>{m_ik_drag.get_pole_position()}
            : std::optional<glm::vec3>{},
        .chain_color     = style.ik_chain_color,
        .root_color      = style.ik_root_color,
        .pole_color      = style.ik_pole_color
    };
    build_ik_drag_lines(input, m_ik_drag_lines);

    erhe::renderer::Primitive_renderer line_renderer = context.get_gizmo(handle_line_config);
    for (const Ik_drag_line& line : m_ik_drag_lines.path_lines) {
        line_renderer.add_line(line.color, style.ik_chain_width, line.p0, line.color, style.ik_chain_width, line.p1);
    }
    for (const Ik_drag_line& line : m_ik_drag_lines.marker_lines) {
        line_renderer.add_line(line.color, style.ik_marker_width, line.p0, line.color, style.ik_marker_width, line.p1);
    }

    // Nothing of the chain is held past the frame that drew it.
    m_ik_drag_positions.clear();
    m_ik_drag_lines.clear();
}

void Transform_tool::render_offscreen_indicator(const Render_context& context)
{
    // Same presence condition as Handle_visualizations::has_target(): the
    // gizmo exists only when a node selection or a component anchor drives it.
    if (shared.entries.empty() && !shared.component_mode) {
        return;
    }

    // The whole-view frustum comes from Scene_view::get_camera() - the one
    // union-view implementation (see its declaration): the viewport camera on
    // desktop; in XR the Headset_view root camera at the head pose, whose
    // perspective_xr projection is maintained as the union of both eye
    // frusta. So one test and one triangle placement cover both eyes; the
    // world-space triangle is fanned out to all views by the debug renderer.
    const std::shared_ptr<erhe::scene::Camera> camera = context.scene_view.get_camera();
    if (!camera) {
        return;
    }
    const erhe::scene::Projection* projection_ptr = camera->projection();
    const erhe::scene::Node*       node_ptr       = camera.get();
    if ((projection_ptr == nullptr) || (node_ptr == nullptr)) {
        return;
    }
    const erhe::scene::Projection& projection = *projection_ptr;
    const erhe::scene::Node&       node       = *node_ptr;

    const erhe::scene::Projection::Type type = projection.projection_type;
    const bool perspective =
        (type == erhe::scene::Projection::Type::perspective) ||
        (type == erhe::scene::Projection::Type::perspective_xr) ||
        (type == erhe::scene::Projection::Type::perspective_horizontal) ||
        (type == erhe::scene::Projection::Type::perspective_vertical);
    const bool orthographic =
        (type == erhe::scene::Projection::Type::orthographic) ||
        (type == erhe::scene::Projection::Type::orthographic_horizontal) ||
        (type == erhe::scene::Projection::Type::orthographic_vertical) ||
        (type == erhe::scene::Projection::Type::orthographic_rectangle);
    if (!perspective && !orthographic) {
        return;
    }

    // Frustum containment test for the gizmo anchor, in camera space
    // (X right, Y up, camera looking down -Z).
    const vec3  target        = shared.world_from_anchor.get_translation();
    const vec3  p_view        = vec3{node.node_from_world() * vec4{target, 1.0f}};
    const float anchor_depth  = -p_view.z;
    const bool  desktop       = context.scene_view.as_viewport_scene_view() != nullptr;
    erhe::scene::Projection::Fov_sides fov = projection.get_fov_sides(context.viewport);
    if (!desktop && perspective) {
        // In XR the rendered frustum extends past the lens-visible area, so
        // an indicator at the frustum edge can be invisible. Inset the
        // frustum the indicator uses (both the outside test below and the
        // edge placement) by the user-tunable per-side margins.
        const Transform_tool_config& tt_config = m_context.editor_settings->transform_tool;
        fov.left  += glm::radians(tt_config.indicator_fov_margin_left );
        fov.right -= glm::radians(tt_config.indicator_fov_margin_right);
        fov.up    -= glm::radians(tt_config.indicator_fov_margin_up   );
        fov.down  += glm::radians(tt_config.indicator_fov_margin_down );
        if ((fov.left >= fov.right) || (fov.down >= fov.up)) {
            return; // margins collapse the frustum
        }
    }

    // In XR the lens-visible area is not the full frustum rectangle - its
    // corners are cut off. Model it as the rectangle's inscribed stadium
    // (central segment along the longer axis, capped by circles of the
    // shorter half extent) and use that shape for both the outside test and
    // the edge placement. Desktop viewports keep the exact rectangle.
    //
    // Is point p (relative to the rectangle center, half extents hx / hy)
    // inside the inscribed stadium?
    const auto stadium_contains = [](const vec2 p, float hx, float hy) -> bool {
        float px = std::abs(p.x);
        float py = std::abs(p.y);
        if (hy > hx) {
            std::swap(px, py);
            std::swap(hx, hy);
        }
        const float a  = hx - hy;                    // central segment half length
        const float dx = std::max(px - a, 0.0f);
        return ((dx * dx) + (py * py)) <= (hy * hy);
    };
    // Distance from the rectangle center to the inscribed stadium's boundary
    // along the unit direction u.
    const auto stadium_ray_t = [](const vec2 u, float hx, float hy) -> float {
        float ux = std::abs(u.x);
        float uy = std::abs(u.y);
        if (hy > hx) {
            std::swap(ux, uy);
            std::swap(hx, hy);
        }
        const float a = hx - hy; // central segment half length
        const float r = hy;      // cap radius
        // Flat side: |y| = r while |x| <= a.
        if (uy > 1e-6f) {
            const float t = r / uy;
            if ((t * ux) <= a) {
                return t;
            }
        }
        // Cap circle centered at (a, 0) with radius r (in folded first-
        // quadrant coordinates): (t*ux - a)^2 + (t*uy)^2 = r^2, u is unit
        // length so the quadratic coefficient is 1; take the positive root.
        const float b            = -2.0f * a * ux;
        const float c            = (a * a) - (r * r);
        const float discriminant = (b * b) - (4.0f * c);
        if (discriminant < 0.0f) {
            return r; // never with a unit direction; guard against fp noise
        }
        return 0.5f * (-b + std::sqrt(discriminant));
    };

    const float z_near = projection.get_z_near();
    const float z_far  = projection.get_z_far();
    if ((anchor_depth >= z_near) && (anchor_depth <= z_far)) {
        // Lateral frustum extents at the anchor's depth: angular sides for
        // perspective projections, fixed world-unit sides for orthographic.
        const float x_min = perspective ? (anchor_depth * std::tan(fov.left )) : fov.left;
        const float x_max = perspective ? (anchor_depth * std::tan(fov.right)) : fov.right;
        const float y_min = perspective ? (anchor_depth * std::tan(fov.down )) : fov.down;
        const float y_max = perspective ? (anchor_depth * std::tan(fov.up   )) : fov.up;
        const bool in_rect =
            (p_view.x >= x_min) && (p_view.x <= x_max) &&
            (p_view.y >= y_min) && (p_view.y <= y_max);
        const bool inside = desktop
            ? in_rect
            : (in_rect && stadium_contains(
                vec2{p_view.x - (0.5f * (x_min + x_max)), p_view.y - (0.5f * (y_min + y_max))},
                0.5f * (x_max - x_min),
                0.5f * (y_max - y_min)
            ));
        if (inside) {
            return;
        }
    }

    // Depth of the plane (in front of the camera) the indicator is drawn on.
    // Perspective: ~1 m, kept inside the clip range; orthographic: mid range
    // (lateral extents are depth-independent there).
    const float d_ref = perspective
        ? std::clamp(1.0f, 2.0f * z_near, 0.5f * z_far)
        : (0.5f * (z_near + z_far));

    const float x_min = perspective ? (d_ref * std::tan(fov.left )) : fov.left;
    const float x_max = perspective ? (d_ref * std::tan(fov.right)) : fov.right;
    const float y_min = perspective ? (d_ref * std::tan(fov.down )) : fov.down;
    const float y_max = perspective ? (d_ref * std::tan(fov.up   )) : fov.up;
    const float width  = x_max - x_min;
    const float height = y_max - y_min;
    if (!(width > 0.0f) || !(height > 0.0f)) {
        return;
    }
    const vec2  rect_center{0.5f * (x_min + x_max), 0.5f * (y_min + y_max)};
    // Fraction of the view's smaller extent, shared by desktop and XR.
    const float indicator_size = (0.05f / 3.0f) * std::min(width, height);

    // Direction from the view center toward the anchor, on the d_ref plane.
    vec2 direction;
    if (perspective && (anchor_depth <= z_near)) {
        // At or behind the camera plane: no stable plane projection; the
        // view-space lateral offset still tells which side the anchor is on.
        direction = vec2{p_view.x, p_view.y} - rect_center;
    } else {
        const vec2 q = perspective
            ? (vec2{p_view.x, p_view.y} * (d_ref / anchor_depth))
            : vec2{p_view.x, p_view.y};
        direction = q - rect_center;
    }
    const float direction_length = glm::length(direction);
    if (!(direction_length > 1e-6f) || !std::isfinite(direction_length)) {
        direction = vec2{0.0f, -1.0f}; // exactly behind/ahead of center: point down
    } else {
        direction = direction / direction_length;
    }

    // Clamp a ray from the rect center along `direction` to the placement
    // area's border - the rect (desktop) or its inscribed stadium (XR),
    // inset by the triangle's own extent so the triangle stays fully inside
    // the visible area.
    const float margin        = 2.0f * indicator_size;
    const float half_extent_x = std::max(0.5f * width  - margin, 0.0f);
    const float half_extent_y = std::max(0.5f * height - margin, 0.0f);
    float t;
    if (desktop) {
        t = std::numeric_limits<float>::max();
        if (std::abs(direction.x) > 1e-6f) {
            t = std::min(t, half_extent_x / std::abs(direction.x));
        }
        if (std::abs(direction.y) > 1e-6f) {
            t = std::min(t, half_extent_y / std::abs(direction.y));
        }
        if (!std::isfinite(t)) {
            return;
        }
    } else {
        t = stadium_ray_t(direction, half_extent_x, half_extent_y);
    }
    const vec2 edge_point = rect_center + (direction * t);

    // Arrow triangle on the d_ref plane: tip at the clamped edge point
    // pointing along `direction`, base inward.
    const vec2 u = direction;
    const vec2 v{-u.y, u.x};
    const vec2 tip    = edge_point + (u * indicator_size);
    const vec2 base_a = edge_point - (u * (0.8f * indicator_size)) + (v * (0.6f * indicator_size));
    const vec2 base_b = edge_point - (u * (0.8f * indicator_size)) - (v * (0.6f * indicator_size));

    const mat4 world_from_view = node.world_from_node();
    const auto to_world = [&world_from_view, d_ref](const vec2 point) -> vec3 {
        return vec3{world_from_view * vec4{point.x, point.y, -d_ref, 1.0f}};
    };

    constexpr vec4 indicator_yellow{1.0f, 1.0f, 0.0f, 0.85f};
    erhe::renderer::Primitive_renderer triangle_renderer = context.get(offscreen_indicator_fill_config);
    triangle_renderer.add_triangle(mat4{1.0f}, indicator_yellow, to_world(tip), to_world(base_a), to_world(base_b));
}

void Transform_tool::render_translate_drag_guides(const Render_context& context)
{
    // Active translate drag feedback (shown instead of the hover previews
    // for the duration of the drag), anchored on the NODE's travel: the
    // yellow traveled segment (axis drag: along the axis, plane drag: the
    // travel diagonal) from the anchor's position at drag start to its
    // current (snapped) position - the delta color, matching the delta text
    // at its midpoint and the rotate sector. Kept subtle: 1 px, reduced
    // alpha.
    const Handle_type type       = get_handle_type(m_active_handle);
    const bool        axis_drag  = (type == Handle_type::e_handle_type_translate_axis);
    const bool        plane_drag = (type == Handle_type::e_handle_type_translate_plane);
    if (!axis_drag && !plane_drag) {
        return;
    }
    constexpr float guide_width = -1.0f; // negative = constant screen-space pixels
    constexpr float guide_alpha = 0.75f;
    constexpr vec4  delta_yellow{1.0f, 1.0f, 0.0f, guide_alpha};

    const vec3 p0 = shared.world_from_anchor_initial_state.get_translation();
    const vec3 p1 = shared.world_from_anchor.get_translation();

    erhe::renderer::Primitive_renderer line_renderer = context.get_gizmo(handle_line_config);
    line_renderer.set_thickness(guide_width);

    // End-stop markers: a short line across each end of a traveled segment,
    // orthogonal to it in screen space (dimension-line style). Built in
    // window space and unprojected back to world at each end's own depth,
    // because the debug line renderer takes world positions. Used on the
    // axis-drag segment and the plane-drag diagonal (both yellow).
    const auto add_end_stops = [&](const vec3& a, const vec3& b) {
        if (context.camera == nullptr) {
            return;
        }
        const auto projection_transforms = context.camera->projection_transforms(
            context.viewport,
            context.scene_view.get_reverse_depth(),
            context.scene_view.get_depth_range(),
            context.scene_view.get_conventions()
        );
        const mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();
        const mat4 world_from_clip = projection_transforms.clip_from_world.get_inverse_matrix();
        const vec3 w0 = context.viewport.project_to_screen_space(clip_from_world, a, 0.0f, 1.0f, context.scene_view.get_conventions());
        const vec3 w1 = context.viewport.project_to_screen_space(clip_from_world, b, 0.0f, 1.0f, context.scene_view.get_conventions());
        const vec2  delta_px  = vec2{w1} - vec2{w0};
        const float length_px = glm::length(delta_px);
        if (length_px < 1.0f) {
            return;
        }
        constexpr float stop_half_length_px = 5.0f;
        const vec2 ortho_px = (stop_half_length_px / length_px) * vec2{-delta_px.y, delta_px.x};
        for (const vec3& w : {w0, w1}) {
            const auto unproject_window = [&](const vec2 position_px) -> std::optional<vec3> {
                return erhe::math::unproject<float>(
                    world_from_clip,
                    vec3{position_px, w.z},
                    0.0f,
                    1.0f,
                    static_cast<float>(context.viewport.x),
                    static_cast<float>(context.viewport.y),
                    static_cast<float>(context.viewport.width),
                    static_cast<float>(context.viewport.height),
                    context.scene_view.get_conventions()
                );
            };
            const std::optional<vec3> stop_a = unproject_window(vec2{w} + ortho_px);
            const std::optional<vec3> stop_b = unproject_window(vec2{w} - ortho_px);
            if (stop_a.has_value() && stop_b.has_value()) {
                line_renderer.add_lines({{stop_a.value(), stop_b.value()}});
            }
        }
    };

    if (axis_drag) {
        line_renderer.set_line_color(delta_yellow);
        line_renderer.add_lines({{p0, p1}});
        add_end_stops(p0, p1);
        return;
    }

    // Plane drag: just the yellow diagonal with end stops - the axis-colored
    // rectangle edges were dropped as noise.
    line_renderer.set_line_color(delta_yellow);
    line_renderer.add_lines({{p0, p1}});
    add_end_stops(p0, p1);
}

void Transform_tool::render_drag_readout(const Render_context& context)
{
    erhe::renderer::Text_renderer* text_renderer = m_context.text_renderer;
    if ((text_renderer == nullptr) || !text_renderer->config.enabled || (context.camera == nullptr)) {
        return;
    }
    // Text readouts are window-space; the headset render context has no
    // viewport scene view. No text in XR (for now).
    if (context.viewport_scene_view == nullptr) {
        return;
    }
    if (m_active_handle == Handle::e_handle_none) {
        return; // a modal edit has its scale (doc/editor/transform.md "Amount scale")
    }

    std::string initial_line;
    std::string current_line;
    switch (get_handle_type(m_active_handle)) {
        case Handle_type::e_handle_type_translate_axis:
        case Handle_type::e_handle_type_translate_plane: {
            // Bare coordinate values only. The initial position is identified
            // by place (printed at its own window projection); the yellow
            // delta sits at the midpoint of the travel (the guide segment /
            // plane-drag diagonal, drawn in the same yellow); the current
            // position goes below the hover text's mesh name, whose anchor
            // (+50 px x) and 16 px line step are mirrored from
            // Hover_tool::tool_render().
            const vec3 p0 = shared.world_from_anchor_initial_state.get_translation();
            const vec3 p1 = shared.world_from_anchor.get_translation();

            // All three labels are placed first so the yellow delta can be
            // hidden when its ink box would run into the initial or current
            // label (same policy as the rotate protractor's delta label).
            // Measure bounds are in font space (baseline origin, y up); with
            // a top-left framebuffer origin the text renderer flips glyph y.
            const bool top_left = context.scene_view.get_framebuffer_origin() == erhe::math::Framebuffer_origin::top_left;
            struct Placed_label {
                bool        valid{false};
                glm::vec2   print_position{0.0f};
                glm::vec2   rect_min{0.0f};
                glm::vec2   rect_max{0.0f};
                std::string text;
            };
            const auto place = [&](const glm::vec2 print_position, std::string text) -> Placed_label {
                const erhe::ui::Rectangle bounds = text_renderer->measure(text);
                if (top_left) {
                    return Placed_label{
                        true,
                        print_position,
                        {print_position.x + bounds.min().x, print_position.y - bounds.max().y},
                        {print_position.x + bounds.max().x, print_position.y - bounds.min().y},
                        std::move(text)
                    };
                }
                return Placed_label{
                    true,
                    print_position,
                    {print_position.x + bounds.min().x, print_position.y + bounds.min().y},
                    {print_position.x + bounds.max().x, print_position.y + bounds.max().y},
                    std::move(text)
                };
            };
            const auto place_centered = [&](const vec3 position_in_world, std::string text) -> Placed_label {
                const std::optional<vec3> position_in_window = context.viewport_scene_view->project_to_viewport(position_in_world);
                if (!position_in_window.has_value()) {
                    return Placed_label{};
                }
                const float width = static_cast<float>(text_renderer->measure(text).size().x);
                return place({position_in_window.value().x - 0.5f * width, position_in_window.value().y}, std::move(text));
            };

            const vec3 delta = p1 - p0;
            const Placed_label placed_initial = place_centered(p0,                fmt::format("{:.3f}, {:.3f}, {:.3f}", p0.x, p0.y, p0.z));
            const Placed_label placed_delta   = place_centered(0.5f * (p0 + p1), fmt::format("{:.3f}, {:.3f}, {:.3f}", delta.x, delta.y, delta.z));

            // Current position below the hover text's mesh name, whose anchor
            // (+50 px x) and 16 px line step are mirrored from
            // Hover_tool::tool_render(); needs a valid hover entry.
            Placed_label placed_current;
            const Hover_entry* entry = context.scene_view.get_nearest_hover(
                context.scene_view.get_pickable_slot_mask(
                    Hover_entry::content_bit | Hover_entry::grid_bit | Hover_entry::rendertarget_bit
                )
            );
            if ((entry != nullptr) && entry->valid && entry->position.has_value() && (entry->slot != Hover_entry::rendertarget_slot)) {
                const std::optional<vec3> name_in_window = context.viewport_scene_view->project_to_viewport(entry->position.value());
                if (name_in_window.has_value()) {
                    placed_current = place(
                        {name_in_window.value().x + 3.5f * text_renderer->font_size(), name_in_window.value().y + 1.15f * text_renderer->font_size()},
                        fmt::format("{:.3f}, {:.3f}, {:.3f}", p1.x, p1.y, p1.z)
                    );
                }
            }

            const auto overlaps = [](const Placed_label& a, const Placed_label& b) -> bool {
                constexpr float padding = 2.0f;
                return
                    a.valid && b.valid &&
                    (a.rect_min.x - padding < b.rect_max.x) && (a.rect_max.x + padding > b.rect_min.x) &&
                    (a.rect_min.y - padding < b.rect_max.y) && (a.rect_max.y + padding > b.rect_min.y);
            };
            const bool delta_fits =
                placed_delta.valid &&
                !overlaps(placed_delta, placed_initial) &&
                !overlaps(placed_delta, placed_current);

            if (placed_initial.valid) {
                text_renderer->print(vec3{placed_initial.print_position, -0.5f}, 0xffffffffu, placed_initial.text);
            }
            if (delta_fits) {
                text_renderer->print(vec3{placed_delta.print_position, -0.5f}, 0xff00ffffu, placed_delta.text);
            }
            if (placed_current.valid) {
                text_renderer->print(vec3{placed_current.print_position, -0.5f}, 0xffffffffu, placed_current.text);
            }
            // The limit of the edit and its turned walls, under the value.
            const Component_edit_state* const edit_state = get_component_edit_state();
            if ((edit_state != nullptr) && placed_delta.valid) {
                const std::optional<vec3> middle_in_window = context.viewport_scene_view->project_to_viewport(0.5f * (p0 + p1));
                float                     y                = placed_delta.print_position.y;
                for (const std::string* const line : {&edit_state->limit_text, &edit_state->turned_walls_text}) {
                    if (line->empty() || !middle_in_window.has_value()) {
                        continue;
                    }
                    y += (top_left ? 1.0f : -1.0f) * 1.5f * text_renderer->font_size();
                    const float width = static_cast<float>(text_renderer->measure(*line).size().x);
                    text_renderer->print(vec3{middle_in_window.value().x - (0.5f * width), y, -0.5f}, 0xff00ffffu, *line);
                }
            }
            return;
        }
        case Handle_type::e_handle_type_scale_axis:
        case Handle_type::e_handle_type_scale_plane:
        case Handle_type::e_handle_type_scale_uniform:
        case Handle_type::e_handle_type_box_scale: {
            const vec3 s0 = shared.world_from_anchor_initial_state.get_scale();
            const vec3 s1 = shared.world_from_anchor.get_scale();
            initial_line = fmt::format("initial ({:.3f}, {:.3f}, {:.3f})", s0.x, s0.y, s0.z);
            current_line = fmt::format("current ({:.3f}, {:.3f}, {:.3f})", s1.x, s1.y, s1.z);
            break;
        }
        default: {
            return;
        }
    }

    const auto projection_transforms = context.camera->projection_transforms(
        context.viewport,
        context.scene_view.get_reverse_depth(),
        context.scene_view.get_depth_range(),
        context.scene_view.get_conventions()
    );
    const mat4 clip_from_world  = projection_transforms.clip_from_world.get_matrix();
    const vec3 anchor           = shared.world_from_anchor.get_translation();
    const vec3 anchor_in_window = context.viewport.project_to_screen_space(
        clip_from_world, anchor, 0.0f, 1.0f, context.scene_view.get_conventions()
    );

    // Text block goes just below the gizmo sphere: measure the gizmo radius in
    // pixels by projecting a point one radius toward the camera's right.
    float radius_px = 48.0f;
    const Handle_visualizations* visualizations = shared.get_visualizations();
    const auto*                  camera_node    = context.get_camera_node();
    if ((visualizations != nullptr) && (camera_node != nullptr)) {
        const float radius = visualizations->get_gizmo_radius();
        if (std::isfinite(radius) && (radius > 0.0f)) {
            const vec3 camera_right   = normalize(vec3{camera_node->world_from_node()[0]});
            const vec3 edge_in_window = context.viewport.project_to_screen_space(
                clip_from_world, anchor + radius * camera_right, 0.0f, 1.0f, context.scene_view.get_conventions()
            );
            radius_px = distance(vec2{anchor_in_window}, vec2{edge_in_window});
        }
    }

    const float    line_height = text_renderer->font_size() * 1.5f;
    const float    down        = (context.scene_view.get_framebuffer_origin() == erhe::math::Framebuffer_origin::top_left) ? 1.0f : -1.0f;
    const uint32_t text_color  = 0xffffffffu; // abgr
    float y = anchor_in_window.y + down * (radius_px + line_height);
    for (const std::string* line : {&initial_line, &current_line}) {
        const float width = static_cast<float>(text_renderer->measure(*line).size().x);
        text_renderer->print(vec3{anchor_in_window.x - 0.5f * width, y, -anchor_in_window.z}, text_color, *line);
        y += down * line_height;
    }
}

void Transform_tool::render_hover_preview(const Render_context& context)
{
    // Preview the hovered handle. Active drags draw their own feedback
    // (render_translate_drag_guides(), Rotate_tool::render()), so every
    // preview here is pre-drag only. Axis handles (translate arrows, rotate
    // ring axes) have no guide line: the infinite axis line was dropped.
    // Plane-translate handles have no preview either: the old plane grid was
    // dropped in favor of Handle_visualizations showing both direction
    // arrows of the plane's two axes while the sector is hovered.
    const Handle handle = (m_active_handle != Handle::e_handle_none) ? m_active_handle : m_hover_handle;
    const Handle_type type = get_handle_type(handle);
    const bool rotate = (type == Handle_type::e_handle_type_rotate) && (m_active_handle == Handle::e_handle_none);
    if (!rotate) {
        return;
    }

    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations == nullptr) {
        return;
    }

    // The preview frame matches the gizmo: anchor position always, anchor
    // orientation in every mode except Global (world axes).
    const vec3 center = shared.world_from_anchor.get_translation();
    const mat3 basis  = shared.settings.use_anchor_orientation()
        ? mat3_cast(shared.world_from_anchor.get_rotation())
        : mat3{1.0f};

    // World-space rotate-ring radius with the view-dependent handle scale
    // applied, so the preview keeps a constant size relative to the gizmo.
    const float radius = visualizations->get_gizmo_radius();
    if (!(radius > 0.0f) || !std::isfinite(radius)) {
        return;
    }

    const Rotate_ring_frames rings = get_rotate_ring_frames(basis);
    const int  ring_index = static_cast<int>(get_handle_axis(handle)) - 1;
    const vec4 color = (rings.euler_gimbal && (ring_index >= 0) && (ring_index < 3))
        ? rings.colors[ring_index]
        : get_axis_color(get_axis_mask(handle), context.app_context.editor_settings->transform_tool);

    if (rotate) {
        // Free (arcball) rotation has no rotation plane to preview.
        if (handle == Handle::e_handle_rotate_free) {
            return;
        }
        // Hover highlight: a filled low-alpha annulus hugging the hovered
        // ring - the ring circle widened a small amount inward and outward.
        // No depth test (x-ray fill) so the band reads at full strength even
        // where scene content covers the ring. The view-rotate ring's plane
        // is camera-aligned (perpendicular to the eye-to-anchor direction),
        // matching its drag.
        vec3  side1{0.0f};
        vec3  side2{0.0f};
        float ring_r = radius;
        if (handle == Handle::e_handle_rotate_view) {
            if (context.camera == nullptr) {
                return;
            }
            const vec3 view_dir = normalize(visualizations->get_eye(*context.camera) - center);
            const vec3 ref      = (std::abs(view_dir.y) < 0.9f) ? vec3{0.0f, 1.0f, 0.0f} : vec3{1.0f, 0.0f, 0.0f};
            side1  = normalize(cross(view_dir, ref));
            side2  = normalize(cross(view_dir, side1));
            ring_r = visualizations->get_view_ring_radius();
        } else {
            side1  = rings.frames[ring_index][1];
            side2  = rings.frames[ring_index][2];
            ring_r = radius - (visualizations->get_view_scale() * rings.radius_insets[ring_index]);
        }

        const float half_width = m_context.editor_settings->transform_tool.hover_ring_band_half_width * ring_r;
        const float r_inner    = ring_r - half_width;
        const float r_outer    = ring_r + half_width;
        constexpr int sector_count = 64;
        std::vector<vec3>     band_positions;
        std::vector<uint32_t> band_indices;
        band_positions.reserve(2 * sector_count);
        band_indices.reserve(6 * sector_count);
        for (int i = 0; i < sector_count; ++i) {
            const float theta     = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(sector_count);
            const vec3  direction = std::cos(theta) * side1 + std::sin(theta) * side2;
            band_positions.push_back(center + r_inner * direction);
            band_positions.push_back(center + r_outer * direction);
        }
        for (int i = 0; i < sector_count; ++i) {
            const uint32_t inner_0 = static_cast<uint32_t>(2 * i);
            const uint32_t outer_0 = inner_0 + 1;
            const uint32_t inner_1 = static_cast<uint32_t>(2 * ((i + 1) % sector_count));
            const uint32_t outer_1 = inner_1 + 1;
            band_indices.push_back(inner_0);
            band_indices.push_back(outer_0);
            band_indices.push_back(outer_1);
            band_indices.push_back(inner_0);
            band_indices.push_back(outer_1);
            band_indices.push_back(inner_1);
        }
        // Stencil reference 1, below the rings' 2 (see the layering table in
        // handle_visualizations.cpp): the band overlaps the ring it
        // highlights, and buckets of one reference layer first-drawn-wins in
        // bucket creation order, which is not defined between this triangle
        // bucket and the ring line bucket.
        erhe::renderer::Primitive_renderer triangle_renderer = context.get_gizmo(
            erhe::renderer::Debug_renderer_config{
                .primitive_type    = erhe::graphics::Primitive_type::triangle,
                .stencil_reference = 1,
                .draw_visible      = true,
                .draw_hidden       = true,
                .xray              = true
            }
        );
        triangle_renderer.add_triangles(mat4{1.0f}, vec4{vec3{color}, m_context.editor_settings->transform_tool.hover_ring_band_opacity}, band_positions, band_indices);
    }
}

#pragma endregion Render

void Transform_tool::update_for_view(Scene_view* scene_view)
{
    // Keep the gizmo anchor tracking the live mesh component selection (or the
    // selected points of a point set tool) while idle. Skipped
    // during an active gizmo drag or numeric component edit so the captured
    // initial anchor is not stomped mid-edit.
    if (!is_transform_tool_active() && !is_component_edit_active()) {
        Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
        // Bone mode is not a mesh component mode: a selected bone is an
        // ordinary joint Node, so the gizmo must fall through to the node
        // selection below rather than look for mesh components.
        const bool want_component =
            (mesh_component_selection != nullptr) &&
            is_mesh_component_mode(mesh_component_selection->get_mode());
        shared.settings.uses_selection_frame = m_context.OpenXR && want_component && is_frame_transform_mode(get_component_transform_mode(m_context));
        IPoint_set* point_set = nullptr;
        if (!want_component) {
            // A designated lattice bound into the active scene owns the gizmo
            // (as a Houdini display flag would); then the selected points of
            // the selected curve, then the selected scatter region handle.
            for (IPoint_set* candidate : {static_cast<IPoint_set*>(m_context.lattice_tool), static_cast<IPoint_set*>(m_context.curve_tool), static_cast<IPoint_set*>(m_context.kit_layout_region_tool)}) {
                if ((candidate == nullptr) || !candidate->update_point_set()) {
                    continue;
                }
                candidate->update_hot_point();
                if (m_point_set_transform.update_anchor(*candidate, shared)) {
                    point_set = candidate;
                    break;
                }
            }
        }
        if (want_component) {
            // The mesh component selection owns the gizmo for as long as a
            // mesh component mode is active, anchored or not: an empty
            // component selection leaves shared.entries empty (gizmo hidden),
            // and the node-selection handlers must not rebuild it meanwhile.
            if (is_frame_transform_mode(get_component_transform_mode(m_context))) {
                m_frame_transform.update_anchor(m_context, shared);
            } else {
                m_component_transform.update_anchor(m_context, shared);
            }
            m_component_source = Component_source::mesh_components;
            m_point_set        = nullptr;
        } else if (point_set != nullptr) {
            m_component_source = Component_source::point_set;
            m_point_set        = point_set;
        } else if (!is_node_selection_driving()) {
            // Left component / point set mode: restore the node gizmo.
            m_component_source = Component_source::none;
            m_point_set        = nullptr;
            shared.component_mode = false;
            update_target_nodes(nullptr);
        } else {
            m_component_source = Component_source::none;
            m_point_set        = nullptr;
        }
    }

    // Refresh the visualizations' scene view FIRST: update_transforms()
    // dereferences the visualizations' cached scene view. Refreshing
    // afterwards (as this used to) made that a stale pointer from the
    // previous message -- a use-after-free when the previous viewport had
    // been destroyed (scene closed). Per-view gizmo scoping needs no state
    // here: rendering and picking are both gated on views of the active
    // scene at their call sites.
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        visualizations->update_for_view(scene_view);
    }
    update_transforms();
}

void Transform_tool::evaluate_handles_for(Scene_view& scene_view)
{
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        visualizations->update_for_view(&scene_view);
        visualizations->update_transforms();
    }
}

auto Transform_tool::is_scene_view_of_active_scene(Scene_view* scene_view) const -> bool
{
    if (scene_view == nullptr) {
        return false;
    }
    const std::shared_ptr<Scene_root> view_scene_root   = scene_view->get_scene_root();
    const std::shared_ptr<Scene_root> active_scene_root = m_context.selection->get_active_scene_root();
    return view_scene_root && (view_scene_root == active_scene_root);
}

void Transform_tool::update_visibility()
{
    // Handle visibility is evaluated directly at render / pick time
    // (Handle_visualizations::is_handle_shown); only the transforms and the
    // selection box need refreshing here.
    update_transforms();
}

void Transform_tool::update_transforms()
{
    Handle_visualizations* visualizations = shared.get_visualizations();
    if (visualizations != nullptr) {
        visualizations->set_anchor(shared.world_from_anchor);
        visualizations->update_transforms();
    };
}

void Transform_tool::apply_component_transform(const glm::mat4& updated_world_from_anchor)
{
    // The component path commits through the producer's is_active(), not record_transform_operation().
    if (m_component_source == Component_source::point_set) {
        m_point_set_transform.apply(shared, updated_world_from_anchor);
    } else if (is_frame_rotation_gizmo()) {
        m_frame_transform.apply(m_context, shared, updated_world_from_anchor);
    } else {
        // At the limit of an edit the gizmo stops with the vertices.
        shared.world_from_anchor.set(m_component_transform.apply(m_context, shared, updated_world_from_anchor));
        update_transforms();
        return;
    }
    shared.world_from_anchor.set(updated_world_from_anchor);
    update_transforms();
}

void Transform_tool::begin_component_edit(const Component_edit_origin origin)
{
    if (m_component_source == Component_source::point_set) {
        if (m_point_set != nullptr) {
            m_point_set_transform.begin(*m_point_set, shared, origin);
            update_transforms();
        }
    } else if (is_frame_rotation_gizmo()) {
        m_frame_transform.begin(m_context);
    } else {
        m_component_transform.begin(m_context);
    }
}

void Transform_tool::commit_component_edit()
{
    if (m_point_set_transform.is_active()) {
        m_point_set_transform.commit();
    }
    if (m_component_transform.is_active()) {
        m_component_transform.commit(m_context);
    }
    m_frame_transform.commit(m_context); // does nothing when it is not active
}

auto Transform_tool::get_component_edit_state() const -> const Component_edit_state*
{
    return m_component_transform.get_edit_state();
}

auto Transform_tool::is_component_edit_active() const -> bool
{
    return m_component_transform.is_active() || m_frame_transform.is_active() || m_point_set_transform.is_active();
}

auto Transform_tool::is_hover_in_sphere() const -> bool
{
    return (m_hover_handle == Handle::e_handle_rotate_free) && !shared.settings.uses_selection_frame;
}

auto Transform_tool::is_on_normal_sphere(const Scene_view& scene_view) const -> bool
{
    return (m_hover_state_scene_view == &scene_view) && (m_hover_handle == Handle::e_handle_rotate_free) && m_pick_active && shared.settings.uses_selection_frame;
}

auto Transform_tool::get_sphere_point() const -> std::optional<glm::vec3>
{
    if (m_active_handle == Handle::e_handle_rotate_free) {
        return m_context.rotate_tool->get_sphere_point();
    }
    const bool is_hovered = (m_active_handle == Handle::e_handle_none) && (m_hover_handle == Handle::e_handle_rotate_free) && m_pick_active && shared.settings.uses_selection_frame;
    return is_hovered ? std::optional<glm::vec3>{m_pick_position} : std::nullopt;
}

auto Transform_tool::is_frame_rotation_gizmo() const -> bool
{
    return
        m_frame_transform.is_active() ||
        (
            (m_component_source == Component_source::mesh_components) &&
            !m_component_transform.is_active() &&
            is_frame_transform_mode(get_component_transform_mode(m_context))
        );
}

auto Transform_tool::begin_vector_turn(const Mesh_transform_mode mode, const Frame_edit_corners& corners) -> bool
{
    if (
        m_scalar_drag.active || is_component_edit_active() || is_transform_tool_active() || m_scripted_drag_active ||
        (m_component_source != Component_source::mesh_components)
    ) {
        return false;
    }
    m_frame_transform.begin(m_context, mode, corners);
    return m_frame_transform.is_active();
}

void Transform_tool::apply_vector_turn(const Frame_turn& turn)
{
    m_frame_transform.apply(m_context, turn);
}

auto Transform_tool::is_vector_turn_active() const -> bool
{
    return m_frame_transform.is_active() && (m_frame_transform.get_driver() == Frame_edit_driver::vector);
}

auto Transform_tool::begin_frame_value_edit() -> std::uint64_t
{
    if (m_scalar_drag.active || is_component_edit_active() || is_transform_tool_active() || m_scripted_drag_active) {
        return 0;
    }
    m_frame_transform.begin_values(m_context);
    return m_frame_transform.is_active() ? ++m_frame_value_serial : 0;
}

auto Transform_tool::apply_frame_values(const Frame_values& values) -> Frame_values_refusal
{
    m_frame_transform.apply(m_context, Frame_turn{.kind = Frame_turn::Kind::values, .values = values});
    return m_frame_transform.get_refusal();
}

auto Transform_tool::is_frame_value_edit_active(const std::uint64_t serial) const -> bool
{
    return m_frame_transform.is_active() && (m_frame_transform.get_driver() == Frame_edit_driver::values) && (serial == m_frame_value_serial);
}

void Transform_tool::on_component_transform_mode_changed()
{
    m_context.mesh_component_selection_tool->on_frame_vectors_changed(); // the mode says whether they are shown
    m_frame_transform.mark_anchor_stale();
    if (m_frame_transform.is_active()) {
        cancel_component_edit();
    }
}

void Transform_tool::on_mesh_component_selection_changed()
{
    m_frame_transform.mark_anchor_stale();
    // A fork carries the selection over to its Geometry, which also announces a change.
    if (m_frame_transform.is_active() && !m_frame_transform.is_selection_kept(m_context)) {
        cancel_component_edit();
    }
}

auto Transform_tool::is_pointer_on_handle(Scene_view& scene_view) -> bool
{
    const std::optional<glm::vec3> ray_origin    = scene_view.get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = scene_view.get_control_ray_direction_in_world();
    return ray_origin.has_value() && ray_direction.has_value() && (pick_handle(scene_view, ray_origin.value(), ray_direction.value()) != Handle::e_handle_none);
}

auto Transform_tool::pick_handle(Scene_view& scene_view, const glm::vec3& ray_origin, const glm::vec3& ray_direction) -> Handle
{
    Handle_visualizations* const visualizations = shared.get_visualizations();
    if ((visualizations == nullptr) || !is_scene_view_of_active_scene(&scene_view)) {
        return Handle::e_handle_none;
    }
    evaluate_handles_for(scene_view);
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    const glm::vec3                  eye_position = camera ? visualizations->get_eye(*camera.get()) : ray_origin;
    const std::optional<Handle_pick> pick         = visualizations->pick(eye_position, ray_origin, ray_direction);
    return pick.has_value() ? pick->handle : Handle::e_handle_none;
}

auto Transform_tool::get_gizmo_point_set() const -> const IPoint_set*
{
    return (m_component_source == Component_source::point_set) ? m_point_set : nullptr;
}

auto Transform_tool::is_point_gizmo() const -> bool
{
    const IPoint_set* const point_set = get_gizmo_point_set();
    return (point_set != nullptr) && (point_set->get_point_drawing() == Point_drawing::gizmos);
}

auto Transform_tool::get_shown_handle_tools() const -> Shown_handle_tools
{
    if (is_point_gizmo()) {
        // Only on the hovered point; the selection away from the pointer shows no gizmo.
        return Shown_handle_tools{.translate = m_point_set->get_hot_point().has_value(), .rotate = false, .scale = false};
    }
    if (m_frame_transform.is_active() && (m_frame_transform.get_driver() != Frame_edit_driver::gizmo)) {
        return Shown_handle_tools{.translate = false, .rotate = false, .scale = false};
    }
    if (is_frame_rotation_gizmo()) {
        const Handle_visualizations* const visualizations = shared.get_visualizations();
        const bool is_replaced = (visualizations != nullptr) && visualizations->is_in_viewport() && m_context.mesh_component_selection_tool->has_frame_gizmos();
        return Shown_handle_tools{.translate = false, .rotate = !is_replaced, .scale = false};
    }
    const bool is_one_point = (m_component_source == Component_source::mesh_components) && m_context.mesh_component_selection->is_one_point_selected();
    return Shown_handle_tools{
        .translate = shared.settings.show_translate,
        .rotate    = shared.settings.show_rotate && !is_one_point,
        .scale     = shared.settings.show_scale
    };
}

auto Transform_tool::get_point_set_edit() const -> const IPoint_set*
{
    return m_point_set_transform.get_point_set();
}

auto Transform_tool::begin_scalar_drag(
    const Scalar_edit_kind            kind,
    Viewport_scene_view&              view,
    const Scalar_topology_step* const topology_step
) -> bool
{
    if (m_scalar_drag.active || is_component_edit_active() || is_transform_tool_active() || m_scripted_drag_active) {
        return false;
    }
    if (m_component_source != Component_source::mesh_components) {
        return false;
    }
    const std::optional<glm::vec2> position = view.get_position_in_viewport();
    if (!position.has_value()) {
        return false;
    }
    if (!m_component_transform.begin_scalar(m_context, kind, topology_step)) {
        return false;
    }
    // The active slide vertex is the one nearest to the pointer; edge slide
    // loops orient against it on screen.
    m_component_transform.select_active_slide_vertex(view, position.value());
    m_scalar_drag                = Scalar_drag{};
    m_scalar_drag.active         = true;
    m_scalar_drag.view           = &view;
    m_scalar_drag.start_position = position.value();
    log_trs_tool->info(
        "{} started: {} vertices",
        c_str(kind),
        m_component_transform.get_slide_vertex_count()
    );
    update_scalar_drag();
    return true;
}

// Along the axis of the screen that the slide of the active vertex follows most, so that the edges go with the pointer.
auto Transform_tool::make_slide_scale(const Viewport_scene_view& view) -> bool
{
    Slide_screen_frame frame{};
    if (!m_component_transform.get_active_slide_screen_frame(view, frame)) {
        return false;
    }
    const glm::vec2 side_a        = frame.side_a - frame.origin;
    const glm::vec2 side_b        = frame.side_b - frame.origin;
    const glm::vec2 across        = glm::abs(side_a - side_b);
    const bool      is_horizontal = (across.x >= across.y);
    const float     along_a       = is_horizontal ? side_a.x : side_a.y;
    const float     along_b       = is_horizontal ? side_b.x : side_b.y;
    const float     viewport_size = static_cast<float>(is_horizontal ? view.get_projection_viewport().width : view.get_projection_viewport().height);
    const bool      has_a         = (side_a != glm::vec2{0.0f});
    const bool      has_b         = (side_b != glm::vec2{0.0f});
    constexpr float c_least_length = 120.0f;
    m_scalar_drag.scale = Amount_scale{Amount_scale_parameters{
        .label     = "Slide",
        .axis      = is_horizontal ? Amount_scale_axis::horizontal : Amount_scale_axis::vertical,
        .kind      = Amount_scale_kind::fraction,
        .pointer   = m_scalar_drag.start_position,
        .least     = (has_b || !has_a) ? -1.0f : 0.0f,
        .greatest  = (has_a || !has_b) ?  1.0f : 0.0f,
        .length    = std::clamp(std::max(std::abs(along_a), std::abs(along_b)), c_least_length, std::max(c_least_length, 0.4f * viewport_size)),
        .direction = ((along_a - along_b) >= 0.0f) ? 1.0f : -1.0f
    }};
    return true;
}

void Transform_tool::update_scalar_drag()
{
    if (!m_scalar_drag.active) {
        return;
    }
    if (!m_component_transform.is_scalar_active()) {
        m_scalar_drag = Scalar_drag{}; // ended elsewhere (scene close)
        return;
    }
    if (m_scalar_drag.held) {
        return;
    }
    // The start view is dereferenced only while it is the hovered view; with
    // the pointer elsewhere the drag holds its last step.
    Viewport_scene_view* const view = m_scalar_drag.view;
    if ((view == nullptr) || (get_hover_scene_view() != view)) {
        return;
    }
    const std::optional<glm::vec2> position = view->get_position_in_viewport();
    if (!position.has_value()) {
        return;
    }
    const bool alt   = (m_context.input_state != nullptr) && m_context.input_state->alt;
    const bool clamp = m_scalar_drag.clamp && !alt;
    if (m_scalar_drag.applied && (m_scalar_drag.last_position == position.value()) && (m_scalar_drag.last_clamp == clamp)) {
        return; // nothing changed since the last step
    }
    m_scalar_drag.applied       = true;
    m_scalar_drag.last_position = position.value();
    m_scalar_drag.last_clamp    = clamp;

    const glm::vec2        delta = position.value() - m_scalar_drag.start_position;
    const Scalar_edit_kind kind  = m_component_transform.get_scalar_kind();
    if ((kind == Scalar_edit_kind::vertex_slide) && clamp) {
        m_component_transform.pick_vertex_slide_neighbours(*view, delta);
    }
    // Vertex slide: the drag projected on the edge toward the chosen neighbour, 1 at the neighbour. Edge slide: the value of
    // the scale, positive toward side a.
    float factor = 0.0f;
    if (kind == Scalar_edit_kind::vertex_slide) {
        Slide_screen_frame frame{};
        if (!m_component_transform.get_active_slide_screen_frame(*view, frame)) {
            return;
        }
        const glm::vec2 rail           = frame.side_a - frame.origin;
        const float     length_squared = glm::dot(rail, rail);
        factor = (length_squared > 1e-6f) ? (glm::dot(delta, rail) / length_squared) : 0.0f;
    } else {
        if (!m_scalar_drag.scale.is_active() && !make_slide_scale(*view)) {
            return;
        }
        factor = m_scalar_drag.scale.get_value(position.value());
        if (clamp) {
            factor = std::clamp(factor, m_scalar_drag.scale.get_parameters().least, m_scalar_drag.scale.get_parameters().greatest);
        }
    }
    m_scalar_drag.factor = factor;

    Scalar_input input{};
    input.factor  = factor;
    input.even    = m_scalar_drag.even;
    input.flipped = m_scalar_drag.flipped;
    input.clamp   = clamp;
    m_component_transform.apply_scalar(m_context, input);
}

auto Transform_tool::get_slide_input() const -> Scalar_input
{
    return Scalar_input{.factor = m_scalar_drag.factor, .even = m_scalar_drag.even, .flipped = m_scalar_drag.flipped, .clamp = m_scalar_drag.last_clamp};
}

void Transform_tool::set_slide_input(const Scalar_input& input, const Slide_driver driver)
{
    if (!m_scalar_drag.active || !m_component_transform.is_scalar_active()) {
        return;
    }
    m_scalar_drag.held       = (driver == Slide_driver::window);
    m_scalar_drag.factor     = input.factor;
    m_scalar_drag.even       = input.even;
    m_scalar_drag.flipped    = input.flipped;
    m_scalar_drag.clamp      = input.clamp;
    m_scalar_drag.last_clamp = input.clamp;
    m_component_transform.apply_scalar(m_context, input);
}

void Transform_tool::confirm_scalar_drag()
{
    if (!m_scalar_drag.active) {
        return;
    }
    update_scalar_drag();
    m_scalar_drag = Scalar_drag{};
    m_component_transform.commit(m_context);
}

auto Transform_tool::toggle_scalar_drag_option(const Scalar_drag_option option) -> bool
{
    if (!m_scalar_drag.active) {
        return false;
    }
    switch (option) {
        case Scalar_drag_option::even:    m_scalar_drag.even    = !m_scalar_drag.even;    break;
        case Scalar_drag_option::flipped: m_scalar_drag.flipped = !m_scalar_drag.flipped; break;
        case Scalar_drag_option::clamp:   m_scalar_drag.clamp   = !m_scalar_drag.clamp;   break;
        default: break;
    }
    if (m_scalar_drag.held) {
        set_slide_input(Scalar_input{.factor = m_scalar_drag.factor, .even = m_scalar_drag.even, .flipped = m_scalar_drag.flipped, .clamp = m_scalar_drag.clamp}, Slide_driver::window);
        return true;
    }
    m_scalar_drag.applied = false; // re-apply with the new option
    update_scalar_drag();
    return true;
}

auto Transform_tool::cancel_component_edit() -> bool
{
    m_scalar_drag = Scalar_drag{};
    if (m_point_set_transform.is_active()) {
        m_point_set_transform.cancel();
        log_trs_tool->info("Point edit cancelled");
        return true;
    }
    if (m_frame_transform.is_active()) {
        m_frame_transform.cancel(m_context);
        log_trs_tool->info("Frame rotation cancelled");
        return true;
    }
    if (!m_component_transform.is_active()) {
        return false;
    }
    m_component_transform.cancel(m_context);
    log_trs_tool->info("Mesh component edit cancelled");
    return true;
}

void Transform_tool::cancel_replaced_component_edit()
{
    if (m_component_transform.is_geometry_replaced() || m_frame_transform.is_geometry_replaced()) {
        log_trs_tool->info("The component edit cannot go on: a mesh of it got another geometry, or the edit was refused");
        cancel_component_edit();
    }
}

void Transform_tool::cancel_component_edit_on(const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry)
{
    if (m_component_transform.references_geometry(mesh, geometry) || m_frame_transform.references_geometry(mesh, geometry)) {
        cancel_component_edit();
    }
}

auto Transform_tool::begin_scalar_edit(const Scalar_edit_kind kind, const Scalar_topology_step& topology_step) -> bool
{
    if (m_scalar_drag.active || is_component_edit_active() || is_transform_tool_active() || m_scripted_drag_active) {
        return false;
    }
    if (!m_component_transform.begin_scalar(m_context, kind, &topology_step)) {
        return false;
    }
    log_trs_tool->info("{} started: {} vertices", c_str(kind), m_component_transform.get_slide_vertex_count());
    return true;
}

void Transform_tool::apply_scalar_edit(const Scalar_input& input)
{
    m_component_transform.apply_scalar(m_context, input);
}

void Transform_tool::commit_scalar_edit()
{
    if (m_component_transform.is_scalar_active()) {
        m_component_transform.commit(m_context);
    }
}

auto Transform_tool::is_scalar_edit_active() const -> bool
{
    return m_component_transform.is_scalar_active();
}

auto Transform_tool::get_held_step_label() const -> const std::string*
{
    return m_component_transform.get_held_step_label();
}

auto Transform_tool::run_scalar_edit(
    const Scalar_edit_kind            kind,
    const Scalar_input&               input,
    Scalar_edit_result&               result,
    std::string&                      error,
    const Scalar_topology_step* const topology_step
) -> bool
{
    if (m_scalar_drag.active || is_component_edit_active() || is_transform_tool_active() || m_scripted_drag_active) {
        error = "another transform or component edit is active";
        return false;
    }
    if (!m_component_transform.begin_scalar(m_context, kind, topology_step)) {
        error = (kind == Scalar_edit_kind::edge_slide)
            ? "edge slide refused: needs a live selection whose vertices are each on one or two selected edges, every selected edge manifold or boundary"
            : "vertex slide refused: needs a live selection of vertices with neighbours";
        return false;
    }
    m_component_transform.apply_scalar(m_context, input);
    result.slide_vertices = m_component_transform.get_slide_vertex_count();
    result.loops          = (kind == Scalar_edit_kind::edge_slide) ? m_component_transform.get_slide_loop_count() : 0;
    result.moved_vertices = m_component_transform.count_moved_vertices();
    m_component_transform.commit(m_context);
    return true;
}

void Transform_tool::restore_start_entries()
{
    using namespace erhe::utility;
    for (const Transform_entry& entry : shared.entries) {
        const std::shared_ptr<erhe::scene::Node>& node = entry.node;
        if (!node || test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform)) {
            continue;
        }
        // A target carried by a moved ancestor is not driven, as in adjust_translation().
        if (!has_moved_ancestor_entry(*node) && m_physics_drag.drive(node.get(), entry.world_from_node_before.get_matrix())) {
            continue; // pulled through physics; the simulation writes the node
        }
        node->restore_local_transform(entry.parent_from_node_before, entry.xform_op_stack_before);
    }
    shared.world_from_anchor = shared.world_from_anchor_initial_state;
}

void Transform_tool::restore_start_pose()
{
    restore_start_entries();
    finish_drag_step();
}

void Transform_tool::finish_drag_step()
{
    apply_drag_connector_step();
    follow_layout_preview();
    update_transforms();
}

auto Transform_tool::get_drag_refusal(const Transform_drag_kind kind) const -> std::string
{
    const std::string save_refusal = m_context.operation_stack->get_save_refusal("Transform");
    if (!save_refusal.empty()) {
        return save_refusal;
    }
    if (!shared.component_mode && Physics_driven_drag::is_pull_of_jointed_bodies(shared.entries, kind)) {
        return {};
    }
    return m_context.operation_stack->get_play_refusal("Transform");
}

void Transform_tool::begin_node_edit()
{
    m_node_edit_active = true;
    for (Transform_entry& entry : shared.entries) {
        if (is_moved_by_drag(entry)) {
            adopt_node_pose(m_context, entry);
        }
    }
}

void Transform_tool::give_up_adopted_poses()
{
    m_node_edit_active = false;
    for (Transform_entry& entry : shared.entries) {
        if (entry.has_adopted) {
            give_up_node_edit(m_context, entry);
        }
    }
}

auto Transform_tool::is_moved_by_drag(const Transform_entry& entry) const -> bool
{
    // A locked entry keeps its pose from the selection, which a play's character controller may have left since.
    return entry.node &&
        (m_ik_entries_appended || !erhe::utility::test_bit_set(entry.node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_transform));
}

namespace {

// The simulation writes the node of a dynamic body (one the drag pulls included): where it is belongs to the play.
auto is_simulated(const erhe::scene::Node& node) -> bool
{
    const erhe::physics::IRigid_body* const rigid_body = get_node_rigid_body(node);
    const std::shared_ptr<Scene_root>       scene_root = get_hosting_scene_root(&node);
    return
        (rigid_body != nullptr) && (rigid_body->get_motion_mode() == erhe::physics::Motion_mode::e_dynamic) &&
        scene_root && scene_root->get_scene_play().is_playing();
}

} // anonymous namespace

auto Transform_tool::take_back_node_edit(const std::string& refusal) -> Take_back
{
    std::vector<std::shared_ptr<erhe::scene::Node>> restored;
    for (Transform_entry& entry : shared.entries) {
        if (!is_moved_by_drag(entry) || is_simulated(*entry.node) || !is_node_edit_changed(entry)) {
            continue;
        }
        give_up_node_edit(m_context, entry);
        restored.push_back(entry.node);
    }
    give_up_adopted_poses();
    if (restored.empty()) {
        return Take_back::unchanged;
    }
    log_trs_tool->warn("{}", refusal);
    for (const std::shared_ptr<erhe::scene::Node>& node : restored) {
        m_context.app_message_bus->node_touched.send_message(
            Node_touched_message{.source = Node_touch_source::operation_stack, .node = node.get()}
        );
    }
    return Take_back::restored;
}

auto Transform_tool::record_transform_operation() -> std::string
{
    // The moved layouts get their children from before the drag back; the move hook below records their generation.
    end_layout_preview();
    if (const std::string refusal = m_context.operation_stack->get_play_refusal("Transform"); !refusal.empty()) {
        return (take_back_node_edit(refusal) == Take_back::restored) ? refusal : std::string{};
    }
    m_node_edit_active = false;
    Compound_operation::Parameters compompound_parameters;
    std::vector<Keying_request>    edits;
    bool                           changed = false;
    for (Transform_entry& entry : shared.entries) {
        if (!entry.node) {
            continue;
        }
        Node_edit_end end = end_node_edit(m_context, entry);
        changed = changed || end.is_changed;
        if (end.operation) {
            compompound_parameters.operations.push_back(end.operation);
        }
        edits.push_back(Keying_request{.item = entry.node, .properties = std::move(end.components)});
    }
    if (!changed) {
        // No operation touches the nodes, which places the anchor: a refused drag has left it at the drag's pose.
        update_target_nodes(nullptr);
        return {};
    }

    log_trs_tool->trace("creating transform operation");

    // Autokey (LightWave-style): the keying operation joins the same
    // compound, so a single undo reverts both the transform and the keys.
    if (std::shared_ptr<Operation> keying_operation = make_autokey_operation(m_context, std::move(edits)); keying_operation) {
        compompound_parameters.operations.push_back(std::move(keying_operation));
    }

    // A moved locked kit layout node with a surface setting snaps its pieces to the surface again in the same entry (D3.9).
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (scene_root && (m_context.level_kits != nullptr)) {
        // Step 41: a release snapped to a connector attaches the piece when the recorded poses are a join of the pair.
        const Kit_connector_snap_state& snap_state = m_connector_snap.get_state();
        std::optional<Kit_snap_pair> snap;
        if (snap_state.snapped) {
            snap = Kit_snap_pair{
                .piece            = snap_state.piece.lock(),
                .connector        = snap_state.connector,
                .target           = snap_state.target.lock(),
                .target_connector = snap_state.target_connector
            };
        }
        m_moved_nodes.clear();
        // S2.1, S6.1: the entries the last surface step rested attach to their supports.
        std::vector<Kit_surface_snap> surface_snaps;
        for (const Transform_entry& entry : shared.entries) {
            m_moved_nodes.push_back(entry.node);
            if (m_surface_snapped_options.has_value() && entry.surface_found && entry.node) {
                surface_snaps.push_back(Kit_surface_snap{.node = entry.node, .options = m_surface_snapped_options.value()});
            }
        }
        m_context.level_kits->append_layout_move_operations(
            *scene_root, m_moved_nodes, compompound_parameters.operations, snap.has_value() ? &snap.value() : nullptr, surface_snaps
        );
        m_moved_nodes.clear();
        m_surface_snapped_options.reset();
    }

    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(
            std::move(compompound_parameters)
        )
    );
    return {};
}

auto Transform_tool::begin_scripted_drag(
    const Transform_drag_kind        kind,
    const Surface_options&           surface,
    const Surface_drag_direction     surface_direction_mode,
    const float                      connector_snap_distance,
    const Connector_snap_orientation connector_snap_orientation
) -> std::string
{
    if ((m_active_handle != Handle::e_handle_none) || m_scripted_drag_active) {
        return "Drag refused: a pointer drag is active";
    }
    if (shared.component_mode || shared.entries.empty()) {
        return "Drag refused: no node is selected";
    }
    if (std::string refusal = get_drag_refusal(kind); !refusal.empty()) {
        return refusal;
    }
    begin_node_edit();
    m_scripted_drag_active = true;
    // The subtool a gizmo press on a handle of this kind makes active, so the
    // drag is the interactive one in every respect the adjust_*() paths check
    // (a translate drag of a bone solves IK, try_translate_ik()). Its begin()
    // is not called: that resolves pointer rays, which a scripted drag has
    // none of.
    m_active_tool =
        (kind == Transform_drag_kind::scale)  ? static_cast<Subtool*>(m_context.scale_tool)  :
        (kind == Transform_drag_kind::rotate) ? static_cast<Subtool*>(m_context.rotate_tool) :
                                                static_cast<Subtool*>(m_context.move_tool);
    m_physics_drag.begin(shared.entries, kind);
    m_drag_surface           = (kind == Transform_drag_kind::translate) ? surface : Surface_options{};
    m_drag_surface_direction = surface_direction_mode;
    m_drag_orient_half_turn.reset();
    m_connector_snap_axis_mode = Connector_snap_axis_mode::full_offset; // no handle: the full offset
    begin_connector_snap(connector_snap_distance, get_effective_orientation(connector_snap_orientation, surface.orient));
    return {};
}

auto Transform_tool::end_scripted_drag() -> std::string
{
    if (!m_scripted_drag_active) {
        return {};
    }
    std::string refusal = record_transform_operation();
    m_physics_drag.end();
    end_layout_preview();
    m_connector_snap.end();
    m_scripted_drag_active = false;
    m_active_tool          = nullptr;
    m_drag_surface         = Surface_options{};
    m_drag_surface_direction = Surface_drag_direction::explicit_vector;
    m_drag_orient_half_turn.reset();
    end_ik_drag();
    return refusal;
}

auto Transform_tool::is_scripted_drag_active() const -> bool
{
    return m_scripted_drag_active;
}

auto Transform_tool::is_node_pointer_drag_active() const -> bool
{
    return !m_scripted_drag_active && !shared.component_mode && is_transform_tool_active();
}

auto Transform_tool::cancel_node_drag() -> bool
{
    const bool pointer_drag = is_node_pointer_drag_active();
    if (!pointer_drag && !m_scripted_drag_active) {
        return false;
    }
    if (m_active_tool != nullptr) {
        m_active_tool->cancel();
    }
    // The moved layouts get their children from before the drag back.
    end_layout_preview();
    m_physics_drag.end();
    m_connector_snap.end();
    for (Transform_entry& entry : shared.entries) {
        if (is_moved_by_drag(entry) && !is_simulated(*entry.node)) {
            give_up_node_edit(m_context, entry);
        }
    }
    m_node_edit_active = false;
    m_scripted_drag_active = false;
    m_active_handle        = Handle::e_handle_none;
    m_active_tool          = nullptr;
    m_drag_scene_view      = nullptr;
    m_drag_surface         = Surface_options{};
    m_drag_surface_direction = Surface_drag_direction::explicit_vector;
    m_drag_orient_half_turn.reset();
    shared.initial_drag_position_distance_to_camera = 0.0;
    // end_ik_drag() rebuilds the entries when the IK drag appended joints; otherwise the rebuild is here.
    const bool entries_rebuilt = m_ik_entries_appended;
    end_ik_drag();
    if (!entries_rebuilt) {
        update_target_nodes(nullptr);
    }
    if (pointer_drag) {
        // The held button moves nothing more and its release records nothing.
        m_drag_command.set_inactive();
    }
    log_trs_tool->info("Transform drag cancelled");
    return true;
}

auto Transform_tool::cancel_node_drag_in(const erhe::Item_host* const item_host) -> bool
{
    const bool holds_node = std::any_of(
        shared.entries.begin(), shared.entries.end(),
        [item_host](const Transform_entry& entry) -> bool { return entry.node && (entry.node->get_item_host() == item_host); }
    );
    return holds_node && cancel_node_drag();
}

auto Transform_tool::is_node_pulled_through_physics(const erhe::scene::Node* const node) const -> bool
{
    return m_physics_drag.is_spring_driven(node);
}

void Transform_tool::create_node_from_anchor()
{
    if (m_context.operation_stack->refuse_during_play("Create node from frame")) {
        return;
    }
    // Resolve the scene root for the new node (handles selection / viewport /
    // single-scene fallbacks). The new node is parented to the scene root, so its
    // parent space equals world space and the gizmo anchor frame can be baked in
    // directly.
    Scene_root* scene_root = m_context.scene_commands->get_scene_root(static_cast<erhe::scene::Node*>(nullptr));
    if (scene_root == nullptr) {
        return;
    }
    const std::shared_ptr<erhe::scene::Node> root_node = scene_root->get_hosted_scene()->get_root_node();
    if (!root_node) {
        return;
    }

    auto new_node = std::make_shared<erhe::scene::Xform>("frame node");
    new_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    new_node->set_parent_from_node(shared.world_from_anchor);

    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = m_context,
                .item    = new_node,
                .parent  = root_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );
}

Edit_state::Edit_state()
{
}

Edit_state::Edit_state(
    Transform_tool_shared& shared,
    Transform_tool&        transform_tool,
    Rotation_inspector&    rotation_inspector,
    Property_editor&       property_editor
)
{
    static_cast<void>(property_editor);
    const bool component_mode = shared.component_mode;
    const bool has_target       = component_mode || !shared.entries.empty();
    const bool is_rotation_only = transform_tool.is_frame_rotation_gizmo();
    if (!has_target) {
        // The rows stay, disabled, with the values of an identity transform.
        static const erhe::scene::Trs_transform identity{};
        m_use_world_mode     = true;
        m_transform          = &identity;
        m_rotation_transform = &identity;
    } else if (component_mode) {
        // Mesh component editing: there is no node; all edits are world-space deltas
        // around the selection-centroid anchor.
        m_multiselect        = false;
        m_first_node         = nullptr;
        m_world_from_parent  = glm::mat4{1.0f};
        m_use_world_mode     = true;
        m_transform          = &shared.world_from_anchor;
        m_rotation_transform = &shared.world_from_anchor;
    } else {
        m_multiselect       = shared.entries.size() > 1;
        m_first_node        = shared.entries.front().node;
        m_world_from_parent = m_first_node->world_from_parent();
        m_use_world_mode    = !shared.settings.is_local() || m_multiselect;
        shared.world_from_origin = shared.get_world_from_origin();

        m_transform =
            m_use_world_mode
                ? &shared.world_from_origin
                : &shared.entries.front().node->parent_from_node_transform();

        m_rotation_transform =
            (m_use_world_mode || m_multiselect)
                ? &shared.world_from_origin
                : &shared.entries.front().node->parent_from_node_transform();
    }

    m_scale       = m_transform->get_scale      ();
    m_rotation    = m_rotation_transform->get_rotation();
    m_translation = m_transform->get_translation();
    m_skew        = m_transform->get_skew       ();

    // Channel locks grey out the locked components' widgets for the single
    // node in local mode - the only case where a field maps one-to-one to a
    // local component (the commit paths mask locked components in every
    // case, world/multiselect edits included).
    if (!component_mode && !m_multiselect && !m_use_world_mode && m_first_node) {
        using namespace erhe::utility;
        const uint64_t flags = m_first_node->get_flag_bits();
        m_lock_translation = {
            test_bit_set(flags, erhe::Item_flags::lock_translation_x),
            test_bit_set(flags, erhe::Item_flags::lock_translation_y),
            test_bit_set(flags, erhe::Item_flags::lock_translation_z)
        };
        m_lock_rotation = {
            test_bit_set(flags, erhe::Item_flags::lock_rotation_x),
            test_bit_set(flags, erhe::Item_flags::lock_rotation_y),
            test_bit_set(flags, erhe::Item_flags::lock_rotation_z)
        };
        m_lock_scale = {
            test_bit_set(flags, erhe::Item_flags::lock_scale_x),
            test_bit_set(flags, erhe::Item_flags::lock_scale_y),
            test_bit_set(flags, erhe::Item_flags::lock_scale_z)
        };
    }

    const glm::mat4 m           = m_transform->get_matrix();
    const float     determinant = glm::determinant(m);
    if (determinant < 0.0f) {
        ImGui::Text("Negative determinant (%.9f)", determinant);
    }

    bool euler_matches_gizmo = true;
    if (has_target && !component_mode) {
        const std::shared_ptr<erhe::scene::Node> first_parent = m_first_node->get_parent_node();
        euler_matches_gizmo = !m_multiselect &&
            (
                !m_use_world_mode ||
                !first_parent ||
                first_parent == m_first_node->get_scene()->get_root_node()
            );
    }

    using namespace erhe::imgui;

    Property_editor& p = property_editor;
    p.reset();

    p.add_entry(
        Property_row_id::transform_translation, "Translation",
        [this, is_rotation_only]() {
            ImGui::BeginDisabled(is_rotation_only);
            const ImGuiSliderFlags flags =
                ImGuiSliderFlags_NoRoundToFormat |
                ImGuiSliderFlags_ColorMarkers |
                (m_lock_translation[0] ? ImGuiSliderFlags_LockComponent0 : 0) |
                (m_lock_translation[1] ? ImGuiSliderFlags_LockComponent1 : 0) |
                (m_lock_translation[2] ? ImGuiSliderFlags_LockComponent2 : 0);
            ImGui::PushStyleColor(ImGuiCol_ColorMarker0, get_drag_color(0, m_lock_translation[0]));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker1, get_drag_color(1, m_lock_translation[1]));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker2, get_drag_color(2, m_lock_translation[2]));
            m_translate_state.combine(
                make_drag_vec3(m_translation, {}, {}, 0.02f, flags, "##Translation", "%.4f")
            );
            ImGui::PopStyleColor(3);
            ImGui::EndDisabled();
        }
    );

    p.push_group(Property_row_id::transform_rotation, "Rotation", ImGuiTreeNodeFlags_DefaultOpen);
    // Per-component rotation disabling is not expressible in the rotation
    // inspector's widgets (quaternion / axis-angle views mix axes, and the
    // inspector registers deferred entries of its own); rotation locks are
    // enforced by the commit path (apply_rotation_edit masks locked
    // components in every case).
    rotation_inspector.imgui(m_rotate_quaternion_state, m_rotate_euler_state, m_rotate_axis_angle_state, m_rotation, euler_matches_gizmo, p);
    p.pop_group();

    p.add_entry(
        Property_row_id::transform_scale, "Scale",
        [this, is_rotation_only]() {
            ImGui::BeginDisabled(is_rotation_only);
            const ImGuiSliderFlags flags =
                ImGuiSliderFlags_NoRoundToFormat |
                ImGuiSliderFlags_ColorMarkers |
                (m_lock_scale[0] ? ImGuiSliderFlags_LockComponent0 : 0) |
                (m_lock_scale[1] ? ImGuiSliderFlags_LockComponent1 : 0) |
                (m_lock_scale[2] ? ImGuiSliderFlags_LockComponent2 : 0);
            ImGui::PushStyleColor(ImGuiCol_ColorMarker0, get_drag_color(0, m_lock_scale[0]));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker1, get_drag_color(1, m_lock_scale[1]));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker2, get_drag_color(2, m_lock_scale[2]));
            m_scale_state.combine(
                make_drag_vec3(m_scale, {}, {}, 0.02f, flags, "##Scale", "%.4f")
            );
            ImGui::PopStyleColor(3);
            ImGui::EndDisabled();
        }
    );

    p.add_entry(
        Property_row_id::transform_skew, "Skew",
        [this, is_rotation_only]() {
            ImGui::BeginDisabled(is_rotation_only);
            const ImGuiSliderFlags flags = ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_ColorMarkers;
            ImGui::PushStyleColor(ImGuiCol_ColorMarker0, get_drag_color(0, false));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker1, get_drag_color(1, false));
            ImGui::PushStyleColor(ImGuiCol_ColorMarker2, get_drag_color(2, false));
            m_skew_state.combine(
                make_drag_vec3(m_skew, {}, {}, 0.02f, flags, "##Skew", "%.4f")
            );
            ImGui::PopStyleColor(3);
            ImGui::EndDisabled();
        }
    );

    ImGui::BeginDisabled(!has_target);
    p.show_entries();
    ImGui::EndDisabled();

    if (!has_target) {
        rotation_inspector.set_active(false);
        return;
    }

    if (m_translate_state.value_changed) {
        transform_tool.apply_translation_edit(m_translation, !m_use_world_mode);
    }

    if (m_rotate_quaternion_state.value_changed) {
        rotation_inspector.update_from_quaternion();
    }
    if (m_rotate_euler_state.value_changed) {
        rotation_inspector.update_matrix_and_quaternion_from_euler_angles();
    }
    if (m_rotate_axis_angle_state.value_changed) {
        rotation_inspector.update_from_axis_angle();
    }
    erhe::imgui::Value_edit_state rotate_state;
    rotate_state.combine(m_rotate_quaternion_state);
    rotate_state.combine(m_rotate_euler_state);
    rotate_state.combine(m_rotate_axis_angle_state);

    rotation_inspector.set_active(rotate_state.active);

    if (rotate_state.value_changed) {
        transform_tool.apply_rotation_edit(rotation_inspector.get_quaternion(), !m_use_world_mode);
    }

    if (m_scale_state.value_changed) {
        transform_tool.apply_scale_edit(m_scale, !m_use_world_mode);
    }

    if (m_skew_state.value_changed) {
        transform_tool.apply_skew_edit(m_skew, !m_use_world_mode);
    }

    Value_edit_state edit_state;
    edit_state.combine(m_translate_state);
    edit_state.combine(rotate_state);
    edit_state.combine(m_scale_state);
    edit_state.combine(m_skew_state);

    if (edit_state.edit_ended) {
        if (component_mode) {
            transform_tool.commit_component_edit();
        } else {
            static_cast<void>(transform_tool.record_transform_operation());
        }
    }
}

auto Transform_tool::get_rotation_inspector() const -> const Rotation_inspector&
{
    return m_rotation;
}

auto Transform_tool::get_rotate_ring_frames(const glm::mat3& basis) const -> Rotate_ring_frames
{
    Rotate_ring_frames result;
    for (int k = 0; k < 3; ++k) {
        result.frames[k] = glm::mat3{basis[k], basis[(k + 1) % 3], basis[(k + 2) % 3]};
    }

    // The gimbal describes the Euler angles the Rotation inspector shows:
    // a single node's rotation, relative to its parent in Local mode and to
    // world otherwise (the same frames Edit_state gives the inspector).
    const bool single_node = !shared.component_mode && (shared.entries.size() == 1);
    if (
        m_rotation.is_orthogonal_gizmo() ||
        !single_node ||
        (m_rotation.get_representation() != Rotation_inspector::Representation::e_euler_angles)
    ) {
        return result;
    }
    const std::shared_ptr<erhe::scene::Node>& node = shared.entries.front().node;
    if (!node) {
        return result;
    }
    glm::quat reference_from_rotation{1.0f, 0.0f, 0.0f, 0.0f}; // world from the Euler angles' base frame
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    if (shared.settings.is_local()) {
        rotation                = glm::normalize(node->parent_from_node_transform().get_rotation());
        reference_from_rotation = glm::normalize(node->world_from_node_transform().get_rotation() * glm::inverse(rotation));
    } else {
        rotation = glm::normalize(shared.world_from_anchor.get_rotation());
    }

    const Rotation_inspector::Euler_angle_order order = m_rotation.get_euler_order();
    const int axes[3] = {
        Rotation_inspector::get_euler_axis(order, 0),
        Rotation_inspector::get_euler_axis(order, 1),
        Rotation_inspector::get_euler_axis(order, 2)
    };

    // Prefer the angles the inspector shows (it keeps them continuous past
    // +-180 deg); extract fresh ones when they no longer give this rotation.
    float angles[3] = {m_rotation.get_euler_value(0), m_rotation.get_euler_value(1), m_rotation.get_euler_value(2)};
    const glm::quat shown = erhe::math::euler_angles_to_quaternion(axes[0], axes[1], axes[2], angles[0], angles[1], angles[2]);
    if (std::abs(glm::dot(shown, rotation)) < 0.99999f) {
        erhe::math::quaternion_to_euler_angles(rotation, axes[0], axes[1], axes[2], angles[0], angles[1], angles[2]);
    }

    // R = R_A(t1) * R_B(t2) * R_C(t3): ring 0 turns about A in the base
    // frame, ring 1 about B after R_A(t1), ring 2 about C after
    // R_A(t1) * R_B(t2) (the node's own axis).
    const glm::vec3 unit_axes[3] = {glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 0.0f, 1.0f}};
    glm::quat frame = reference_from_rotation;
    for (int k = 0; k < 3; ++k) {
        const glm::mat3 m = glm::mat3_cast(frame);
        const int       a = axes[k];
        result.frames[k] = glm::mat3{m[a], m[(a + 1) % 3], m[(a + 2) % 3]};
        const ImVec4 color = get_drag_color(static_cast<std::size_t>(Rotation_inspector::get_euler_axis2(order, k)), false);
        result.colors[k] = glm::vec4{color.x, color.y, color.z, color.w};
        frame = glm::normalize(frame * glm::angleAxis(angles[k], unit_axes[a]));
    }
    const float gap = m_context.editor_settings->transform_tool.gimbal_ring_gap;
    for (int k = 0; k < 3; ++k) {
        result.radius_insets[k] = static_cast<float>(2 - k) * gap;
    }
    result.gimbal_lock_warning = Rotation_inspector::gimbal_lock_warning(order, angles[1]);
    result.euler_gimbal        = true;
    return result;
}

void Transform_tool::transform_properties()
{
    const Play_gate_scope play_gate{*m_context.operation_stack, m_context.operation_stack->get_play_hold(), "Transform", Play_gate_extent::group};
    m_edit_state = Edit_state(shared, *this, m_rotation, m_property_editor);
}

}

