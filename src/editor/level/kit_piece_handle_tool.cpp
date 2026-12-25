#include "level/kit_piece_handle_tool.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece_handle_drag.hpp"
#include "level/level_kits.hpp"
#include "level/level_queries.hpp"
#include "operations/operation_stack.hpp"
#include "prefabs/instance_structure.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace editor {

Kit_piece_handle_tool::Kit_piece_handle_tool(
    erhe::commands::Commands& commands,
    App_context&              context,
    App_message_bus&          app_message_bus,
    Headset_view&             headset_view,
    Tools&                    tools
)
    : Tool           {context, tools, Tool_flags::background}
    , m_drag_commands{commands, headset_view, *this, "Kit_piece_handle_tool", *this}
{
    set_base_priority(c_priority);
    set_description  ("Kit Piece Parameter Handles");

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
    m_kit_shape_changed_subscription = app_message_bus.kit_shape_changed.subscribe(
        [this](Kit_shape_changed_message&) {
            update_target();
        }
    );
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
    if ((message.destroyed_scene_view != nullptr) && m_pointer_drag.has_value() && (&m_pointer_drag.value().get_scene_view() == message.destroyed_scene_view)) {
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

auto Kit_piece_handle_tool::is_hovering(const Scene_view& scene_view) const -> bool
{
    return m_hovered.has_value() && (m_hovered.value().scene_view == &scene_view);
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
    m_pointer_drag.emplace(*scene_view, m_hovered.value().position, Kit_pointer_constraint{.direction = glm::normalize(direction)});
    m_pointer_drag.value().begin(m_context);
    return true;
}

auto Kit_piece_handle_tool::on_drag(const Kit_pointer_motion motion) -> bool
{
    if (!is_pointer_drag_live()) {
        return false;
    }
    Kit_handle_pointer& pointer = m_pointer_drag.value();
    if (pointer.step(m_context, motion) == Kit_handle_pointer::Step::none) {
        return true;
    }
    Kit_handle_drag_options options = pointer.get_snap(m_context, Kit_pointer_snap::translate);
    options.anchor = pointer.is_alt_held() ? Kit_handle_anchor::about_origin : Kit_handle_anchor::opposite_held;
    const std::string refusal = m_context.level_kits->step_handle_drag(pointer.get_motion(), options);
    if (!refusal.empty()) {
        log_scene->trace("Kit piece: a parameter handle drag keeps its last step: {}", refusal);
    }
    return is_pointer_drag_live();
}

void Kit_piece_handle_tool::on_drag_released()
{
    if (is_pointer_drag_live()) {
        if (!m_pointer_drag.value().has_moved()) {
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
    if (is_pointer_drag_live() && !get_target_in_view(m_pointer_drag.value().get_scene_view())) {
        cancel_pointer_drag();
    }
}

auto Kit_piece_handle_tool::get_target_in_view(Scene_view& scene_view) const -> std::shared_ptr<erhe::scene::Mesh>
{
    std::shared_ptr<erhe::scene::Mesh> target = m_target.lock();
    if (!target || !shows_kit_handles(m_context, scene_view)) {
        return {};
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view.get_scene_root();
    if (!scene_root || (target->get_item_host() != scene_root.get())) {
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
            .kind              = (m_values.get_shape()->handles[handle_shape.handle_index].kind == Kit_handle_kind::face) ? Kit_view_handle_kind::face : Kit_view_handle_kind::line,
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

auto Kit_piece_handle_tool::is_analytic_drag_held(const Scene_view& scene_view) const -> bool
{
    return is_pointer_drag_live() && (&m_pointer_drag.value().get_scene_view() == &scene_view);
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
    if (is_pointer_drag_live() && (&m_pointer_drag.value().get_scene_view() == &scene_view)) {
        // The drag owns the pointer of its view, wherever the ray meets the handle.
        m_context.transform_tool->clear_analytic_hover(scene_view);
        const glm::vec3 point    = m_pointer_drag.value().get_point();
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
