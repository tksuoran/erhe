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
#include "transform/handle_visualizations.hpp"
#include "transform/transform_tool.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>

namespace editor {

namespace {

constexpr float c_idle_segment_strength{0.6f};   // an idle line's segment against its bar
constexpr float c_direction_line_length{1.8f};   // each way through a hovered face handle's grip, in its half sizes
constexpr float c_eye_pull             {0.003f}; // of the distance
constexpr float c_orthographic_pixels  {1000.0f}; // an orthographic view sizes a handle as a perspective one does at this many pixels

enum class Handle_pass : unsigned int {
    visible = 0,
    hidden
};

// Whether the pointer is on something other than the target in front of a handle hit at handle_t. A handle lies on the
// target's surface, and so on a surface that touches or shares it: only a hit more than the margin nearer is in front.
[[nodiscard]] auto is_covered(
    const Hover_entry&       content,
    const erhe::scene::Mesh& target,
    const glm::vec3&         ray_origin,
    const glm::vec3&         ray_direction,
    const float              handle_t,
    const float              margin
) -> bool
{
    if (!content.valid || !content.position.has_value() || (content.scene_mesh_weak.lock().get() == &target)) {
        return false;
    }
    const float content_t = glm::dot(content.position.value() - ray_origin, ray_direction) / glm::dot(ray_direction, ray_direction);
    return content_t < (handle_t - margin);
}

} // anonymous namespace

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

Kit_piece_handle_tool::View_eye::View_eye(const erhe::scene::Camera& camera)
    : position    {camera.position_in_world()}
    , back        {glm::normalize(glm::vec3{camera.world_from_node()[2]})}
    , orthographic{(camera.projection() != nullptr) && camera.projection()->is_orthographic()}
{
}

auto Kit_piece_handle_tool::View_eye::get_to_eye(const glm::vec3& from) const -> glm::vec3
{
    return orthographic ? back : glm::normalize(position - from);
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
        log_scene->trace("Kit piece: no drag of a parameter handle of '{}': {}", target->get_name(), refusal);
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
    const View_eye&         eye,
    const glm::mat4&        world_from_node,
    const Kit_handle_shape& handle_shape
) const -> std::optional<View_handle>
{
    const glm::vec3 grip      = glm::vec3{world_from_node * glm::vec4{handle_shape.grip, 1.0f}};
    const glm::mat3 basis     {world_from_node};
    const glm::vec3 direction = basis * handle_shape.direction;
    const glm::vec3 axis_u    = basis * handle_shape.axis_u;
    const glm::vec3 axis_v    = basis * handle_shape.axis_v;
    const float     scale     = glm::length(direction);
    const float     scale_u   = glm::length(axis_u);
    const float     scale_v   = glm::length(axis_v);
    const float     distance  = glm::distance(eye.position, grip);
    if (!(scale > 0.0f) || !(scale_u > 0.0f) || !(scale_v > 0.0f) || !(distance > 0.0f)) {
        return std::nullopt;
    }
    const float     world_per_pixel = scene_view.get_projection_scale(distance) / 500.0f; // it is 500 x world units per pixel
    const float     size_distance   = eye.orthographic ? (c_orthographic_pixels * world_per_pixel) : distance;
    const glm::vec3 to_eye          = eye.get_to_eye(grip);
    const Debug_visualizations_style& style = m_context.editor_settings->debug_visualizations_style;
    View_handle result{
        .index           = handle_shape.handle_index,
        .kind            = m_values.get_shape()->handles[handle_shape.handle_index].kind,
        .grip            = grip,
        .direction       = direction / scale,
        .world_per_pixel = world_per_pixel,
        .pull            = (c_eye_pull * size_distance) * to_eye
    };
    // Along the line of sight a drag has no usable motion; a drag that runs keeps its handle.
    const glm::vec3 across = glm::cross(result.direction, to_eye);
    const float     sine   = glm::length(across);
    if ((sine < c_min_direction_sine) && (get_dragged_handle() != result.index)) {
        return std::nullopt;
    }
    const float idle_share = (style.parameter_handle_hover_size > 0.0f)
        ? std::clamp(style.parameter_handle_idle_size / style.parameter_handle_hover_size, 0.0f, 1.0f)
        : 0.0f;
    result.half_sizes = glm::vec2{style.parameter_handle_hover_size * size_distance};
    if (result.kind == Kit_handle_kind::face) {
        result.side_u    = axis_u / scale_u;
        result.side_v    = axis_v / scale_v;
        result.face      = glm::vec3{world_from_node * glm::vec4{handle_shape.side_center, 1.0f}};
        result.face_u    = handle_shape.half_extents.x * axis_u;
        result.face_v    = handle_shape.half_extents.y * axis_v;
        // The grip stands at the entry's place, not at the side's center: the rectangle stays on the side.
        const glm::vec3 from_center = handle_shape.grip - handle_shape.side_center;
        const glm::vec2 across_side = glm::abs(glm::vec2{glm::dot(from_center, handle_shape.axis_u), glm::dot(from_center, handle_shape.axis_v)});
        const glm::vec2 room        = glm::max(handle_shape.half_extents - across_side, glm::vec2{0.0f}) * glm::vec2{scale_u, scale_v};
        const float     limit       = c_face_size_limit * std::min(glm::length(result.face_u), glm::length(result.face_v));
        result.half_sizes = glm::min(glm::min(result.half_sizes, glm::vec2{limit}), room);
    } else {
        result.start  = glm::vec3{world_from_node * glm::vec4{handle_shape.start, 1.0f}};
        result.side_u = (sine > 1.0e-4f) ? (across / sine) : (axis_u / scale_u);
    }
    result.idle_half_sizes = idle_share * result.half_sizes;
    return result;
}

void Kit_piece_handle_tool::get_shown_handles(Scene_view& scene_view, std::vector<std::size_t>& out_handles) const
{
    out_handles.clear();
    const std::shared_ptr<erhe::scene::Mesh>   target = get_target_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    if (!target || !camera) {
        return;
    }
    const View_eye eye{*camera};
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
    const View_eye eye{*camera};
    const glm::mat4 world_from_node = target->world_from_node();

    float                      best_t = std::numeric_limits<float>::max();
    std::optional<std::size_t> best_handle;
    float                      best_margin{0.0f};
    const auto pick_segment = [&](const std::size_t index, const glm::vec3& a, const glm::vec3& b, const float reach) {
        float     t       {0.0f};
        float     distance{0.0f};
        glm::vec3 closest {0.0f};
        if (ray_segment_distance(ray_origin, ray_direction, a, b, t, closest, distance) && (distance <= reach) && (t < best_t)) {
            best_t      = t;
            best_handle = index;
        }
    };
    for (const Kit_handle_shape& handle_shape : m_handle_shapes) {
        const std::optional<View_handle> view_handle = make_view_handle(scene_view, eye, world_from_node, handle_shape);
        if (!view_handle.has_value()) {
            continue;
        }
        const View_handle& handle     = view_handle.value();
        const glm::vec3    u          = handle.half_sizes.x * handle.side_u;
        const float        previous_t = best_t;
        const auto keep_margin = [&]() {
            if (best_t < previous_t) {
                best_margin = glm::length(handle.pull); // the handle is drawn that much in front of its surface
            }
        };
        if (handle.kind == Kit_handle_kind::line) {
            pick_segment(handle.index, handle.grip - u, handle.grip + u, c_line_pick_pixels * handle.world_per_pixel);
            keep_margin();
            continue;
        }
        const glm::vec3 v           = handle.half_sizes.y * handle.side_v;
        const glm::vec3 normal      = glm::cross(handle.side_u, handle.side_v);
        const float     normal_dot  = glm::dot(normal, normal);
        const float     denominator = glm::dot(normal, ray_direction);
        if ((normal_dot > 0.0f) && (std::abs(denominator) > 1.0e-5f)) {
            const float     t      = glm::dot(handle.grip - ray_origin, normal) / denominator;
            const glm::vec3 offset = ray_origin + (t * ray_direction) - handle.grip;
            // The coordinates along the sides, which a sheared piece does not keep perpendicular.
            const float     a      = glm::dot(glm::cross(offset, handle.side_v), normal) / normal_dot;
            const float     b      = glm::dot(glm::cross(handle.side_u, offset), normal) / normal_dot;
            if ((t > 0.0f) && (t < best_t) && (std::abs(a) <= handle.half_sizes.x) && (std::abs(b) <= handle.half_sizes.y)) {
                best_t      = t;
                best_handle = handle.index;
            }
        }
        // Seen edge on or from afar the rectangle is thinner than the least pick width: its rim's reach makes up for it.
        const float longer      = std::max(glm::length(glm::cross(u, ray_direction)), glm::length(glm::cross(v, ray_direction)));
        const float half_width  = (longer > 0.0f) ? (std::abs(glm::dot(glm::cross(u, v), ray_direction)) / longer) : 0.0f;
        const float reach       = (0.5f * c_face_pick_pixels * handle.world_per_pixel) - half_width;
        if (reach > 0.0f) {
            const std::array<glm::vec3, 4> corners{handle.grip - u - v, handle.grip + u - v, handle.grip + u + v, handle.grip - u + v};
            for (std::size_t i = 0; i < 4; ++i) {
                pick_segment(handle.index, corners[i], corners[(i + 1) % 4], reach);
            }
        }
        keep_margin();
    }
    if (!best_handle.has_value()) {
        return std::nullopt;
    }
    // The view's content sources have run (Viewport_scene_view::update_hover()): what stands in front keeps its click.
    if (is_covered(scene_view.get_hover(Hover_entry::content_slot), *target, ray_origin, ray_direction, best_t, best_margin)) {
        return std::nullopt;
    }
    if ((m_context.transform_tool != nullptr) && !m_context.transform_tool->yield_area_hover(scene_view)) {
        return std::nullopt;
    }
    m_hovered = Hovered{.scene_view = &scene_view, .index = best_handle.value(), .position = ray_origin + (best_t * ray_direction)};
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
    const View_eye eye{*camera};
    const glm::mat4 world_from_node = target->world_from_node();

    // Over the connector indicators and the gizmo rings (2), under the gizmo arrows (4); the fill is under every line. The
    // x-ray hidden pass draws at full strength, so the alpha carries the hidden strength.
    const auto get_renderer = [&context](const erhe::graphics::Primitive_type type, const unsigned int stencil_reference, const Handle_pass pass) -> erhe::renderer::Primitive_renderer {
        const bool hidden = (pass == Handle_pass::hidden);
        return context.get(
            erhe::renderer::Debug_renderer_config{
                .primitive_type    = type,
                .stencil_reference = stencil_reference,
                .draw_visible      = !hidden,
                .draw_hidden       = hidden,
                .xray              = hidden
            }
        );
    };
    erhe::renderer::Primitive_renderer visible_lines = get_renderer(erhe::graphics::Primitive_type::line,     3, Handle_pass::visible);
    erhe::renderer::Primitive_renderer hidden_lines  = get_renderer(erhe::graphics::Primitive_type::line,     3, Handle_pass::hidden);
    erhe::renderer::Primitive_renderer visible_fill  = get_renderer(erhe::graphics::Primitive_type::triangle, 1, Handle_pass::visible);
    erhe::renderer::Primitive_renderer hidden_fill   = get_renderer(erhe::graphics::Primitive_type::triangle, 1, Handle_pass::hidden);

    const Debug_visualizations_style& style = m_context.editor_settings->debug_visualizations_style;
    const float hidden_strength = std::clamp(style.point_hidden_strength, 0.0f, 1.0f);
    glm::vec3   pull{0.0f}; // of the handle that is drawn
    const auto  faded  = [](const glm::vec4& color, const float strength) -> glm::vec4 { return glm::vec4{glm::vec3{color}, strength * color.a}; };
    const auto  add_line = [&](const glm::vec4& color, const float width, const glm::vec3& a, const glm::vec3& b) {
        visible_lines.add_line(color, width, a + pull, color, width, b + pull);
        if (hidden_strength > 0.0f) {
            const glm::vec4 hidden_color = faded(color, hidden_strength);
            hidden_lines.add_line(hidden_color, width, a + pull, hidden_color, width, b + pull);
        }
    };
    const auto add_rectangle = [&](const glm::vec4& color, const float width, const glm::vec3& center, const glm::vec3& u, const glm::vec3& v) {
        add_line(color, width, center - u - v, center + u - v);
        add_line(color, width, center + u - v, center + u + v);
        add_line(color, width, center + u + v, center - u + v);
        add_line(color, width, center - u + v, center - u - v);
    };
    const auto draw_idle = [&](const View_handle& handle) {
        pull = handle.pull;
        const glm::vec4& color = style.parameter_handle_idle_color;
        const float      width = style.parameter_handle_idle_width;
        const glm::vec3  u     = handle.idle_half_sizes.x * handle.side_u;
        if (handle.kind == Kit_handle_kind::face) {
            add_rectangle(color, width, handle.grip, u, handle.idle_half_sizes.y * handle.side_v);
            return;
        }
        add_line(faded(color, c_idle_segment_strength), width, handle.start, handle.grip);
        add_line(color, width, handle.grip - u, handle.grip + u);
    };
    const auto draw_highlighted = [&](const View_handle& handle) {
        pull = handle.pull;
        const glm::vec4& color = style.parameter_handle_hover_color;
        const float      width = style.parameter_handle_hover_width;
        const glm::vec3  u     = handle.half_sizes.x * handle.side_u;
        if (handle.kind == Kit_handle_kind::line) {
            add_line(color, width, handle.start, handle.grip);
            add_line(color, width, handle.grip - u, handle.grip + u);
            return;
        }
        const glm::vec3 v = handle.half_sizes.y * handle.side_v;
        const glm::vec3 d = (c_direction_line_length * std::max(handle.half_sizes.x, handle.half_sizes.y)) * handle.direction;
        add_rectangle(color, style.parameter_handle_idle_width, handle.face, handle.face_u, handle.face_v);
        add_rectangle(color, width, handle.grip, u, v);
        add_line(color, width, handle.grip - d, handle.grip + d);
        const float fill_strength = std::clamp(style.parameter_handle_fill_strength, 0.0f, 1.0f);
        if (fill_strength > 0.0f) {
            const std::array<glm::vec3, 4> corners{pull + handle.grip - u - v, pull + handle.grip + u - v, pull + handle.grip + u + v, pull + handle.grip - u + v};
            const glm::vec4 fill_color   = faded(color, fill_strength);
            const glm::vec4 hidden_color = faded(fill_color, hidden_strength);
            visible_fill.add_triangle(glm::mat4{1.0f}, fill_color,   corners[0], corners[1], corners[2]);
            visible_fill.add_triangle(glm::mat4{1.0f}, fill_color,   corners[0], corners[2], corners[3]);
            hidden_fill .add_triangle(glm::mat4{1.0f}, hidden_color, corners[0], corners[1], corners[2]);
            hidden_fill .add_triangle(glm::mat4{1.0f}, hidden_color, corners[0], corners[2], corners[3]);
        }
    };

    const std::optional<std::size_t> dragged = get_dragged_handle();
    std::optional<std::size_t>       hovered;
    if (m_hovered.has_value() && (m_hovered.value().scene_view == &context.scene_view)) {
        hovered = m_hovered.value().index;
    }
    // Lines of one bucket: the last drawn wins a pixel, so the highlighted handles come last.
    std::optional<View_handle> highlighted_hovered;
    std::optional<View_handle> highlighted_dragged;
    for (const Kit_handle_shape& handle_shape : m_handle_shapes) {
        const std::optional<View_handle> view_handle = make_view_handle(context.scene_view, eye, world_from_node, handle_shape);
        if (!view_handle.has_value()) {
            continue;
        }
        if (dragged == view_handle.value().index) {
            highlighted_dragged = view_handle;
        } else if (hovered == view_handle.value().index) {
            highlighted_hovered = view_handle;
        } else {
            draw_idle(view_handle.value());
        }
    }
    if (highlighted_hovered.has_value()) {
        draw_highlighted(highlighted_hovered.value());
    }
    if (highlighted_dragged.has_value()) {
        draw_highlighted(highlighted_dragged.value());
    }
    const std::optional<View_handle>& read_out = dragged.has_value() ? highlighted_dragged : highlighted_hovered;
    if (read_out.has_value()) {
        render_readout(context, read_out.value());
    }
}

void Kit_piece_handle_tool::render_readout(const Render_context& context, const View_handle& handle)
{
    erhe::renderer::Text_renderer* const text_renderer       = m_context.text_renderer;
    const Viewport_scene_view* const     viewport_scene_view = context.viewport_scene_view; // null in XR, which shows no text
    if ((text_renderer == nullptr) || !text_renderer->config.enabled || (viewport_scene_view == nullptr)) {
        return;
    }
    if (!get_readout(m_readout_value, m_readout_change).has_value()) {
        return;
    }
    const float     font_size = text_renderer->font_size();
    const float     line_step = 1.15f * font_size;                // Hover_tool::tool_render()'s, as is the inset
    const glm::vec2 inset     {3.5f * font_size, 0.0f};
    const bool      at_pointer = m_hovered.has_value() && (m_hovered.value().scene_view == &context.scene_view) && (m_hovered.value().index == handle.index);
    const std::optional<glm::vec3> anchor = viewport_scene_view->project_to_viewport(at_pointer ? m_hovered.value().position : handle.grip);
    if (!anchor.has_value()) {
        return;
    }
    // Below the line where Hover_tool names what is under the pointer.
    glm::vec2 position = glm::vec2{anchor.value()} + inset + glm::vec2{0.0f, line_step};
    if (!at_pointer) {
        const Hover_entry* const entry = context.scene_view.get_nearest_hover(
            context.scene_view.get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::grid_bit | Hover_entry::rendertarget_bit)
        );
        const std::optional<glm::vec3> pointer = ((entry != nullptr) && entry->position.has_value())
            ? viewport_scene_view->project_to_viewport(entry->position.value())
            : std::nullopt;
        if (pointer.has_value()) {
            const glm::vec2 name       = glm::vec2{pointer.value()} + inset;
            const float     name_width = static_cast<float>(text_renderer->measure(entry->get_name()).size().x);
            const float     width      = static_cast<float>(text_renderer->measure(m_readout_value).size().x);
            const bool      beside     = (position.x > (name.x + name_width)) || ((position.x + width) < name.x);
            const bool      above      = (position.y + (2.0f * line_step)) <= name.y;
            if (!beside && !above && (position.y < (name.y + line_step))) {
                position.y = name.y + line_step;
            }
        }
    }
    text_renderer->print(glm::vec3{position, -0.5f}, 0xffffffffu, m_readout_value); // abgr
    if (!m_readout_change.empty()) {
        text_renderer->print(glm::vec3{position.x, position.y + line_step, -0.5f}, 0xff00ffffu, m_readout_change);
    }
}

} // namespace editor
