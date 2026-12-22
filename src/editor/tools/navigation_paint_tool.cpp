#include "tools/navigation_paint_tool.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/navigation_paint_area.hpp"
#include "config/generated/navigation_paint_config.hpp"
#include "editor_log.hpp"
#include "graphics/icon_set.hpp"
#include "navigation/navigation_mesh.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/tools.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <glm/gtc/constants.hpp>
#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr float       brush_line_width   = -2.0f; // pixels
constexpr std::size_t brush_segment_count = 48;
constexpr float       radius_wheel_step  = 1.1f;
constexpr float       radius_wheel_floor = 0.01f; // the wheel steps between 0 and this in one step

// Tool Properties labels in Navigation_paint_area order.
constexpr const char* c_area_labels[] = {"Mark Walkable", "Mark Blocked", "Mark Steep"};

[[nodiscard]] auto to_navigation_area(const Navigation_paint_area area) -> Navigation_area
{
    switch (area) {
        case Navigation_paint_area::walkable: return Navigation_area::walkable;
        case Navigation_paint_area::blocked:  return Navigation_area::blocked;
        case Navigation_paint_area::steep:    return Navigation_area::steep;
    }
    return Navigation_area::walkable;
}

[[nodiscard]] auto to_config_area(const Navigation_area area) -> Navigation_paint_area
{
    switch (area) {
        case Navigation_area::blocked: return Navigation_paint_area::blocked;
        case Navigation_area::steep:   return Navigation_paint_area::steep;
        default:                       return Navigation_paint_area::walkable;
    }
}

[[nodiscard]] auto is_valid_area(const Navigation_paint_area area) -> bool
{
    return static_cast<unsigned int>(area) <= static_cast<unsigned int>(Navigation_paint_area::steep);
}

[[nodiscard]] auto c_str(const Navigation_paint_button button) -> const char*
{
    return (button == Navigation_paint_button::left) ? "left" : "right";
}

} // anonymous namespace

#pragma region Commands
Navigation_paint_stroke_command::Navigation_paint_stroke_command(
    erhe::commands::Commands&     commands,
    const char* const             name,
    Navigation_paint_tool&        tool,
    const Navigation_paint_button button
)
    : Command {commands, name}
    , m_tool  {tool}
    , m_button{button}
{
}

void Navigation_paint_stroke_command::try_ready()
{
    if (m_tool.is_stroke_ready(m_button)) {
        set_ready();
    }
}

auto Navigation_paint_stroke_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    // The press (called while Ready) begins the stroke; motion while the button is held is consumed.
    if (get_command_state() == erhe::commands::State::Ready) {
        m_tool.begin_stroke(m_button);
        set_active();
        return true;
    }
    return get_command_state() == erhe::commands::State::Active;
}

void Navigation_paint_stroke_command::on_inactive()
{
    m_tool.end_stroke(m_button);
}

Navigation_paint_radius_command::Navigation_paint_radius_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool)
    : Command{commands, "Navigation_paint_tool.radius"}
    , m_tool {tool}
{
}

auto Navigation_paint_radius_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_tool.adjust_radius(input.variant.vector2.relative_value.y);
}

Navigation_paint_cancel_command::Navigation_paint_cancel_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool)
    : Command{commands, "Navigation_paint_tool.cancel"}
    , m_tool {tool}
{
}

auto Navigation_paint_cancel_command::try_call() -> bool
{
    return m_tool.cancel_stroke();
}

Navigation_paint_dab_command::Navigation_paint_dab_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool)
    : Command{commands, "Navigation_paint_tool.dab"}
    , m_tool {tool}
{
}

auto Navigation_paint_dab_command::try_call() -> bool
{
    m_tool.apply_dab();
    return false;
}
#pragma endregion Commands

Navigation_paint_tool::Navigation_paint_tool(
    Navigation_paint_config&  config,
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Icon_set&                 icon_set,
    Tools&                    tools
)
    : Tool                  {context, tools, Tool_flags::toolbox | Tool_flags::surface_brush}
    , m_config              {config}
    , m_stroke_command      {commands, "Navigation_paint_tool.stroke",       *this, Navigation_paint_button::left}
    , m_right_stroke_command{commands, "Navigation_paint_tool.right_stroke", *this, Navigation_paint_button::right}
    , m_radius_command      {commands, *this}
    , m_cancel_command      {commands, *this}
    , m_dab_command         {commands, *this}
    , m_stroke              {context}
{
    ERHE_PROFILE_FUNCTION();

    set_base_priority(c_priority);
    set_description  ("Navigation Paint Tool");
    set_icon         (icon_set.custom_icons, icon_set.icons.brush_big);

    m_stroke_command      .set_host(this);
    m_right_stroke_command.set_host(this);
    m_radius_command      .set_host(this);
    m_cancel_command      .set_host(this);
    m_dab_command         .set_host(this);
    commands.register_command(&m_stroke_command);
    commands.register_command(&m_right_stroke_command);
    commands.register_command(&m_radius_command);
    commands.register_command(&m_cancel_command);
    commands.register_command(&m_dab_command);
    commands.bind_command_to_update(&m_dab_command);
    // Exactly the binding's modifiers: a press with others reaches the camera's drags (Alt + right drag tumbles).
    commands.bind_command_to_mouse_drag (&m_stroke_command,       erhe::window::Mouse_button_left,  true, 0u, erhe::commands::Drag_modifier_match::exact);
    commands.bind_command_to_mouse_drag (&m_right_stroke_command, erhe::window::Mouse_button_right, true, 0u, erhe::commands::Drag_modifier_match::exact);
    commands.bind_command_to_mouse_wheel(&m_radius_command, erhe::window::Key_modifier_bit_shift);
    commands.bind_command_to_key        (&m_cancel_command, erhe::window::Key_escape, erhe::commands::Button_trigger::Button_pressed);

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message& message) {
            on_hover_scene_view(message);
        }
    );
    m_hover_mesh_subscription = app_message_bus.hover_mesh.subscribe(
        [this](Hover_mesh_message&) {
            update_brush();
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<const erhe::Item_host*>(message.scene_root.get()));
        }
    );
    m_stroke.set_abandon_callback([this]() { on_stroke_abandoned(); });

    // A saved value outside the limits (a hand-edited settings file) is brought within them.
    if (!is_valid_area(m_config.operation)) {
        m_config.operation = Navigation_paint_area::walkable;
    }
    if (!is_valid_area(m_config.right_operation)) {
        m_config.right_operation = Navigation_paint_area::blocked;
    }
    m_config.radius = std::isfinite(m_config.radius) ? std::clamp(m_config.radius, 0.0f, c_navigation_paint_max_radius) : 1.0f;
}

Navigation_paint_tool::~Navigation_paint_tool() noexcept
{
    // The shutdown abandons an open stroke before the parts go (Operation_stack::abandon_live_edit()).
    ERHE_VERIFY(!m_stroke.is_open());
}

void Navigation_paint_tool::set_area(const Navigation_paint_button button, const Navigation_area area)
{
    // A stroke keeps the area it began with; the change applies from the next stroke.
    if (button == Navigation_paint_button::left) {
        m_config.operation = to_config_area(area);
    } else {
        m_config.right_operation = to_config_area(area);
    }
    on_settings_changed();
}

auto Navigation_paint_tool::get_area(const Navigation_paint_button button) const -> Navigation_area
{
    return to_navigation_area((button == Navigation_paint_button::left) ? m_config.operation : m_config.right_operation);
}

void Navigation_paint_tool::set_radius(const float radius)
{
    ERHE_VERIFY(std::isfinite(radius));
    m_config.radius = std::clamp(radius, 0.0f, c_navigation_paint_max_radius);
    on_settings_changed();
}

auto Navigation_paint_tool::get_radius() const -> float
{
    return m_config.radius;
}

void Navigation_paint_tool::on_settings_changed()
{
    if (m_context.app_settings != nullptr) {
        m_context.app_settings->settings_store().touch();
    }
}

void Navigation_paint_tool::handle_priority_update(const int old_priority, const int new_priority)
{
    if (new_priority < old_priority) {
        // A drag in progress ends with its stroke (on_inactive()); no active mouse command is left behind.
        m_stroke_command.set_inactive();
        m_right_stroke_command.set_inactive();
        finish_stroke();
        disable_command_host();
        m_brush.reset();
    }
    if (new_priority > old_priority) {
        enable_command_host();
        update_brush();
    }
}

void Navigation_paint_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    update_brush();
}

void Navigation_paint_tool::on_close_scene(const erhe::Item_host* const closing_host)
{
    if (m_brush.has_value()) {
        const std::shared_ptr<Scene_root> scene_root = m_brush->scene_root.lock();
        if (!scene_root || (static_cast<const erhe::Item_host*>(scene_root.get()) == closing_host)) {
            m_brush.reset();
        }
    }
}

void Navigation_paint_tool::on_stroke_abandoned()
{
    m_last_stroke = "abandoned: the areas from before the stroke were restored";
    m_last_dab_center.reset();
    log_tools->info("Navigation Paint tool: the stroke was abandoned (a scene close or the shutdown); its areas were restored");
}

auto Navigation_paint_tool::is_pointer_in_view(const Scene_view& scene_view) const -> bool
{
    const Viewport_scene_view* const viewport_scene_view = dynamic_cast<const Viewport_scene_view*>(&scene_view);
    if (viewport_scene_view == nullptr) {
        return true;
    }
    const std::optional<glm::vec2> position = viewport_scene_view->get_position_in_viewport();
    const erhe::math::Viewport&    viewport = viewport_scene_view->get_window_viewport();
    return
        position.has_value() && (position->x >= 0.0f) && (position->y >= 0.0f) &&
        (position->x < static_cast<float>(viewport.width)) && (position->y < static_cast<float>(viewport.height));
}

void Navigation_paint_tool::update_brush()
{
    m_brush.reset();
    if (!is_enabled()) {
        return;
    }
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || !is_pointer_in_view(*scene_view)) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view->get_scene_root();
    const Hover_entry&                entry      = scene_view->get_hover(Hover_entry::content_slot);
    if (!scene_root || !entry.valid || !entry.position.has_value()) {
        return;
    }
    // A stroke stays in its scene.
    if (m_stroke.is_open() && (scene_root != m_stroke.get_scene_root())) {
        return;
    }
    const glm::vec3 hit = entry.position.value();
    if (!std::isfinite(hit.x) || !std::isfinite(hit.y) || !std::isfinite(hit.z)) {
        return;
    }
    // The navigation mesh is in the scene root's space.
    const std::shared_ptr<erhe::scene::Node> root            = scene_root->get_scene().get_root_node();
    const glm::mat4                          world_from_root = root ? root->world_from_node() : glm::mat4{1.0f};
    m_brush = Navigation_paint_brush{
        .scene_root      = scene_root,
        .center          = glm::vec3{glm::inverse(world_from_root) * glm::vec4{hit, 1.0f}},
        .world_center    = hit,
        .world_from_root = world_from_root
    };
}

auto Navigation_paint_tool::is_stroke_ready(const Navigation_paint_button button) const -> bool
{
    if (!is_enabled() || m_stroke.is_open() || !m_brush.has_value() || m_brush->scene_root.expired()) {
        return false;
    }
    // With a brush the plain right press is the tool's, also when its stroke does not begin: the camera does not turn.
    if (button == Navigation_paint_button::right) {
        return true;
    }
    return (m_context.operation_stack != nullptr) && (m_context.operation_stack->get_undo_block_reason() == nullptr);
}

void Navigation_paint_tool::begin_stroke(const Navigation_paint_button button)
{
    if (!m_brush.has_value() || m_stroke.is_open()) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = m_brush->scene_root.lock();
    const Navigation_area             area       = get_area(button);
    const std::string                 refusal    = m_stroke.begin(scene_root, area);
    if (!refusal.empty()) {
        m_last_stroke = "did not begin: " + refusal;
        log_tools->info("Navigation Paint tool: the {} {} stroke did not begin: {}", c_str(button), c_str(area), refusal);
        return;
    }
    m_stroke_button = button;
    m_last_dab_center.reset();
    m_last_stroke   = fmt::format("{} stroke open on '{}'", c_str(area), scene_root->get_name());
    log_tools->info("Navigation Paint tool: {} {} stroke began on '{}'", c_str(button), c_str(area), scene_root->get_name());
}

void Navigation_paint_tool::apply_dab()
{
    // Not a poll: the work of the open stroke, one dab per update while the button is held; a still brush skips.
    if (!m_stroke.is_open() || !m_brush.has_value()) {
        return;
    }
    if (m_last_dab_center.has_value() && (m_last_dab_center.value() == m_brush->center) && (m_last_dab_radius == m_config.radius)) {
        return;
    }
    m_last_dab_center = m_brush->center;
    m_last_dab_radius = m_config.radius;
    static_cast<void>(m_stroke.dab(m_brush->center, m_config.radius));
}

void Navigation_paint_tool::end_stroke(const Navigation_paint_button button)
{
    // Only the release of the stroke's own button ends it.
    if (button == m_stroke_button) {
        finish_stroke();
    }
}

void Navigation_paint_tool::finish_stroke()
{
    if (!m_stroke.is_open()) {
        return;
    }
    const std::string     name      = m_stroke.get_scene_root()->get_name();
    const Navigation_area area      = m_stroke.get_area();
    const std::size_t     dab_count = m_stroke.get_dab_count();
    const std::size_t     changed   = m_stroke.end();
    m_last_dab_center.reset();
    m_last_stroke = fmt::format(
        "{} stroke on '{}' {}: {} dabs, {} polygons changed", c_str(area), name, (changed > 0) ? "recorded" : "unchanged", dab_count, changed
    );
    log_tools->info("Navigation Paint tool: {}", m_last_stroke);
}

auto Navigation_paint_tool::cancel_stroke() -> bool
{
    if (!m_stroke.is_open()) {
        return false;
    }
    m_stroke.cancel();
    m_last_dab_center.reset();
    m_last_stroke = "cancelled: the areas from before the stroke were restored";
    log_tools->info("Navigation Paint tool: the stroke was cancelled");
    return true;
}

auto Navigation_paint_tool::adjust_radius(const float wheel_steps) -> bool
{
    const Scene_view* const scene_view = get_hover_scene_view();
    if (!is_enabled() || (scene_view == nullptr) || !is_pointer_in_view(*scene_view) || (wheel_steps == 0.0f) || !std::isfinite(wheel_steps)) {
        return false;
    }
    const float base   = (wheel_steps > 0.0f) ? std::max(m_config.radius, radius_wheel_floor) : m_config.radius;
    const float scaled = base * std::pow(radius_wheel_step, wheel_steps);
    set_radius(((wheel_steps < 0.0f) && (scaled < radius_wheel_floor)) ? 0.0f : scaled);
    return true;
}

void Navigation_paint_tool::tool_render(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    if (!is_enabled() || !m_brush.has_value() || !context.scene_root || (m_brush->scene_root.lock() != context.scene_root) ||
        (context.app_context.editor_settings == nullptr)) {
        return;
    }
    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    const glm::vec4& color = m_stroke.is_open() ? style.terrain_stroke_color : style.terrain_brush_color;
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .thin_lines        = false,
            .xray              = true
        }
    );
    // A level circle at the centre's height in the scene root's space, and a tick of 0.5 m at the centre.
    const float radius = m_config.radius;
    const auto to_world = [this](const glm::vec3& point) -> glm::vec3 {
        return glm::vec3{m_brush->world_from_root * glm::vec4{point, 1.0f}};
    };
    if (radius > 0.0f) {
        for (std::size_t i = 0; i < brush_segment_count; ++i) {
            const float a0 = (glm::two_pi<float>() * static_cast<float>(i))     / static_cast<float>(brush_segment_count);
            const float a1 = (glm::two_pi<float>() * static_cast<float>(i + 1)) / static_cast<float>(brush_segment_count);
            const glm::vec3 p0 = m_brush->center + glm::vec3{radius * std::cos(a0), 0.0f, radius * std::sin(a0)};
            const glm::vec3 p1 = m_brush->center + glm::vec3{radius * std::cos(a1), 0.0f, radius * std::sin(a1)};
            line_renderer.add_line(color, brush_line_width, to_world(p0), color, brush_line_width, to_world(p1));
        }
    }
    line_renderer.add_line(color, brush_line_width, m_brush->world_center, color, brush_line_width, to_world(m_brush->center + glm::vec3{0.0f, 0.5f, 0.0f}));
}

void Navigation_paint_tool::tool_properties(erhe::imgui::Imgui_window&)
{
    ERHE_PROFILE_FUNCTION();

    // The widgets are the change site.
    static_assert(IM_ARRAYSIZE(c_area_labels) == (static_cast<int>(Navigation_paint_area::steep) + 1));
    const int last_area = static_cast<int>(Navigation_paint_area::steep);
    int left_area = static_cast<int>(m_config.operation);
    if (ImGui::Combo("Left Operation", &left_area, c_area_labels, IM_ARRAYSIZE(c_area_labels))) {
        m_config.operation = static_cast<Navigation_paint_area>(std::clamp(left_area, 0, last_area));
        on_settings_changed();
    }
    int right_area = static_cast<int>(m_config.right_operation);
    if (ImGui::Combo("Right Operation", &right_area, c_area_labels, IM_ARRAYSIZE(c_area_labels))) {
        m_config.right_operation = static_cast<Navigation_paint_area>(std::clamp(right_area, 0, last_area));
        on_settings_changed();
    }
    float radius = m_config.radius;
    if (ImGui::SliderFloat("Radius", &radius, 0.0f, c_navigation_paint_max_radius, "%.2f m", ImGuiSliderFlags_Logarithmic)) {
        set_radius(radius);
    }
    if (m_brush.has_value()) {
        const std::shared_ptr<Scene_root> scene_root = m_brush->scene_root.lock();
        if (scene_root && !scene_root->get_navigation().get_mesh()) {
            ImGui::TextWrapped("Scene '%s' has no navigation mesh: build one (Mesh > Build Navigation Mesh) to paint it.", scene_root->get_name().c_str());
        }
    }
    ImGui::TextWrapped(
        "Left drag and right drag: each button's own operation on the navigation polygons within the radius "
        "(radius 0: the polygon under the pointer). Shift + wheel sets the radius, Escape cancels a stroke. "
        "A build of the navigation mesh drops the paint."
    );
    ImGui::SeparatorText("Last Stroke");
    ImGui::TextWrapped("%s", m_last_stroke.empty() ? "No stroke yet." : m_last_stroke.c_str());
}

} // namespace editor
