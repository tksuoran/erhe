#include "tools/mesh_frame_gizmo_tool.hpp"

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
#include "tools/mesh_frame_tip_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace editor {

namespace {

constexpr unsigned int c_ring_stencil_reference  {5}; // over the other gizmos (4), as a hovered vector
constexpr unsigned int c_sector_stencil_reference{3}; // under them
constexpr float        c_line_width              {-2.0f}; // pixels
constexpr float        c_hot_line_width          {-3.5f};
constexpr float        c_other_ring_alpha        {0.5f};  // during a drag
constexpr float        c_inner_readout_radius    {0.9f};  // of the ring's

void set_part(Mesh_frame_gizmo_tool::Part& part, const Frame_gizmo_part& found)
{
    part.mesh = std::static_pointer_cast<erhe::scene::Mesh>(const_cast<erhe::scene::Mesh*>(found.gizmo.id.mesh)->shared_from_this());
    part.corners.assign(found.gizmo.corners.begin(), found.gizmo.corners.end());
    part.gizmo         = found.gizmo;
    part.gizmo.corners = {};
    part.kind          = found.kind;
    part.axis          = found.axis;
    part.position      = found.position;
}

} // anonymous namespace

Mesh_frame_gizmo_tool::Mesh_frame_gizmo_tool(
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Tools&                    tools
)
    : Tool                 {context, tools, Tool_flags::background}
    , m_drag_command       {commands, "Mesh_frame_gizmo_tool.drag", *this}
    , m_cancel_drag_command{commands, "Mesh_frame_gizmo_tool.cancel_drag", *this}
{
    set_base_priority(c_priority);
    set_description  ("Frame Gizmos");

    // As Mesh_frame_tip_tool: any modifiers, the press is not consumed, no headset binding.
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

void Mesh_frame_gizmo_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    // A view the pointer has left makes no other pick that would say so.
    m_hover_view = (m_hover_view == message.scene_view) ? m_hover_view : nullptr;
    m_sphere_view = (m_sphere_view == message.scene_view) ? m_sphere_view  : nullptr;
    if (m_large_view != message.scene_view) {
        forget();
    }
    if ((message.destroyed_scene_view != nullptr) && m_press.has_value() && (m_press->view == message.destroyed_scene_view)) {
        cancel_pointer_drag();
        m_press.reset();
    }
}

#pragma region Hover
auto Mesh_frame_gizmo_tool::get_analytic_hover_name() const -> const std::string&
{
    static const std::string name{"Frame gizmo"};
    return name;
}

auto Mesh_frame_gizmo_tool::get_analytic_hover_merge() const -> Analytic_hover_merge
{
    // A hit is returned only where no drawn handle of the transform gizmo is under the pointer.
    return Analytic_hover_merge::replace;
}

void Mesh_frame_gizmo_tool::leave(const Scene_view& scene_view)
{
    m_hover_view = (m_hover_view == &scene_view) ? nullptr : m_hover_view;
    m_sphere_view = (m_sphere_view == &scene_view) ? nullptr : m_sphere_view;
}

void Mesh_frame_gizmo_tool::forget()
{
    m_large.reset();
    m_large_view = nullptr;
    m_last_pick.reset(); // the same ray grows it again
    m_is_found = false;
}

auto Mesh_frame_gizmo_tool::is_analytic_drag_held(const Scene_view& scene_view) const -> bool
{
    return is_dragging() && (m_press->view == &scene_view);
}

void Mesh_frame_gizmo_tool::clear_analytic_hover(Scene_view& scene_view)
{
    leave(scene_view);
    if (m_large_view == &scene_view) {
        forget();
    }
}

void Mesh_frame_gizmo_tool::pick(const Frame_pick& pick)
{
    Mesh_component_selection_tool&        selection_tool = *m_context.mesh_component_selection_tool;
    const std::optional<Frame_gizmo_id>   area           = selection_tool.pick_frame_gizmo_area(pick);
    const std::optional<Frame_gizmo_part> part           = selection_tool.pick_frame_gizmo_part(pick, area);
    ++m_pick_count;
    m_last_pick  = pick;
    m_is_found   = part.has_value();
    m_large      = m_is_found ? std::optional<Frame_gizmo_id>{part->gizmo.id} : area; // another one on the point takes over at its tip
    m_large_view = pick.scene_view;
    if (m_is_found) {
        set_part(m_found, part.value());
    }
}

auto Mesh_frame_gizmo_tool::pick_analytic_hover(
    Scene_view&     scene_view,
    const glm::vec3 ray_origin,
    const glm::vec3 ray_direction
) -> std::optional<Hover_entry>
{
    leave(scene_view);
    const auto make_entry = [&](const glm::vec3& position) -> Hover_entry {
        m_hover_view = &scene_view;
        return Hover_entry{
            .valid    = true,
            .position = ray_origin + (std::max(0.0f, glm::dot(position - ray_origin, ray_direction)) * ray_direction),
            .normal   = -ray_direction
        };
    };
    if (is_dragging()) {
        if (m_press->view != &scene_view) {
            return std::nullopt;
        }
        m_context.transform_tool->clear_analytic_hover(scene_view);
        return make_entry(m_press->ring.position);
    }
    // Another edit that is held leaves the gizmos as they are.
    if (m_context.transform_tool->is_component_edit_active()) {
        return std::nullopt;
    }
    const std::optional<Frame_pick> pointer = m_context.mesh_component_selection_tool->make_frame_pick(scene_view, ray_origin, ray_direction);
    if (!pointer.has_value()) {
        forget();
        return std::nullopt;
    }
    if (m_last_pick != pointer) {
        pick(pointer.value());
    }
    if (!m_is_found) {
        return std::nullopt;
    }
    if (m_found.kind != Frame_gizmo_part_kind::ring) {
        m_sphere_view = &scene_view;
        return std::nullopt;
    }
    return m_context.transform_tool->yield_area_hover(scene_view) ? std::optional<Hover_entry>{make_entry(m_found.position)} : std::nullopt;
}

auto Mesh_frame_gizmo_tool::get_large_gizmo(const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>
{
    if (is_dragging()) {
        return (m_press->view == &scene_view) ? get_dragged_gizmo() : std::nullopt;
    }
    const std::optional<Frame_gizmo_id> dragged_sphere = m_context.mesh_frame_tip_tool->get_dragged_sphere(scene_view);
    if (dragged_sphere.has_value()) {
        return dragged_sphere;
    }
    return (m_large_view == &scene_view) ? m_large : std::nullopt;
}

auto Mesh_frame_gizmo_tool::get_held_radius(const Scene_view& scene_view) const -> std::optional<float>
{
    if (is_dragging()) {
        return (m_press->view == &scene_view) ? std::optional<float>{m_press->ring.gizmo.radius} : std::nullopt;
    }
    return m_context.mesh_frame_tip_tool->get_dragged_sphere(scene_view).has_value() ? m_context.mesh_frame_tip_tool->get_dragged_length() : std::nullopt;
}

auto Mesh_frame_gizmo_tool::get_sphere(const Scene_view& scene_view) const -> const Part*
{
    return (m_sphere_view == &scene_view) ? &m_found : nullptr;
}

auto Mesh_frame_gizmo_tool::get_pick_count() const -> std::uint64_t
{
    return m_pick_count;
}

auto Mesh_frame_gizmo_tool::is_on_ring() const -> bool
{
    return get_ring() != nullptr;
}

auto Mesh_frame_gizmo_tool::is_on_ring(const Scene_view& scene_view) const -> bool
{
    return is_on_ring() && (m_hover_view == &scene_view);
}

auto Mesh_frame_gizmo_tool::is_dragging() const -> bool
{
    return m_press.has_value() && m_press->is_dragged;
}

auto Mesh_frame_gizmo_tool::get_ring() const -> const Part*
{
    if (is_dragging()) {
        return &m_press->ring;
    }
    return ((m_hover_view != nullptr) && m_is_found) ? &m_found : nullptr;
}

auto Mesh_frame_gizmo_tool::get_turn_angle() const -> float
{
    return is_dragging() ? m_press->angle : 0.0f;
}

auto Mesh_frame_gizmo_tool::get_dragged_gizmo() const -> std::optional<Frame_gizmo_id>
{
    return is_dragging() ? std::optional<Frame_gizmo_id>{m_press->ring.gizmo.id} : std::nullopt;
}
#pragma endregion Hover

#pragma region Drag
auto Mesh_frame_gizmo_tool::on_drag_ready() -> bool
{
    Scene_view* const          scene_view = get_hover_scene_view();
    Viewport_scene_view* const view       = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    if ((view == nullptr) || (m_hover_view != scene_view) || !m_is_found || !m_last_pick.has_value() || !m_last_pick->gizmos.has_value()) {
        return false;
    }
    const Frame_gizmo& gizmo  = m_found.gizmo;
    const glm::vec3    axis   = gizmo.axes[static_cast<int>(m_found.axis)];
    const glm::vec3    radial = m_found.position - gizmo.center;
    const glm::vec3    side   = glm::normalize(radial - (glm::dot(radial, axis) * axis));
    const glm::vec3    to_eye = glm::normalize(m_last_pick->gizmos->get_eye(m_found.position) - m_found.position); // each place of a large ring is seen at another angle
    // The frame as the orientation of a gizmo, whose twist about the axis the readout and the absolute snapping start from.
    const glm::mat3    basis{gizmo.axes[1], glm::cross(gizmo.axes[0], gizmo.axes[1]), gizmo.axes[0]};
    m_press = Press{
        .view          = view,
        .ring          = m_found,
        .pointer       = Kit_handle_pointer{*view, m_found.position, make_turn_constraint(gizmo.center, gizmo.radius * side, gizmo.radius * glm::cross(axis, side), m_found.position, to_eye)},
        .start_axes    = gizmo.axes,
        .axis          = axis,
        .side          = side,
        .initial_twist = get_twist(glm::quat_cast(basis), axis),
        .is_shift      = m_context.input_state->shift
    };
    m_press->pointer.begin(m_context);
    return true;
}

auto Mesh_frame_gizmo_tool::is_frame_turn(const Frame_vector_kind axis) const -> bool
{
    // About the normal nothing but the tangent turns.
    return (axis == Frame_vector_kind::normal) || (get_component_transform_mode(m_context) == Mesh_transform_mode::rotate_frames);
}

auto Mesh_frame_gizmo_tool::begin_drag() -> bool
{
    const Part&                              ring = m_press->ring;
    const std::shared_ptr<erhe::scene::Mesh> mesh = ring.mesh.lock();
    if (
        !mesh ||
        (m_context.mesh_component_selection_tool->get_draggable_tips() == Draggable_tips::none) ||
        m_context.operation_stack->refuse_gesture_during_play("Frame gizmo drag")
    ) {
        return false;
    }
    const Frame_edit_corners corners = m_press->is_shift
        ? Frame_edit_corners{.mesh = mesh, .primitive_index = ring.gizmo.id.primitive_index, .corners = ring.corners}
        : Frame_edit_corners{};
    m_press->is_dragged = m_context.transform_tool->begin_vector_turn(is_frame_turn(ring.axis) ? Mesh_transform_mode::rotate_frames : Mesh_transform_mode::rotate_normals, corners);
    return m_press->is_dragged;
}

void Mesh_frame_gizmo_tool::step_drag(const Kit_pointer_motion motion)
{
    if (m_press->pointer.step(m_context, motion) != Kit_handle_pointer::Step::taken) {
        return;
    }
    const float     free_angle = glm::radians(std::remainder(m_press->pointer.get_motion(), 360.0f));
    m_press->angle = snap_rotation(m_context, free_angle, m_press->initial_twist);
    const glm::dquat rotation = glm::angleAxis(static_cast<double>(m_press->angle), glm::normalize(glm::dvec3{m_press->axis}));
    m_context.transform_tool->apply_vector_turn(Frame_turn{.kind = Frame_turn::Kind::world, .rotation = rotation});
    Frame_gizmo& gizmo = m_press->ring.gizmo;
    gizmo.axes             = glm::mat3{glm::mat3_cast(rotation) * glm::dmat3{m_press->start_axes}};
    m_press->ring.position = gizmo.center + (gizmo.radius * glm::vec3{rotation * glm::dvec3{m_press->side}});
}

auto Mesh_frame_gizmo_tool::on_drag(const Kit_pointer_motion motion) -> bool
{
    if (!m_press.has_value()) {
        return false;
    }
    if (!is_dragging() && ((motion == Kit_pointer_motion::still) || !begin_drag())) {
        return false;
    }
    if (!m_context.transform_tool->is_vector_turn_active()) {
        m_press.reset(); // cancelled
        return false;
    }
    step_drag(motion);
    return true;
}

void Mesh_frame_gizmo_tool::on_drag_released()
{
    if (is_dragging() && m_context.transform_tool->is_vector_turn_active()) {
        step_drag(Kit_pointer_motion::still); // to where the pointer is now
        m_context.transform_tool->commit_component_edit();
    }
    m_press.reset();
}

auto Mesh_frame_gizmo_tool::cancel_pointer_drag() -> bool
{
    if (!is_dragging() || !m_context.transform_tool->is_vector_turn_active()) {
        return false;
    }
    m_context.transform_tool->cancel_component_edit();
    m_press.reset(); // the rest of the held motion begins no other drag
    return true;
}
#pragma endregion Drag

#pragma region Render
void Mesh_frame_gizmo_tool::tool_render(const Render_context& context)
{
    const Part* const ring = get_ring();
    if ((ring == nullptr) || (context.viewport_scene_view == nullptr) || (m_hover_view != &context.scene_view)) {
        return;
    }
    render_rings(context, *ring);
    if (is_dragging()) {
        render_protractor(context);
    } else {
        render_description(context, *ring);
    }
}

void Mesh_frame_gizmo_tool::render_rings(const Render_context& context, const Part& ring)
{
    const std::optional<Frame_gizmo_view> view = make_frame_gizmo_view(m_context, context.scene_view);
    if (!view.has_value()) {
        return;
    }
    const Mesh_component_style&    style = m_context.editor_settings->mesh_component_style;
    const std::array<glm::vec4, 3> colors{style.normal_color, style.tangent_color, (ring.gizmo.handedness < 0.0f) ? style.mirrored_bitangent_color : style.bitangent_color};
    const Rotate_rings             rings = make_rings(view.value(), ring.gizmo);
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {.primitive_type = erhe::graphics::Primitive_type::line, .stencil_reference = c_ring_stencil_reference, .draw_visible = true, .draw_hidden = false}
    );
    const int segment_count = view->get_large_segment_count(ring.gizmo.center, ring.gizmo.radius);
    // Lines of one bucket: the first is in front.
    for (const bool is_hot : {true, false}) {
        for (int k = 0; k < 3; ++k) {
            if (((static_cast<int>(ring.axis) == k) != is_hot) || (!is_hot && !is_dragging())) {
                continue; // at rest the overlay draws the others
            }
            glm::vec4 color = colors[k];
            if (is_hot && !is_dragging()) {
                color = m_context.editor_settings->debug_visualizations_style.point_hover_color; // as a hovered tip
            }
            if (!is_hot) {
                color.a *= c_other_ring_alpha;
            }
            m_lines.clear();
            rings.append_ring(k, segment_count, m_lines);
            line_renderer.set_thickness(is_hot ? c_hot_line_width : c_line_width);
            line_renderer.set_line_color(color);
            line_renderer.add_lines(m_lines);
        }
    }
}

void Mesh_frame_gizmo_tool::render_protractor(const Render_context& context)
{
    const std::optional<Frame_gizmo_view> view = make_frame_gizmo_view(m_context, context.scene_view);
    if (!view.has_value()) {
        return;
    }
    const Transform_tool_config& config = m_context.editor_settings->transform_tool;
    const Mesh_component_style&  style  = m_context.editor_settings->mesh_component_style;
    const Frame_gizmo&           gizmo  = m_press->ring.gizmo;
    const glm::vec4              axis_color =
        (m_press->ring.axis == Frame_vector_kind::normal)  ? style.normal_color             :
        (m_press->ring.axis == Frame_vector_kind::tangent) ? style.tangent_color            :
        (gizmo.handedness < 0.0f)                          ? style.mirrored_bitangent_color : style.bitangent_color;
    // Around a large ring the band is as wide on the screen as around the rings of the transform gizmo, around a small one narrower.
    const float band             = std::min(gizmo.radius / config.rotate_ring_radius, view->get_unit(gizmo.center)) * (config.rotate_ring_size - config.rotate_ring_radius);
    const bool  is_axis_absolute = config.rotate_sector_anchoring == Rotate_sector_anchoring::axis_absolute;
    m_protractor_renderer.render(
        context,
        Protractor{
            .center                 = gizmo.center,
            .axis                   = m_press->axis,
            .side                   = is_axis_absolute
                ? (glm::angleAxis(-m_press->initial_twist, m_press->axis) * m_press->start_axes[(static_cast<int>(m_press->ring.axis) + 1) % 3])
                : m_press->side,
            .start_angle            = is_axis_absolute ? m_press->initial_twist : 0.0f,
            .turn                   = m_press->angle,
            .initial_twist          = m_press->initial_twist,
            .radius                 = gizmo.radius + band,
            .sector_inner           = gizmo.radius,
            .axis_inner             = gizmo.radius,
            .inner_readout_radius   = c_inner_readout_radius * gizmo.radius,
            .axis_color             = axis_color,
            .line_stencil_reference = c_ring_stencil_reference,
            .fill_stencil_reference = c_sector_stencil_reference
        }
    );
}

void Mesh_frame_gizmo_tool::render_description(const Render_context& context, const Part& ring)
{
    erhe::renderer::Text_renderer* const text_renderer = m_context.text_renderer;
    const erhe::scene::Node* const       camera_node   = context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    const glm::vec3                      up            = glm::normalize(glm::vec3{camera_node->world_from_node()[1]});
    const Dot_view                       dots          = make_dot_view(m_context, context);
    const glm::vec3                      top           = ring.gizmo.center + (1.1f * ring.gizmo.radius * up);
    // The top of a sphere larger than the view is outside it.
    const std::optional<glm::vec3>       position      = context.viewport_scene_view->project_to_viewport(dots.is_in_view(top) ? top : ring.position);
    if ((text_renderer == nullptr) || !text_renderer->config.enabled || !position.has_value()) {
        return;
    }
    m_text.clear();
    if (ring.axis == Frame_vector_kind::normal) {
        m_text = "Drag: twist about the normal";
    } else {
        fmt::format_to(std::back_inserter(m_text), "Drag: {} about the {}", is_frame_turn(ring.axis) ? "rotate frames" : "rotate normals", c_str(ring.axis));
    }
    // Above the gizmo, clear of the name Hover_tool writes at the pointer.
    const bool  is_y_down  = context.scene_view.get_conventions().framebuffer_origin == erhe::math::Framebuffer_origin::top_left;
    const float offset     = (is_y_down ? -0.8f : 0.8f) * text_renderer->font_size();
    const float text_width = static_cast<float>(text_renderer->measure(m_text).size().x);
    text_renderer->print(glm::vec3{position->x - (0.5f * text_width), position->y + offset, -0.5f}, 0xffffffffu, m_text);
}
#pragma endregion Render

} // namespace editor
