#include "level/kit_piece_handle_tool.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"
#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/transform_tool_config.hpp"
#include "editor_log.hpp"
#include "input_state.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece_handle_drag.hpp"
#include "level/level_kits.hpp"
#include "level/level_queries.hpp"
#include "operations/operation_stack.hpp"
#include "prefabs/instance_structure.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"
#include "transform/transform_tool.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace editor {

Kit_piece_handle_drag_command::Kit_piece_handle_drag_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Kit_piece_handle_tool.drag"}
    , m_context{context}
{
}

void Kit_piece_handle_drag_command::try_ready()
{
    if (m_context.kit_piece_handle_tool->on_drag_ready()) {
        set_ready();
    }
}

auto Kit_piece_handle_drag_command::try_call() -> bool
{
    return drag(Kit_pointer_motion::moved);
}

auto Kit_piece_handle_drag_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        return drag(Kit_pointer_motion::still); // the press: the input holds the button, not a motion
    }
    // Commands::tick() also calls an active drag once per frame, with no motion.
    const glm::vec2 motion = input.variant.vector2.relative_value;
    return drag((motion != glm::vec2{0.0f}) ? Kit_pointer_motion::moved : Kit_pointer_motion::still);
}

auto Kit_piece_handle_drag_command::drag(const Kit_pointer_motion motion) -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        set_active();
    }
    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }
    const bool still_active = m_context.kit_piece_handle_tool->on_drag(motion);
    if (!still_active) {
        set_inactive();
    }
    return still_active;
}

void Kit_piece_handle_drag_command::on_inactive()
{
    m_context.kit_piece_handle_tool->on_drag_released();
}

Kit_piece_handle_cancel_drag_command::Kit_piece_handle_cancel_drag_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Kit_piece_handle_tool.cancel_drag"}
    , m_context{context}
{
}

auto Kit_piece_handle_cancel_drag_command::try_call() -> bool
{
    return m_context.kit_piece_handle_tool->cancel_pointer_drag();
}

Kit_piece_handle_tool::Kit_piece_handle_tool(
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Headset_view&             headset_view,
    Tools&                    tools
)
    : Tool                          {context, tools, Tool_flags::background}
    , m_drag_command                {commands, context}
    , m_cancel_drag_command         {commands, context}
    , m_drag_redirect_update_command{commands, m_drag_command}
    , m_drag_enable_command         {commands, m_drag_redirect_update_command}
{
    set_base_priority(c_priority);
    set_description  ("Kit Piece Parameter Handles");

    // Any modifiers: Ctrl (snap) and Alt (anchor) may be held at the press and at Escape.
    m_drag_command.set_host(this);
    commands.register_command          (&m_drag_command);
    commands.bind_command_to_mouse_drag(&m_drag_command, erhe::window::Mouse_button_left, true);
    m_cancel_drag_command.set_host(this);
    commands.register_command   (&m_cancel_drag_command);
    commands.bind_command_to_key(&m_cancel_drag_command, erhe::window::Key_escape, erhe::commands::Button_trigger::Button_pressed);

#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::xr::Headset* const    headset  = headset_view.get_headset();
    erhe::xr::Xr_actions* const xr_right = (headset != nullptr) ? headset->get_actions_right() : nullptr;
    if (xr_right != nullptr) {
        commands.bind_command_to_xr_boolean_action(&m_drag_enable_command, xr_right->trigger_click, erhe::commands::Button_trigger::Any);
        commands.bind_command_to_xr_boolean_action(&m_drag_enable_command, xr_right->a_click,       erhe::commands::Button_trigger::Any);
        commands.bind_command_to_update           (&m_drag_redirect_update_command);
    }
#else
    static_cast<void>(headset_view);
#endif

    m_selection_subscription = app_message_bus.selection.subscribe(
        [this](Selection_message&) {
            update_target();
        }
    );
    // A value change, its undo, a replace and each step of a live preview.
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message& message) {
            if (message.mesh && (message.mesh->is_selected() || (message.mesh == m_target.lock()))) {
                update_target();
            }
        }
    );
    // A layout's lock decides whether its selected child has handles.
    m_kit_layout_changed_subscription = app_message_bus.kit_layout_changed.subscribe(
        [this](Kit_layout_changed_message&) {
            update_target();
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(message);
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(message);
        }
    );
    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message& message) {
            on_hover_scene_view(message);
        }
    );
    // Both decide whether a view shows the handles (get_target_in_view()).
    m_tool_select_subscription = app_message_bus.tool_select.subscribe(
        [this](Tool_select_message&) {
            on_handles_hidden();
        }
    );
    m_mesh_component_mode_changed_subscription = app_message_bus.mesh_component_mode_changed.subscribe(
        [this](Mesh_component_mode_changed_message&) {
            on_handles_hidden();
        }
    );
}

void Kit_piece_handle_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    if ((message.destroyed_scene_view != nullptr) && m_pointer_drag.has_value() && (m_pointer_drag.value().scene_view == message.destroyed_scene_view)) {
        cancel_pointer_drag();
        m_pointer_drag.reset();
    }
}

void Kit_piece_handle_tool::on_items_removed(const Items_removed_message& message)
{
    const std::shared_ptr<erhe::scene::Mesh> target = m_target.lock();
    if (target && message.removed->lookup.contains(target.get())) {
        set_target({});
    }
}

void Kit_piece_handle_tool::on_close_scene(const Close_scene_message& message)
{
    const std::shared_ptr<erhe::scene::Mesh> target = m_target.lock();
    if (!target) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(target.get());
    if (!scene_root || (scene_root == message.scene_root)) {
        set_target({});
    }
}

void Kit_piece_handle_tool::set_target(const std::shared_ptr<erhe::scene::Mesh>& target)
{
    if (target != m_target.lock()) {
        m_target = target;
        m_hovered.reset();
    }
    if (!target) {
        m_handle_shapes.clear();
    }
}

void Kit_piece_handle_tool::update_target()
{
    const Level_kits* const level_kits = m_context.level_kits;
    if ((m_context.selection == nullptr) || (level_kits == nullptr)) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected = m_context.selection->get_selected_items();
    const std::shared_ptr<erhe::scene::Mesh> mesh = (selected.size() == 1) ? std::dynamic_pointer_cast<erhe::scene::Mesh>(selected.front()) : std::shared_ptr<erhe::scene::Mesh>{};
    if (
        !mesh ||
        !get_hosting_scene_root(mesh.get()) ||
        is_instance_structure_protected(*mesh) ||
        find_locking_kit_layout(*mesh) ||
        !level_kits->read_shown_values(*mesh, m_values).empty()
    ) {
        set_target({});
        on_handles_hidden();
        return;
    }
    get_kit_handle_shapes(m_values, mesh_local_bounds(*mesh), m_handle_shapes);
    // A live drag keeps its target at a step where no handle applies: this runs inside the step's own message.
    const bool dragged = is_pointer_drag_live() && (level_kits->get_preview_node() == mesh);
    if (m_handle_shapes.empty() && !dragged) {
        set_target({});
        on_handles_hidden();
        return;
    }
    set_target(mesh);
    if (m_hovered.has_value() && (find_handle_shape(m_hovered.value().index) == nullptr)) {
        m_hovered.reset(); // a replaced shape, or a value at which the handle does not apply
    }
}

auto Kit_piece_handle_tool::find_handle_shape(const std::size_t handle_index) const -> const Kit_handle_shape*
{
    const std::vector<Kit_handle_shape>::const_iterator i = std::find_if(
        m_handle_shapes.begin(), m_handle_shapes.end(), [handle_index](const Kit_handle_shape& shape) -> bool { return shape.handle_index == handle_index; }
    );
    return (i != m_handle_shapes.end()) ? &*i : nullptr;
}

auto Kit_piece_handle_tool::get_target() const -> std::shared_ptr<erhe::scene::Mesh>
{
    return m_target.lock();
}

auto Kit_piece_handle_tool::get_hovered_handle() const -> std::optional<std::size_t>
{
    return m_hovered.has_value() ? std::optional<std::size_t>{m_hovered.value().index} : std::nullopt;
}

auto Kit_piece_handle_tool::get_dragged_handle() const -> std::optional<std::size_t>
{
    const Level_kits* const            level_kits = m_context.level_kits;
    const Kit_piece_handle_drag* const drag       = (level_kits != nullptr) ? level_kits->get_handle_drag() : nullptr;
    if ((drag == nullptr) || (level_kits->get_preview_node() != m_target.lock())) {
        return std::nullopt;
    }
    return drag->get_handle_index();
}

auto Kit_piece_handle_tool::get_readout(std::string& out_value, std::string& out_change) const -> std::optional<std::size_t>
{
    out_value .clear();
    out_change.clear();
    const std::optional<std::size_t> dragged = get_dragged_handle();
    const std::optional<std::size_t> index   = dragged.has_value() ? dragged : get_hovered_handle();
    if (!index.has_value() || m_target.expired()) {
        return std::nullopt;
    }
    const std::string& parameter = m_values.get_shape()->handles[index.value()].parameter;
    const float        value     = m_values.get_float(parameter);
    fmt::format_to(std::back_inserter(out_value), "{} {:.3f} m", parameter, value);
    if (dragged.has_value()) {
        const float change = value - m_context.level_kits->get_handle_drag()->get_start_values().get_float(parameter);
        fmt::format_to(std::back_inserter(out_change), "{:+.3f} m", (std::abs(change) < 0.0005f) ? 0.0f : change);
    }
    return index;
}

auto Kit_piece_handle_tool::is_pointer_drag_live() const -> bool
{
    if (!m_pointer_drag.has_value()) {
        return false;
    }
    const Kit_piece_handle_drag* const drag = m_context.level_kits->get_handle_drag();
    return (drag != nullptr) && (drag->get_source() == Kit_handle_drag_source::pointer);
}

auto Kit_piece_handle_tool::read_pointer(Scene_view& scene_view) const -> Pointer_sample
{
    const Input_state& input_state = *m_context.input_state;
    Pointer_sample     sample{.control = input_state.control, .alt = input_state.alt};
    const Viewport_scene_view* const viewport_scene_view = scene_view.as_viewport_scene_view();
    if (viewport_scene_view != nullptr) {
        sample.position = glm::vec3{viewport_scene_view->get_position_in_viewport().value_or(glm::vec2{0.0f}), 0.0f};
    } else {
        sample.position  = scene_view.get_control_ray_origin_in_world   ().value_or(glm::vec3{0.0f});
        sample.direction = scene_view.get_control_ray_direction_in_world().value_or(glm::vec3{0.0f});
    }
    return sample;
}

auto Kit_piece_handle_tool::measure_pointer(const Pointer_drag& drag) const -> std::optional<float>
{
    // The commands run before the frame's hover update: a viewport's control ray is still that of the previous pointer position.
    Viewport_scene_view* const viewport_scene_view = drag.scene_view->as_viewport_scene_view();
    if (viewport_scene_view != nullptr) {
        viewport_scene_view->update_hover(true);
    }
    const std::optional<glm::vec3> ray_origin    = drag.scene_view->get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = drag.scene_view->get_control_ray_direction_in_world();
    const std::optional<glm::vec3> point         = drag.scene_view->get_closest_point_on_line(drag.grab, drag.grab + drag.direction);
    // Past the direction's vanishing point the lines meet behind the eye.
    if (!ray_origin.has_value() || !ray_direction.has_value() || !point.has_value() || !(glm::dot(point.value() - ray_origin.value(), ray_direction.value()) > 0.0f)) {
        return std::nullopt;
    }
    // Near it a pixel is a jump to the parameter's limit.
    if (!(glm::length(glm::cross(glm::normalize(ray_direction.value()), drag.direction)) >= c_min_drag_sine)) {
        return std::nullopt;
    }
    return glm::dot(point.value() - drag.grab, drag.direction);
}

auto Kit_piece_handle_tool::get_drag_options(const Pointer_sample& sample) const -> Kit_handle_drag_options
{
    // The Move tool's snap: its switch, or Ctrl held.
    const Transform_tool_settings& settings = m_context.transform_tool->shared.settings;
    Kit_handle_drag_options options{.anchor = sample.alt ? Kit_handle_anchor::about_origin : Kit_handle_anchor::opposite_held};
    if (settings.translate_snap_enable || sample.control) {
        options.snap      = m_context.editor_settings->transform_tool.translate_snap_absolute ? Kit_handle_snap::absolute : Kit_handle_snap::relative;
        options.snap_step = settings.translate_snap;
    }
    return options;
}

auto Kit_piece_handle_tool::on_drag_ready() -> bool
{
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || !m_hovered.has_value() || (m_hovered.value().scene_view != scene_view)) {
        return false;
    }
    const std::shared_ptr<erhe::scene::Mesh> target       = get_target_in_view(*scene_view);
    const std::size_t                        index        = m_hovered.value().index;
    const Kit_handle_shape* const            handle_shape = find_handle_shape(index);
    if (!target || (handle_shape == nullptr)) {
        return false;
    }
    if (m_context.operation_stack->refuse_gesture_during_play("Parameter handle drag")) {
        return false;
    }
    const glm::vec3   direction = glm::mat3{target->world_from_node()} * handle_shape->direction;
    const std::string refusal   = m_context.level_kits->begin_handle_drag(target, index, Kit_handle_drag_source::pointer);
    if (!refusal.empty()) {
        m_context.operation_stack->note_refusal(refusal);
        return false;
    }
    m_pointer_drag = Pointer_drag{
        .scene_view = scene_view,
        .grab       = m_hovered.value().position,
        .direction  = glm::normalize(direction),
        .sample     = read_pointer(*scene_view)
    };
    m_pointer_drag.value().origin = measure_pointer(m_pointer_drag.value()).value_or(0.0f);
    m_pointer_drag.value().offset = m_pointer_drag.value().origin;
    return true;
}

auto Kit_piece_handle_tool::on_drag(const Kit_pointer_motion motion) -> bool
{
    if (!is_pointer_drag_live()) {
        return false;
    }
    // The sample trails the motion events by a frame, so it is compared here rather than read at the event.
    Pointer_drag&        drag   = m_pointer_drag.value();
    const Pointer_sample sample = read_pointer(*drag.scene_view);
    const bool           same   = (sample == drag.sample);
    drag.sample = sample;
    if (!drag.moved) {
        // Until the first motion event a new position is motion from before the press.
        if (!same) {
            drag.origin = measure_pointer(drag).value_or(drag.origin);
            drag.offset = drag.origin;
        }
        drag.moved = (motion == Kit_pointer_motion::moved);
        return true;
    }
    if (same) {
        return true;
    }
    drag.offset = measure_pointer(drag).value_or(drag.offset);
    const std::string refusal = m_context.level_kits->step_handle_drag(drag.offset - drag.origin, get_drag_options(sample));
    if (!refusal.empty()) {
        log_scene->trace("Kit piece: a parameter handle drag keeps its last step: {}", refusal);
    }
    return is_pointer_drag_live();
}

void Kit_piece_handle_tool::on_drag_released()
{
    if (is_pointer_drag_live()) {
        if (!m_pointer_drag.value().moved) {
            cancel_pointer_drag();
        } else if (on_drag(Kit_pointer_motion::still)) { // to where the pointer is now
            const Kit_set_parameters_result result = m_context.level_kits->release_handle_drag();
            if (!result.error.empty()) {
                log_scene->warn("Kit piece: a parameter handle drag was not recorded: {}", result.error);
            }
        }
    }
    m_pointer_drag.reset();
}

auto Kit_piece_handle_tool::cancel_pointer_drag() -> bool
{
    if (!is_pointer_drag_live()) {
        return false;
    }
    m_context.level_kits->cancel_parameter_preview();
    return true;
}

void Kit_piece_handle_tool::on_handles_hidden()
{
    if (is_pointer_drag_live() && !get_target_in_view(*m_pointer_drag.value().scene_view)) {
        cancel_pointer_drag();
    }
}

auto Kit_piece_handle_tool::get_target_in_view(Scene_view& scene_view) const -> std::shared_ptr<erhe::scene::Mesh>
{
    std::shared_ptr<erhe::scene::Mesh> target = m_target.lock();
    if (!target || !scene_view.get_debug_visualizations_settings().parameter_handles) {
        return {};
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view.get_scene_root();
    if (!scene_root || (target->get_item_host() != scene_root.get())) {
        return {};
    }
    const Tool* const priority_tool = (m_context.tools != nullptr) ? m_context.tools->get_priority_tool() : nullptr;
    if ((priority_tool != nullptr) && erhe::utility::test_bit_set(priority_tool->get_flags(), Tool_flags::surface_brush)) {
        return {};
    }
    if ((m_context.mesh_component_selection != nullptr) && is_mesh_component_mode(m_context.mesh_component_selection->get_mode())) {
        return {};
    }
    return target;
}

auto Kit_piece_handle_tool::make_view_handle(
    const Scene_view&       scene_view,
    const Kit_handle_eye&   eye,
    const glm::mat4&        world_from_node,
    const Kit_handle_shape& handle_shape
) const -> std::optional<Kit_view_handle>
{
    // A schematic link has the parameter: read here, as a link changes neither the piece nor the selection.
    const std::shared_ptr<erhe::scene::Mesh> target = m_target.lock();
    const Kit_shape_definition&              shape  = *m_values.get_shape();
    if (!target || (Level_kits::find_driver(*target, shape.parameters[shape.find_parameter(shape.handles[handle_shape.handle_index].parameter).value()]) != nullptr)) {
        return std::nullopt;
    }
    const glm::mat3 basis      {world_from_node};
    const glm::vec3 from_center{handle_shape.grip - handle_shape.side_center};
    return make_kit_view_handle(
        scene_view,
        eye,
        m_context.editor_settings->debug_visualizations_style,
        Kit_world_handle{
            .kind              = m_values.get_shape()->handles[handle_shape.handle_index].kind,
            .grip              = glm::vec3{world_from_node * glm::vec4{handle_shape.grip, 1.0f}},
            .direction         = basis * handle_shape.direction,
            .axis_u            = basis * handle_shape.axis_u,
            .axis_v            = basis * handle_shape.axis_v,
            .start             = glm::vec3{world_from_node * glm::vec4{handle_shape.start, 1.0f}},
            .side_center       = glm::vec3{world_from_node * glm::vec4{handle_shape.side_center, 1.0f}},
            .side_half_extents = handle_shape.half_extents,
            .grip_on_side      = glm::vec2{glm::dot(from_center, handle_shape.axis_u), glm::dot(from_center, handle_shape.axis_v)}
        },
        (get_dragged_handle() == handle_shape.handle_index) ? Kit_handle_drag_state::dragged : Kit_handle_drag_state::idle
    );
}

void Kit_piece_handle_tool::get_shown_handles(Scene_view& scene_view, std::vector<std::size_t>& out_handles) const
{
    out_handles.clear();
    const std::shared_ptr<erhe::scene::Mesh>   target = get_target_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    if (!target || !camera) {
        return;
    }
    const Kit_handle_eye eye{*camera};
    for (const Kit_handle_shape& handle_shape : m_handle_shapes) {
        if (make_view_handle(scene_view, eye, target->world_from_node(), handle_shape).has_value()) {
            out_handles.push_back(handle_shape.handle_index);
        }
    }
}

auto Kit_piece_handle_tool::get_analytic_hover_name() const -> const std::string&
{
    static const std::string name{"Parameter handle"};
    return name;
}

auto Kit_piece_handle_tool::get_analytic_hover_merge() const -> Analytic_hover_merge
{
    // A hit is returned only where no drawn gizmo handle is under the pointer.
    return Analytic_hover_merge::replace;
}

void Kit_piece_handle_tool::clear_analytic_hover(Scene_view& scene_view)
{
    if (m_hovered.has_value() && (m_hovered.value().scene_view == &scene_view)) {
        m_hovered.reset();
    }
}

auto Kit_piece_handle_tool::pick_analytic_hover(
    Scene_view&     scene_view,
    const glm::vec3 ray_origin,
    const glm::vec3 ray_direction
) -> std::optional<Hover_entry>
{
    clear_analytic_hover(scene_view);
    if (is_pointer_drag_live() && (m_pointer_drag.value().scene_view == &scene_view)) {
        // The drag owns the pointer of its view, wherever the ray meets the handle.
        m_context.transform_tool->clear_analytic_hover(scene_view);
        const glm::vec3 point    = m_pointer_drag.value().grab + (m_pointer_drag.value().offset * m_pointer_drag.value().direction);
        const glm::vec3 position = ray_origin + (std::max(0.0f, glm::dot(point - ray_origin, ray_direction)) * ray_direction);
        m_hovered = Hovered{.scene_view = &scene_view, .index = m_context.level_kits->get_handle_drag()->get_handle_index(), .position = position};
        return Hover_entry{
            .valid    = true,
            .position = position,
            .normal   = -ray_direction
        };
    }
    const std::shared_ptr<erhe::scene::Mesh>   target = get_target_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    if (!target || !camera) {
        return std::nullopt;
    }
    const Kit_handle_eye eye{*camera};
    const glm::mat4      world_from_node = target->world_from_node();

    Kit_handle_hit             best_hit{.t = std::numeric_limits<float>::max()};
    std::optional<std::size_t> best_handle;
    for (const Kit_handle_shape& handle_shape : m_handle_shapes) {
        const std::optional<Kit_view_handle> view_handle = make_view_handle(scene_view, eye, world_from_node, handle_shape);
        if (!view_handle.has_value()) {
            continue;
        }
        const std::optional<Kit_handle_hit> hit = pick_kit_handle(view_handle.value(), ray_origin, ray_direction, best_hit.t);
        if (hit.has_value()) {
            best_hit    = hit.value();
            best_handle = handle_shape.handle_index;
        }
    }
    if (!best_handle.has_value()) {
        return std::nullopt;
    }
    // The view's content sources have run (Viewport_scene_view::update_hover()): what stands in front keeps its click.
    if (is_kit_handle_covered(scene_view.get_hover(Hover_entry::content_slot), target.get(), ray_origin, ray_direction, best_hit)) {
        return std::nullopt;
    }
    if ((m_context.transform_tool != nullptr) && !m_context.transform_tool->yield_area_hover(scene_view)) {
        return std::nullopt;
    }
    m_hovered = Hovered{.scene_view = &scene_view, .index = best_handle.value(), .position = ray_origin + (best_hit.t * ray_direction)};
    return Hover_entry{
        .valid    = true,
        .position = m_hovered.value().position,
        .normal   = -ray_direction
    };
}

void Kit_piece_handle_tool::tool_render(const Render_context& context)
{
    const std::shared_ptr<erhe::scene::Mesh> target = get_target_in_view(context.scene_view);
    const erhe::scene::Camera* const         camera = context.camera;
    if (!target || (camera == nullptr)) {
        return;
    }
    const Kit_handle_eye eye{*camera};
    const glm::mat4      world_from_node = target->world_from_node();

    Kit_handle_painter painter{context, m_context.editor_settings->debug_visualizations_style};

    const std::optional<std::size_t> dragged = get_dragged_handle();
    std::optional<std::size_t>       hovered;
    if (m_hovered.has_value() && (m_hovered.value().scene_view == &context.scene_view)) {
        hovered = m_hovered.value().index;
    }
    // Lines of one bucket: the last drawn wins a pixel, so the highlighted handles come last.
    std::optional<Kit_view_handle> highlighted_hovered;
    std::optional<Kit_view_handle> highlighted_dragged;
    for (const Kit_handle_shape& handle_shape : m_handle_shapes) {
        const std::optional<Kit_view_handle> view_handle = make_view_handle(context.scene_view, eye, world_from_node, handle_shape);
        if (!view_handle.has_value()) {
            continue;
        }
        if (dragged == handle_shape.handle_index) {
            highlighted_dragged = view_handle;
        } else if (hovered == handle_shape.handle_index) {
            highlighted_hovered = view_handle;
        } else {
            painter.draw_idle(view_handle.value());
        }
    }
    if (highlighted_hovered.has_value()) {
        painter.draw_highlighted(highlighted_hovered.value());
    }
    if (highlighted_dragged.has_value()) {
        painter.draw_highlighted(highlighted_dragged.value());
    }
    const std::optional<Kit_view_handle>& read_out = dragged.has_value() ? highlighted_dragged : highlighted_hovered;
    if (read_out.has_value()) {
        render_readout(context, read_out.value(), dragged.has_value() ? dragged.value() : hovered.value());
    }
}

void Kit_piece_handle_tool::render_readout(const Render_context& context, const Kit_view_handle& handle, const std::size_t handle_index)
{
    if ((m_context.text_renderer == nullptr) || !get_readout(m_readout_value, m_readout_change).has_value()) {
        return;
    }
    const bool at_pointer = m_hovered.has_value() && (m_hovered.value().scene_view == &context.scene_view) && (m_hovered.value().index == handle_index);
    draw_kit_handle_readout(
        context,
        *m_context.text_renderer,
        handle,
        at_pointer ? std::optional<glm::vec3>{m_hovered.value().position} : std::nullopt,
        m_readout_value,
        m_readout_change
    );
}

} // namespace editor
