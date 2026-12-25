#include "tools/mesh_frame_tip_tool.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "input_state.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/mesh_frame_gizmo_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/projection.hpp"

#include <fmt/format.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace editor {

namespace {

constexpr double c_edge_on_sine     {0.1};  // a twist plane seen at a lower angle is a line on the screen
constexpr double c_min_twist_radius {0.05}; // in vector lengths: nearer to the start the pointer gives no direction

void set_tip(Mesh_frame_tip_tool::Tip& tip, const Frame_vector& vector)
{
    tip.mesh            = std::static_pointer_cast<erhe::scene::Mesh>(const_cast<erhe::scene::Mesh*>(vector.mesh)->shared_from_this());
    tip.primitive_index = vector.primitive_index;
    tip.corners.assign(vector.corners.begin(), vector.corners.end());
    tip.kind            = vector.kind;
    tip.strength        = vector.strength;
    tip.start           = vector.start;
    tip.tip             = vector.tip;
    tip.normal          = vector.normal;
    tip.disc.reset();
}

void set_tip(Mesh_frame_tip_tool::Tip& tip, const Mesh_frame_gizmo_tool::Part& disc)
{
    tip.mesh            = disc.mesh;
    tip.primitive_index = disc.gizmo.id.primitive_index;
    tip.corners.assign(disc.corners.begin(), disc.corners.end());
    tip.kind            = Frame_vector_kind::normal;
    tip.strength        = Frame_vector_strength::selected;
    tip.start           = disc.gizmo.center;
    tip.tip             = disc.position;
    tip.normal          = disc.gizmo.axes[0];
    tip.disc            = disc.gizmo.id;
}

[[nodiscard]] auto get_any_perpendicular(const glm::dvec3& v) -> glm::dvec3
{
    const glm::dvec3 other = (std::abs(v.x) < 0.5) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0};
    return glm::normalize(glm::cross(v, other));
}

} // anonymous namespace

Mesh_frame_tip_tool::Mesh_frame_tip_tool(
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Tools&                    tools
)
    : Tool                 {context, tools, Tool_flags::background}
    , m_drag_command       {commands, "Mesh_frame_tip_tool.drag", *this}
    , m_cancel_drag_command{commands, "Mesh_frame_tip_tool.cancel_drag", *this}
{
    set_base_priority(c_priority);
    set_description  ("Frame Vector Tips");

    // Any modifiers. The press is not consumed, so a click on a tip selects what is under the pointer as any click does.
    // No headset binding: a tip is picked in the pixels of a viewport.
    m_drag_command.set_host(this);
    commands.register_command          (&m_drag_command);
    commands.bind_command_to_mouse_drag(&m_drag_command, erhe::window::Mouse_button_left, false);
    m_cancel_drag_command.set_host(this);
    commands.register_command   (&m_cancel_drag_command);
    commands.bind_command_to_key(&m_cancel_drag_command, erhe::window::Key_escape, erhe::commands::Button_trigger::Button_pressed);

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message& message) {
            on_hover_scene_view(message);
        }
    );
}

void Mesh_frame_tip_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    m_hover_view = (m_hover_view == message.scene_view) ? m_hover_view : nullptr; // a view the pointer has left makes no other pick
    if ((message.destroyed_scene_view != nullptr) && m_press.has_value() && (m_press->view == message.destroyed_scene_view)) {
        cancel_pointer_drag();
        m_drag.reset();
        m_press.reset();
    }
}

#pragma region Hover
auto Mesh_frame_tip_tool::get_analytic_hover_name() const -> const std::string&
{
    static const std::string name{"Frame vector"};
    return name;
}

auto Mesh_frame_tip_tool::get_analytic_hover_merge() const -> Analytic_hover_merge
{
    // A hit is returned only where no drawn gizmo handle is under the pointer.
    return Analytic_hover_merge::replace;
}

auto Mesh_frame_tip_tool::is_analytic_drag_held(const Scene_view& scene_view) const -> bool
{
    return is_dragging() && (m_press->view == &scene_view);
}

void Mesh_frame_tip_tool::clear_analytic_hover(Scene_view& scene_view)
{
    if (m_hover_view == &scene_view) {
        m_hover_view = nullptr;
    }
}

auto Mesh_frame_tip_tool::pick_analytic_hover(
    Scene_view&     scene_view,
    const glm::vec3 ray_origin,
    const glm::vec3 ray_direction
) -> std::optional<Hover_entry>
{
    clear_analytic_hover(scene_view);
    const auto make_entry = [&](const glm::vec3& tip) -> Hover_entry {
        m_hover_view = &scene_view;
        return Hover_entry{
            .valid    = true,
            .position = ray_origin + (std::max(0.0f, glm::dot(tip - ray_origin, ray_direction)) * ray_direction),
            .normal   = -ray_direction
        };
    };
    if (is_dragging()) {
        if (m_press->view != &scene_view) {
            return std::nullopt;
        }
        m_context.transform_tool->clear_analytic_hover(scene_view);
        return make_entry(m_press->tip.tip);
    }
    const std::optional<Frame_pick> pick = m_context.mesh_component_selection_tool->make_frame_pick(scene_view, ray_origin, ray_direction);
    if (!pick.has_value()) {
        m_last_pick.reset();
        m_is_found = false;
        return std::nullopt;
    }
    // Mesh_frame_gizmo_tool has picked before: a disc wins over a tip.
    const std::uint64_t gizmo_pick_count = m_context.mesh_frame_gizmo_tool->get_pick_count();
    if ((m_last_pick != pick) || (m_gizmo_pick_count != gizmo_pick_count)) {
        m_last_pick        = pick;
        m_gizmo_pick_count = gizmo_pick_count;
        const Mesh_frame_gizmo_tool::Part* const disc   = m_context.mesh_frame_gizmo_tool->get_disc(scene_view);
        const std::optional<Frame_vector>        vector = (disc == nullptr) ? m_context.mesh_component_selection_tool->pick_frame_vector_tip(pick.value(), c_grab_radius) : std::nullopt;
        m_is_found = (disc != nullptr) || vector.has_value();
        if (disc != nullptr) {
            set_tip(m_found, *disc);
        } else if (m_is_found) {
            set_tip(m_found, vector.value());
        }
    }
    // A drawn gizmo handle or a ring keeps the pointer; the inside of the rotation sphere gives it up.
    if (!m_is_found || m_context.mesh_frame_gizmo_tool->is_on_ring() || !m_context.transform_tool->yield_area_hover(scene_view)) {
        return std::nullopt;
    }
    return make_entry(m_found.tip);
}

auto Mesh_frame_tip_tool::is_on_tip() const -> bool
{
    return get_tip() != nullptr;
}

auto Mesh_frame_tip_tool::is_dragging() const -> bool
{
    return m_drag.has_value();
}

auto Mesh_frame_tip_tool::get_tip() const -> const Tip*
{
    if (is_dragging()) {
        return &m_press->tip;
    }
    return ((m_hover_view != nullptr) && m_is_found) ? &m_found : nullptr;
}

auto Mesh_frame_tip_tool::get_hot_disc(const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>
{
    const Tip* const tip = get_tip();
    return ((tip != nullptr) && (m_hover_view == &scene_view)) ? tip->disc : std::nullopt;
}

auto Mesh_frame_tip_tool::get_dragged_disc(const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>
{
    return (is_dragging() && (m_press->view == &scene_view)) ? m_press->tip.disc : std::nullopt;
}

auto Mesh_frame_tip_tool::get_dragged_length() const -> std::optional<float>
{
    return is_dragging() ? std::optional<float>{static_cast<float>(m_drag->length)} : std::nullopt;
}

auto Mesh_frame_tip_tool::get_turn_angle() const -> float
{
    return is_dragging() ? static_cast<float>(m_drag->angle) : 0.0f;
}
#pragma endregion Hover

#pragma region Drag
auto Mesh_frame_tip_tool::on_drag_ready() -> bool
{
    Scene_view* const          scene_view = get_hover_scene_view();
    Viewport_scene_view* const view       = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    if ((view == nullptr) || (m_hover_view != scene_view) || !m_is_found || (m_context.mesh_component_selection_tool->get_draggable_tips() == Draggable_tips::none)) {
        return false;
    }
    const std::optional<glm::vec2> pointer = view->get_position_in_viewport();
    const std::optional<glm::vec3> tip     = view->project_to_viewport(m_found.tip);
    if (!pointer.has_value() || !tip.has_value()) {
        return false;
    }
    m_press = Press{
        .view        = view,
        .tip         = m_found,
        .grab_offset = glm::vec2{tip.value()} - pointer.value(),
        .is_shift    = m_context.input_state->shift
    };
    return true;
}

auto Mesh_frame_tip_tool::is_twist() const -> bool
{
    return m_press->tip.kind != Frame_vector_kind::normal;
}

auto Mesh_frame_tip_tool::is_press_selected() const -> bool
{
    const Tip&                               tip  = m_press->tip;
    const std::shared_ptr<erhe::scene::Mesh> mesh = tip.mesh.lock();
    std::vector<GEO::index_t>                selected;
    for (const Mesh_component_entry& entry : m_context.mesh_component_selection->get_entries()) {
        if ((entry.mesh.lock() != mesh) || (entry.primitive_index != tip.primitive_index)) {
            continue;
        }
        m_context.mesh_component_selection->get_selected_corners(entry, selected);
        if (std::any_of(tip.corners.begin(), tip.corners.end(), [&selected](const GEO::index_t corner) { return std::binary_search(selected.begin(), selected.end(), corner); })) {
            return true;
        }
    }
    return false;
}

auto Mesh_frame_tip_tool::begin_turn() -> bool
{
    Tip&                                     tip            = m_press->tip;
    const std::shared_ptr<erhe::scene::Mesh> mesh           = tip.mesh.lock();
    Mesh_component_selection_tool&           selection_tool = *m_context.mesh_component_selection_tool;
    if (!mesh || (selection_tool.get_draggable_tips() == Draggable_tips::none) || m_context.operation_stack->refuse_gesture_during_play("Frame vector drag")) {
        return false;
    }
    if (!m_press->is_shift && (tip.strength != Frame_vector_strength::selected)) {
        m_press->selection_before = m_context.mesh_component_selection->get_entries();
        selection_tool.select_vector_element(mesh, tip.primitive_index, tip.corners, tip.strength);
        tip.strength = Frame_vector_strength::selected;
    }
    if (!m_press->is_shift && !is_press_selected()) {
        return false;
    }
    const Mesh_transform_mode mode = (is_twist() || (get_component_transform_mode(m_context) == Mesh_transform_mode::rotate_frames))
        ? Mesh_transform_mode::rotate_frames
        : Mesh_transform_mode::rotate_normals;
    const Frame_edit_corners corners = m_press->is_shift
        ? Frame_edit_corners{.mesh = mesh, .primitive_index = tip.primitive_index, .corners = tip.corners}
        : Frame_edit_corners{};
    return m_context.transform_tool->begin_vector_turn(mode, corners);
}

void Mesh_frame_tip_tool::restore_selection()
{
    if (m_press->selection_before.has_value()) {
        m_context.mesh_component_selection_tool->restore_selection(std::move(m_press->selection_before.value()));
        m_press->selection_before.reset();
    }
}

auto Mesh_frame_tip_tool::begin_drag() -> bool
{
    if (!begin_turn()) {
        restore_selection();
        return false;
    }
    const Tip&       tip      = m_press->tip;
    const glm::dvec3 along    = glm::dvec3{tip.tip} - glm::dvec3{tip.start};
    const glm::dvec3 camera   = glm::dvec3{m_press->view->get_camera()->position_in_world()};
    const glm::dvec3 forward  = -glm::normalize(glm::dvec3{m_press->view->get_camera()->world_from_node()[2]});
    const bool       is_ortho = m_press->view->get_camera()->projection()->is_orthographic();
    const glm::dvec3 to_tip   = is_ortho ? forward : glm::normalize(glm::dvec3{tip.tip} - camera);
    Drag drag;
    drag.length          = glm::length(along);
    drag.start_direction = along / drag.length;
    drag.normal          = glm::normalize(glm::dvec3{tip.normal});
    drag.axis            = is_twist() ? drag.normal : get_any_perpendicular(drag.start_direction);
    drag.side            = (glm::dot(drag.start_direction, to_tip) > 0.0) ? Sphere_side::back : Sphere_side::front;
    drag.is_edge_on      = std::abs(glm::dot(drag.normal, to_tip)) < c_edge_on_sine;
    m_drag = drag;
    return true;
}

auto Mesh_frame_tip_tool::get_aim_ray() const -> std::optional<Aim_ray>
{
    // With the pointer outside its view the drag keeps its last step.
    const Viewport_scene_view&                 view    = *m_press->view;
    const std::optional<glm::vec2>             pointer = view.get_position_in_viewport();
    const std::shared_ptr<erhe::scene::Camera> camera  = view.get_camera();
    if ((get_hover_scene_view() != m_press->view) || !pointer.has_value() || !camera) {
        return std::nullopt;
    }
    const glm::vec2                aim            = pointer.value() + m_press->grab_offset;
    const float                    near_depth     = view.get_reverse_depth() ? 1.0f : 0.0f;
    const std::optional<glm::vec3> near_position  = view.unproject_to_world(glm::vec3{aim, near_depth});
    const std::optional<glm::vec3> other_position = view.unproject_to_world(glm::vec3{aim, 0.5f});
    if (!near_position.has_value() || !other_position.has_value()) {
        return std::nullopt;
    }
    return Aim_ray{
        .origin          = glm::dvec3{near_position.value()},
        .direction       = glm::normalize(glm::dvec3{other_position.value()} - glm::dvec3{near_position.value()}),
        .is_orthographic = camera->projection()->is_orthographic()
    };
}

// The two sides meet in the silhouette, where a ray that misses the sphere ends: a drag keeps its side, and so has no jump.
auto Mesh_frame_tip_tool::aim_at_sphere(const Aim_ray& ray, const glm::dvec3& center, const double radius, const Sphere_side side) -> glm::dvec3
{
    const glm::dvec3 to_center = center - ray.origin;
    const double     along     = glm::dot(to_center, ray.direction);
    const glm::dvec3 nearest   = (along * ray.direction) - to_center; // of the ray to the center, from the center
    const double     distance  = glm::length(nearest);
    if (distance < radius) {
        const double half    = std::sqrt((radius * radius) - (distance * distance));
        const bool   is_back = (side == Sphere_side::back) || (along < half); // the front one is behind the ray's origin
        return (nearest + ((is_back ? half : -half) * ray.direction)) / radius;
    }
    const double center_distance = glm::length(to_center);
    if (ray.is_orthographic || !(center_distance > radius)) {
        return nearest / distance;
    }
    const glm::dvec3 axis    = to_center / center_distance;
    const glm::dvec3 outward = glm::normalize(ray.direction - (glm::dot(ray.direction, axis) * axis));
    const double     sine    = radius / center_distance;
    return (std::sqrt(1.0 - (sine * sine)) * outward) - (sine * axis);
}

auto Mesh_frame_tip_tool::get_aimed_direction(const Aim_ray& ray) const -> std::optional<glm::dvec3>
{
    const Drag&      drag  = m_drag.value();
    const glm::dvec3 start = glm::dvec3{m_press->tip.start};
    if (!is_twist()) {
        return aim_at_sphere(ray, start, drag.length, drag.side);
    }
    glm::dvec3 direction{0.0};
    if (drag.is_edge_on) {
        direction  = aim_at_sphere(ray, start, drag.length, drag.side);
        direction -= glm::dot(direction, drag.normal) * drag.normal;
    } else {
        const double t = glm::dot(start - ray.origin, drag.normal) / glm::dot(ray.direction, drag.normal);
        if (!std::isfinite(t) || !(t > 0.0)) {
            return std::nullopt; // above the plane's horizon
        }
        direction = (ray.origin + (t * ray.direction) - start) / drag.length;
    }
    const double length = glm::length(direction);
    return (length > c_min_twist_radius) ? std::optional<glm::dvec3>{direction / length} : std::nullopt;
}

auto Mesh_frame_tip_tool::is_snapping() const -> bool
{
    return m_context.transform_tool->shared.settings.rotate_snap_enable || m_context.input_state->control;
}

void Mesh_frame_tip_tool::step_drag()
{
    Drag&                        drag    = m_drag.value();
    const std::optional<Aim_ray> ray     = get_aim_ray();
    const bool                   is_snap = is_snapping();
    if (!ray.has_value() || ((drag.last_ray == ray) && (drag.last_snap == is_snap))) {
        return;
    }
    drag.last_ray  = ray;
    drag.last_snap = is_snap;
    const std::optional<glm::dvec3> direction = get_aimed_direction(ray.value());
    if (!direction.has_value()) {
        return;
    }
    const glm::dvec3 across = glm::cross(drag.start_direction, direction.value());
    const double     sine   = glm::length(across);
    const double     cosine = glm::dot(drag.start_direction, direction.value());
    if (is_twist()) {
        drag.angle = std::atan2(glm::dot(drag.normal, across), cosine);
    } else {
        // Straight back the last axis goes on.
        drag.axis  = (sine > 1.0e-9) ? (across / sine) : drag.axis;
        drag.angle = std::atan2(sine, cosine);
    }
    if (is_snap) {
        const double step = glm::radians(static_cast<double>(m_context.transform_tool->shared.settings.rotate_snap));
        drag.angle = step * std::round(drag.angle / step);
    }
    const glm::dquat rotation = glm::angleAxis(drag.angle, drag.axis);
    m_context.transform_tool->apply_vector_turn(
        is_twist()
            ? Frame_turn{.kind = Frame_turn::Kind::twist, .angle = drag.angle}
            : Frame_turn{.kind = Frame_turn::Kind::world, .rotation = rotation}
    );
    m_press->tip.tip = glm::vec3{glm::dvec3{m_press->tip.start} + (drag.length * (rotation * drag.start_direction))};
}

auto Mesh_frame_tip_tool::on_drag(const Kit_pointer_motion motion) -> bool
{
    if (!m_press.has_value()) {
        return false;
    }
    if (!m_drag.has_value() && ((motion == Kit_pointer_motion::still) || !begin_drag())) {
        return false;
    }
    if (!m_context.transform_tool->is_vector_turn_active()) {
        m_drag.reset(); // cancelled
        return false;
    }
    step_drag();
    return true;
}

void Mesh_frame_tip_tool::on_drag_released()
{
    if (m_drag.has_value()) {
        if (m_context.transform_tool->is_vector_turn_active()) {
            step_drag(); // to where the pointer is now
            m_context.transform_tool->commit_component_edit();
        }
        m_drag.reset();
    }
    m_press.reset();
}

auto Mesh_frame_tip_tool::cancel_pointer_drag() -> bool
{
    if (!m_drag.has_value() || !m_context.transform_tool->is_vector_turn_active()) {
        return false;
    }
    m_context.transform_tool->cancel_component_edit();
    restore_selection();
    m_drag.reset();
    m_press.reset(); // the rest of the held motion begins no other drag
    return true;
}
#pragma endregion Drag

void Mesh_frame_tip_tool::render_vector(const Render_context& context, const erhe::scene::Node& camera_node, const Tip& tip)
{
    // As a hovered point handle (Point_set_tool), over the vectors (4) and under the gizmo's arrows (6).
    const Debug_visualizations_style& style         = m_context.editor_settings->debug_visualizations_style;
    const Mesh_component_style&       vector_style  = m_context.editor_settings->mesh_component_style;
    const glm::mat4                   world_from_camera = camera_node.world_from_node();
    const float                       radius        = style.point_hover_size * glm::distance(glm::vec3{world_from_camera[3]}, tip.tip);
    const glm::vec3                   right         = radius * glm::normalize(glm::vec3{world_from_camera[0]});
    const glm::vec3                   up            = radius * glm::normalize(glm::vec3{world_from_camera[1]});
    const glm::vec4                   color         = style.point_hover_color;
    const float                       width         = style.point_circle_width;
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {.primitive_type = erhe::graphics::Primitive_type::line, .stencil_reference = 5, .draw_visible = true, .draw_hidden = true, .xray = true}
    );
    constexpr int segment_count = 24;
    glm::vec3     previous      = tip.tip + right;
    for (int i = 1; i <= segment_count; ++i) {
        const float     angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segment_count);
        const glm::vec3 point = tip.tip + (std::cos(angle) * right) + (std::sin(angle) * up);
        line_renderer.add_line(color, width, previous, color, width, point);
        previous = point;
    }
    line_renderer.add_line(color, vector_style.vector_thickness, tip.start, color, 0.0f, tip.tip);
    if (is_dragging()) {
        const glm::vec4 start_color{glm::vec3{color}, 0.4f};
        line_renderer.add_line(
            start_color, width, tip.start,
            start_color, width, glm::vec3{glm::dvec3{tip.start} + (m_drag->length * m_drag->start_direction)}
        );
    }
}

void Mesh_frame_tip_tool::render_disc(const Render_context& context, const Tip& tip)
{
    const std::optional<Frame_gizmo_view> view = make_frame_gizmo_view(m_context, context.scene_view);
    if (!view.has_value()) {
        return;
    }
    // As the overlay draws the others.
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {.primitive_type = erhe::graphics::Primitive_type::line, .stencil_reference = 6, .draw_visible = true, .draw_hidden = true, .xray = true}
    );
    const Dot_view  dots  = make_dot_view(m_context, context);
    const glm::vec4 color = m_context.editor_settings->debug_visualizations_style.point_hover_color;
    const glm::vec3 eye   = view->get_eye(tip.start);
    const auto      draw  = [&](const glm::vec3& position, const float alpha) {
        m_dots.clear();
        dots.append(position, view->get_large_disc_radius(position), m_dots);
        line_renderer.add_dots(glm::vec4{glm::vec3{color}, alpha * get_disc_strength(tip.start, position, eye) * color.a}, m_dots);
    };
    if (is_dragging()) {
        draw(glm::vec3{glm::dvec3{tip.start} + (m_drag->length * m_drag->start_direction)}, 0.4f);
    }
    draw(tip.tip, 1.0f);
}

void Mesh_frame_tip_tool::tool_render(const Render_context& context)
{
    const Tip* const tip = get_tip();
    if ((tip == nullptr) || (context.viewport_scene_view == nullptr) || (m_hover_view != &context.scene_view)) {
        return;
    }
    const erhe::scene::Node* const camera_node = context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    if (tip->disc.has_value()) {
        render_disc(context, *tip);
    } else {
        render_vector(context, *camera_node, *tip);
    }

    erhe::renderer::Text_renderer* const text_renderer = m_context.text_renderer;
    const std::optional<glm::vec3>       position      = context.viewport_scene_view->project_to_viewport(tip->tip);
    if ((text_renderer == nullptr) || !text_renderer->config.enabled || !position.has_value()) {
        return;
    }
    // Above the tip, clear of the name Hover_tool writes below and beside the pointer.
    const bool  is_y_down = context.scene_view.get_conventions().framebuffer_origin == erhe::math::Framebuffer_origin::top_left;
    const float up_step   = (is_y_down ? -1.15f : 1.15f) * text_renderer->font_size();
    const auto  print     = [&](const int line) {
        constexpr std::uint32_t white{0xffffffffu};
        const float text_width = static_cast<float>(text_renderer->measure(m_text).size().x);
        text_renderer->print(glm::vec3{position->x - (0.5f * text_width), position->y + (static_cast<float>(line) * up_step), -0.5f}, white, m_text);
    };
    m_text.clear();
    if (is_dragging()) {
        const glm::vec3 direction = glm::normalize(tip->tip - tip->start);
        fmt::format_to(std::back_inserter(m_text), "{:.3f}, {:.3f}, {:.3f}", direction.x, direction.y, direction.z);
        print(1);
        m_text.clear();
        fmt::format_to(std::back_inserter(m_text), "{:.1f}\xc2\xb0", glm::degrees(m_drag->angle));
        print(2);
        return;
    }
    const bool turns_frames = get_component_transform_mode(m_context) == Mesh_transform_mode::rotate_frames;
    fmt::format_to(
        std::back_inserter(m_text), "Drag {}: {}",
        c_str(tip->kind),
        (tip->kind != Frame_vector_kind::normal) ? "twist about the normal" : (turns_frames ? "rotate frames" : "rotate normals")
    );
    print(2);
}

} // namespace editor
