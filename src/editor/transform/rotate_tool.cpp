#include "transform/rotate_tool.hpp"
#include "windows/property_editor.hpp"

#include "app_context.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "input_state.hpp"
#include "graphics/icon_set.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"
#include "tools/tools.hpp"
#include "transform/handle_enums.hpp"
#include "transform/handle_visualizations.hpp"
#include "transform/protractor.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_math/math_util.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/camera.hpp"

#include <glm/gtx/quaternion.hpp>
#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace editor {

using namespace glm;

namespace {

[[nodiscard]] auto get_unit_axis(const vec3& axis) -> vec3
{
    const float length = glm::length(axis);
    return (length > 1e-6f) ? (axis / length) : vec3{0.0f, 0.0f, 1.0f};
}

} // anonymous namespace

Rotate_tool::Rotate_tool(App_context& app_context, Icon_set& icon_set, Tools& tools)
    : Subtool{app_context, tools, Tool_flags::toolbox | Tool_flags::allow_secondary}
{
    set_base_priority  (c_priority);
    set_description    ("Rotate");
    set_icon           (icon_set.custom_icons, icon_set.icons.rotate);
}

Rotate_tool::~Rotate_tool() noexcept = default;

void Rotate_tool::handle_priority_update(const int old_priority, const int new_priority)
{
    auto& shared = get_shared();
    shared.settings.show_rotate = new_priority > old_priority;
}

void Rotate_tool::imgui(Property_editor& property_editor)
{
    Property_editor& p = property_editor;
    p.reset();
    //auto& shared = get_shared();
    p.push_group(Property_row_id::rotate_rotate_tool, "Rotate Tool", ImGuiTreeNodeFlags_DefaultOpen);
    p.add_entry(Property_row_id::rotate_snap_enable, "Snap Enable", [this]() { ImGui::Checkbox("##", &get_shared().settings.rotate_snap_enable); });
    // Persistent preference (Transform_tool_config); touch() schedules the autosave.
    p.add_entry(Property_row_id::rotate_snap_absolute, "Snap Absolute", [this]() {
        if (ImGui::Checkbox("##", &m_context.editor_settings->transform_tool.rotate_snap_absolute)) {
            m_context.app_settings->settings_store().touch();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Snap the resulting absolute angle around the rotation axis to snap multiples; when off, snap the drag delta instead");
        }
    });
    p.add_entry(Property_row_id::rotate_snap_value, "Snap Value", [this]() {
        const float snap_values[] = {  5.0f, 10.0f, 15.0f, 20.0f, 30.0f, 45.0f, 60.0f, 90.0f };
        const char* snap_items [] = { "5",  "10",  "15",  "20",  "30",  "45",  "60",  "90" };
        if (ImGui::BeginCombo("##", snap_items[m_rotate_snap_index])) {
            ImGui::TextUnformatted("Rotation Snap Value:");
            for (int i = 0, end = IM_ARRAYSIZE(snap_items); i < end; ++i) {
                bool selected = (i == m_rotate_snap_index);
                bool clicked = ImGui::Selectable(snap_items[i], &selected, ImGuiSelectableFlags_None);
                if (clicked) {
                    m_rotate_snap_index = i;
                }
            }
            ImGui::EndCombo();
        }
        if (
            (m_rotate_snap_index >= 0) &&
            (m_rotate_snap_index < IM_ARRAYSIZE(snap_values))
        ) {
            get_shared().settings.rotate_snap = snap_values[m_rotate_snap_index];
        }
    });
    p.pop_group();
    p.show_entries();
}

auto Rotate_tool::begin(unsigned int axis_mask, Scene_view* scene_view) -> bool
{
    m_axis_mask     = axis_mask;
    m_current_angle = 0.0f;
    m_view_mode     = (axis_mask == Axis_mask::view);
    m_free_mode     = (axis_mask == Axis_mask::free);
    m_ring_color.reset();
    m_ring_radius_inset    = 0.0f;
    m_innermost_ring_inset = 0.0f;

    auto& shared = get_shared();
    const vec3 center = shared.world_from_anchor_initial_state.get_translation();
    m_center_of_rotation = center;

    if (m_free_mode) {
        // Incremental screen-plane trackball: state primed by the first
        // update_arcball() call.
        const Handle_visualizations* visualizations = shared.get_visualizations();
        if (visualizations == nullptr) {
            return false;
        }
        m_arcball_radius     = visualizations->get_gizmo_radius();
        m_arcball_rotation   = glm::quat{1.0f, 0.0f, 0.0f, 0.0f};
        m_arcball_prev_valid = false;
        m_is_normal_sphere   = visualizations->has_normal_sphere();
        return !m_is_normal_sphere || begin_normal_sphere(scene_view);
    }

    vec3 n;
    vec3 side;
    if (m_view_mode) {
        // Rotation around the viewing axis (the camera-aligned outer ring):
        // plane normal = eye-to-anchor direction, side = any perpendicular.
        // The eye is the camera node (in XR the head, not the controller
        // ray origin) so the drag plane is the same plane render() and
        // pick() place the ring in.
        std::optional<vec3> eye_opt = scene_view->get_control_ray_origin_in_world();
        const std::shared_ptr<erhe::scene::Camera> camera = scene_view->get_camera();
        const Handle_visualizations* visualizations = shared.get_visualizations();
        if (camera && (visualizations != nullptr)) {
            eye_opt = visualizations->get_eye(*camera.get());
        }
        if (!eye_opt.has_value()) {
            return false;
        }
        n = normalize(center - eye_opt.value());
        const vec3 ref = (std::abs(n.y) < 0.9f) ? vec3{0.0f, 1.0f, 0.0f} : vec3{1.0f, 0.0f, 0.0f};
        side = normalize(cross(n, ref));
    } else {
        // Ring k of the axis mask is the ring drawn for that handle: a gizmo
        // basis axis, or an Euler gimbal axis (get_rotate_ring_frames()).
        const int ring =
            (axis_mask == Axis_mask::x) ? 0 :
            (axis_mask == Axis_mask::y) ? 1 :
            (axis_mask == Axis_mask::z) ? 2 : -1;
        if (ring < 0) {
            log_trs_tool->warn("Rotate_tool::begin(): unexpected axis mask {:02x}", axis_mask);
            return false;
        }
        const Rotate_ring_frames rings = m_context.transform_tool->get_rotate_ring_frames(get_basis());
        n    = rings.frames[ring][0];
        side = rings.frames[ring][1];
        if (rings.euler_gimbal) {
            m_ring_color           = rings.colors[ring];
            m_ring_radius_inset    = rings.radius_insets[ring];
            m_innermost_ring_inset = std::max({rings.radius_insets[0], rings.radius_insets[1], rings.radius_insets[2]});
        }
    }
    const auto intersection = project_pointer_to_plane(scene_view, n, center);

    if (!intersection.has_value()) {
        log_trs_tool->trace("drag not possible - no intersection");
        return false;
    }

    m_normal               = n;
    m_reference_direction  = normalize(intersection.value() - center);
    m_axis_side            = side;
    m_start_rotation_angle = erhe::math::angle_of_rotation<float>(m_reference_direction, n, side);

    return true;
}

auto Rotate_tool::get_normal_sphere_ray(Scene_view* scene_view) const -> std::optional<Aim_ray>
{
    const std::optional<vec3> origin    = scene_view->get_control_ray_origin_in_world();
    const std::optional<vec3> direction = scene_view->get_control_ray_direction_in_world();
    if (!origin.has_value() || !direction.has_value()) {
        return std::nullopt;
    }
    return Aim_ray{.origin = glm::dvec3{origin.value()}, .direction = glm::normalize(glm::dvec3{direction.value()}), .is_orthographic = false};
}

auto Rotate_tool::begin_normal_sphere(Scene_view* scene_view) -> bool
{
    const std::optional<Aim_ray> ray = get_normal_sphere_ray(scene_view);
    if (!ray.has_value()) {
        return false;
    }
    m_sphere_start = vec3{aim_at_sphere(ray.value(), glm::dvec3{m_center_of_rotation}, m_arcball_radius, Sphere_side::front)};
    return std::isfinite(m_sphere_start.x + m_sphere_start.y + m_sphere_start.z);
}

auto Rotate_tool::get_sphere_point() const -> std::optional<vec3>
{
    if (!m_free_mode || !m_is_normal_sphere) {
        return std::nullopt;
    }
    return m_center_of_rotation + (m_arcball_radius * (m_arcball_rotation * m_sphere_start));
}

auto Rotate_tool::update_normal_sphere(Scene_view* scene_view) -> bool
{
    const std::optional<Aim_ray> ray = get_normal_sphere_ray(scene_view);
    if (!ray.has_value()) {
        return false;
    }
    const glm::quat turn{turn_sphere(ray.value(), glm::dvec3{m_center_of_rotation}, m_arcball_radius, glm::normalize(glm::dvec3{m_sphere_start}))};
    if (!std::isfinite(turn.x + turn.y + turn.z + turn.w)) {
        return false;
    }
    m_current_angle    = snap_rotation(m_context, glm::angle(turn), 0.0f);
    m_arcball_rotation = glm::angleAxis(m_current_angle, glm::axis(turn));
    m_context.transform_tool->adjust_rotation(m_center_of_rotation, m_arcball_rotation);
    return true;
}

// Incremental screen-plane trackball: each frame, the pointer's displacement
// in the view plane through the rotation center adds a rotation about the
// in-plane axis perpendicular to that motion, with angle = distance / gizmo
// radius, accumulated into a quaternion. Mapping increments instead of a
// fixed start-to-current pair keeps the rotation unbounded - any ball-surface
// mapping saturates once the pointer leaves the sphere, because the angle
// between two mapped vectors can never exceed 180 degrees.
auto Rotate_tool::update_arcball(Scene_view* scene_view) -> bool
{
    const auto origin_opt    = scene_view->get_control_ray_origin_in_world();
    const auto direction_opt = scene_view->get_control_ray_direction_in_world();
    if (!origin_opt.has_value() || !direction_opt.has_value()) {
        return false;
    }
    const vec3  o       = origin_opt.value();
    const vec3  d       = normalize(direction_opt.value());
    const vec3  to_eye  = o - m_center_of_rotation;
    const float eye_len = glm::length(to_eye);
    if (!(eye_len > 1e-6f)) {
        return false;
    }
    const vec3  n     = to_eye / eye_len;                       // view plane normal (toward the eye)
    const float denom = glm::dot(d, n);
    if (std::abs(denom) < 1e-6f) {
        return false;
    }
    const float t = glm::dot(m_center_of_rotation - o, n) / denom;
    if (t <= 0.0f) {
        return false;
    }
    const vec3 planar = o + t * d - m_center_of_rotation;       // pointer in the view plane, from the center

    if (!m_arcball_prev_valid) {
        m_arcball_prev       = planar;
        m_arcball_prev_valid = true;
        return true;
    }

    const vec3  dp  = planar - m_arcball_prev;
    const float len = glm::length(dp);
    if (len > 1e-9f) {
        // cross(n, dp) has length |dp| (dp lies in the plane normal to n),
        // so dividing by len normalizes it. The sign makes the sphere point
        // under the pointer follow the pointer's motion.
        const vec3  axis  = cross(n, dp) / len;
        const float angle = len / m_arcball_radius;
        m_arcball_rotation = glm::angleAxis(angle, axis) * m_arcball_rotation;
        m_arcball_prev     = planar;
        m_current_angle += angle;
        m_context.transform_tool->note_node_drag_motion();
    }
    m_context.transform_tool->adjust_rotation(m_center_of_rotation, m_arcball_rotation);
    return true;
}

// The anchor's twist about the rotation axis at drag start (swing-twist
// decomposition), wrapped to (-pi, pi]. Used for the protractor angle labels
// and the axis-absolute frame, and as the absolute-snap bias.
auto Rotate_tool::initial_twist() const -> float
{
    return get_twist(get_shared().world_from_anchor_initial_state.get_rotation(), get_unit_axis(m_normal));
}

auto Rotate_tool::snap(const float angle_radians) const -> float
{
    return snap_rotation(m_context, angle_radians, initial_twist());
}

auto Rotate_tool::update(Scene_view* scene_view) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (scene_view == nullptr) {
        return false;
    }

    if (m_free_mode) {
        return m_is_normal_sphere ? update_normal_sphere(scene_view) : update_arcball(scene_view);
    }

    bool ready_to_rotate = update_circle_around(scene_view);
    if (!ready_to_rotate) {
        ready_to_rotate = update_parallel(scene_view);
    }

    if (ready_to_rotate) {
        update_final();
    }

    return ready_to_rotate;
}

auto Rotate_tool::update_circle_around(Scene_view* scene_view) -> bool
{
    m_intersection = project_pointer_to_plane(
        scene_view,
        m_normal,
        m_center_of_rotation
    );
    return m_intersection.has_value();
}

auto Rotate_tool::update_parallel(Scene_view* scene_view) -> bool
{
    const auto p_origin_opt    = scene_view->get_control_ray_origin_in_world();
    const auto p_direction_opt = scene_view->get_control_ray_direction_in_world();
    if (!p_origin_opt.has_value() || !p_direction_opt.has_value()) {
        return false;
    }

    const auto& shared = get_shared();
    const auto p0        = p_origin_opt.value();
    const auto direction = p_direction_opt.value();
    const auto q0        = p0 + shared.initial_drag_position_distance_to_camera * direction;

    m_intersection = project_to_offset_plane(m_center_of_rotation, q0);
    return true;
}

void Rotate_tool::update_final()
{
    ERHE_VERIFY(m_intersection.has_value());

    const vec3  q_                     = normalize                           (m_intersection.value() - m_center_of_rotation);
    const float angle                  = erhe::math::angle_of_rotation<float>(q_, m_normal, m_reference_direction);
    const float snapped_angle          = snap                                (angle);
    // The rotation is about the drag plane normal: the viewing axis, a gizmo
    // basis axis or an Euler gimbal axis. It is a unit vector (normalized, or
    // a column of an orthonormal frame), so angleAxis yields a unit
    // quaternion; building a matrix and quat_cast'ing it would silently turn
    // any axis-length error into scale and shear.
    const vec3  rotation_axis_in_world = m_normal;
    const quat  rotation               = glm::angleAxis(snapped_angle, rotation_axis_in_world);

    m_current_angle = angle;

    if (angle != 0.0f) {
        m_context.transform_tool->note_node_drag_motion();
    }
    m_context.transform_tool->adjust_rotation(m_center_of_rotation, rotation);
}

void Rotate_tool::render(const Render_context& context)
{
    if (!is_active()) {
        return;
    }
    // Arcball rotation has no single rotation plane - no protractor.
    if (m_free_mode) {
        return;
    }

    const auto* camera_node = context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }

    const auto& shared = get_shared();

    // The anchor's twist about the rotation axis at drag start; used for the
    // angle labels in both anchoring modes and for the protractor frame in
    // axis-absolute mode.
    const vec3  axis    = get_unit_axis(m_normal);
    const float initial = initial_twist();

    // Protractor frame: drag-relative anchors theta = 0 (the initial spoke)
    // to the pointer position at drag start; axis-absolute anchors theta = 0
    // to the active coordinate space's plane side, placing the initial spoke
    // at the anchor's absolute twist angle around the rotation axis. The
    // drag delta amount is computed identically in both modes.
    const bool axis_absolute =
        context.app_context.editor_settings->transform_tool.rotate_sector_anchoring == Rotate_sector_anchoring::axis_absolute;
    vec3 absolute_side = m_axis_side;
    if (axis_absolute && shared.settings.use_anchor_orientation()) {
        // In local space the plane side is the anchor's own rotated basis
        // and already contains the twist; placing the initial spoke at the
        // twist angle on top of that would show the rotation twice. Untwist
        // the frame so theta 0 is the anchor's zero-rotation direction and
        // the spoke at `initial` lands on the anchor's actual side (this
        // also keeps the tick grid fixed across successive drags).
        absolute_side = glm::angleAxis(-initial, axis) * m_axis_side;
    }

    // Same world-per-gizmo-unit scale as the handle rendering, so the
    // protractor ring radius matches the handles placed at it (the in-plane
    // translate arrows start at the ring during the drag).
    const Handle_visualizations* visualizations = shared.get_visualizations();
    const float scale = (visualizations != nullptr)
        ? visualizations->get_view_scale()
        : context.app_context.editor_settings->transform_tool.gizmo_scale * length(m_center_of_rotation - vec3{camera_node->position_in_world()}) / 100.0f;
    const float r1 = scale * (context.app_context.editor_settings->transform_tool.rotate_ring_size - m_ring_radius_inset);
    // The dragged gizmo ring (drawn by Handle_visualizations) is the inner
    // edge of the swept sector and its spokes; the rotation axis is drawn from
    // the innermost ring outward. Neither reaches the gizmo center.
    const float ring_radius       = context.app_context.editor_settings->transform_tool.rotate_ring_radius;
    const float r_sector_inner    = std::min(scale * (ring_radius - m_ring_radius_inset), r1);
    const float r_axis_inner      = std::min(scale * (ring_radius - m_innermost_ring_inset), r1);

    const vec4 axis_color = m_ring_color.has_value()
        ? m_ring_color.value()
        : get_axis_color(m_axis_mask, context.app_context.editor_settings->transform_tool);
    // Yellow, tinted toward orange as the Euler gimbal nears gimbal lock
    // (the same warning the Rotation inspector shows on its Euler angles).
    constexpr vec4 pure_yellow{1.0f, 1.0f, 0.0f, 1.0f};
    constexpr vec4 orange     {1.0f, 0.5f, 0.0f, 1.0f};
    const Rotate_ring_frames rings = m_context.transform_tool->get_rotate_ring_frames(get_basis());
    const float gimbal_lock_warning = (m_ring_color.has_value() && rings.euler_gimbal) ? rings.gimbal_lock_warning : 0.0f;
    const vec4  yellow = glm::mix(pure_yellow, orange, gimbal_lock_warning);

    m_protractor_renderer.render(
        context,
        Protractor{
            .center         = m_center_of_rotation,
            .axis           = axis,
            .side           = axis_absolute ? absolute_side : m_reference_direction,
            .start_angle    = axis_absolute ? initial : 0.0f,
            .turn           = snap(m_current_angle),
            .initial_twist  = initial,
            .radius         = r1,
            .sector_inner   = r_sector_inner,
            .axis_inner     = r_axis_inner,
            .axis_color     = axis_color,
            .sector_color   = yellow
        }
    );
}

}
