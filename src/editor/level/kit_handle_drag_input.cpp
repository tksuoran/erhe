#include "level/kit_handle_drag_input.hpp"

#include "app_context.hpp"
#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/transform_tool_config.hpp"
#include "input_state.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/tool.hpp"
#include "tools/tools.hpp"
#include "transform/transform_tool.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_utility/bit_helpers.hpp"

namespace editor {

Kit_handle_drag_command::Kit_handle_drag_command(erhe::commands::Commands& commands, const std::string& name, IKit_handle_drag& drag)
    : Command{commands, name}
    , m_drag {drag}
{
}

void Kit_handle_drag_command::try_ready()
{
    if (m_drag.on_drag_ready()) {
        set_ready();
    }
}

auto Kit_handle_drag_command::try_call() -> bool
{
    return drag(Kit_pointer_motion::moved);
}

auto Kit_handle_drag_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        return drag(Kit_pointer_motion::still); // the press: the input holds the button, not a motion
    }
    // Commands::tick() also calls an active drag once per frame, with no motion.
    const glm::vec2 motion = input.variant.vector2.relative_value;
    return drag((motion != glm::vec2{0.0f}) ? Kit_pointer_motion::moved : Kit_pointer_motion::still);
}

auto Kit_handle_drag_command::drag(const Kit_pointer_motion motion) -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        set_active();
    }
    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }
    const bool still_active = m_drag.on_drag(motion);
    if (!still_active) {
        set_inactive();
    }
    return still_active;
}

void Kit_handle_drag_command::on_inactive()
{
    m_drag.on_drag_released();
}

Kit_handle_cancel_drag_command::Kit_handle_cancel_drag_command(erhe::commands::Commands& commands, const std::string& name, IKit_handle_drag& drag)
    : Command{commands, name}
    , m_drag {drag}
{
}

auto Kit_handle_cancel_drag_command::try_call() -> bool
{
    return m_drag.cancel_pointer_drag();
}

Kit_handle_drag_commands::Kit_handle_drag_commands(
    erhe::commands::Commands& commands,
    Headset_view&             headset_view,
    Tool&                     tool,
    const std::string&        tool_name,
    IKit_handle_drag&         drag
)
    : m_drag_command                {commands, tool_name + ".drag", drag}
    , m_cancel_drag_command         {commands, tool_name + ".cancel_drag", drag}
    , m_drag_redirect_update_command{commands, m_drag_command}
    , m_drag_enable_command         {commands, m_drag_redirect_update_command}
{
    // Any modifiers: Ctrl (snap) and Alt (anchor) may be held at the press and at Escape.
    m_drag_command.set_host(&tool);
    commands.register_command          (&m_drag_command);
    commands.bind_command_to_mouse_drag(&m_drag_command, erhe::window::Mouse_button_left, true);
    m_cancel_drag_command.set_host(&tool);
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
}

Kit_handle_pointer::Kit_handle_pointer(Scene_view& scene_view, const glm::vec3& grab, const glm::vec3& unit_direction)
    : m_scene_view{&scene_view}
    , m_grab      {grab}
    , m_direction {unit_direction}
{
}

void Kit_handle_pointer::begin(const App_context& context)
{
    m_sample = read(context);
    m_origin = measure().value_or(0.0f);
    m_offset = m_origin;
}

auto Kit_handle_pointer::step(const App_context& context, const Kit_pointer_motion motion) -> Step
{
    // The sample trails the motion events by a frame, so it is compared here rather than read at the event.
    const Sample sample = read(context);
    const bool   same   = (sample == m_sample);
    m_sample = sample;
    if (!m_moved) {
        // Until the first motion event a new position is motion from before the press.
        if (!same) {
            m_origin = measure().value_or(m_origin);
            m_offset = m_origin;
        }
        m_moved = (motion == Kit_pointer_motion::moved);
        return Step::none;
    }
    if (same) {
        return Step::none;
    }
    m_offset = measure().value_or(m_offset);
    return Step::taken;
}

auto Kit_handle_pointer::has_moved() const -> bool
{
    return m_moved;
}

auto Kit_handle_pointer::get_scene_view() const -> Scene_view&
{
    return *m_scene_view;
}

auto Kit_handle_pointer::get_motion() const -> float
{
    return m_offset - m_origin;
}

auto Kit_handle_pointer::get_point() const -> glm::vec3
{
    return m_grab + (m_offset * m_direction);
}

auto Kit_handle_pointer::is_alt_held() const -> bool
{
    return m_sample.alt;
}

auto Kit_handle_pointer::get_snap(const App_context& context) const -> Kit_handle_drag_options
{
    const Transform_tool_settings& settings = context.transform_tool->shared.settings;
    Kit_handle_drag_options        options;
    if (settings.translate_snap_enable || m_sample.control) {
        options.snap      = context.editor_settings->transform_tool.translate_snap_absolute ? Kit_handle_snap::absolute : Kit_handle_snap::relative;
        options.snap_step = settings.translate_snap;
    }
    return options;
}

auto Kit_handle_pointer::read(const App_context& context) const -> Sample
{
    const Input_state& input_state = *context.input_state;
    Sample             sample{.control = input_state.control, .alt = input_state.alt};
    const Viewport_scene_view* const viewport_scene_view = m_scene_view->as_viewport_scene_view();
    if (viewport_scene_view != nullptr) {
        sample.position = glm::vec3{viewport_scene_view->get_position_in_viewport().value_or(glm::vec2{0.0f}), 0.0f};
    } else {
        sample.position  = m_scene_view->get_control_ray_origin_in_world   ().value_or(glm::vec3{0.0f});
        sample.direction = m_scene_view->get_control_ray_direction_in_world().value_or(glm::vec3{0.0f});
    }
    return sample;
}

auto Kit_handle_pointer::measure() const -> std::optional<float>
{
    // The commands run before the frame's hover update: a viewport's control ray is still that of the previous pointer position.
    Viewport_scene_view* const viewport_scene_view = m_scene_view->as_viewport_scene_view();
    if (viewport_scene_view != nullptr) {
        viewport_scene_view->update_hover(true);
    }
    const std::optional<glm::vec3> ray_origin    = m_scene_view->get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = m_scene_view->get_control_ray_direction_in_world();
    const std::optional<glm::vec3> point         = m_scene_view->get_closest_point_on_line(m_grab, m_grab + m_direction);
    // Past the direction's vanishing point the lines meet behind the eye.
    if (!ray_origin.has_value() || !ray_direction.has_value() || !point.has_value() || !(glm::dot(point.value() - ray_origin.value(), ray_direction.value()) > 0.0f)) {
        return std::nullopt;
    }
    // Near it a pixel is a jump to the parameter's limit.
    if (!(glm::length(glm::cross(glm::normalize(ray_direction.value()), m_direction)) >= c_min_drag_sine)) {
        return std::nullopt;
    }
    return glm::dot(point.value() - m_grab, m_direction);
}

auto shows_kit_handles(const App_context& context, const Scene_view& scene_view) -> bool
{
    if (!scene_view.get_debug_visualizations_settings().parameter_handles) {
        return false;
    }
    const Tool* const priority_tool = (context.tools != nullptr) ? context.tools->get_priority_tool() : nullptr;
    if ((priority_tool != nullptr) && erhe::utility::test_bit_set(priority_tool->get_flags(), Tool_flags::surface_brush)) {
        return false;
    }
    return (context.mesh_component_selection == nullptr) || !is_mesh_component_mode(context.mesh_component_selection->get_mode());
}

} // namespace editor
