#include "terrain/terrain_tool.hpp"
#include "terrain/terrain.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/terrain_tool_config.hpp"
#include "editor_log.hpp"
#include "graphics/icon_set.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "time.hpp"
#include "tools/tools.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <glm/gtc/constants.hpp>
#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>

namespace editor {

namespace {

constexpr float brush_line_width = -2.0f; // pixels

// Tool Properties: the operations in Terrain_brush_operation order (its values 10 - 12 are unused) and their labels.
constexpr Terrain_brush_operation c_operations[] = {
    Terrain_brush_operation::raise, Terrain_brush_operation::lower, Terrain_brush_operation::smooth, Terrain_brush_operation::flatten,
    Terrain_brush_operation::paint, Terrain_brush_operation::spray, Terrain_brush_operation::unpaint, Terrain_brush_operation::smudge,
    Terrain_brush_operation::material_smooth, Terrain_brush_operation::material_smudge, Terrain_brush_operation::tint,
    Terrain_brush_operation::wet, Terrain_brush_operation::dry
};
constexpr const char* c_operation_labels[] = {
    "Raise", "Lower", "Smooth", "Flatten", "Paint", "Spray", "Unpaint", "Smudge", "Material Smooth", "Material Smudge", "Tint", "Wet", "Dry"
};
static_assert(std::size(c_operations) == std::size(c_operation_labels));

// Tool Properties labels in Terrain_brush_shape order.
constexpr const char* c_shape_labels[] = {"Sphere", "Circle"};

constexpr int sphere_outline_walk_steps      = 16;
constexpr int sphere_outline_bisection_steps = 12;

[[nodiscard]] auto is_finite(const glm::vec3 value) -> bool
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

[[nodiscard]] auto find_operation_index(const Terrain_brush_operation operation) -> int
{
    for (std::size_t i = 0; i < std::size(c_operations); ++i) {
        if (c_operations[i] == operation) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

[[nodiscard]] auto is_valid_operation(const Terrain_brush_operation operation) -> bool
{
    return find_operation_index(operation) >= 0;
}

void fill_circle(const Terrain& terrain, const glm::vec3 center, const float radius, Terrain_brush_circle& out_circle)
{
    for (std::size_t i = 0; i < terrain_brush_segment_count; ++i) {
        const float     angle  = (glm::two_pi<float>() * static_cast<float>(i)) / static_cast<float>(terrain_brush_segment_count);
        const glm::vec3 point  = center + glm::vec3{radius * std::cos(angle), 0.0f, radius * std::sin(angle)};
        const std::optional<float> height = terrain.get_world_height(point);
        out_circle.on_terrain[i] = height.has_value() ? 1 : 0;
        out_circle.points[i]     = glm::vec3{point.x, height.value_or(center.y), point.z};
    }
}

// Where the sphere of `radius` around the centre on the terrain cuts the terrain: per outline direction, the first
// point along the draped radial whose 3D distance from the centre reaches the radius; in terrain local space.
void fill_sphere_outline(const Terrain& terrain, const glm::vec3 center, const float radius, Terrain_brush_circle& out_circle)
{
    const erhe::terrain::Terrain_data& data         = terrain.get_data();
    const glm::vec3                    local        = terrain.transform_point_from_world_to_local(center);
    const glm::vec2                    local_center{local.x, local.z};
    const float                        center_height = data.get_height(local_center).value_or(local.y);
    for (std::size_t i = 0; i < terrain_brush_segment_count; ++i) {
        const float     angle     = (glm::two_pi<float>() * static_cast<float>(i)) / static_cast<float>(terrain_brush_segment_count);
        const glm::vec2 direction{std::cos(angle), std::sin(angle)};
        const auto reaches = [&](const float distance) -> bool {
            const std::optional<float> height = data.get_height(local_center + (distance * direction));
            if (!height.has_value()) {
                return true; // off the terrain: the outline point is left out
            }
            const glm::vec3 offset{distance * direction.x, height.value() - center_height, distance * direction.y};
            return glm::length(offset) >= radius;
        };
        float low  = 0.0f;
        float high = radius;
        for (int step = 1; step <= sphere_outline_walk_steps; ++step) {
            const float distance = (radius * static_cast<float>(step)) / static_cast<float>(sphere_outline_walk_steps);
            if (reaches(distance)) {
                high = distance;
                break;
            }
            low = distance;
        }
        for (int step = 0; step < sphere_outline_bisection_steps; ++step) {
            const float middle = 0.5f * (low + high);
            if (reaches(middle)) {
                high = middle;
            } else {
                low = middle;
            }
        }
        const glm::vec2            point  = local_center + (high * direction);
        const std::optional<float> on_terrain = data.get_height(point);
        out_circle.on_terrain[i] = on_terrain.has_value() ? 1 : 0;
        out_circle.points[i]     = terrain.transform_point_from_local_to_world(glm::vec3{point.x, on_terrain.value_or(center_height), point.y});
    }
}

} // anonymous namespace

auto to_brush_shape(const Terrain_brush_shape shape) -> erhe::terrain::Brush_shape
{
    return (shape == Terrain_brush_shape::circle) ? erhe::terrain::Brush_shape::circle : erhe::terrain::Brush_shape::sphere;
}

auto to_config_shape(const erhe::terrain::Brush_shape shape) -> Terrain_brush_shape
{
    return (shape == erhe::terrain::Brush_shape::circle) ? Terrain_brush_shape::circle : Terrain_brush_shape::sphere;
}

auto c_str(const erhe::terrain::Brush_shape shape) -> const char*
{
    switch (shape) {
        case erhe::terrain::Brush_shape::sphere: return "sphere";
        case erhe::terrain::Brush_shape::circle: return "circle";
    }
    return "?";
}

auto find_brush_shape(const std::string_view name) -> std::optional<erhe::terrain::Brush_shape>
{
    if (name == "sphere") {
        return erhe::terrain::Brush_shape::sphere;
    }
    if (name == "circle") {
        return erhe::terrain::Brush_shape::circle;
    }
    return std::nullopt;
}

auto to_patch_anchor(const Terrain_smudge_patch_anchor anchor) -> erhe::terrain::Smudge_patch_anchor
{
    return (anchor == Terrain_smudge_patch_anchor::brush_center) ? erhe::terrain::Smudge_patch_anchor::brush_center : erhe::terrain::Smudge_patch_anchor::sample_grid;
}

auto to_config_anchor(const erhe::terrain::Smudge_patch_anchor anchor) -> Terrain_smudge_patch_anchor
{
    return (anchor == erhe::terrain::Smudge_patch_anchor::brush_center) ? Terrain_smudge_patch_anchor::brush_center : Terrain_smudge_patch_anchor::sample_grid;
}

auto c_str(const erhe::terrain::Smudge_patch_anchor anchor) -> const char*
{
    switch (anchor) {
        case erhe::terrain::Smudge_patch_anchor::sample_grid:  return "sample_grid";
        case erhe::terrain::Smudge_patch_anchor::brush_center: return "brush_center";
    }
    return "?";
}

auto find_patch_anchor(const std::string_view name) -> std::optional<erhe::terrain::Smudge_patch_anchor>
{
    if (name == "sample_grid") {
        return erhe::terrain::Smudge_patch_anchor::sample_grid;
    }
    if (name == "brush_center") {
        return erhe::terrain::Smudge_patch_anchor::brush_center;
    }
    return std::nullopt;
}

auto to_terrain_operation(const Terrain_brush_operation operation) -> Terrain_operation
{
    switch (operation) {
        case Terrain_brush_operation::raise:           return Terrain_operation::raise;
        case Terrain_brush_operation::lower:           return Terrain_operation::lower;
        case Terrain_brush_operation::smooth:          return Terrain_operation::smooth;
        case Terrain_brush_operation::flatten:         return Terrain_operation::flatten;
        case Terrain_brush_operation::paint:           return Terrain_operation::paint;
        case Terrain_brush_operation::spray:           return Terrain_operation::spray;
        case Terrain_brush_operation::unpaint:         return Terrain_operation::unpaint;
        case Terrain_brush_operation::smudge:          return Terrain_operation::smudge;
        case Terrain_brush_operation::material_smooth: return Terrain_operation::material_smooth;
        case Terrain_brush_operation::material_smudge: return Terrain_operation::material_smudge;
        case Terrain_brush_operation::tint:              return Terrain_operation::tint;
        case Terrain_brush_operation::wet:               return Terrain_operation::wet;
        case Terrain_brush_operation::dry:               return Terrain_operation::dry;
    }
    return Terrain_operation::raise;
}

auto to_config_operation(const Terrain_operation operation) -> Terrain_brush_operation
{
    switch (operation) {
        case Terrain_operation::raise:           return Terrain_brush_operation::raise;
        case Terrain_operation::lower:           return Terrain_brush_operation::lower;
        case Terrain_operation::smooth:          return Terrain_brush_operation::smooth;
        case Terrain_operation::flatten:         return Terrain_brush_operation::flatten;
        case Terrain_operation::paint:           return Terrain_brush_operation::paint;
        case Terrain_operation::spray:           return Terrain_brush_operation::spray;
        case Terrain_operation::unpaint:         return Terrain_brush_operation::unpaint;
        case Terrain_operation::smudge:          return Terrain_brush_operation::smudge;
        case Terrain_operation::material_smooth: return Terrain_brush_operation::material_smooth;
        case Terrain_operation::material_smudge: return Terrain_brush_operation::material_smudge;
        case Terrain_operation::tint:              return Terrain_brush_operation::tint;
        case Terrain_operation::wet:               return Terrain_brush_operation::wet;
        case Terrain_operation::dry:               return Terrain_brush_operation::dry;
        case Terrain_operation::mark_walkable:
        case Terrain_operation::mark_blocked:
        case Terrain_operation::clear_walkability: break;
    }
    ERHE_FATAL("the Terrain tool has no walkability operation (MCP terrain_stroke paints the layer)");
}

auto is_terrain_tool_operation(const Terrain_operation operation) -> bool
{
    return get_layer(operation) != Terrain_layer::walkability;
}

auto c_str(const Terrain_stroke_button button) -> const char*
{
    switch (button) {
        case Terrain_stroke_button::left:  return "left";
        case Terrain_stroke_button::right: return "right";
    }
    return "?";
}

#pragma region Commands
Terrain_tool_stroke_command::Terrain_tool_stroke_command(
    erhe::commands::Commands&   commands,
    const char* const           name,
    Terrain_tool&               tool,
    const Terrain_stroke_button button
)
    : Command {commands, name}
    , m_tool  {tool}
    , m_button{button}
{
}

void Terrain_tool_stroke_command::try_ready()
{
    if (m_tool.is_stroke_ready(m_button)) {
        set_ready();
    }
}

auto Terrain_tool_stroke_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    // The press (called while Ready) begins the stroke; motion while the button is held is consumed.
    if (get_command_state() == erhe::commands::State::Ready) {
        m_tool.begin_stroke(m_button);
        // Active from the press: no other mouse command accepts the other button, and Escape reaches the tool first.
        set_active();
        return true;
    }
    return get_command_state() == erhe::commands::State::Active;
}

void Terrain_tool_stroke_command::on_inactive()
{
    m_tool.end_stroke(m_button);
}

Terrain_tool_radius_command::Terrain_tool_radius_command(erhe::commands::Commands& commands, Terrain_tool& tool)
    : Command{commands, "Terrain_tool.radius"}
    , m_tool {tool}
{
}

auto Terrain_tool_radius_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_tool.adjust_radius(input.variant.vector2.relative_value.y);
}

Terrain_tool_cancel_command::Terrain_tool_cancel_command(erhe::commands::Commands& commands, Terrain_tool& tool)
    : Command{commands, "Terrain_tool.cancel"}
    , m_tool {tool}
{
}

auto Terrain_tool_cancel_command::try_call() -> bool
{
    return m_tool.cancel_stroke();
}

Terrain_tool_dab_command::Terrain_tool_dab_command(erhe::commands::Commands& commands, Terrain_tool& tool)
    : Command{commands, "Terrain_tool.dab"}
    , m_tool {tool}
{
}

auto Terrain_tool_dab_command::try_call() -> bool
{
    m_tool.apply_dab();
    return false;
}
#pragma endregion Commands

Terrain_tool::Terrain_tool(
    Terrain_tool_config&      config,
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Icon_set&                 icon_set,
    Tools&                    tools
)
    : Tool            {context, tools, Tool_flags::toolbox | Tool_flags::surface_brush}
    , m_config        {config}
    , m_stroke_command         {commands, "Terrain_tool.stroke",          *this, Terrain_stroke_button::left}
    , m_right_stroke_command{commands, "Terrain_tool.right_stroke", *this, Terrain_stroke_button::right}
    , m_radius_command         {commands, *this}
    , m_cancel_command         {commands, *this}
    , m_dab_command            {commands, *this}
    , m_stroke                 {context}
{
    ERHE_PROFILE_FUNCTION();

    set_base_priority(c_priority);
    set_description  ("Terrain Tool");
    set_icon         (icon_set.custom_icons, icon_set.icons.pull);

    m_stroke_command.set_host(this);
    m_right_stroke_command.set_host(this);
    m_radius_command.set_host(this);
    m_cancel_command.set_host(this);
    m_dab_command   .set_host(this);
    commands.register_command(&m_stroke_command);
    commands.register_command(&m_right_stroke_command);
    commands.register_command(&m_radius_command);
    commands.register_command(&m_cancel_command);
    commands.register_command(&m_dab_command);
    commands.bind_command_to_update(&m_dab_command);
    // Exactly the binding's modifiers: a press with others reaches the camera's drags (Alt + right drag tumbles).
    commands.bind_command_to_mouse_drag (&m_stroke_command,          erhe::window::Mouse_button_left,  true, 0u, erhe::commands::Drag_modifier_match::exact);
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
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
    m_stroke.set_abandon_callback([this]() { on_stroke_abandoned(); });

    // A saved value outside the limits (a hand-edited settings file) is brought within them.
    if (!is_valid_operation(m_config.operation)) {
        m_config.operation = Terrain_brush_operation::raise;
    }
    if (!is_valid_operation(m_config.right_operation)) {
        m_config.right_operation = Terrain_brush_operation::lower;
    }
    m_config.radius   = std::isfinite(m_config.radius)   ? std::clamp(m_config.radius,   min_brush_radius,   max_brush_radius)   : 20.0f;
    m_config.strength = std::isfinite(m_config.strength) ? std::clamp(m_config.strength, min_brush_strength, max_brush_strength) : 5.0f;
    m_config.falloff  = std::isfinite(m_config.falloff)  ? std::clamp(m_config.falloff,  0.0f,               1.0f)               : 0.5f;
    m_config.entry    = std::clamp(m_config.entry, 0, erhe::terrain::surface_entry_count - 1);
    m_config.right_entry = std::clamp(m_config.right_entry, 0, erhe::terrain::surface_entry_count - 1);
    m_config.spray_strength = std::isfinite(m_config.spray_strength)
        ? std::clamp(m_config.spray_strength, min_spray_strength, max_spray_strength)
        : default_spray_strength;
    if ((m_config.shape != Terrain_brush_shape::sphere) && (m_config.shape != Terrain_brush_shape::circle)) {
        m_config.shape = Terrain_brush_shape::sphere;
    }
    if ((m_config.patch_anchor != Terrain_smudge_patch_anchor::sample_grid) && (m_config.patch_anchor != Terrain_smudge_patch_anchor::brush_center)) {
        m_config.patch_anchor = Terrain_smudge_patch_anchor::sample_grid;
    }
    m_config.tint_color = is_finite(m_config.tint_color) ? glm::clamp(m_config.tint_color, glm::vec3{0.0f}, glm::vec3{1.0f}) : glm::vec3{1.0f};
}

Terrain_tool::~Terrain_tool() noexcept
{
    // The shutdown abandons an open stroke before the parts go (Operation_stack::abandon_live_edit()).
    ERHE_VERIFY(!m_stroke.is_open());
}

auto Terrain_tool::get_brush() const -> const std::optional<Terrain_brush>&
{
    return m_brush;
}

auto Terrain_tool::is_stroke_open() const -> bool
{
    return m_stroke.is_open();
}

auto Terrain_tool::get_stroke_button() const -> std::optional<Terrain_stroke_button>
{
    if (!m_stroke.is_open()) {
        return std::nullopt;
    }
    return m_stroke_button;
}

auto Terrain_tool::get_stroke_operation() const -> std::optional<Terrain_operation>
{
    if (!m_stroke.is_open()) {
        return std::nullopt;
    }
    return m_stroke.get_settings().operation;
}

auto Terrain_tool::get_config() const -> const Terrain_tool_config&
{
    return m_config;
}

auto Terrain_tool::get_circle_radius() const -> float
{
    if (!m_brush.has_value()) {
        return 0.0f;
    }
    const glm::vec3 offset = m_outer_circle.points[0] - m_brush->center;
    return glm::length(glm::vec2{offset.x, offset.z});
}

void Terrain_tool::set_values(const Terrain_tool_values& values)
{
    ERHE_VERIFY(std::isfinite(values.radius) && std::isfinite(values.strength) && std::isfinite(values.falloff) && std::isfinite(values.spray_strength));
    ERHE_VERIFY(is_finite(values.tint_color));
    ERHE_VERIFY(is_terrain_tool_operation(values.operation) && is_terrain_tool_operation(values.right_operation));
    m_config.operation       = to_config_operation(values.operation);
    m_config.right_operation = to_config_operation(values.right_operation);
    m_config.radius         = std::clamp(values.radius,   min_brush_radius,   max_brush_radius);
    m_config.strength       = std::clamp(values.strength, min_brush_strength, max_brush_strength);
    m_config.falloff        = std::clamp(values.falloff,  0.0f,               1.0f);
    m_config.entry          = std::min(static_cast<int>(values.entry), erhe::terrain::surface_entry_count - 1);
    m_config.right_entry    = std::min(static_cast<int>(values.right_entry), erhe::terrain::surface_entry_count - 1);
    m_config.spray_strength = std::clamp(values.spray_strength, min_spray_strength, max_spray_strength);
    m_config.shape          = to_config_shape(values.shape);
    m_config.patch_anchor   = to_config_anchor(values.patch_anchor);
    m_config.move_content   = (values.content_follow == Terrain_content_follow::move);
    m_config.tint_color     = glm::clamp(values.tint_color, glm::vec3{0.0f}, glm::vec3{1.0f});
    on_settings_changed();
}

void Terrain_tool::set_tint_color(const glm::vec3 tint_color)
{
    ERHE_VERIFY(is_finite(tint_color));
    m_config.tint_color = glm::clamp(tint_color, glm::vec3{0.0f}, glm::vec3{1.0f});
    on_settings_changed();
}

void Terrain_tool::set_content_follow(const Terrain_content_follow content_follow)
{
    // Read at the stroke's end: nothing to update now.
    m_config.move_content = (content_follow == Terrain_content_follow::move);
}

auto Terrain_tool::get_content_follow() const -> Terrain_content_follow
{
    return m_config.move_content ? Terrain_content_follow::move : Terrain_content_follow::stay;
}

void Terrain_tool::set_patch_anchor(const erhe::terrain::Smudge_patch_anchor anchor)
{
    m_config.patch_anchor = to_config_anchor(anchor);
    on_settings_changed();
}

void Terrain_tool::set_shape(const erhe::terrain::Brush_shape shape)
{
    m_config.shape = to_config_shape(shape);
    on_settings_changed();
}

void Terrain_tool::set_entry(const Terrain_stroke_button button, const std::uint8_t entry)
{
    int& config_entry = (button == Terrain_stroke_button::left) ? m_config.entry : m_config.right_entry;
    config_entry = std::min(static_cast<int>(entry), erhe::terrain::surface_entry_count - 1);
    on_settings_changed();
}

auto Terrain_tool::get_entry(const Terrain_stroke_button button) const -> int
{
    return (button == Terrain_stroke_button::left) ? m_config.entry : m_config.right_entry;
}

void Terrain_tool::set_spray_strength(const float spray_strength)
{
    ERHE_VERIFY(std::isfinite(spray_strength));
    m_config.spray_strength = std::clamp(spray_strength, min_spray_strength, max_spray_strength);
    on_settings_changed();
}

void Terrain_tool::set_operation(const Terrain_stroke_button button, const Terrain_operation operation)
{
    ERHE_VERIFY(is_terrain_tool_operation(operation));
    if (button == Terrain_stroke_button::left) {
        m_config.operation = to_config_operation(operation);
    } else {
        m_config.right_operation = to_config_operation(operation);
    }
    on_settings_changed();
}

auto Terrain_tool::get_operation(const Terrain_stroke_button button) const -> Terrain_operation
{
    return to_terrain_operation((button == Terrain_stroke_button::left) ? m_config.operation : m_config.right_operation);
}

void Terrain_tool::set_radius(const float radius)
{
    ERHE_VERIFY(std::isfinite(radius));
    m_config.radius = std::clamp(radius, min_brush_radius, max_brush_radius);
    on_settings_changed();
}

void Terrain_tool::set_strength(const float strength)
{
    ERHE_VERIFY(std::isfinite(strength));
    m_config.strength = std::clamp(strength, min_brush_strength, max_brush_strength);
    on_settings_changed();
}

void Terrain_tool::set_falloff(const float falloff)
{
    ERHE_VERIFY(std::isfinite(falloff));
    m_config.falloff = std::clamp(falloff, 0.0f, 1.0f);
    on_settings_changed();
}

auto Terrain_tool::get_brush_settings(const Terrain& terrain, const Terrain_stroke_button button) const -> Terrain_brush_settings
{
    const Terrain_operation operation = get_operation(button);
    return Terrain_brush_settings{
        .operation = operation,
        .radius    = std::min(m_config.radius, get_max_brush_radius(terrain)),
        .strength  = (get_layer(operation) == Terrain_layer::heights) ? m_config.strength : m_config.spray_strength,
        .falloff   = m_config.falloff,
        .entry     = static_cast<std::uint8_t>(get_entry(button)),
        .shape     = to_brush_shape(m_config.shape),
        .patch_anchor = to_patch_anchor(m_config.patch_anchor),
        .tint_color   = to_tint_bytes(m_config.tint_color)
    };
}

void Terrain_tool::handle_priority_update(const int old_priority, const int new_priority)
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

void Terrain_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    update_brush();
}

void Terrain_tool::on_items_removed(const Removed_items& removed)
{
    // A deleted terrain (or the undo of its create) leaves the palette list and the brush.
    const std::shared_ptr<Terrain> last = m_last_terrain.lock();
    if (last && removed.lookup.contains(last.get())) {
        m_last_terrain.reset();
    }
    if (m_brush.has_value()) {
        const std::shared_ptr<Terrain> brush_terrain = m_brush->terrain.lock();
        if (brush_terrain && removed.lookup.contains(brush_terrain.get())) {
            m_brush.reset();
        }
    }
}

auto Terrain_tool::get_palette_terrain() const -> std::shared_ptr<Terrain>
{
    return m_last_terrain.lock();
}

void Terrain_tool::on_close_scene(const erhe::Item_host* const closing_host)
{
    const std::shared_ptr<Terrain> last = m_last_terrain.lock();
    if (last && (last->get_item_host() == closing_host)) {
        m_last_terrain.reset();
    }
    if (m_brush.has_value()) {
        const std::shared_ptr<Scene_root> scene_root = m_brush->scene_root.lock();
        if (!scene_root || (static_cast<const erhe::Item_host*>(scene_root.get()) == closing_host)) {
            m_brush.reset();
        }
    }
}

void Terrain_tool::on_stroke_abandoned()
{
    m_last_stroke = "abandoned: the samples from before the stroke were restored";
    log_tools->info("Terrain tool: the stroke was abandoned (a scene close or the shutdown); its samples were restored");
}

auto Terrain_tool::is_pointer_in_view(const Scene_view& scene_view) const -> bool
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

void Terrain_tool::update_brush()
{
    m_brush.reset();
    if (!is_enabled()) {
        return;
    }
    // A drag keeps its viewport hovered (pointer capture) while the pointer is over another window.
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || !is_pointer_in_view(*scene_view)) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view->get_scene_root();
    const Hover_entry&                entry      = scene_view->get_hover(Hover_entry::content_slot);
    if (!scene_root || !entry.valid || !entry.position.has_value()) {
        return;
    }
    const std::shared_ptr<erhe::scene::Mesh> mesh = entry.scene_mesh_weak.lock();
    Terrain* const terrain = mesh ? find_part_terrain(*mesh) : nullptr;
    if (terrain == nullptr) {
        return;
    }
    // A stroke stays on its terrain.
    if (m_stroke.is_open() && (terrain != m_stroke.get_terrain())) {
        return;
    }
    // The brush is at the terrain's own height at the hit's (x, z); a hit whose (x, z) has no quad (beyond an outer
    // skirt wall) gives none.
    const glm::vec3            hit    = entry.position.value();
    const std::optional<float> height = terrain->get_world_height(hit);
    if (!height.has_value() || !std::isfinite(hit.x) || !std::isfinite(hit.z)) {
        return;
    }
    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    m_last_terrain = terrain_shared;
    m_brush = Terrain_brush{
        .scene_root = scene_root,
        .terrain    = terrain_shared,
        .center     = glm::vec3{hit.x, height.value(), hit.z},
        .radius     = get_brush_settings(*terrain, Terrain_stroke_button::left).radius
    };
    update_brush_circles();
}

void Terrain_tool::update_brush_circles()
{
    if (!m_brush.has_value()) {
        return;
    }
    const std::shared_ptr<Terrain> terrain = m_brush->terrain.lock();
    if (!terrain) {
        m_brush.reset();
        return;
    }
    const float inner_radius = m_brush->radius * (1.0f - m_config.falloff);
    if (to_brush_shape(m_config.shape) == erhe::terrain::Brush_shape::sphere) {
        fill_sphere_outline(*terrain, m_brush->center, m_brush->radius, m_outer_circle);
        fill_sphere_outline(*terrain, m_brush->center, inner_radius, m_falloff_circle);
    } else {
        fill_circle(*terrain, m_brush->center, m_brush->radius, m_outer_circle);
        fill_circle(*terrain, m_brush->center, inner_radius, m_falloff_circle);
    }
    // The falloff start shows when the open stroke's operation, or without a stroke either button's, reads it.
    const bool falloff_read = m_stroke.is_open()
        ? uses_falloff(m_stroke.get_settings().operation)
        : (uses_falloff(get_operation(Terrain_stroke_button::left)) || uses_falloff(get_operation(Terrain_stroke_button::right)));
    if (!falloff_read) {
        m_falloff_circle.on_terrain.fill(0);
    }
}

void Terrain_tool::on_settings_changed()
{
    if (m_stroke.is_open()) {
        const Terrain_brush_settings& open = m_stroke.get_settings();
        Terrain_brush_settings settings = get_brush_settings(*m_stroke.get_terrain(), m_stroke_button);
        // A stroke follows its own button's operation and keeps its layer.
        if (get_layer(settings.operation) != get_layer(open.operation)) {
            settings.operation = open.operation;
            settings.strength  = open.strength;
        }
        // A selection the terrain refuses (an entry that holds no material) leaves the stroke's operation and entry.
        if (terrain_brush_refusal(*m_stroke.get_terrain(), settings).has_value()) {
            settings.operation = open.operation;
            settings.strength  = open.strength;
            settings.entry     = open.entry;
        }
        m_stroke.set_settings(settings);
    }
    if (m_brush.has_value()) {
        const std::shared_ptr<Terrain> terrain = m_brush->terrain.lock();
        if (terrain) {
            m_brush->radius = get_brush_settings(*terrain, Terrain_stroke_button::left).radius;
        }
        update_brush_circles();
    }
    if (m_context.app_settings != nullptr) {
        m_context.app_settings->settings_store().touch();
    }
}

auto Terrain_tool::is_stroke_ready(const Terrain_stroke_button button) const -> bool
{
    if (!is_enabled() || m_stroke.is_open() || !m_brush.has_value() || m_brush->scene_root.expired()) {
        return false;
    }
    // With a brush the plain right press is the tool's, also when its stroke does not begin: the camera does not turn.
    if (button == Terrain_stroke_button::right) {
        return true;
    }
    const std::shared_ptr<Terrain> terrain = m_brush->terrain.lock();
    if (!terrain || (find_terrain_system(*terrain) == nullptr)) {
        return false;
    }
    return (m_context.operation_stack != nullptr) && (m_context.operation_stack->get_undo_block_reason() == nullptr);
}

void Terrain_tool::begin_stroke(const Terrain_stroke_button button)
{
    if (!m_brush.has_value() || m_stroke.is_open()) {
        return;
    }
    const std::shared_ptr<Terrain> terrain = m_brush->terrain.lock();
    if (!terrain) {
        return;
    }
    const Terrain_brush_settings settings = get_brush_settings(*terrain, button);
    const std::optional<std::string> brush_refusal = terrain_brush_refusal(*terrain, settings);
    const std::string refusal = brush_refusal.has_value()
        ? brush_refusal.value()
        : m_stroke.begin(terrain, settings, m_brush->center, Terrain_chunk_rebuild::per_dab);
    if (!refusal.empty()) {
        m_last_stroke = "did not begin: " + refusal;
        log_tools->info("Terrain tool: the {} {} stroke on '{}' did not begin: {}", c_str(button), c_str(settings.operation), terrain->get_name(), refusal);
        return;
    }
    m_stroke_button = button;
    m_last_stroke   = fmt::format("{} stroke open on '{}'", c_str(settings.operation), terrain->get_name());
    log_tools->info("Terrain tool: {} {} stroke began on '{}'", c_str(button), c_str(settings.operation), terrain->get_name());
    update_brush_circles();
}

void Terrain_tool::apply_dab()
{
    // Not a poll: the work of the open stroke, one dab per update while the button is held (D8, T4.4).
    if (!m_stroke.is_open() || !m_brush.has_value() || (m_brush->terrain.lock().get() != m_stroke.get_terrain())) {
        return;
    }
    const float frame_step = (m_context.time != nullptr) ? static_cast<float>(static_cast<double>(m_context.time->get_frame_advance_ns()) * 1.0e-9) : 0.0f;
    const float time_step  = std::min(frame_step, max_tool_dab_time_step);
    if (!(time_step > 0.0f)) {
        return;
    }
    const std::string refusal = m_stroke.dab(m_brush->center, time_step);
    if (!refusal.empty()) {
        log_tools->info("Terrain tool: a dab was refused: {}", refusal);
        return;
    }
    if (get_layer(m_stroke.get_settings().operation) != Terrain_layer::heights) {
        return; // the heights are unchanged: the brush stays
    }
    // The heights under the brush changed: its centre and circles follow the new surface.
    const Terrain* const       terrain = m_stroke.get_terrain();
    const std::optional<float> height  = terrain->get_world_height(m_brush->center);
    if (height.has_value()) {
        m_brush->center.y = height.value();
    }
    update_brush_circles();
}

void Terrain_tool::end_stroke(const Terrain_stroke_button button)
{
    // Only the release of the stroke's own button ends it.
    if (button == m_stroke_button) {
        finish_stroke();
    }
}

void Terrain_tool::finish_stroke()
{
    if (!m_stroke.is_open()) {
        return;
    }
    const std::string        name      = m_stroke.get_terrain()->get_name();
    const Terrain_operation  operation = m_stroke.get_settings().operation;
    const Terrain_stroke_end end       = m_stroke.end(get_content_follow());
    m_last_stroke = fmt::format(
        "{} stroke on '{}' {}: {} dabs, at most {} chunks rebuilt per dab, {} content nodes moved",
        c_str(operation), name, c_str(end), m_stroke.get_dab_count(), m_stroke.get_max_rebuild_chunks(), m_stroke.get_moved_content_count()
    );
    log_tools->info("Terrain tool: {}", m_last_stroke);
    update_brush_circles();
}

auto Terrain_tool::cancel_stroke() -> bool
{
    if (!m_stroke.is_open()) {
        return false;
    }
    m_stroke.cancel();
    m_last_stroke = "cancelled: the samples from before the stroke were restored";
    log_tools->info("Terrain tool: the stroke was cancelled");
    update_brush_circles();
    return true;
}

auto Terrain_tool::adjust_radius(const float wheel_steps) -> bool
{
    // T4.3: over a viewport, with a brush or not.
    const Scene_view* const scene_view = get_hover_scene_view();
    if (!is_enabled() || (scene_view == nullptr) || !is_pointer_in_view(*scene_view) || (wheel_steps == 0.0f) || !std::isfinite(wheel_steps)) {
        return false;
    }
    const float base   = (wheel_steps > 0.0f) ? std::max(m_config.radius, brush_radius_wheel_floor) : m_config.radius;
    const float scaled = base * std::pow(brush_radius_wheel_step, wheel_steps);
    set_radius(((wheel_steps < 0.0f) && (scaled < brush_radius_wheel_floor)) ? 0.0f : scaled);
    return true;
}

void Terrain_tool::tool_render(const Render_context& context)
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
    for (const Terrain_brush_circle* circle : {&m_outer_circle, &m_falloff_circle}) {
        for (std::size_t i = 0; i < terrain_brush_segment_count; ++i) {
            const std::size_t next = (i + 1) % terrain_brush_segment_count;
            if ((circle->on_terrain[i] == 0) || (circle->on_terrain[next] == 0)) {
                continue;
            }
            line_renderer.add_line(color, brush_line_width, circle->points[i], color, brush_line_width, circle->points[next]);
        }
    }
    const glm::vec3 tip = m_brush->center + glm::vec3{0.0f, 0.25f * m_brush->radius, 0.0f};
    line_renderer.add_line(color, brush_line_width, m_brush->center, color, brush_line_width, tip);
    const std::shared_ptr<Terrain> terrain = m_brush->terrain.lock();
    if (terrain && (to_brush_shape(m_config.shape) == erhe::terrain::Brush_shape::sphere)) {
        // The sphere in terrain local space, as the dabs weigh the samples.
        const glm::vec3 local_center = terrain->transform_point_from_world_to_local(m_brush->center);
        const erhe::scene::Node* const camera_node = context.get_camera_node();
        const glm::vec4 minor_color{color.r, color.g, color.b, 0.5f * color.a};
        line_renderer.add_sphere(
            terrain->world_from_node_transform(),
            color,
            minor_color,
            brush_line_width,
            0.5f * brush_line_width,
            local_center,
            m_brush->radius,
            (camera_node != nullptr) ? &camera_node->world_from_node_transform() : nullptr
        );
    }
}

void Terrain_tool::palette_entry_imgui()
{
    const std::shared_ptr<Terrain> terrain = m_last_terrain.lock();
    if (!terrain) {
        ImGui::TextWrapped("Hover a terrain to list its palette entries.");
        return;
    }
    const Terrain_palette& palette = terrain->get_palette();
    // Into a stack buffer: the combo labels are formatted every frame.
    char text[128];
    const auto entry_text = [&palette, &text](const int entry) -> const char* {
        const std::shared_ptr<erhe::primitive::Material>& material = palette[static_cast<std::size_t>(entry)];
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(
            text, sizeof(text) - 1, "{}: {}", entry, material ? std::string_view{material->get_name()} : std::string_view{"(empty)"}
        );
        *end.out = '\0';
        return text;
    };
    // Each button whose operation puts an entry on the surface has its own entry; each that reads the palette its problem.
    for (const Terrain_stroke_button button : {Terrain_stroke_button::left, Terrain_stroke_button::right}) {
        if (!uses_palette(get_operation(button))) {
            continue;
        }
        const int selected = get_entry(button);
        if (uses_palette_entry(get_operation(button)) &&
            ImGui::BeginCombo((button == Terrain_stroke_button::left) ? "Left Palette Entry" : "Right Palette Entry", entry_text(selected))) {
            for (int entry = 0; entry < erhe::terrain::surface_entry_count; ++entry) {
                if (ImGui::Selectable(entry_text(entry), entry == selected)) {
                    set_entry(button, static_cast<std::uint8_t>(entry));
                }
            }
            ImGui::EndCombo();
        }
        switch (get_surface_paint_problem(*terrain, get_operation(button), static_cast<std::uint8_t>(selected))) {
            case Surface_paint_problem::none:
                break;
            case Surface_paint_problem::no_palette:
                ImGui::TextWrapped("No %s stroke: terrain '%s' has an empty palette. Set a palette entry in Properties.", c_str(button), terrain->get_name().c_str());
                break;
            case Surface_paint_problem::entry_empty:
                ImGui::TextWrapped("No %s stroke: palette entry %d of terrain '%s' holds no material.", c_str(button), selected, terrain->get_name().c_str());
                break;
        }
    }
}

void Terrain_tool::wetness_problem_imgui()
{
    // Wet and dry change the color layer with or without a palette; only a palette draws the wetness.
    const std::shared_ptr<Terrain> terrain = m_last_terrain.lock();
    if (!terrain || has_palette_entry(terrain->get_palette())) {
        return;
    }
    for (const Terrain_stroke_button button : {Terrain_stroke_button::left, Terrain_stroke_button::right}) {
        const Terrain_operation operation = get_operation(button);
        if ((operation == Terrain_operation::wet) || (operation == Terrain_operation::dry)) {
            ImGui::TextWrapped(
                "The %s stroke's wetness is not drawn: terrain '%s' has an empty palette. Set a palette entry in Properties.",
                c_str(button), terrain->get_name().c_str()
            );
        }
    }
}

void Terrain_tool::tool_properties(erhe::imgui::Imgui_window&)
{
    ERHE_PROFILE_FUNCTION();

    // The widgets are the change site: each edit updates the open stroke and the brush once.
    const int last_operation = static_cast<int>(std::size(c_operations)) - 1;
    int left_operation = find_operation_index(m_config.operation);
    if (ImGui::Combo("Left Operation", &left_operation, c_operation_labels, IM_ARRAYSIZE(c_operation_labels))) {
        m_config.operation = c_operations[std::clamp(left_operation, 0, last_operation)];
        on_settings_changed();
    }
    int right_operation = find_operation_index(m_config.right_operation);
    if (ImGui::Combo("Right Operation", &right_operation, c_operation_labels, IM_ARRAYSIZE(c_operation_labels))) {
        m_config.right_operation = c_operations[std::clamp(right_operation, 0, last_operation)];
        on_settings_changed();
    }
    // A value shows when either button's operation reads it.
    const Terrain_operation left  = get_operation(Terrain_stroke_button::left);
    const Terrain_operation right = get_operation(Terrain_stroke_button::right);
    float radius = m_config.radius;
    if (ImGui::SliderFloat("Radius", &radius, min_brush_radius, max_brush_radius, "%.2f m", ImGuiSliderFlags_Logarithmic)) {
        set_radius(radius);
    }
    if ((get_layer(left) == Terrain_layer::heights) || (get_layer(right) == Terrain_layer::heights)) {
        float strength = m_config.strength;
        if (ImGui::SliderFloat("Strength", &strength, min_brush_strength, max_brush_strength, "%.2f", ImGuiSliderFlags_Logarithmic)) {
            set_strength(strength);
        }
    }
    if (uses_spray_strength(left) || uses_spray_strength(right)) {
        float spray_strength = m_config.spray_strength;
        if (ImGui::SliderFloat("Spray Strength", &spray_strength, min_spray_strength, max_spray_strength, "%.2f / s", ImGuiSliderFlags_Logarithmic)) {
            set_spray_strength(spray_strength);
        }
    }
    if (uses_falloff(left) || uses_falloff(right)) {
        float falloff = m_config.falloff;
        if (ImGui::SliderFloat("Falloff", &falloff, 0.0f, 1.0f, "%.2f")) {
            set_falloff(falloff);
        }
    }
    static_assert(IM_ARRAYSIZE(c_shape_labels) == (static_cast<int>(Terrain_brush_shape::circle) + 1));
    int shape = static_cast<int>(m_config.shape);
    if (ImGui::Combo("Brush Shape", &shape, c_shape_labels, IM_ARRAYSIZE(c_shape_labels))) {
        set_shape(to_brush_shape(static_cast<Terrain_brush_shape>(std::clamp(shape, 0, static_cast<int>(Terrain_brush_shape::circle)))));
    }
    if (is_smudge(left) || is_smudge(right)) {
        bool anchored = (m_config.patch_anchor == Terrain_smudge_patch_anchor::sample_grid);
        if (ImGui::Checkbox("Anchor Smudge Patch to Samples", &anchored)) {
            set_patch_anchor(anchored ? erhe::terrain::Smudge_patch_anchor::sample_grid : erhe::terrain::Smudge_patch_anchor::brush_center);
        }
    }
    if (uses_palette(left) || uses_palette(right)) {
        palette_entry_imgui();
    }
    if ((left == Terrain_operation::tint) || (right == Terrain_operation::tint)) {
        glm::vec3 tint_color = m_config.tint_color;
        if (ImGui::ColorEdit3("Tint Color", &tint_color.x, ImGuiColorEditFlags_Float)) {
            set_tint_color(tint_color);
        }
    }
    wetness_problem_imgui();
    if ((get_layer(left) == Terrain_layer::heights) || (get_layer(right) == Terrain_layer::heights)) {
        bool move_content = m_config.move_content;
        if (ImGui::Checkbox("Move Content", &move_content)) {
            set_content_follow(move_content ? Terrain_content_follow::move : Terrain_content_follow::stay);
        }
    }
    if (m_brush.has_value() && (m_brush->radius < m_config.radius)) {
        ImGui::TextWrapped("The radius is %.2f m on this terrain (%d sample spacings).", m_brush->radius, erhe::terrain::max_dab_radius_samples);
    }
    ImGui::TextWrapped(
        "Left drag and right drag: each button's own operation. "
        "Shift + wheel sets the radius, Escape cancels a stroke."
    );
    ImGui::SeparatorText("Last Stroke");
    ImGui::TextWrapped("%s", m_last_stroke.empty() ? "No stroke yet." : m_last_stroke.c_str());
}

} // namespace editor
