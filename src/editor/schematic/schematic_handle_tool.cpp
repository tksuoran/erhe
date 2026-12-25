#include "schematic/schematic_handle_tool.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/transform_tool_config.hpp"
#include "level/kit_piece_handle_tool.hpp"
#include "level/level_kits.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_handle.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "schematic/schematic_piece_node.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace editor {

Schematic_handle_tool::Schematic_handle_tool(
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Headset_view&             headset_view,
    Tools&                    tools
)
    : Tool           {context, tools, Tool_flags::background}
    , m_drag_commands{commands, headset_view, *this, "Schematic_handle_tool", *this}
{
    set_base_priority(c_priority);
    set_description  ("Schematic Handles");

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message& message) {
            on_hover_scene_view(message);
        }
    );
    // Both decide whether a view shows the handles (shows_kit_handles()).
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

void Schematic_handle_tool::on_hover_scene_view(Hover_scene_view_message& message)
{
    Tool::on_message(message);
    if ((message.destroyed_scene_view != nullptr) && m_pointer.has_value() && (&m_pointer.value().get_scene_view() == message.destroyed_scene_view)) {
        cancel_pointer_drag();
        m_pointer.reset();
    }
}

auto Schematic_handle_tool::get_drag_refusal(const Schematic_handle_node& node) const -> std::string
{
    if (std::string refusal = m_context.operation_stack->get_gesture_refusal("Handle drag"); !refusal.empty()) {
        return refusal;
    }
    if (const erhe::graph::Pin* const driver = node.get_value_driver(); driver != nullptr) {
        std::string name;
        write_schematic_pin_name(*driver, name);
        return "Driven by " + name;
    }
    return {};
}

auto Schematic_handle_tool::begin_drag(const std::shared_ptr<Schematic_handle_node>& node, const Kit_handle_drag_source source, const int part) -> std::string
{
    if (std::string refusal = get_drag_refusal(*node); !refusal.empty()) {
        return refusal;
    }
    m_context.level_kits->cancel_parameter_preview(); // of another drag; it may move the handle
    cancel_drag();
    const Schematic_handle handle = node->get_handle();
    if (handle.problem != nullptr) {
        return handle.problem;
    }
    node->begin_parameter_gesture();
    node->begin_drag();
    m_drag = Drag{.node = node, .source = source, .pressed = handle, .part = part};
    node->step_parameter_gesture(m_context); // from here on whatever ends a parameter preview ends the drag
    return {};
}

void Schematic_handle_tool::step_drag(const Schematic_handle_motion& motion, const Schematic_drag_snap& snap)
{
    if (const std::shared_ptr<Schematic_handle_node> node = get_dragged(); node) {
        node->drag_to(m_drag.value().pressed, motion, snap);
        node->step_parameter_gesture(m_context);
    }
}

void Schematic_handle_tool::release_drag()
{
    const std::shared_ptr<Schematic_handle_node> node = get_dragged();
    m_drag.reset();
    if (node) {
        node->commit_parameter_gesture(m_context);
    }
}

void Schematic_handle_tool::cancel_drag()
{
    const std::shared_ptr<Schematic_handle_node> node = get_dragged();
    m_drag.reset();
    if (node) {
        node->cancel_parameter_gesture(m_context);
    }
}

auto Schematic_handle_tool::get_dragged() const -> std::shared_ptr<Schematic_handle_node>
{
    std::shared_ptr<Schematic_handle_node> node = m_drag.has_value() ? m_drag.value().node.lock() : std::shared_ptr<Schematic_handle_node>{};
    return (node && node->is_parameter_gesture_live()) ? node : std::shared_ptr<Schematic_handle_node>{};
}

auto Schematic_handle_tool::get_drag_source() const -> std::optional<Kit_handle_drag_source>
{
    return get_dragged() ? std::optional<Kit_handle_drag_source>{m_drag.value().source} : std::nullopt;
}

auto Schematic_handle_tool::get_hovered() const -> std::shared_ptr<Schematic_handle_node>
{
    return m_hovered.has_value() ? m_hovered.value().node.lock() : std::shared_ptr<Schematic_handle_node>{};
}

auto Schematic_handle_tool::is_pointer_drag_live() const -> bool
{
    return m_pointer.has_value() && (get_drag_source() == Kit_handle_drag_source::pointer);
}

auto Schematic_handle_tool::get_readout(std::string& out_value, std::string& out_change) const -> bool
{
    out_value .clear();
    out_change.clear();
    if (const std::shared_ptr<Schematic_handle_node> dragged = get_dragged(); dragged) {
        dragged->write_readout(out_value);
        dragged->write_change (out_change);
        return true;
    }
    const std::shared_ptr<Schematic_handle_node> hovered = get_hovered();
    if (!hovered) {
        return false;
    }
    hovered->write_readout(out_value);
    out_change = get_drag_refusal(*hovered);
    return true;
}

auto Schematic_handle_tool::on_drag_ready() -> bool
{
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || !m_hovered.has_value() || (m_hovered.value().scene_view != scene_view)) {
        return false;
    }
    const std::shared_ptr<Schematic_handle_node> node = get_hovered();
    if (!node || !is_shown(*scene_view, *node)) {
        return false;
    }
    const glm::vec3 grab = m_hovered.value().position;
    if (const std::string refusal = begin_drag(node, Kit_handle_drag_source::pointer, m_hovered.value().part); !refusal.empty()) {
        m_context.operation_stack->note_refusal(refusal);
        return false;
    }
    m_pointer.emplace(*scene_view, grab, make_constraint(*scene_view));
    m_pointer.value().begin(m_context);
    return true;
}

auto Schematic_handle_tool::make_constraint(const Scene_view& scene_view) const -> Kit_pointer_constraint
{
    const Drag&             drag    = m_drag.value();
    const Schematic_handle& pressed = drag.pressed;
    const Kit_handle_eye    eye{*scene_view.get_camera()};
    const glm::vec3         to_eye = eye.get_to_eye(pressed.grip);
    switch (pressed.kind) {
        case Schematic_handle_kind::angle: {
            return make_turn_constraint(pressed.start, pressed.axis_u, pressed.axis_v, pressed.grip, to_eye);
        }
        case Schematic_handle_kind::point: {
            if (drag.part != c_kit_handle_whole) {
                return Kit_pointer_constraint{.direction = glm::normalize(pressed.axes[drag.part])};
            }
            if (glm::all(pressed.moves)) {
                return make_plane_constraint(eye.back, to_eye);
            }
            const glm::length_t still = !pressed.moves.x ? 0 : (!pressed.moves.y ? 1 : 2);
            return make_plane_constraint(glm::normalize(glm::cross(pressed.axes[(still + 1) % 3], pressed.axes[(still + 2) % 3])), to_eye);
        }
        case Schematic_handle_kind::distance: {
            break;
        }
    }
    return Kit_pointer_constraint{.direction = pressed.direction};
}

auto Schematic_handle_tool::on_drag(const Kit_pointer_motion motion) -> bool
{
    if (!is_pointer_drag_live()) {
        return false;
    }
    Kit_handle_pointer& pointer = m_pointer.value();
    if (pointer.step(m_context, motion) == Kit_handle_pointer::Step::none) {
        return true;
    }
    const std::shared_ptr<Schematic_handle_node> node = get_dragged();
    const Kit_handle_drag_options     options    = pointer.get_snap(m_context, node->get_pointer_snap());
    const std::shared_ptr<Scene_root> scene_root = pointer.get_scene_view().get_scene_root();
    step_drag(
        Schematic_handle_motion{.amount = pointer.get_motion(), .offset = pointer.get_offset(), .part = m_drag.value().part},
        Schematic_drag_snap{.mode = options.snap, .step = options.snap_step, .module = scene_root ? m_context.level_kits->get_lengths(*scene_root).module : 0.0f}
    );
    return is_pointer_drag_live();
}

void Schematic_handle_tool::on_drag_released()
{
    if (is_pointer_drag_live()) {
        if (!m_pointer.value().has_moved()) {
            cancel_drag();
        } else if (on_drag(Kit_pointer_motion::still)) { // to where the pointer is now
            release_drag();
        }
    }
    m_pointer.reset();
}

auto Schematic_handle_tool::cancel_pointer_drag() -> bool
{
    if (!is_pointer_drag_live()) {
        return false;
    }
    cancel_drag();
    return true;
}

void Schematic_handle_tool::on_handles_hidden()
{
    if (is_pointer_drag_live() && (get_handles_in_view(m_pointer.value().get_scene_view()) == nullptr)) {
        cancel_drag();
    }
}

auto Schematic_handle_tool::get_handles_in_view(const Scene_view& scene_view) const -> const std::vector<std::shared_ptr<Schematic_handle_node>>*
{
    const std::shared_ptr<Scene_root> scene_root = scene_view.get_scene_root();
    const Scene_schematic* const      schematic  = scene_root ? scene_root->find_schematic() : nullptr;
    return ((schematic != nullptr) && !schematic->get_handles().empty() && shows_kit_handles(m_context, scene_view)) ? &schematic->get_handles() : nullptr;
}

auto Schematic_handle_tool::make_view_handle(const Scene_view& scene_view, const Kit_handle_eye& eye, const Schematic_handle_node& node) const -> std::optional<Kit_view_handle>
{
    const Schematic_handle handle = node.get_handle();
    if (handle.problem != nullptr) {
        return std::nullopt;
    }
    const Kit_handle_drag_state drag_state = (get_dragged().get() == &node) ? Kit_handle_drag_state::dragged : Kit_handle_drag_state::idle;
    if (handle.kind == Schematic_handle_kind::point) {
        const Transform_tool_config& config = m_context.editor_settings->transform_tool;
        const std::array<glm::vec4, 3> colors{config.axis_color_x, config.axis_color_y, config.axis_color_z};
        Kit_world_handle world_handle{
            .kind      = Kit_view_handle_kind::point,
            .grip      = handle.grip,
            .direction = handle.axes[0], // of any length above zero, as the other two
            .axis_u    = handle.axes[1],
            .axis_v    = handle.axes[2]
        };
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            if (handle.moves[axis]) {
                world_handle.arms[static_cast<std::size_t>(axis)] = Kit_handle_arm{.direction = handle.axes[axis], .color = colors[static_cast<std::size_t>(axis)]};
            }
        }
        return make_kit_view_handle(scene_view, eye, m_context.editor_settings->debug_visualizations_style, world_handle, drag_state);
    }
    if (handle.kind == Schematic_handle_kind::angle) {
        return make_kit_view_handle(
            scene_view,
            eye,
            m_context.editor_settings->debug_visualizations_style,
            Kit_world_handle{
                .kind      = Kit_view_handle_kind::arc,
                .grip      = handle.grip,
                .direction = handle.direction,
                .axis_u    = handle.axis_u,
                .axis_v    = handle.axis_v,
                .center    = handle.start,
                .angle     = handle.angle
            },
            drag_state
        );
    }
    const glm::vec3 side   = (std::abs(handle.direction.y) < 0.9f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    const glm::vec3 axis_u = glm::normalize(glm::cross(handle.direction, side));
    return make_kit_view_handle(
        scene_view,
        eye,
        m_context.editor_settings->debug_visualizations_style,
        Kit_world_handle{
            .kind      = Kit_view_handle_kind::line,
            .grip      = handle.grip,
            .direction = handle.direction,
            .axis_u    = axis_u,
            .axis_v    = glm::cross(handle.direction, axis_u),
            .start     = handle.start
        },
        drag_state
    );
}

auto Schematic_handle_tool::get_view_handle(const Scene_view& scene_view, const Schematic_handle_node& node) const -> std::optional<Kit_view_handle>
{
    const std::vector<std::shared_ptr<Schematic_handle_node>>* const handles = get_handles_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera>                       camera  = scene_view.get_camera();
    const bool is_of_view =
        (handles != nullptr) && camera &&
        std::ranges::any_of(*handles, [&node](const std::shared_ptr<Schematic_handle_node>& handle) { return handle.get() == &node; });
    return is_of_view ? make_view_handle(scene_view, Kit_handle_eye{*camera}, node) : std::nullopt;
}

auto Schematic_handle_tool::is_shown(const Scene_view& scene_view, const Schematic_handle_node& node) const -> bool
{
    return get_view_handle(scene_view, node).has_value();
}

auto Schematic_handle_tool::get_analytic_hover_name() const -> const std::string&
{
    static const std::string name{"Schematic handle"};
    return name;
}

auto Schematic_handle_tool::get_analytic_hover_merge() const -> Analytic_hover_merge
{
    // A hit is returned only where no drawn gizmo handle is under the pointer.
    return Analytic_hover_merge::replace;
}

auto Schematic_handle_tool::is_analytic_drag_held(const Scene_view& scene_view) const -> bool
{
    return is_pointer_drag_live() && (&m_pointer.value().get_scene_view() == &scene_view);
}

void Schematic_handle_tool::clear_analytic_hover(Scene_view& scene_view)
{
    if (m_hovered.has_value() && (m_hovered.value().scene_view == &scene_view)) {
        m_hovered.reset();
    }
}

auto Schematic_handle_tool::pick_analytic_hover(
    Scene_view&     scene_view,
    const glm::vec3 ray_origin,
    const glm::vec3 ray_direction
) -> std::optional<Hover_entry>
{
    clear_analytic_hover(scene_view);
    if (is_pointer_drag_live() && (&m_pointer.value().get_scene_view() == &scene_view)) {
        // The drag owns the pointer of its view, wherever the ray meets the handle.
        m_context.transform_tool       ->clear_analytic_hover(scene_view);
        m_context.kit_piece_handle_tool->clear_analytic_hover(scene_view);
        const glm::vec3 position = ray_origin + (std::max(0.0f, glm::dot(m_pointer.value().get_point() - ray_origin, ray_direction)) * ray_direction);
        m_hovered = Hovered{.scene_view = &scene_view, .node = get_dragged(), .position = position, .part = m_drag.value().part};
        return Hover_entry{
            .valid    = true,
            .position = position,
            .normal   = -ray_direction
        };
    }
    const std::vector<std::shared_ptr<Schematic_handle_node>>* const handles = get_handles_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera>                       camera  = scene_view.get_camera();
    if ((handles == nullptr) || !camera || m_context.kit_piece_handle_tool->is_hovering(scene_view)) {
        return std::nullopt;
    }
    const Kit_handle_eye                         eye{*camera};
    Kit_handle_hit                               best_hit{.t = std::numeric_limits<float>::max()};
    const std::shared_ptr<Schematic_handle_node>* best = nullptr;
    for (const std::shared_ptr<Schematic_handle_node>& node : *handles) {
        const std::optional<Kit_view_handle> view_handle = make_view_handle(scene_view, eye, *node);
        if (!view_handle.has_value()) {
            continue;
        }
        if (const std::optional<Kit_handle_hit> hit = pick_kit_handle(view_handle.value(), ray_origin, ray_direction, best_hit.t); hit.has_value()) {
            best_hit = hit.value();
            best     = &node;
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    // The view's content sources have run (Viewport_scene_view::update_hover()): what stands in front keeps its click.
    const std::shared_ptr<erhe::scene::Mesh> anchor = std::dynamic_pointer_cast<erhe::scene::Mesh>((*best)->get_anchor());
    if (is_kit_handle_covered(scene_view.get_hover(Hover_entry::content_slot), anchor.get(), ray_origin, ray_direction, best_hit)) {
        return std::nullopt;
    }
    if ((m_context.transform_tool != nullptr) && !m_context.transform_tool->yield_area_hover(scene_view)) {
        return std::nullopt;
    }
    m_hovered = Hovered{.scene_view = &scene_view, .node = *best, .position = ray_origin + (best_hit.t * ray_direction), .part = best_hit.part};
    return Hover_entry{
        .valid    = true,
        .position = m_hovered.value().position,
        .normal   = -ray_direction
    };
}

void Schematic_handle_tool::tool_render(const Render_context& context)
{
    const std::vector<std::shared_ptr<Schematic_handle_node>>* const handles = get_handles_in_view(context.scene_view);
    if ((handles == nullptr) || (context.camera == nullptr)) {
        return;
    }
    const Kit_handle_eye eye{*context.camera};
    Kit_handle_painter   painter{context, m_context.editor_settings->debug_visualizations_style};

    // Lines of one bucket: the last drawn wins a pixel, so the highlighted handles come last.
    const std::shared_ptr<Schematic_handle_node> dragged = get_dragged();
    const std::shared_ptr<Schematic_handle_node> hovered =
        (m_hovered.has_value() && (m_hovered.value().scene_view == &context.scene_view)) ? get_hovered() : std::shared_ptr<Schematic_handle_node>{};
    std::optional<Kit_view_handle> highlighted_hovered;
    std::optional<Kit_view_handle> highlighted_dragged;
    for (const std::shared_ptr<Schematic_handle_node>& node : *handles) {
        std::optional<Kit_view_handle> view_handle = make_view_handle(context.scene_view, eye, *node);
        if (!view_handle.has_value()) {
            continue;
        }
        if (node == dragged) {
            view_handle.value().highlighted_part = m_drag.value().part;
            highlighted_dragged = view_handle;
        } else if (node == hovered) {
            view_handle.value().highlighted_part = m_hovered.value().part;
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
    const std::optional<Kit_view_handle>& read_out = dragged ? highlighted_dragged : highlighted_hovered;
    if (!read_out.has_value() || (m_context.text_renderer == nullptr) || !get_readout(m_readout_value, m_readout_change)) {
        return;
    }
    const bool at_pointer = hovered && (!dragged || (hovered == dragged));
    draw_kit_handle_readout(
        context,
        *m_context.text_renderer,
        read_out.value(),
        at_pointer ? std::optional<glm::vec3>{m_hovered.value().position} : std::nullopt,
        m_readout_value,
        m_readout_change
    );
}

} // namespace editor
