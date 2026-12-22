#include "level/kit_piece_handle_tool.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"
#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece_handle_drag.hpp"
#include "level/level_kits.hpp"
#include "level/level_queries.hpp"
#include "prefabs/instance_structure.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"
#include "transform/handle_visualizations.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace editor {

namespace {

constexpr float c_idle_segment_strength{0.6f};   // an idle line's segment against its bar
constexpr float c_direction_line_length{1.8f};   // each way through a hovered face handle's grip, in its half sizes
constexpr float c_eye_pull             {0.003f}; // of the distance
constexpr float c_orthographic_pixels  {1000.0f}; // an orthographic view sizes a handle as a perspective one does at this many pixels

} // anonymous namespace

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

Kit_piece_handle_tool::Kit_piece_handle_tool(App_context& context, App_message_bus& app_message_bus, Tools& tools)
    : Tool{context, tools, Tool_flags::background}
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
        !level_kits->read_shown_values(*mesh, m_values).empty() ||
        m_values.get_shape()->handles.empty()
    ) {
        set_target({});
        return;
    }
    set_target(mesh);
    get_kit_handle_shapes(m_values, mesh_local_bounds(*mesh), m_handle_shapes);
    if (m_hovered.has_value() && (m_hovered.value().index >= m_values.get_shape()->handles.size())) {
        m_hovered.reset(); // a replaced shape
    }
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
    result.half_size = style.parameter_handle_hover_size * size_distance;
    if (result.kind == Kit_handle_kind::face) {
        result.side_u    = axis_u / scale_u;
        result.side_v    = axis_v / scale_v;
        result.face_u    = handle_shape.half_extents.x * axis_u;
        result.face_v    = handle_shape.half_extents.y * axis_v;
        result.half_size = std::min(result.half_size, c_face_size_limit * std::min(glm::length(result.face_u), glm::length(result.face_v)));
    } else {
        result.start  = glm::vec3{world_from_node * glm::vec4{handle_shape.start, 1.0f}};
        result.side_u = (sine > 1.0e-4f) ? (across / sine) : (axis_u / scale_u);
    }
    result.idle_half_size = idle_share * result.half_size;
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
    const std::shared_ptr<erhe::scene::Mesh>   target = get_target_in_view(scene_view);
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    if (!target || !camera) {
        return std::nullopt;
    }
    const View_eye eye{*camera};
    const glm::mat4 world_from_node = target->world_from_node();

    float                      best_t = std::numeric_limits<float>::max();
    std::optional<std::size_t> best_handle;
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
        const View_handle& handle = view_handle.value();
        const glm::vec3    u      = handle.half_size * handle.side_u;
        if (handle.kind == Kit_handle_kind::line) {
            pick_segment(handle.index, handle.grip - u, handle.grip + u, c_line_pick_pixels * handle.world_per_pixel);
            continue;
        }
        const glm::vec3 v           = handle.half_size * handle.side_v;
        const glm::vec3 normal      = glm::cross(handle.side_u, handle.side_v);
        const float     normal_dot  = glm::dot(normal, normal);
        const float     denominator = glm::dot(normal, ray_direction);
        if ((normal_dot > 0.0f) && (std::abs(denominator) > 1.0e-5f)) {
            const float     t      = glm::dot(handle.grip - ray_origin, normal) / denominator;
            const glm::vec3 offset = ray_origin + (t * ray_direction) - handle.grip;
            // The coordinates along the sides, which a sheared piece does not keep perpendicular.
            const float     a      = glm::dot(glm::cross(offset, handle.side_v), normal) / normal_dot;
            const float     b      = glm::dot(glm::cross(handle.side_u, offset), normal) / normal_dot;
            if ((t > 0.0f) && (t < best_t) && (std::abs(a) <= handle.half_size) && (std::abs(b) <= handle.half_size)) {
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
    }
    if (!best_handle.has_value()) {
        return std::nullopt;
    }
    if ((m_context.transform_tool != nullptr) && !m_context.transform_tool->yield_area_hover(scene_view)) {
        return std::nullopt;
    }
    m_hovered = Hovered{.scene_view = &scene_view, .index = best_handle.value()};
    return Hover_entry{
        .valid    = true,
        .position = ray_origin + (best_t * ray_direction),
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
    const auto get_renderer = [&context](const erhe::graphics::Primitive_type type, const unsigned int stencil_reference, const bool hidden) {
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
    erhe::renderer::Primitive_renderer visible_lines = get_renderer(erhe::graphics::Primitive_type::line,     3, false);
    erhe::renderer::Primitive_renderer hidden_lines  = get_renderer(erhe::graphics::Primitive_type::line,     3, true);
    erhe::renderer::Primitive_renderer visible_fill  = get_renderer(erhe::graphics::Primitive_type::triangle, 1, false);
    erhe::renderer::Primitive_renderer hidden_fill   = get_renderer(erhe::graphics::Primitive_type::triangle, 1, true);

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
        const glm::vec3  u     = handle.idle_half_size * handle.side_u;
        if (handle.kind == Kit_handle_kind::face) {
            add_rectangle(color, width, handle.grip, u, handle.idle_half_size * handle.side_v);
            return;
        }
        add_line(faded(color, c_idle_segment_strength), width, handle.start, handle.grip);
        add_line(color, width, handle.grip - u, handle.grip + u);
    };
    const auto draw_highlighted = [&](const View_handle& handle) {
        pull = handle.pull;
        const glm::vec4& color = style.parameter_handle_hover_color;
        const float      width = style.parameter_handle_hover_width;
        const glm::vec3  u     = handle.half_size * handle.side_u;
        if (handle.kind == Kit_handle_kind::line) {
            add_line(color, width, handle.start, handle.grip);
            add_line(color, width, handle.grip - u, handle.grip + u);
            return;
        }
        const glm::vec3 v = handle.half_size * handle.side_v;
        const glm::vec3 d = (c_direction_line_length * handle.half_size) * handle.direction;
        add_rectangle(color, style.parameter_handle_idle_width, handle.grip, handle.face_u, handle.face_v);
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
}

} // namespace editor
