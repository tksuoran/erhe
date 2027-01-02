#include "tools/mesh_component_selection_tool.hpp"
#include "tools/gesture_options_imgui.hpp"

#include "tools/mesh_component_selection.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/viewport_config.hpp"
#include "editor_log.hpp"
#include "graphics/gradients.hpp"
#include "input_state.hpp"
#include "operations/compound_operation.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/normal_weld.hpp"
#include "operations/operation_stack.hpp"
#include "operations/operations_window.hpp"
#include "operations/set_edge_sharpness_operation.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "renderers/id_renderer.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "time.hpp"
#include "tools/mesh_frame_gizmo_tool.hpp"
#include "tools/mesh_frame_tip_tool.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"
#include "transform/transform_tool.hpp"
#include "windows/viewport_window.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/operation/subdivide_edges.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/ray.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>
#include <glm/gtx/norm.hpp>

#include "erhe_imgui/flow_toolbar.hpp"
#include "erhe_imgui/imgui_helpers.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <set>
#include <string>

using erhe::geometry::get_pointf;
using erhe::geometry::to_glm_vec3;
using erhe::geometry::mesh_facet_normalf;

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

namespace editor {

namespace {

// Per-edge surface frame for the two-face "tent" used by surface-aligned edge
// lines: the edge's two adjacent face normals (world space) plus the
// interior-tangent sign of face A. sign_a is chosen so that
//   sign_a * cross(normal_a, edge_direction_world)
// points toward face A's interior; the compute line shader projects that
// tangent to decide which face governs each screen side of the wide-line
// ribbon. A boundary edge (single facet) sets normal_b = normal_a so the tent
// degenerates to hugging one plane. All-zero normals mean "ordinary line, no
// bias". See Primitive_renderer::add_surface_lines / compute_before_line.comp.
class Edge_surface_frame
{
public:
    glm::vec3 normal_a{0.0f};
    glm::vec3 normal_b{0.0f};
    float     sign_a  {0.0f};
};

[[nodiscard]] auto compute_edge_surface_frame(
    const erhe::geometry::Geometry& geometry,
    const glm::mat4&                world_from_node,
    const glm::mat3&                normal_matrix,
    const GEO::index_t              v0,
    const GEO::index_t              v1
) -> Edge_surface_frame
{
    Edge_surface_frame frame{};
    const GEO::Mesh& geo_mesh = geometry.get_mesh();

    // Find the (up to two) facets that have v0..v1 as one of their edges.
    GEO::index_t facet_a = GEO::NO_INDEX;
    GEO::index_t facet_b = GEO::NO_INDEX;
    for (const GEO::index_t corner : geometry.get_vertex_corners(v0)) {
        const GEO::index_t facet = geometry.get_corner_facet(corner);
        if (facet == GEO::NO_INDEX) {
            continue;
        }
        const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
        const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
        const GEO::index_t corner_count = corner_end - corner_begin;
        if (corner_count < 3) {
            continue;
        }
        bool has_edge = false;
        for (GEO::index_t c = corner_begin; c < corner_end; ++c) {
            if (geo_mesh.facet_corners.vertex(c) != v0) {
                continue;
            }
            const GEO::index_t local      = c - corner_begin;
            const GEO::index_t c_next      = corner_begin + ((local + 1) % corner_count);
            const GEO::index_t c_prev      = corner_begin + ((local + corner_count - 1) % corner_count);
            const GEO::index_t vertex_next = geo_mesh.facet_corners.vertex(c_next);
            const GEO::index_t vertex_prev = geo_mesh.facet_corners.vertex(c_prev);
            if ((vertex_next == v1) || (vertex_prev == v1)) {
                has_edge = true;
            }
            break;
        }
        if (!has_edge) {
            continue;
        }
        if (facet_a == GEO::NO_INDEX) {
            facet_a = facet;
        } else if (facet != facet_a) {
            facet_b = facet;
            break;
        }
    }

    if (facet_a == GEO::NO_INDEX) {
        return frame; // no adjacent facet -> zero normals -> unbiased flat line
    }

    const glm::vec3 p0_local   = to_glm_vec3(get_pointf(geo_mesh.vertices, v0));
    const glm::vec3 p1_local   = to_glm_vec3(get_pointf(geo_mesh.vertices, v1));
    const glm::vec3 world_p0   = glm::vec3{world_from_node * glm::vec4{p0_local, 1.0f}};
    const glm::vec3 world_p1   = glm::vec3{world_from_node * glm::vec4{p1_local, 1.0f}};
    const glm::vec3 edge_world = world_p1 - world_p0;

    const glm::vec3 normal_a_local = to_glm_vec3(mesh_facet_normalf(geo_mesh, facet_a));
    const glm::vec3 normal_a_world = normal_matrix * normal_a_local;
    const float     normal_a_len   = glm::length(normal_a_world);
    frame.normal_a = (normal_a_len > 1e-6f) ? (normal_a_world / normal_a_len) : glm::vec3{0.0f};

    // Interior-tangent sign for face A: sign so that sign * cross(n_a, edge)
    // points from the edge midpoint toward face A's centroid.
    glm::vec3    centroid_a_local{0.0f};
    GEO::index_t centroid_count = 0;
    {
        const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet_a);
        const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet_a);
        for (GEO::index_t c = corner_begin; c < corner_end; ++c) {
            centroid_a_local += to_glm_vec3(get_pointf(geo_mesh.vertices, geo_mesh.facet_corners.vertex(c)));
            ++centroid_count;
        }
    }
    if (centroid_count > 0) {
        centroid_a_local /= static_cast<float>(centroid_count);
    }
    const glm::vec3 centroid_a_world = glm::vec3{world_from_node * glm::vec4{centroid_a_local, 1.0f}};
    const glm::vec3 edge_mid_world   = 0.5f * (world_p0 + world_p1);
    const glm::vec3 to_interior_a    = centroid_a_world - edge_mid_world;
    const glm::vec3 tangent_a        = glm::cross(frame.normal_a, edge_world);
    frame.sign_a = (glm::dot(tangent_a, to_interior_a) >= 0.0f) ? 1.0f : -1.0f;

    // Face B, or fall back to A for a boundary edge (single-plane hug).
    if (facet_b != GEO::NO_INDEX) {
        const glm::vec3 normal_b_local = to_glm_vec3(mesh_facet_normalf(geo_mesh, facet_b));
        const glm::vec3 normal_b_world = normal_matrix * normal_b_local;
        const float     normal_b_len   = glm::length(normal_b_world);
        frame.normal_b = (normal_b_len > 1e-6f) ? (normal_b_world / normal_b_len) : frame.normal_a;
    } else {
        frame.normal_b = frame.normal_a;
    }
    return frame;
}

// Only meshes flagged as scene content are valid mesh-component-selection
// targets. Tool / brush / controller / rendertarget / id meshes (and any other
// non-content mesh) must never be selectable as components, nor show a hover
// highlight. Used by both the single-click/hover pick() and the box/paint scan.
[[nodiscard]] auto is_content_mesh(const erhe::scene::Mesh& mesh) -> bool
{
    return erhe::utility::test_bit_set(mesh.get_flag_bits(), erhe::Item_flags::content);
}

// The facet of a corner, without connectivity: corners are numbered facet by facet.
[[nodiscard]] auto find_corner_facet(const GEO::Mesh& mesh, const GEO::index_t corner) -> GEO::index_t
{
    GEO::index_t first = 0;
    GEO::index_t last  = mesh.facets.nb();
    while ((last - first) > 1) {
        const GEO::index_t middle = first + ((last - first) / 2);
        if (mesh.facets.corners_begin(middle) <= corner) {
            first = middle;
        } else {
            last = middle;
        }
    }
    return first;
}

constexpr float       c_unselected_corner_scale  {0.7f};
constexpr float       c_hovered_mark_scale       {1.3f};
constexpr std::size_t c_max_unselected_corners   {4096};  // drawn per view
constexpr std::size_t c_max_hard_edges           {4096};  // drawn per view
constexpr float       c_hard_edge_extra_thickness{1.0f};  // screen pixels: a selected or crease edge keeps a rim of the color

// One mark for welded corners: on the point for all of its corners, else on the surface between the group's facets.
[[nodiscard]] auto make_group_mark(
    const GEO::Mesh&                         geo_mesh,
    const erhe::geometry::Weld_state&        weld_state,
    const erhe::geometry::Weld_state::Group& group,
    const Corner_mark_transform&             transform
) -> Corner_mark
{
    const Mark_place place = (group.count == group.vertex_corner_count) ? Mark_place::on_point : Mark_place::between_facets;
    return make_shared_mark(
        geo_mesh,
        std::span<const GEO::index_t>{weld_state.corner_facets}.subspan(group.first, group.count),
        std::span<const GEO::index_t>{weld_state.corners}.subspan(group.first, group.count),
        place,
        transform
    );
}

} // anonymous namespace

#pragma region Commands
Component_select_command::Component_select_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Component_click     click
)
    : Command  {commands, name}
    , m_context{context}
    , m_click  {click}
{
}

void Component_select_command::try_ready()
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return;
    }
    if (m_context.mesh_component_selection_tool->try_ready()) {
        set_ready();
    }
}

auto Component_select_command::try_call() -> bool
{
    if (get_command_state() != erhe::commands::State::Ready) {
        return false;
    }
    if (m_context.mesh_component_selection_tool == nullptr) {
        set_inactive();
        return false;
    }
    const bool consumed = m_context.mesh_component_selection_tool->on_select(m_click);
    set_inactive();
    return consumed;
}

Component_box_select_command::Component_box_select_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.box_select"}
    , m_context{context}
{
}

void Component_box_select_command::try_ready()
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return;
    }
    if (m_context.mesh_component_selection_tool->box_select_try_ready()) {
        set_ready();
    }
}

auto Component_box_select_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    // accept_mouse_command allows multiple Ready commands on the same button, and
    // a click without motion can leave this drag command armed (Ready). If the
    // gesture sub-mode changed to Click/Paint since then, drop it now instead of
    // box-selecting (and instead of becoming the active mouse command, which
    // would block the paint drag).
    if (!m_context.mesh_component_selection_tool->is_gesture_box_mode()) {
        set_inactive();
        return false;
    }
    // The drag binding has already set the command Active before calling this
    // (on the first real motion). The per-frame held-button tick re-enters with
    // a zero dummy input (absolute (0,0)); treat that as "no new cursor, just
    // re-scan the current box" rather than a real motion to window origin.
    const glm::vec2 absolute_value = input.variant.vector2.absolute_value;
    const bool      real_motion    = (absolute_value.x != 0.0f) || (absolute_value.y != 0.0f);
    m_context.mesh_component_selection_tool->box_select_update(absolute_value, real_motion);
    return true;
}

void Component_box_select_command::on_inactive()
{
    if (m_context.mesh_component_selection_tool != nullptr) {
        m_context.mesh_component_selection_tool->box_select_release();
    }
}

Component_gesture_update_command::Component_gesture_update_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.gesture_update"}
    , m_context{context}
{
}

auto Component_gesture_update_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool != nullptr) {
        m_context.mesh_component_selection_tool->gesture_update();
    }
    return false; // never consumes
}

Component_paint_select_command::Component_paint_select_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.paint_select"}
    , m_context{context}
{
}

void Component_paint_select_command::try_ready()
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return;
    }
    if (m_context.mesh_component_selection_tool->paint_select_try_ready()) {
        set_ready();
    }
}

auto Component_paint_select_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    // Drop a command left armed (Ready) by a prior click after the sub-mode
    // changed away from Paint.
    if (!m_context.mesh_component_selection_tool->is_gesture_paint_mode()) {
        set_inactive();
        return false;
    }
    const glm::vec2 absolute_value = input.variant.vector2.absolute_value;
    const bool      real_motion    = (absolute_value.x != 0.0f) || (absolute_value.y != 0.0f);
    m_context.mesh_component_selection_tool->paint_select_update(absolute_value, real_motion);
    return true;
}

void Component_paint_select_command::on_inactive()
{
    if (m_context.mesh_component_selection_tool != nullptr) {
        m_context.mesh_component_selection_tool->paint_select_release();
    }
}

Component_brush_radius_command::Component_brush_radius_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.brush_radius"}
    , m_context{context}
{
}

auto Component_brush_radius_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    if (!m_context.mesh_component_selection_tool->is_gesture_paint_mode()) {
        return false; // not consumed -> the wheel falls through to fly-camera zoom
    }
    m_context.mesh_component_selection_tool->adjust_brush_radius(input.variant.vector2.relative_value.y);
    return true;
}

Component_gesture_hotkey_command::Component_gesture_hotkey_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Component_gesture_mode mode
)
    : Command  {commands, name}
    , m_context{context}
    , m_mode   {mode}
{
}

auto Component_gesture_hotkey_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->try_set_gesture_hotkey(m_mode);
}

Component_grow_selection_command::Component_grow_selection_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.grow"}
    , m_context{context}
{
}

auto Component_grow_selection_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->grow_selection();
}

Component_shrink_selection_command::Component_shrink_selection_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.shrink"}
    , m_context{context}
{
}

auto Component_shrink_selection_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->shrink_selection();
}

namespace {

constexpr const char* c_no_outline = "no edge lies between a selected and an unselected face";

}

auto c_str(const Component_selection_action action) -> const char*
{
    switch (action) {
        case Component_selection_action::select_all:                   return "Mesh_component_selection.select_all";
        case Component_selection_action::select_none:                  return "Mesh_component_selection.select_none";
        case Component_selection_action::invert:                       return "Mesh_component_selection.invert";
        case Component_selection_action::select_linked_under_cursor:   return "Mesh_component_selection.select_linked_under_cursor";
        case Component_selection_action::select_linked_from_selection: return "Mesh_component_selection.select_linked_from_selection";
        case Component_selection_action::select_outline:               return "Mesh_component_selection.select_outline";
        default:                                                       return "?";
    }
}

Component_selection_action_command::Component_selection_action_command(
    erhe::commands::Commands&        commands,
    App_context&                     context,
    const Component_selection_action action
)
    : Command  {commands, c_str(action)}
    , m_context{context}
    , m_action {action}
{
}

auto Component_selection_action_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->run_selection_action(m_action);
}
Component_loop_select_command::Component_loop_select_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Loop_select_gesture gesture
)
    : Command  {commands, name}
    , m_context{context}
    , m_gesture{gesture}
{
}

void Component_loop_select_command::try_ready()
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return;
    }
    if (m_context.mesh_component_selection_tool->try_ready()) {
        set_ready();
    }
}

auto Component_loop_select_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (get_command_state() != erhe::commands::State::Ready) {
        return false;
    }
    if (m_context.mesh_component_selection_tool == nullptr) {
        set_inactive();
        return false;
    }
    const bool consumed = m_context.mesh_component_selection_tool->on_loop_select(m_gesture, input.modifier_mask);
    set_inactive();
    return consumed;
}

Component_slide_command::Component_slide_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.slide"}
    , m_context{context}
{
}

auto Component_slide_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->begin_slide();
}

auto c_str(const Component_modal_action action) -> const char*
{
    switch (action) {
        case Component_modal_action::confirm:        return "confirm";
        case Component_modal_action::cancel:         return "cancel";
        case Component_modal_action::toggle_even:    return "toggle_even";
        case Component_modal_action::toggle_flipped: return "toggle_flipped";
        case Component_modal_action::toggle_clamp:   return "toggle_clamp";
        case Component_modal_action::confirm_click:  return "confirm_click";
        case Component_modal_action::cancel_click:   return "cancel_click";
        default:                                     return "?";
    }
}

Component_modal_command::Component_modal_command(
    erhe::commands::Commands&    commands,
    App_context&                 context,
    const char*                  name,
    const Component_modal_action action
)
    : Command  {commands, name}
    , m_context{context}
    , m_action {action}
{
}

void Component_modal_command::try_ready()
{
    if ((m_context.mesh_component_selection_tool != nullptr) && m_context.mesh_component_selection_tool->is_modal_active()) {
        set_ready();
    }
}

auto Component_modal_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    // The clicks act on the press only: a press command still Ready at the
    // release (the knife re-arms them for its many clicks) sees the release
    // too.
    const bool click = (m_action == Component_modal_action::confirm_click) || (m_action == Component_modal_action::cancel_click);
    if (click && !input.variant.button_pressed) {
        return false;
    }
    return try_call();
}

auto Component_modal_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->run_modal_action(m_action);
}

auto c_str(const Loop_cut_action action) -> const char*
{
    switch (action) {
        case Loop_cut_action::start:           return "start";
        case Loop_cut_action::more_cuts:       return "more_cuts";
        case Loop_cut_action::fewer_cuts:      return "fewer_cuts";
        case Loop_cut_action::more_smoothness: return "more_smoothness";
        case Loop_cut_action::less_smoothness: return "less_smoothness";
        case Loop_cut_action::type_digit:      return "type_digit";
        default:                               return "?";
    }
}

Component_loop_cut_command::Component_loop_cut_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Loop_cut_action     action,
    const int                 digit
)
    : Command  {commands, name}
    , m_context{context}
    , m_action {action}
    , m_digit  {digit}
{
}

auto Component_loop_cut_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    if (m_action == Loop_cut_action::start) {
        return m_context.mesh_component_selection_tool->begin_loop_cut();
    }
    return m_context.mesh_component_selection_tool->run_loop_cut_action(m_action, m_digit);
}

Component_loop_cut_wheel_command::Component_loop_cut_wheel_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.loop_cut_wheel"}
    , m_context{context}
{
}

auto Component_loop_cut_wheel_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->adjust_loop_cut_wheel(input.variant.vector2.relative_value.y, input.modifier_mask);
}

auto c_str(const Inset_action action) -> const char*
{
    switch (action) {
        case Inset_action::start:             return "start";
        case Inset_action::toggle_outset:     return "toggle_outset";
        case Inset_action::toggle_individual: return "toggle_individual";
        case Inset_action::toggle_boundary:   return "toggle_boundary";
        case Inset_action::toggle_relative:   return "toggle_relative";
        default:                              return "?";
    }
}

Component_inset_command::Component_inset_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Inset_action        action
)
    : Command  {commands, name}
    , m_context{context}
    , m_action {action}
{
}

auto Component_inset_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    if (m_action == Inset_action::start) {
        return m_context.mesh_component_selection_tool->begin_inset();
    }
    return m_context.mesh_component_selection_tool->run_inset_action(m_action);
}

auto c_str(const Bevel_action action) -> const char*
{
    switch (action) {
        case Bevel_action::start:             return "start";
        case Bevel_action::cycle_offset_type: return "cycle_offset_type";
        case Bevel_action::toggle_loop_slide: return "toggle_loop_slide";
        case Bevel_action::toggle_shading:    return "toggle_shading";
        case Bevel_action::toggle_corner:     return "toggle_corner";
        case Bevel_action::more_spread:       return "more_spread";
        case Bevel_action::less_spread:       return "less_spread";
        case Bevel_action::segments_wheel:    return "segments_wheel";
        case Bevel_action::more_segments:     return "more_segments";
        case Bevel_action::fewer_segments:    return "fewer_segments";
        case Bevel_action::more_profile:      return "more_profile";
        case Bevel_action::less_profile:      return "less_profile";
        default:                              return "?";
    }
}

Component_bevel_command::Component_bevel_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Bevel_action        action
)
    : Command  {commands, name}
    , m_context{context}
    , m_action {action}
{
}

auto Component_bevel_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    if (m_action == Bevel_action::start) {
        return m_context.mesh_component_selection_tool->begin_bevel();
    }
    return m_context.mesh_component_selection_tool->run_bevel_action(m_action);
}

Component_bevel_wheel_command::Component_bevel_wheel_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Mesh_component_selection.bevel_wheel"}
    , m_context{context}
{
}

auto Component_bevel_wheel_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->adjust_bevel_wheel(input.variant.vector2.relative_value.y, input.modifier_mask);
}

auto c_str(const Knife_action action) -> const char*
{
    switch (action) {
        case Knife_action::start:       return "start";
        case Knife_action::confirm:     return "confirm";
        case Knife_action::undo_point:  return "undo_point";
        case Knife_action::cycle_angle: return "cycle_angle";
        case Knife_action::lock_x:      return "lock_x";
        case Knife_action::lock_y:      return "lock_y";
        case Knife_action::lock_z:      return "lock_z";
        default:                        return "?";
    }
}

auto c_str(const Knife_angle_constraint constraint) -> const char*
{
    switch (constraint) {
        case Knife_angle_constraint::off:      return "off";
        case Knife_angle_constraint::screen:   return "screen";
        case Knife_angle_constraint::relative: return "relative";
        default:                               return "?";
    }
}

Component_knife_command::Component_knife_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const char*               name,
    const Knife_action        action
)
    : Command  {commands, name}
    , m_context{context}
    , m_action {action}
{
}

auto Component_knife_command::try_call() -> bool
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return false;
    }
    return m_context.mesh_component_selection_tool->run_knife_action(m_action);
}
#pragma endregion Commands

Mesh_component_selection_tool::Mesh_component_selection_tool(
    erhe::commands::Commands&    commands,
    App_context&                 context,
    App_message_bus&             app_message_bus,
    Mesh_component_selection&    mesh_component_selection,
    Tools&                       tools
)
    : Tool                      {context, tools, Tool_flags::background}
    , m_mesh_component_selection{mesh_component_selection}
    , m_frame_overlay           {context, mesh_component_selection, m_weld_states}
    , m_select_command          {commands, context, "Mesh_component_selection.select",        Component_click::replace}
    , m_select_toggle_command   {commands, context, "Mesh_component_selection.select_toggle", Component_click::toggle}
    , m_box_select_command      {commands, context}
    , m_gesture_update_command  {commands, context}
    , m_paint_select_command    {commands, context}
    , m_brush_radius_command    {commands, context}
    , m_box_hotkey_command      {commands, context, "Mesh_component_selection.hotkey_box",   Component_gesture_mode::box}
    , m_paint_hotkey_command    {commands, context, "Mesh_component_selection.hotkey_paint", Component_gesture_mode::paint}
    , m_grow_selection_command  {commands, context}
    , m_shrink_selection_command{commands, context}
    , m_select_all_command                  {commands, context, Component_selection_action::select_all}
    , m_select_none_command                 {commands, context, Component_selection_action::select_none}
    , m_invert_command                      {commands, context, Component_selection_action::invert}
    , m_select_linked_under_cursor_command  {commands, context, Component_selection_action::select_linked_under_cursor}
    , m_select_linked_from_selection_command{commands, context, Component_selection_action::select_linked_from_selection}
    , m_select_outline_command              {commands, context, Component_selection_action::select_outline}
    , m_loop_select_command                 {commands, context, "Mesh_component_selection.loop_select", Loop_select_gesture::loop}
    , m_ring_select_command                 {commands, context, "Mesh_component_selection.ring_select", Loop_select_gesture::ring}
    , m_slide_command                       {commands, context}
    , m_modal_confirm_command               {commands, context, "Mesh_component_selection.modal_confirm",        Component_modal_action::confirm}
    , m_modal_cancel_command                {commands, context, "Mesh_component_selection.modal_cancel",         Component_modal_action::cancel}
    , m_modal_toggle_even_command           {commands, context, "Mesh_component_selection.modal_toggle_even",    Component_modal_action::toggle_even}
    , m_modal_toggle_flipped_command        {commands, context, "Mesh_component_selection.modal_toggle_flipped", Component_modal_action::toggle_flipped}
    , m_modal_toggle_clamp_command          {commands, context, "Mesh_component_selection.modal_toggle_clamp",   Component_modal_action::toggle_clamp}
    , m_modal_confirm_click_command         {commands, context, "Mesh_component_selection.modal_confirm_click",  Component_modal_action::confirm_click}
    , m_modal_cancel_click_command          {commands, context, "Mesh_component_selection.modal_cancel_click",   Component_modal_action::cancel_click}
    , m_loop_cut_command                    {commands, context, "Mesh_component_selection.loop_cut",                 Loop_cut_action::start,           0}
    , m_loop_cut_more_cuts_command          {commands, context, "Mesh_component_selection.loop_cut_more_cuts",       Loop_cut_action::more_cuts,       0}
    , m_loop_cut_fewer_cuts_command         {commands, context, "Mesh_component_selection.loop_cut_fewer_cuts",      Loop_cut_action::fewer_cuts,      0}
    , m_loop_cut_more_smoothness_command    {commands, context, "Mesh_component_selection.loop_cut_more_smoothness", Loop_cut_action::more_smoothness, 0}
    , m_loop_cut_less_smoothness_command    {commands, context, "Mesh_component_selection.loop_cut_less_smoothness", Loop_cut_action::less_smoothness, 0}
    , m_loop_cut_wheel_command              {commands, context}
    , m_inset_command                       {commands, context, "Mesh_component_selection.inset",                   Inset_action::start}
    , m_inset_outset_command                {commands, context, "Mesh_component_selection.inset_toggle_outset",     Inset_action::toggle_outset}
    , m_inset_individual_command            {commands, context, "Mesh_component_selection.inset_toggle_individual", Inset_action::toggle_individual}
    , m_inset_boundary_command              {commands, context, "Mesh_component_selection.inset_toggle_boundary",   Inset_action::toggle_boundary}
    , m_inset_relative_command              {commands, context, "Mesh_component_selection.inset_toggle_relative",   Inset_action::toggle_relative}
    , m_bevel_command                       {commands, context, "Mesh_component_selection.bevel",                   Bevel_action::start}
    , m_bevel_cycle_offset_type_command     {commands, context, "Mesh_component_selection.bevel_cycle_offset_type", Bevel_action::cycle_offset_type}
    , m_bevel_toggle_loop_slide_command     {commands, context, "Mesh_component_selection.bevel_toggle_loop_slide", Bevel_action::toggle_loop_slide}
    , m_bevel_toggle_shading_command        {commands, context, "Mesh_component_selection.bevel_toggle_shading",    Bevel_action::toggle_shading}
    , m_bevel_toggle_corner_command         {commands, context, "Mesh_component_selection.bevel_toggle_corner",     Bevel_action::toggle_corner}
    , m_bevel_segments_wheel_command        {commands, context, "Mesh_component_selection.bevel_segments_wheel",    Bevel_action::segments_wheel}
    , m_bevel_more_segments_command         {commands, context, "Mesh_component_selection.bevel_more_segments",     Bevel_action::more_segments}
    , m_bevel_fewer_segments_command        {commands, context, "Mesh_component_selection.bevel_fewer_segments",    Bevel_action::fewer_segments}
    , m_bevel_more_profile_command          {commands, context, "Mesh_component_selection.bevel_more_profile",      Bevel_action::more_profile}
    , m_bevel_less_profile_command          {commands, context, "Mesh_component_selection.bevel_less_profile",      Bevel_action::less_profile}
    , m_bevel_wheel_command                 {commands, context}
    , m_knife_command                       {commands, context, "Mesh_component_selection.knife",              Knife_action::start}
    , m_knife_confirm_command               {commands, context, "Mesh_component_selection.knife_confirm",      Knife_action::confirm}
    , m_knife_undo_point_command            {commands, context, "Mesh_component_selection.knife_undo_point",   Knife_action::undo_point}
    , m_knife_cycle_angle_command           {commands, context, "Mesh_component_selection.knife_cycle_angle",  Knife_action::cycle_angle}
    , m_knife_lock_x_command                {commands, context, "Mesh_component_selection.knife_lock_x",       Knife_action::lock_x}
    , m_knife_lock_y_command                {commands, context, "Mesh_component_selection.knife_lock_y",       Knife_action::lock_y}
    , m_knife_lock_z_command                {commands, context, "Mesh_component_selection.knife_lock_z",       Knife_action::lock_z}
{
    set_base_priority(c_priority);
    set_description  ("Mesh Component Selection");

    m_select_command.set_host(this);
    commands.register_command            (&m_select_command);
    m_select_toggle_command.set_host(this);
    commands.register_command            (&m_select_toggle_command);
    commands.bind_command_to_mouse_button(&m_select_command, erhe::window::Mouse_button_left, erhe::commands::Button_trigger::Button_released);

    // Box-select drag (Box gesture sub-mode). call_on_button_down_without_motion
    // is false so a click without motion never activates the box; the single
    // click command above handles it instead. The update command drives the
    // deferred commit once per frame.
    m_box_select_command.set_host(this);
    commands.register_command          (&m_box_select_command);
    commands.bind_command_to_mouse_drag(&m_box_select_command, erhe::window::Mouse_button_left, false);

    m_gesture_update_command.set_host(this);
    commands.register_command     (&m_gesture_update_command);
    commands.bind_command_to_update(&m_gesture_update_command);

    // Paint-select drag (Paint gesture sub-mode). call_on_button_down_without_motion
    // is true so a click without motion paints one dab (the single-click command
    // is suppressed in paint mode, see try_ready).
    m_paint_select_command.set_host(this);
    commands.register_command          (&m_paint_select_command);
    commands.bind_command_to_mouse_drag(&m_paint_select_command, erhe::window::Mouse_button_left, true);

    // Brush radius wheel. gesture_update keeps it Ready while paint-selecting so
    // it wins the wheel over fly-camera zoom (sort_mouse_wheel_bindings).
    m_brush_radius_command.set_host(this);
    commands.register_command          (&m_brush_radius_command);
    commands.bind_command_to_mouse_wheel(&m_brush_radius_command);

    // B -> Box, C -> Paint (shortcuts for the gesture combo). Gated to mesh
    // component modes in try_set_gesture_hotkey, so C still falls through to brush preview etc.
    m_box_hotkey_command.set_host(this);
    commands.register_command(&m_box_hotkey_command);
    commands.bind_command_to_key(&m_box_hotkey_command, erhe::window::Key_b);

    m_paint_hotkey_command.set_host(this);
    commands.register_command(&m_paint_hotkey_command);
    commands.bind_command_to_key(&m_paint_hotkey_command, erhe::window::Key_c);

    // Blender Select More / Select Less. Bound to both the numpad +/- (Blender's
    // exact keys) and the main-row =/- (the '+' lives on '='), so it works on
    // keyboards without a numpad. Gated to component modes in grow_selection /
    // shrink_selection so the key falls through in Object mode.
    m_grow_selection_command.set_host(this);
    commands.register_command(&m_grow_selection_command);
    commands.bind_command_to_key(&m_grow_selection_command, erhe::window::Key_kp_add, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key(&m_grow_selection_command, erhe::window::Key_equal,  erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);

    m_shrink_selection_command.set_host(this);
    commands.register_command(&m_shrink_selection_command);
    commands.bind_command_to_key(&m_shrink_selection_command, erhe::window::Key_kp_subtract, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key(&m_shrink_selection_command, erhe::window::Key_minus,       erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);

    // Bevel (doc/editor/mesh_modeling.md): Ctrl+B starts it in vertex, edge
    // or face mode; while it runs W cycles the offset type, L toggles loop slide, H smooth and flat, R round and
    // sharp corners (Ctrl+wheel: their spread), S hands the wheel to the segment count, PageUp / PageDown change the
    // segment count and ] / [ the profile; Shift+wheel changes the profile.
    // The exact masks dispatch them before the mask-less bindings of the same
    // keys (fly camera W, S, PageUp, PageDown), which they fall through to
    // while the mode does not run; L is declared before select linked (L, the
    // same exact mask) so the toggle sees the key first.
    {
        using erhe::commands::Button_trigger;
        const std::pair<Component_bevel_command*, std::pair<erhe::window::Keycode, uint32_t>> bevel_keys[] = {
            {&m_bevel_command,                   {erhe::window::Key_b,             erhe::window::Key_modifier_bit_ctrl}},
            {&m_bevel_cycle_offset_type_command, {erhe::window::Key_w,             0u}},
            {&m_bevel_toggle_loop_slide_command, {erhe::window::Key_l,             0u}},
            {&m_bevel_toggle_shading_command,    {erhe::window::Key_h,             0u}},
            {&m_bevel_toggle_corner_command,     {erhe::window::Key_r,             0u}},
            {&m_bevel_segments_wheel_command,    {erhe::window::Key_s,             0u}},
            {&m_bevel_more_segments_command,     {erhe::window::Key_page_up,       0u}},
            {&m_bevel_fewer_segments_command,    {erhe::window::Key_page_down,     0u}},
            {&m_bevel_more_profile_command,      {erhe::window::Key_right_bracket, 0u}},
            {&m_bevel_less_profile_command,      {erhe::window::Key_left_bracket,  0u}}
        };
        for (const auto& [command, key] : bevel_keys) {
            command->set_host(this);
            commands.register_command(command);
            commands.bind_command_to_key(command, key.first, Button_trigger::Button_pressed, key.second);
        }
        m_bevel_wheel_command.set_host(this);
        commands.register_command           (&m_bevel_wheel_command);
        commands.bind_command_to_mouse_wheel(&m_bevel_wheel_command);
    }

    // Blender selection keys. Each consumes the key only in a component mode.
    // Ctrl+A / Alt+A carry a modifier mask, so they dispatch before the fly
    // camera's mask-less A (erhe::commands orders masked key bindings first).
    using erhe::commands::Button_trigger;
    const std::pair<Component_selection_action_command*, std::pair<erhe::window::Keycode, uint32_t>> selection_keys[] = {
        {&m_select_all_command,                   {erhe::window::Key_a, erhe::window::Key_modifier_bit_ctrl}},
        {&m_select_none_command,                  {erhe::window::Key_a, erhe::window::Key_modifier_bit_menu}},
        {&m_invert_command,                       {erhe::window::Key_i, erhe::window::Key_modifier_bit_ctrl}},
        {&m_select_linked_under_cursor_command,   {erhe::window::Key_l, 0u}},
        {&m_select_linked_from_selection_command, {erhe::window::Key_l, erhe::window::Key_modifier_bit_ctrl}}
    };
    for (const auto& [command, key] : selection_keys) {
        command->set_host(this);
        commands.register_command(command);
        commands.bind_command_to_key(command, key.first, Button_trigger::Button_pressed, key.second);
    }
    m_select_outline_command.set_host(this);
    commands.register_command(&m_select_outline_command);

    // Loop select (Alt+click) and ring select (Ctrl+Alt+click), each with and
    // without Shift (doc/plans/mesh_modeling.md D7). A mouse button binding
    // with a modifier mask matches that mask exactly, and at equal priority
    // the masked bindings dispatch before the mask-less single-click select.
    // The fly camera's Alt drags are on the right and middle buttons.
    const uint32_t alt = erhe::window::Key_modifier_bit_menu;
    const std::pair<Component_loop_select_command*, uint32_t> loop_select_buttons[] = {
        {&m_loop_select_command, alt},
        {&m_loop_select_command, alt | erhe::window::Key_modifier_bit_shift},
        {&m_ring_select_command, alt | erhe::window::Key_modifier_bit_ctrl},
        {&m_ring_select_command, alt | erhe::window::Key_modifier_bit_ctrl | erhe::window::Key_modifier_bit_shift}
    };
    m_loop_select_command.set_host(this);
    m_ring_select_command.set_host(this);
    commands.register_command(&m_loop_select_command);
    commands.register_command(&m_ring_select_command);
    for (const auto& [command, modifier_mask] : loop_select_buttons) {
        commands.bind_command_to_mouse_button(command, erhe::window::Mouse_button_left, Button_trigger::Button_released, modifier_mask);
    }

    // Slide (doc/editor/transform.md "Scalar edits"): G starts it, and while
    // it runs Enter / left click confirm, Escape / right click cancel, E / F /
    // C toggle even / flipped / clamp. The keys carry the exact mask 0 (no
    // modifier) so they dispatch before the mask-less bindings of the same
    // keys (fly camera E, frame F, paint gesture C, log pause Escape), which
    // they fall through to while no slide runs. The mouse buttons take any
    // modifiers: Alt (unclamped) may be held at the click.
    const std::pair<Component_modal_command*, erhe::window::Keycode> modal_keys[] = {
        {&m_modal_confirm_command,        erhe::window::Key_enter},
        {&m_modal_confirm_command,        erhe::window::Key_kp_enter},
        {&m_modal_cancel_command,         erhe::window::Key_escape},
        {&m_modal_toggle_even_command,    erhe::window::Key_e},
        {&m_modal_toggle_flipped_command, erhe::window::Key_f},
        {&m_modal_toggle_clamp_command,   erhe::window::Key_c}
    };
    m_slide_command.set_host(this);
    commands.register_command(&m_slide_command);
    commands.bind_command_to_key(&m_slide_command, erhe::window::Key_g, Button_trigger::Button_pressed, 0u);
    for (Component_modal_command* command : {
        &m_modal_confirm_command, &m_modal_cancel_command, &m_modal_toggle_even_command,
        &m_modal_toggle_flipped_command, &m_modal_toggle_clamp_command,
        &m_modal_confirm_click_command, &m_modal_cancel_click_command
    }) {
        command->set_host(this);
        commands.register_command(command);
    }
    for (const auto& [command, key] : modal_keys) {
        commands.bind_command_to_key(command, key, Button_trigger::Button_pressed, 0u);
    }
    commands.bind_command_to_mouse_button(&m_modal_confirm_click_command, erhe::window::Mouse_button_left,  Button_trigger::Button_pressed);
    commands.bind_command_to_mouse_button(&m_modal_cancel_click_command,  erhe::window::Mouse_button_right, Button_trigger::Button_pressed);

    // Loop cut (doc/editor/mesh_modeling.md): Ctrl+R starts it; while it runs
    // PageUp / PageDown / numpad plus / minus change the cut count (with Alt
    // the smoothness), digits type the count and the wheel does either. The
    // keys carry exact masks so they dispatch before the mask-less bindings
    // of the same keys (fly camera PageUp / PageDown, hotbar digits), which
    // they fall through to while the mode does not run. Enter / Escape and
    // the clicks are the modal commands above.
    const uint32_t alt_mask = erhe::window::Key_modifier_bit_menu;
    const std::pair<Component_loop_cut_command*, std::pair<erhe::window::Keycode, uint32_t>> loop_cut_keys[] = {
        {&m_loop_cut_command,                 {erhe::window::Key_r,           erhe::window::Key_modifier_bit_ctrl}},
        {&m_loop_cut_more_cuts_command,       {erhe::window::Key_page_up,     0u}},
        {&m_loop_cut_more_cuts_command,       {erhe::window::Key_kp_add,      0u}},
        {&m_loop_cut_fewer_cuts_command,      {erhe::window::Key_page_down,   0u}},
        {&m_loop_cut_fewer_cuts_command,      {erhe::window::Key_kp_subtract, 0u}},
        {&m_loop_cut_more_smoothness_command, {erhe::window::Key_page_up,     alt_mask}},
        {&m_loop_cut_more_smoothness_command, {erhe::window::Key_kp_add,      alt_mask}},
        {&m_loop_cut_less_smoothness_command, {erhe::window::Key_page_down,   alt_mask}},
        {&m_loop_cut_less_smoothness_command, {erhe::window::Key_kp_subtract, alt_mask}}
    };
    for (Component_loop_cut_command* command : {
        &m_loop_cut_command, &m_loop_cut_more_cuts_command, &m_loop_cut_fewer_cuts_command,
        &m_loop_cut_more_smoothness_command, &m_loop_cut_less_smoothness_command
    }) {
        command->set_host(this);
        commands.register_command(command);
    }
    for (const auto& [command, key] : loop_cut_keys) {
        commands.bind_command_to_key(command, key.first, Button_trigger::Button_pressed, key.second);
    }
    static constexpr const char* c_loop_cut_digit_names[10] = {
        "Mesh_component_selection.loop_cut_digit_0", "Mesh_component_selection.loop_cut_digit_1",
        "Mesh_component_selection.loop_cut_digit_2", "Mesh_component_selection.loop_cut_digit_3",
        "Mesh_component_selection.loop_cut_digit_4", "Mesh_component_selection.loop_cut_digit_5",
        "Mesh_component_selection.loop_cut_digit_6", "Mesh_component_selection.loop_cut_digit_7",
        "Mesh_component_selection.loop_cut_digit_8", "Mesh_component_selection.loop_cut_digit_9"
    };
    m_loop_cut_digit_commands.reserve(10);
    for (int digit = 0; digit < 10; ++digit) {
        m_loop_cut_digit_commands.push_back(
            std::make_unique<Component_loop_cut_command>(commands, context, c_loop_cut_digit_names[digit], Loop_cut_action::type_digit, digit)
        );
        Component_loop_cut_command* const command = m_loop_cut_digit_commands.back().get();
        command->set_host(this);
        commands.register_command(command);
        commands.bind_command_to_key(command, static_cast<erhe::window::Keycode>(erhe::window::Key_0    + digit), Button_trigger::Button_pressed, 0u);
        commands.bind_command_to_key(command, static_cast<erhe::window::Keycode>(erhe::window::Key_kp_0 + digit), Button_trigger::Button_pressed, 0u);
    }
    m_loop_cut_wheel_command.set_host(this);
    commands.register_command           (&m_loop_cut_wheel_command);
    commands.bind_command_to_mouse_wheel(&m_loop_cut_wheel_command);

    // Inset (doc/editor/mesh_modeling.md): I starts it in face mode; while it
    // runs O / I / B / R toggle outset / individual / boundary / relative
    // offset (E even offset is the modal toggle above). The exact mask 0
    // dispatches them before the mask-less bindings of the same keys (B box
    // gesture), which they fall through to while the mode does not run; I
    // starts the mode only while it does not run and toggles individual only
    // while it runs.
    const std::pair<Component_inset_command*, erhe::window::Keycode> inset_keys[] = {
        {&m_inset_command,            erhe::window::Key_i},
        {&m_inset_outset_command,     erhe::window::Key_o},
        {&m_inset_individual_command, erhe::window::Key_i},
        {&m_inset_boundary_command,   erhe::window::Key_b},
        {&m_inset_relative_command,   erhe::window::Key_r}
    };
    for (const auto& [command, key] : inset_keys) {
        command->set_host(this);
        commands.register_command(command);
        commands.bind_command_to_key(command, key, Button_trigger::Button_pressed, 0u);
    }

    // Knife (doc/editor/mesh_modeling.md): K starts it; while it runs Space
    // confirms, Ctrl+Z removes the last cut point, A cycles the angle
    // constraint, X / Y / Z lock an axis (Enter / Escape / C and the clicks
    // are the modal commands above). The exact masks dispatch them before the
    // mask-less bindings of the same keys (hotbar Space, fly camera A, brush
    // Z / X), which they fall through to while the mode does not run. Ctrl+Z
    // reaches the knife because the undo command declines while the knife
    // runs (Operation_stack::get_undo_block_reason()).
    const std::pair<Component_knife_command*, std::pair<erhe::window::Keycode, uint32_t>> knife_keys[] = {
        {&m_knife_command,             {erhe::window::Key_k,     0u}},
        {&m_knife_confirm_command,     {erhe::window::Key_space, 0u}},
        {&m_knife_undo_point_command,  {erhe::window::Key_z,     erhe::window::Key_modifier_bit_ctrl}},
        {&m_knife_cycle_angle_command, {erhe::window::Key_a,     0u}},
        {&m_knife_lock_x_command,      {erhe::window::Key_x,     0u}},
        {&m_knife_lock_y_command,      {erhe::window::Key_y,     0u}},
        {&m_knife_lock_z_command,      {erhe::window::Key_z,     0u}}
    };
    for (const auto& [command, key] : knife_keys) {
        command->set_host(this);
        commands.register_command(command);
        commands.bind_command_to_key(command, key.first, Button_trigger::Button_pressed, key.second);
    }

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message& message) {
            Tool::on_message(message);
            on_scene_view_destroyed(message.destroyed_scene_view);
            update_hovered_component();
            update_loop_preview();
            update_loop_cut_preview();
            update_knife_candidate();
        }
    );
    // The loop and loop cut previews follow the hover: Hover_mesh_message is
    // sent when the hovered mesh or the pointer ray changes.
    m_hover_mesh_subscription = app_message_bus.hover_mesh.subscribe(
        [this](Hover_mesh_message&) {
            update_hovered_component();
            update_loop_preview();
            update_loop_cut_preview();
            update_knife_candidate();
        }
    );
    m_mode_changed_subscription = app_message_bus.mesh_component_mode_changed.subscribe(
        [this](Mesh_component_mode_changed_message&) {
            on_frame_vectors_changed();
            update_hovered_component();
            invalidate_loop_preview();
            if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
                m_weld_states.clear();
            }
            // Leaving the topology edit modes ends the loop cut mode.
            if (m_loop_cut.active && !is_topology_edit_mode(m_mesh_component_selection.get_mode())) {
                end_loop_cut();
            }
            // Leaving the topology edit modes ends the knife mode (nothing cut).
            if (m_knife.active && !is_topology_edit_mode(m_mesh_component_selection.get_mode())) {
                log_selection->info("Knife cancelled: the component mode ended");
                end_knife();
            }
            invalidate_loop_cut_preview();
        }
    );
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message& message) {
            if (message.mesh) {
                m_weld_states  .on_geometry_changed(*message.mesh);
                m_frame_overlay.on_geometry_changed(*message.mesh);
                m_hard_edge_choices.clear();
                m_hover_is_behind = true;
            }
            invalidate_loop_preview();
            invalidate_loop_cut_preview();
            // A swap of the knife's mesh ends the knife (checked there).
            update_knife_candidate();
        }
    );
    m_selection_changed_subscription = app_message_bus.mesh_component_selection_changed.subscribe(
        [this](Mesh_component_selection_changed_message&) {
            on_frame_vectors_changed();
        }
    );
}

void Mesh_component_selection_tool::on_frame_vectors_changed()
{
    m_frame_overlay.on_lists_changed();
    m_hard_edge_choices.clear();
}

void Mesh_component_selection_tool::on_corner_frames_edited(
    const erhe::geometry::Geometry&     geometry,
    const std::span<const GEO::index_t> corners,
    const Welded_groups                 groups
)
{
    m_context.app_message_bus->corner_frames_edited.send_message(Corner_frames_edited_message{});
    if (groups == Welded_groups::kept) {
        m_frame_overlay.update_corners(geometry, corners);
        return;
    }
    m_weld_states.on_geometry_changed(geometry);
    m_frame_overlay.on_geometry_changed(geometry);
    m_hard_edge_choices.clear();
}

void Mesh_component_selection_tool::update_hovered_component()
{
    // The vectors of the hovered component stay while the pointer is on the tip of one, which can be beside the component.
    Scene_view* const                     scene_view = get_hover_scene_view();
    const Mesh_frame_tip_tool::Tip* const tip        = m_context.mesh_frame_tip_tool->get_tip();
    if ((tip != nullptr) && !tip->sphere.has_value()) {
        return;
    }
    const bool        is_picked  = is_mesh_component_mode(m_mesh_component_selection.get_mode()) && (scene_view != nullptr);
    const Pick_result hover      = is_picked ? pick(*scene_view) : Pick_result{};
    // A pick from before a swap names the geometry that is gone: a later one is taken.
    m_hover_is_behind = hover.valid && !m_mesh_component_selection.is_live(hover.mesh, hover.primitive_index, hover.geometry);
    if (m_hover_is_behind && m_frame_overlay.is_hovered(*hover.mesh, hover.primitive_index)) {
        return;
    }
    set_hovered_component(m_hover_is_behind ? Pick_result{} : hover);
}

void Mesh_component_selection_tool::set_hovered_component(const Pick_result& hover)
{
    const Focus_change focus_change = m_frame_overlay.set_hover(
        hover.valid
            ? Hovered_component{
                .mesh            = hover.mesh,
                .primitive_index = hover.primitive_index,
                .geometry        = hover.geometry,
                .vertex          = hover.vertex,
                .corner          = hover.corner,
                .facet           = hover.facet,
                .edge            = make_edge_key(hover.edge_v0, hover.edge_v1)
            }
            : Hovered_component{}
    );
    if (focus_change == Focus_change::moved) {
        m_hard_edge_choices.clear();
    }
}

auto Mesh_component_selection_tool::make_frame_overlay_view(const Scene_view& scene_view) const -> Frame_overlay_view
{
    const bool shows_hover = !m_loop_cut.active && !m_knife.active && (get_hover_scene_view() == &scene_view);
    return Frame_overlay_view{
        .scene_root     = scene_view.get_scene_root().get(),
        .hover_vectors  = shows_hover ? Hover_vectors::shown : Hover_vectors::hidden,
        .draggable_tips = get_draggable_tips(),
        .gizmos         = (get_shown_gizmos() == Shown_gizmos::frame_gizmos) ? make_frame_gizmo_view(m_context, scene_view) : std::nullopt,
        .large_gizmo    = m_context.mesh_frame_gizmo_tool->get_large_gizmo(scene_view),
        .held_radius    = m_context.mesh_frame_gizmo_tool->get_held_radius(scene_view),
        .dragged_gizmo  = m_context.mesh_frame_gizmo_tool->get_dragged_gizmo()
    };
}

auto Mesh_component_selection_tool::is_on_frame_handle() const -> bool
{
    return m_context.mesh_frame_tip_tool->is_on_tip() || m_context.mesh_frame_gizmo_tool->is_on_ring();
}

auto Mesh_component_selection_tool::get_draggable_tips() const -> Draggable_tips
{
    const Tool* const priority_tool = m_context.tools->get_priority_tool();
    if (
        !is_mesh_component_mode(m_mesh_component_selection.get_mode()) ||
        is_modal_active() ||
        ((priority_tool != nullptr) && erhe::utility::test_bit_set(priority_tool->get_flags(), Tool_flags::surface_brush)) ||
        (m_gesture_mode == Component_gesture_mode::paint)
    ) {
        return Draggable_tips::none;
    }
    // A box starts anywhere on a mesh, and a hovered component always has its tips near the pointer.
    return (m_gesture_mode == Component_gesture_mode::box) ? Draggable_tips::selected : Draggable_tips::all;
}

auto Mesh_component_selection_tool::make_frame_pick(Scene_view& scene_view, const glm::vec3& ray_origin, const glm::vec3& ray_direction) const -> std::optional<Frame_pick>
{
    const Viewport_scene_view* const           view           = scene_view.as_viewport_scene_view(); // null in the headset
    const std::shared_ptr<erhe::scene::Camera> camera         = scene_view.get_camera();
    const Draggable_tips                       draggable_tips = get_draggable_tips();
    if ((view == nullptr) || !camera || (draggable_tips == Draggable_tips::none)) {
        return std::nullopt;
    }
    const Hover_entry&          content  = scene_view.get_hover(Hover_entry::content_slot);
    const erhe::math::Viewport& viewport = view->get_projection_viewport();
    return Frame_pick{
        .scene_view      = &scene_view,
        .clip_from_world = camera->projection_transforms(viewport, view->get_reverse_depth(), view->get_depth_range(), view->get_conventions()).clip_from_world.get_matrix(),
        .half_viewport   = 0.5f * glm::vec2{static_cast<float>(viewport.width), static_cast<float>(viewport.height)},
        .ray_origin      = ray_origin,
        .ray_direction   = ray_direction,
        .content_t       = (content.valid && content.position.has_value()) ? std::optional<float>{glm::dot(content.position.value() - ray_origin, ray_direction)} : std::nullopt,
        .stamp           = m_frame_overlay.get_pick_stamp(),
        .draggable_tips  = draggable_tips,
        .gizmos          = (get_shown_gizmos() == Shown_gizmos::frame_gizmos) ? make_frame_gizmo_view(m_context, scene_view) : std::nullopt
    };
}

auto Mesh_component_selection_tool::pick_frame_vector_tip(const Frame_pick& pick, const float radius) -> std::optional<Frame_vector>
{
    return m_frame_overlay.pick_tip(make_frame_overlay_view(*pick.scene_view), pick, radius);
}

auto Mesh_component_selection_tool::pick_frame_gizmo_area(const Frame_pick& pick) -> std::optional<Frame_gizmo_id>
{
    return m_frame_overlay.pick_area(make_frame_overlay_view(*pick.scene_view), pick);
}

auto Mesh_component_selection_tool::pick_frame_gizmo_part(const Frame_pick& pick, const std::optional<Frame_gizmo_id>& large_gizmo) -> std::optional<Frame_gizmo_part>
{
    Frame_overlay_view view = make_frame_overlay_view(*pick.scene_view);
    view.held_radius = (view.large_gizmo == large_gizmo) ? view.held_radius : std::nullopt;
    view.large_gizmo = large_gizmo;
    return m_frame_overlay.pick_part(view, pick);
}

void Mesh_component_selection_tool::get_frame_gizmos(const Viewport_scene_view& view, std::vector<Frame_gizmo>& out_gizmos)
{
    m_frame_overlay.get_gizmos(make_frame_overlay_view(view), out_gizmos);
}

auto Mesh_component_selection_tool::has_frame_gizmos() -> bool
{
    return (get_shown_gizmos() == Shown_gizmos::frame_gizmos) && m_frame_overlay.has_gizmos();
}

auto Mesh_component_selection_tool::get_shown_gizmos() const -> Shown_gizmos
{
    // One kind of rings at a time.
    return is_frame_transform_mode(get_component_transform_mode(m_context))
        ? Shown_gizmos::frame_gizmos
        : Shown_gizmos::transform_gizmo;
}

void Mesh_component_selection_tool::select_vector_element(
    const std::shared_ptr<erhe::scene::Mesh>& mesh,
    const std::size_t                         primitive_index,
    const std::span<const GEO::index_t>       corners,
    const Frame_vector_strength               strength
)
{
    const std::shared_ptr<erhe::geometry::Geometry>& geometry = mesh->get_primitives()[primitive_index].primitive->render_shape->get_geometry_const();
    const GEO::Mesh&         geo_mesh  = geometry->get_mesh();
    const GEO::index_t       vertex    = geo_mesh.facet_corners.vertex(corners.front());
    const GEO::index_t       facet     = geometry->get_corner_facet(corners.front());
    const Hovered_component& hover     = m_frame_overlay.get_hover_element();
    const bool               is_hover  = strength == Frame_vector_strength::hovered; // of that component
    Mesh_component_selection& selection = m_mesh_component_selection;
    selection.clear_all();
    Mesh_component_entry& entry = selection.find_or_create_entry(mesh, primitive_index, geometry);
    switch (selection.get_mode()) {
        case Mesh_component_mode::vertex: {
            entry.add_vertex(vertex);
            break;
        }
        case Mesh_component_mode::corner: {
            for (const GEO::index_t corner : corners) {
                entry.add_corner(corner);
            }
            break;
        }
        case Mesh_component_mode::edge: {
            const GEO::index_t next = (corners.front() + 1 == geo_mesh.facets.corners_end(facet)) ? geo_mesh.facets.corners_begin(facet) : (corners.front() + 1);
            entry.add_edge(is_hover ? hover.edge.first : vertex, is_hover ? hover.edge.second : geo_mesh.facet_corners.vertex(next));
            break;
        }
        case Mesh_component_mode::face: {
            entry.add_facet(is_hover ? hover.facet : facet);
            break;
        }
        default: {
            break;
        }
    }
    selection.flush();
    on_frame_vectors_changed(); // now, for the drag that begins; the message comes later
}

void Mesh_component_selection_tool::restore_selection(std::vector<Mesh_component_entry>&& entries)
{
    m_mesh_component_selection.restore_entries(std::move(entries));
    on_frame_vectors_changed();
}

void Mesh_component_selection_tool::on_edited_primitive_replaced(const std::shared_ptr<erhe::scene::Mesh>& mesh, const std::size_t primitive_index)
{
    m_frame_overlay.on_geometry_changed(*mesh);
    m_hard_edge_choices.clear();
    m_hover_is_behind = true;
    if (!m_frame_overlay.is_hovered(*mesh, primitive_index)) {
        return;
    }
    Hovered_component hover = m_frame_overlay.get_hover_element();
    hover.mesh     = mesh;
    hover.geometry = mesh->get_primitives()[primitive_index].primitive->render_shape->get_geometry_const();
    const GEO::Mesh& geo_mesh = hover.geometry->get_mesh();
    if ((hover.corner < geo_mesh.facet_corners.nb()) && (hover.facet < geo_mesh.facets.nb()) && (hover.vertex < geo_mesh.vertices.nb())) {
        static_cast<void>(m_frame_overlay.set_hover(hover));
    }
}

void Mesh_component_selection_tool::get_frame_vectors(const Viewport_scene_view& view, std::vector<Frame_vector>& out_vectors)
{
    m_frame_overlay.get_vectors(make_frame_overlay_view(view), out_vectors);
}

auto Mesh_component_selection_tool::get_frame_overlay_statistics() -> Frame_overlay_statistics
{
    return m_frame_overlay.get_statistics(get_shown_gizmos());
}

auto Mesh_component_selection_tool::get_loop_delimit() const -> erhe::geometry::Edge_loop_delimit
{
    return m_loop_delimit_crease
        ? (erhe::geometry::Edge_loop_delimit::outer_corners | erhe::geometry::Edge_loop_delimit::crease)
        : erhe::geometry::Edge_loop_delimit::outer_corners;
}

auto Mesh_component_selection_tool::on_loop_select(const Loop_select_gesture gesture, const uint32_t modifier_mask) -> bool
{
    Mesh_component_selection& selection = m_mesh_component_selection;
    const Mesh_component_mode mode      = selection.get_mode();
    if (!has_loop_select(mode)) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    const Pick_result pick_result = pick(*scene_view);
    if (!pick_result.valid || (pick_result.edge_v0 == pick_result.edge_v1)) {
        return false;
    }
    const erhe::geometry::Geometry& geometry = *pick_result.geometry;
    if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
        log_selection->warn("Loop select: geometry '{}' has no connectivity; skipped", geometry.get_name());
        return true;
    }

    const Mesh_component_target target{
        .mesh            = pick_result.mesh,
        .primitive_index = pick_result.primitive_index,
        .geometry        = pick_result.geometry
    };
    const Mesh_edge_key                     edge_key = make_edge_key(pick_result.edge_v0, pick_result.edge_v1);
    const erhe::geometry::Edge_loop_delimit delimit  = get_loop_delimit();
    const bool                              shift    = (modifier_mask & erhe::window::Key_modifier_bit_shift) != 0;
    Loop_kind kind = (mode == Mesh_component_mode::face)
        ? Loop_kind::face_loop
        : ((gesture == Loop_select_gesture::ring) ? Loop_kind::edge_ring : Loop_kind::edge_loop);

    // Boundary cycle: a plain Alt+click on a boundary edge whose loop is
    // already selected selects the whole boundary loop; the next click on
    // the same edge returns to the loop.
    const GEO::index_t edge        = geometry.get_edge(edge_key.first, edge_key.second);
    const bool         is_boundary = (edge != GEO::NO_EDGE) && (geometry.get_edge_facets(edge).size() == 1);
    if (!shift && (kind == Loop_kind::edge_loop) && is_boundary) {
        const bool same_edge =
            (m_boundary_cycle.mesh.lock()     == pick_result.mesh)     &&
            (m_boundary_cycle.geometry.lock() == pick_result.geometry) &&
            (m_boundary_cycle.edge_key        == edge_key);
        const bool boundary_selected = (same_edge && m_boundary_cycle.boundary_selected)
            ? false
            : selection.is_loop_selected(target, edge_key, Loop_kind::edge_loop, delimit);
        if (boundary_selected) {
            kind = Loop_kind::boundary_loop;
        }
        m_boundary_cycle = Boundary_cycle{
            .mesh              = pick_result.mesh,
            .geometry          = pick_result.geometry,
            .edge_key          = edge_key,
            .boundary_selected = boundary_selected
        };
    } else {
        m_boundary_cycle = Boundary_cycle{};
    }

    Select_action action = Select_action::replace;
    if (shift) {
        action = selection.is_loop_selected(target, edge_key, kind, delimit) ? Select_action::deselect : Select_action::extend;
    }
    const std::size_t count = selection.select_loop(target, edge_key, kind, action, delimit);
    log_selection->trace("Loop select: {} {} from edge ({}, {}) -> {} elements", c_str(kind), c_str(action), edge_key.first, edge_key.second, count);
    return true;
}

void Mesh_component_selection_tool::on_modifiers_changed()
{
    update_loop_preview();
    // Shift (edge midpoints) and Ctrl (no snapping) change the knife point.
    update_knife_candidate();
}

void Mesh_component_selection_tool::invalidate_loop_preview()
{
    m_loop_preview.valid = false;
    m_loop_preview_elements.clear();
    update_loop_preview();
}

void Mesh_component_selection_tool::update_loop_preview()
{
    const Mesh_component_mode mode       = m_mesh_component_selection.get_mode();
    const bool                alt_held   = (m_context.input_state != nullptr) && m_context.input_state->alt;
    const bool                ctrl_held  = (m_context.input_state != nullptr) && m_context.input_state->control;
    Scene_view* const         scene_view = get_hover_scene_view();
    if (!has_loop_select(mode) || !alt_held || (scene_view == nullptr)) {
        m_loop_preview = Loop_preview{};
        m_loop_preview_elements.clear();
        return;
    }
    const Pick_result pick_result = pick(*scene_view);
    if (!pick_result.valid || (pick_result.edge_v0 == pick_result.edge_v1)) {
        m_loop_preview = Loop_preview{};
        m_loop_preview_elements.clear();
        return;
    }
    const Loop_kind kind = (mode == Mesh_component_mode::face)
        ? Loop_kind::face_loop
        : (ctrl_held ? Loop_kind::edge_ring : Loop_kind::edge_loop);
    const erhe::geometry::Edge_loop_delimit delimit  = get_loop_delimit();
    const Mesh_edge_key                     edge_key = make_edge_key(pick_result.edge_v0, pick_result.edge_v1);
    if (
        m_loop_preview.valid                                            &&
        (m_loop_preview.scene_view      == scene_view)                  &&
        (m_loop_preview.mesh.lock()     == pick_result.mesh)            &&
        (m_loop_preview.primitive_index == pick_result.primitive_index) &&
        (m_loop_preview.geometry.lock() == pick_result.geometry)        &&
        (m_loop_preview.edge_key        == edge_key)                    &&
        (m_loop_preview.kind            == kind)                        &&
        (m_loop_preview.delimit         == delimit)
    ) {
        return;
    }
    m_loop_preview = Loop_preview{
        .valid           = false,
        .scene_view      = scene_view,
        .mesh            = pick_result.mesh,
        .primitive_index = pick_result.primitive_index,
        .geometry        = pick_result.geometry,
        .edge_key        = edge_key,
        .kind            = kind,
        .delimit         = delimit
    };
    m_loop_preview.valid = walk_mesh_loop(*pick_result.geometry, edge_key, kind, delimit, m_loop_preview_elements);
}

auto Mesh_component_selection_tool::pick(Scene_view& scene_view) const -> Pick_result
{
    Pick_result result;
    // The gizmo of a normal is opaque to the pointer.
    if (
        m_context.mesh_frame_tip_tool->is_on_sphere(scene_view) ||
        m_context.mesh_frame_gizmo_tool->is_on_ring(scene_view) ||
        m_context.transform_tool->is_on_normal_sphere(scene_view)
    ) {
        return result;
    }
    const Hover_entry& content = scene_view.get_hover(Hover_entry::content_slot);
    std::shared_ptr<erhe::scene::Mesh> mesh = content.scene_mesh_weak.lock();
    if (
        !content.valid                ||
        !content.position.has_value() ||
        scene_view.is_behind_ui_quad(content.position.value()) ||
        !content.geometry             ||
        !mesh                         ||
        (content.facet == GEO::NO_INDEX) ||
        (content.scene_mesh_primitive_index == std::numeric_limits<std::size_t>::max())
    ) {
        return result;
    }

    // Only scene content is selectable. Non-content meshes (tools, brushes,
    // controllers, rendertargets, id meshes, ...) must not be component-
    // selectable nor show a hover highlight. pick() is the single choke point
    // for try_ready(), on_select() and the hover highlight, so rejecting here
    // suppresses all three.
    if (!is_content_mesh(*mesh)) {
        return result;
    }

    // Skinned and edit-locked meshes are not component-selection targets. pick() is the single choke point for
    // try_ready(), on_select() and the hover highlight, so rejecting here suppresses selection and hover both.
    if (get_component_edit_block(*mesh) != Component_edit_block::none) {
        return result;
    }

    const erhe::scene::Node* node = mesh.get();
    if (node == nullptr) {
        return result;
    }

    const GEO::Mesh&   geo_mesh     = content.geometry->get_mesh();
    const GEO::index_t facet        = content.facet;
    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
    const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
    const GEO::index_t corner_count = corner_end - corner_begin;
    if (corner_count < 3) {
        return result;
    }

    result.valid           = true;
    result.mesh            = mesh;
    result.primitive_index = content.scene_mesh_primitive_index;
    result.geometry        = content.geometry;
    result.facet           = facet;

    const glm::vec3 hover_in_mesh = node->transform_point_from_world_to_local(content.position.value());

    // Nearest facet-corner vertex.
    float        nearest_vertex_d2 = std::numeric_limits<float>::max();
    GEO::index_t nearest_vertex    = geo_mesh.facet_corners.vertex(corner_begin);
    GEO::index_t nearest_corner    = corner_begin;
    for (GEO::index_t corner = corner_begin; corner < corner_end; ++corner) {
        const GEO::index_t vertex = geo_mesh.facet_corners.vertex(corner);
        const glm::vec3    p      = to_glm_vec3(get_pointf(geo_mesh.vertices, vertex));
        const float        d2     = glm::distance2(hover_in_mesh, p);
        if (d2 < nearest_vertex_d2) {
            nearest_vertex_d2 = d2;
            nearest_vertex    = vertex;
            nearest_corner    = corner;
        }
    }
    result.vertex = nearest_vertex;
    result.corner = nearest_corner;

    // Nearest facet boundary edge (point-to-segment over consecutive corners).
    float        nearest_edge_d2 = std::numeric_limits<float>::max();
    GEO::index_t best_v0         = nearest_vertex;
    GEO::index_t best_v1         = nearest_vertex;
    for (GEO::index_t i = 0; i < corner_count; ++i) {
        const GEO::index_t corner0 = corner_begin + i;
        const GEO::index_t corner1 = corner_begin + ((i + 1) % corner_count);
        const GEO::index_t v0      = geo_mesh.facet_corners.vertex(corner0);
        const GEO::index_t v1      = geo_mesh.facet_corners.vertex(corner1);
        const glm::vec3    p0      = to_glm_vec3(get_pointf(geo_mesh.vertices, v0));
        const glm::vec3    p1      = to_glm_vec3(get_pointf(geo_mesh.vertices, v1));
        const glm::vec3    d       = p1 - p0;
        const float        len2    = glm::dot(d, d);
        const float        t       = (len2 > 0.0f) ? glm::clamp(glm::dot(hover_in_mesh - p0, d) / len2, 0.0f, 1.0f) : 0.0f;
        const glm::vec3    closest = p0 + (t * d);
        const float        d2      = glm::distance2(hover_in_mesh, closest);
        if (d2 < nearest_edge_d2) {
            nearest_edge_d2 = d2;
            best_v0         = v0;
            best_v1         = v1;
        }
    }
    result.edge_v0 = best_v0;
    result.edge_v1 = best_v1;

    return result;
}

auto Mesh_component_selection_tool::vertex_normal_local(const erhe::geometry::Geometry& geometry, const GEO::index_t vertex) const -> glm::vec3
{
    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    glm::vec3        sum{0.0f};
    for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
        const GEO::index_t facet = geometry.get_corner_facet(corner);
        if (facet != GEO::NO_INDEX) {
            sum += to_glm_vec3(mesh_facet_normalf(geo_mesh, facet)); // area-weighted
        }
    }
    return sum;
}

auto Mesh_component_selection_tool::edge_world_normal(
    const erhe::geometry::Geometry& geometry,
    const glm::mat3&                normal_matrix,
    const GEO::index_t              v0,
    const GEO::index_t              v1
) const -> glm::vec3
{
    const glm::vec3 local = vertex_normal_local(geometry, v0) + vertex_normal_local(geometry, v1);
    const glm::vec3 world = normal_matrix * local;
    const float     len   = glm::length(world);
    return (len > 1e-6f) ? (world / len) : glm::vec3{0.0f};
}

auto Mesh_component_selection_tool::begin_slide() -> bool
{
    if (m_context.operation_stack->refuse_gesture("Slide")) {
        return false;
    }
    const Mesh_component_mode mode = m_mesh_component_selection.get_mode();
    if (!is_topology_edit_mode(mode) || (m_context.transform_tool == nullptr) || m_loop_cut.active || m_inset.active || m_bevel.active || m_knife.active) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    Viewport_scene_view* viewport_scene_view = scene_view->as_viewport_scene_view();
    if (viewport_scene_view == nullptr) {
        return false;
    }
    const Scalar_edit_kind kind = (mode == Mesh_component_mode::vertex)
        ? Scalar_edit_kind::vertex_slide
        : Scalar_edit_kind::edge_slide;
    if (!m_context.transform_tool->begin_scalar_drag(kind, *viewport_scene_view)) {
        return false;
    }
    // Ready for the length of the slide: ranks the click commands above the
    // other press commands of the same buttons.
    m_modal_confirm_click_command.set_ready();
    m_modal_cancel_click_command.set_ready();
    return true;
}

auto Mesh_component_selection_tool::is_slide_active() const -> bool
{
    return (m_context.transform_tool != nullptr) && m_context.transform_tool->is_scalar_drag_active();
}

auto Mesh_component_selection_tool::is_modal_active() const -> bool
{
    return m_loop_cut.active || m_inset.active || m_bevel.active || m_knife.active || is_slide_active();
}

auto Mesh_component_selection_tool::run_modal_action(const Component_modal_action action) -> bool
{
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return false;
    }
    // The knife mode: Enter confirms, Escape cancels, a left press adds a
    // cut point (a double click closes the polyline), a right press ends the
    // polyline, C toggles cut through; the other toggles fall through.
    if (m_knife.active) {
        bool knife_consumed = true;
        switch (action) {
            case Component_modal_action::confirm:       confirm_knife();            break;
            case Component_modal_action::cancel:        static_cast<void>(cancel_knife()); break;
            case Component_modal_action::confirm_click: knife_press();              break;
            case Component_modal_action::cancel_click:  knife_end_polyline();       break;
            case Component_modal_action::toggle_clamp:  knife_toggle_cut_through(); break;
            default:                                    knife_consumed = false;     break;
        }
        if (!is_modal_active()) {
            m_modal_confirm_click_command.set_inactive();
            m_modal_cancel_click_command.set_inactive();
        }
        return knife_consumed;
    }
    // Outside the knife the clicks confirm and cancel.
    const Component_modal_action modal_action =
        (action == Component_modal_action::confirm_click) ? Component_modal_action::confirm :
        (action == Component_modal_action::cancel_click)  ? Component_modal_action::cancel  :
        action;
    // The inset mode: confirm commits, cancel restores the mesh, E toggles
    // even offset; the other toggles fall through.
    if (m_inset.active) {
        bool inset_consumed = false;
        switch (modal_action) {
            case Component_modal_action::confirm: confirm_inset(); inset_consumed = true; break;
            case Component_modal_action::cancel:  cancel_inset();  inset_consumed = true; break;
            case Component_modal_action::toggle_even: {
                m_inset.options.even_offset = !m_inset.options.even_offset;
                log_selection->info("Inset: even offset {}", m_inset.options.even_offset ? "on" : "off");
                if (!start_inset_step()) {
                    end_inset();
                }
                inset_consumed = true;
                break;
            }
            default: break;
        }
        if (!is_modal_active()) {
            m_modal_confirm_click_command.set_inactive();
            m_modal_cancel_click_command.set_inactive();
        }
        return inset_consumed;
    }
    // The bevel mode: confirm commits, cancel restores the mesh; the toggles
    // fall through.
    if (m_bevel.active) {
        bool bevel_consumed = false;
        switch (modal_action) {
            case Component_modal_action::confirm: confirm_bevel(); bevel_consumed = true; break;
            case Component_modal_action::cancel:  cancel_bevel();  bevel_consumed = true; break;
            default: break;
        }
        if (!is_modal_active()) {
            m_modal_confirm_click_command.set_inactive();
            m_modal_cancel_click_command.set_inactive();
        }
        return bevel_consumed;
    }
    // The loop cut mode: confirm cuts (and chains into the slide), cancel
    // ends the mode with the mesh untouched; the toggles fall through.
    if (m_loop_cut.active) {
        bool loop_cut_consumed = false;
        if (modal_action == Component_modal_action::confirm) {
            loop_cut_consumed = confirm_loop_cut();
        } else if (modal_action == Component_modal_action::cancel) {
            log_selection->info("Loop cut cancelled");
            end_loop_cut();
            loop_cut_consumed = true;
        }
        if (!is_modal_active()) {
            m_modal_confirm_click_command.set_inactive();
            m_modal_cancel_click_command.set_inactive();
        }
        return loop_cut_consumed;
    }
    bool consumed = false;
    switch (modal_action) {
        case Component_modal_action::confirm: {
            if (transform_tool->is_scalar_drag_active()) {
                transform_tool->confirm_scalar_drag();
                consumed = true;
            }
            break;
        }
        case Component_modal_action::cancel: {
            consumed = transform_tool->cancel_component_edit();
            break;
        }
        case Component_modal_action::toggle_even:    consumed = transform_tool->toggle_scalar_drag_option(Scalar_drag_option::even);    break;
        case Component_modal_action::toggle_flipped: consumed = transform_tool->toggle_scalar_drag_option(Scalar_drag_option::flipped); break;
        case Component_modal_action::toggle_clamp:   consumed = transform_tool->toggle_scalar_drag_option(Scalar_drag_option::clamp);   break;
        default: break;
    }
    if (consumed) {
        log_selection->trace("slide modal action {}", c_str(modal_action));
    }
    if (!transform_tool->is_scalar_drag_active()) {
        m_modal_confirm_click_command.set_inactive();
        m_modal_cancel_click_command.set_inactive();
    }
    return consumed;
}

#pragma region Loop cut
namespace {

[[nodiscard]] auto is_quad(const GEO::Mesh& mesh, const GEO::index_t facet) -> bool
{
    return mesh.facets.nb_vertices(facet) == 4;
}

[[nodiscard]] auto has_quad_facet(const erhe::geometry::Geometry& geometry, const GEO::index_t edge) -> bool
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (const GEO::index_t facet : geometry.get_edge_facets(edge)) {
        if (is_quad(mesh, facet)) {
            return true;
        }
    }
    return false;
}

// A quad holding both edges other than the excluded facets; GEO::NO_INDEX
// when there is none.
[[nodiscard]] auto find_shared_quad(
    const erhe::geometry::Geometry& geometry,
    const GEO::index_t              edge_a,
    const GEO::index_t              edge_b,
    const GEO::index_t              exclude_0,
    const GEO::index_t              exclude_1
) -> GEO::index_t
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (const GEO::index_t facet_a : geometry.get_edge_facets(edge_a)) {
        if ((facet_a == exclude_0) || (facet_a == exclude_1) || !is_quad(mesh, facet_a)) {
            continue;
        }
        for (const GEO::index_t facet_b : geometry.get_edge_facets(edge_b)) {
            if (facet_a == facet_b) {
                return facet_a;
            }
        }
    }
    return GEO::NO_INDEX;
}

// In `facet`, the endpoint of the edge (edge_v0, edge_v1) next to `vertex`
// along the facet boundary; GEO::NO_INDEX when neither is.
[[nodiscard]] auto find_paired_vertex(
    const GEO::Mesh&   mesh,
    const GEO::index_t facet,
    const GEO::index_t vertex,
    const GEO::index_t edge_v0,
    const GEO::index_t edge_v1
) -> GEO::index_t
{
    const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        if (mesh.facets.vertex(facet, local) != vertex) {
            continue;
        }
        const GEO::index_t next = mesh.facets.vertex(facet, (local + 1) % corner_count);
        const GEO::index_t prev = mesh.facets.vertex(facet, (local + corner_count - 1) % corner_count);
        if ((next == edge_v0) || (next == edge_v1)) {
            return next;
        }
        if ((prev == edge_v0) || (prev == edge_v1)) {
            return prev;
        }
    }
    return GEO::NO_INDEX;
}

constexpr int   c_loop_cut_min_cuts         = 1;
constexpr int   c_loop_cut_max_cuts         = 500;
constexpr float c_loop_cut_smoothness_step  = 0.05f;
constexpr float c_loop_cut_smoothness_limit = 1.0f;

} // anonymous namespace

auto Mesh_component_selection_tool::compute_loop_cut_ring(
    const erhe::geometry::Geometry& geometry,
    const GEO::index_t              edge,
    std::vector<GEO::index_t>&      out_edges
) const -> erhe::geometry::Walk_shape
{
    if (!has_quad_facet(geometry, edge)) {
        out_edges.clear();
        out_edges.push_back(edge);
        return erhe::geometry::Walk_shape::open;
    }
    return erhe::geometry::walk_edge_ring(geometry, edge, out_edges);
}

void Mesh_component_selection_tool::invalidate_loop_cut_preview()
{
    m_loop_cut_preview.valid = false;
    m_loop_cut_lines.clear();
    m_loop_cut_line_normals.clear();
    m_loop_cut_points.clear();
    update_loop_cut_preview();
}

void Mesh_component_selection_tool::update_loop_cut_preview()
{
    const auto clear_preview = [this]() {
        m_loop_cut_preview = Loop_cut_preview{};
        m_loop_cut_lines.clear();
        m_loop_cut_line_normals.clear();
        m_loop_cut_points.clear();
    };
    const bool        is_kept    = m_gesture_window.is_hovered && (m_loop_cut_place.scene_view != nullptr);
    Scene_view* const scene_view = is_kept ? m_loop_cut_place.scene_view : get_hover_scene_view(); // the kept one is only compared
    if (!m_loop_cut.active || (scene_view == nullptr) || !is_topology_edit_mode(m_mesh_component_selection.get_mode())) {
        clear_preview();
        return;
    }
    if (!is_kept) {
        const Pick_result pick_result = pick(*scene_view);
        if (!pick_result.valid || (pick_result.edge_v0 == pick_result.edge_v1)) {
            clear_preview();
            return;
        }
        m_loop_cut_place = Loop_cut_place{
            .scene_view      = scene_view,
            .mesh            = pick_result.mesh,
            .primitive_index = pick_result.primitive_index,
            .geometry        = pick_result.geometry,
            .edge_key        = make_edge_key(pick_result.edge_v0, pick_result.edge_v1)
        };
    }
    const std::shared_ptr<erhe::scene::Mesh>        place_mesh     = m_loop_cut_place.mesh.lock();
    const std::shared_ptr<erhe::geometry::Geometry> place_geometry = m_loop_cut_place.geometry.lock();
    if (!place_mesh || !place_geometry) {
        clear_preview();
        return;
    }
    const erhe::geometry::Geometry& geometry = *place_geometry;
    if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
        clear_preview();
        return;
    }
    const Mesh_edge_key edge_key = m_loop_cut_place.edge_key;
    if (
        m_loop_cut_preview.valid                                            &&
        (m_loop_cut_preview.scene_view      == scene_view)                  &&
        (m_loop_cut_preview.mesh.lock()     == place_mesh)                  &&
        (m_loop_cut_preview.primitive_index == m_loop_cut_place.primitive_index) &&
        (m_loop_cut_preview.geometry.lock() == place_geometry)              &&
        (m_loop_cut_preview.edge_key        == edge_key)                    &&
        (m_loop_cut_preview.cuts            == m_loop_cut.cuts)
    ) {
        return;
    }
    clear_preview();
    const GEO::index_t edge = geometry.get_edge(edge_key.first, edge_key.second);
    if (edge == GEO::NO_EDGE) {
        return;
    }

    // The cut points: `cuts` points at i / (cuts + 1) along every ring edge.
    const GEO::Mesh&                 mesh  = geometry.get_mesh();
    const erhe::geometry::Walk_shape shape = compute_loop_cut_ring(geometry, edge, m_loop_cut_ring);
    const int                        cuts  = m_loop_cut.cuts;
    const float                      step  = 1.0f / static_cast<float>(cuts + 1);
    const auto position = [&mesh](const GEO::index_t vertex) -> glm::vec3 {
        return to_glm_vec3(get_pointf(mesh.vertices, vertex));
    };
    for (const GEO::index_t ring_edge : m_loop_cut_ring) {
        const glm::vec3 p0 = position(mesh.edges.vertex(ring_edge, 0));
        const glm::vec3 p1 = position(mesh.edges.vertex(ring_edge, 1));
        for (int k = 1; k <= cuts; ++k) {
            m_loop_cut_points.push_back(glm::mix(p0, p1, static_cast<float>(k) * step));
        }
    }

    // The cut segments between consecutive ring edges. The endpoints of the
    // next edge pair with the current edge's through the quad holding both
    // (each endpoint with its neighbour along the quad boundary), so the
    // segments at the same fraction never cross.
    const auto add_segments = [&](const GEO::index_t facet, const GEO::index_t a0, const GEO::index_t a1, const GEO::index_t b0, const GEO::index_t b1) {
        const glm::vec3 normal = to_glm_vec3(mesh_facet_normalf(mesh, facet));
        const glm::vec3 pa0    = position(a0);
        const glm::vec3 pa1    = position(a1);
        const glm::vec3 pb0    = position(b0);
        const glm::vec3 pb1    = position(b1);
        for (int k = 1; k <= cuts; ++k) {
            const float t = static_cast<float>(k) * step;
            m_loop_cut_lines.push_back(erhe::renderer::Line{glm::mix(pa0, pa1, t), glm::mix(pb0, pb1, t)});
            m_loop_cut_line_normals.push_back(normal);
        }
    };
    const std::size_t ring_size = m_loop_cut_ring.size();
    if (ring_size >= 2) {
        GEO::index_t a0             = mesh.edges.vertex(m_loop_cut_ring[0], 0);
        GEO::index_t a1             = mesh.edges.vertex(m_loop_cut_ring[0], 1);
        GEO::index_t first_facet    = GEO::NO_INDEX;
        GEO::index_t previous_facet = GEO::NO_INDEX;
        bool         paired_all     = true;
        for (std::size_t i = 0; (i + 1) < ring_size; ++i) {
            const GEO::index_t next_edge = m_loop_cut_ring[i + 1];
            const GEO::index_t facet     = find_shared_quad(geometry, m_loop_cut_ring[i], next_edge, GEO::NO_INDEX, GEO::NO_INDEX);
            if (facet == GEO::NO_INDEX) {
                paired_all = false;
                break;
            }
            const GEO::index_t n0 = mesh.edges.vertex(next_edge, 0);
            const GEO::index_t n1 = mesh.edges.vertex(next_edge, 1);
            const GEO::index_t b0 = find_paired_vertex(mesh, facet, a0, n0, n1);
            if (b0 == GEO::NO_INDEX) {
                paired_all = false;
                break;
            }
            const GEO::index_t b1 = (b0 == n0) ? n1 : n0;
            add_segments(facet, a0, a1, b0, b1);
            if (i == 0) {
                first_facet = facet;
            }
            previous_facet = facet;
            a0 = b0;
            a1 = b1;
        }
        // A closed ring: the last and the first edge share one more quad.
        if (paired_all && (shape == erhe::geometry::Walk_shape::closed)) {
            const GEO::index_t first_edge = m_loop_cut_ring[0];
            const GEO::index_t facet      = find_shared_quad(geometry, m_loop_cut_ring[ring_size - 1], first_edge, first_facet, previous_facet);
            if (facet != GEO::NO_INDEX) {
                const GEO::index_t n0 = mesh.edges.vertex(first_edge, 0);
                const GEO::index_t n1 = mesh.edges.vertex(first_edge, 1);
                const GEO::index_t b0 = find_paired_vertex(mesh, facet, a0, n0, n1);
                if (b0 != GEO::NO_INDEX) {
                    add_segments(facet, a0, a1, b0, (b0 == n0) ? n1 : n0);
                }
            }
        }
    }

    m_loop_cut_preview = Loop_cut_preview{
        .valid           = true,
        .scene_view      = scene_view,
        .mesh            = place_mesh,
        .primitive_index = m_loop_cut_place.primitive_index,
        .geometry        = place_geometry,
        .edge_key        = edge_key,
        .cuts            = cuts
    };
}

auto Mesh_component_selection_tool::begin_loop_cut() -> bool
{
    if (m_context.operation_stack->refuse_gesture("Loop cut")) {
        return false;
    }
    if (m_loop_cut.active) {
        return true;
    }
    if (!is_topology_edit_mode(m_mesh_component_selection.get_mode()) || (m_context.transform_tool == nullptr) || m_knife.active) {
        return false;
    }
    if (is_slide_active() || m_context.transform_tool->is_component_edit_active()) {
        return false;
    }
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || (scene_view->as_viewport_scene_view() == nullptr) || !pick(*scene_view).valid) {
        return false;
    }
    m_loop_cut = Loop_cut_state{
        .active     = true,
        .cuts       = c_loop_cut_min_cuts,
        .smoothness = 0.0f,
        .typed_cuts = 0
    };
    // Ready for the length of the mode: the wheel out-ranks the fly-camera
    // zoom, the click commands the other press commands of their buttons.
    m_loop_cut_wheel_command.set_ready();
    m_modal_confirm_click_command.set_ready();
    m_modal_cancel_click_command.set_ready();
    invalidate_loop_cut_preview();
    log_selection->info("Loop cut started");
    return true;
}

void Mesh_component_selection_tool::end_loop_cut()
{
    m_loop_cut.active     = false;
    m_loop_cut.typed_cuts = 0;
    m_loop_cut_preview    = Loop_cut_preview{};
    m_loop_cut_place      = Loop_cut_place{};
    m_loop_cut_lines.clear();
    m_loop_cut_line_normals.clear();
    m_loop_cut_points.clear();
    m_loop_cut_wheel_command.set_inactive();
}

void Mesh_component_selection_tool::set_loop_cut_cuts(const int cuts)
{
    const int clamped = std::clamp(cuts, c_loop_cut_min_cuts, c_loop_cut_max_cuts);
    if (clamped == m_loop_cut.cuts) {
        return;
    }
    m_loop_cut.cuts = clamped;
    log_selection->trace("Loop cut: {} cuts", clamped);
    invalidate_loop_cut_preview();
}

auto Mesh_component_selection_tool::run_loop_cut_action(const Loop_cut_action action, const int digit) -> bool
{
    if (!m_loop_cut.active) {
        return false;
    }
    switch (action) {
        case Loop_cut_action::more_cuts: {
            m_loop_cut.typed_cuts = 0;
            set_loop_cut_cuts(m_loop_cut.cuts + 1);
            break;
        }
        case Loop_cut_action::fewer_cuts: {
            m_loop_cut.typed_cuts = 0;
            set_loop_cut_cuts(m_loop_cut.cuts - 1);
            break;
        }
        case Loop_cut_action::more_smoothness:
        case Loop_cut_action::less_smoothness: {
            const float delta = (action == Loop_cut_action::more_smoothness) ? c_loop_cut_smoothness_step : -c_loop_cut_smoothness_step;
            m_loop_cut.smoothness = std::clamp(m_loop_cut.smoothness + delta, -c_loop_cut_smoothness_limit, c_loop_cut_smoothness_limit);
            log_selection->trace("Loop cut: smoothness {}", m_loop_cut.smoothness);
            break;
        }
        case Loop_cut_action::type_digit: {
            // Typed digits accumulate into the count; a count past the
            // maximum starts over from the digit.
            int typed = (m_loop_cut.typed_cuts * 10) + digit;
            if (typed > c_loop_cut_max_cuts) {
                typed = digit;
            }
            m_loop_cut.typed_cuts = typed;
            if (typed >= c_loop_cut_min_cuts) {
                set_loop_cut_cuts(typed);
            }
            break;
        }
        case Loop_cut_action::start:
        default: {
            break;
        }
    }
    return true;
}

auto Mesh_component_selection_tool::adjust_loop_cut_wheel(const float wheel_delta, const uint32_t modifier_mask) -> bool
{
    if (!m_loop_cut.active) {
        return false;
    }
    if (wheel_delta == 0.0f) {
        return true;
    }
    const bool alt = (modifier_mask & erhe::window::Key_modifier_bit_menu) != 0;
    const bool up  = (wheel_delta > 0.0f);
    if (alt) {
        return run_loop_cut_action(up ? Loop_cut_action::more_smoothness : Loop_cut_action::less_smoothness, 0);
    }
    return run_loop_cut_action(up ? Loop_cut_action::more_cuts : Loop_cut_action::fewer_cuts, 0);
}

auto Mesh_component_selection_tool::perform_loop_cut(
    const Mesh_component_target& target,
    const Mesh_edge_key          edge_key,
    const int                    cuts,
    const float                  smoothness,
    Loop_cut_step&               out_step,
    std::string&                 error
) -> bool
{
    Mesh_component_selection& selection   = m_mesh_component_selection;
    const Mesh_component_mode mode_before = selection.get_mode();
    if (!is_topology_edit_mode(mode_before)) {
        error = "loop cut needs Point, Edge or Face mode";
        return false;
    }
    const std::shared_ptr<erhe::scene::Mesh>& mesh = target.mesh;
    if (!mesh || !target.geometry || (mesh->get_item_host() == nullptr) || (m_context.mesh_memory == nullptr)) {
        error = "loop cut needs a mesh in a scene";
        return false;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (
        (target.primitive_index >= primitives.size())               ||
        !primitives[target.primitive_index].primitive               ||
        !primitives[target.primitive_index].primitive->render_shape ||
        (primitives[target.primitive_index].primitive->render_shape->get_geometry_const() != target.geometry)
    ) {
        error = "loop cut target is not the mesh primitive's current geometry";
        return false;
    }
    const erhe::scene::Mesh_primitive before_mesh_primitive = primitives[target.primitive_index];
    const erhe::geometry::Geometry&   geometry              = *target.geometry;
    if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
        error = "loop cut needs the geometry's connectivity, which is not built: " + mesh->get_name();
        return false;
    }
    const GEO::index_t edge = geometry.get_edge(edge_key.first, edge_key.second);
    if (edge == GEO::NO_EDGE) {
        error = "(" + std::to_string(edge_key.first) + ", " + std::to_string(edge_key.second) + ") is not an edge of " + mesh->get_name();
        return false;
    }

    // The ring, and the single edge case: a seed without a quad facet cuts
    // itself only and selects nothing.
    const erhe::geometry::Walk_shape shape       = compute_loop_cut_ring(geometry, edge, m_loop_cut_ring);
    const bool                       single_edge = !has_quad_facet(geometry, edge);
    const GEO::Mesh&                 source_mesh = geometry.get_mesh();
    std::set<std::pair<GEO::index_t, GEO::index_t>> ring_edges;
    for (const GEO::index_t ring_edge : m_loop_cut_ring) {
        ring_edges.insert(make_edge_key(source_mesh.edges.vertex(ring_edge, 0), source_mesh.edges.vertex(ring_edge, 1)));
    }

    std::shared_ptr<erhe::geometry::Geometry> after_geometry = std::make_shared<erhe::geometry::Geometry>(geometry.get_name());
    erhe::geometry::operation::Subdivide_edges_result subdivide_result;
    erhe::geometry::operation::subdivide_edges(
        geometry,
        *after_geometry,
        ring_edges,
        erhe::geometry::operation::Subdivide_edges_options{
            .cuts       = std::clamp(cuts, c_loop_cut_min_cuts, c_loop_cut_max_cuts),
            .smoothness = smoothness,
            .only_quads = false
        },
        &subdivide_result
    );
    for (const std::string& warning : after_geometry->sanitize()) {
        log_selection->warn("Loop cut on '{}' sanitized: {}", mesh->get_name(), warning);
    }
    const std::string validation_error = after_geometry->validate();
    if (!validation_error.empty()) {
        error = "loop cut result failed validation: " + validation_error;
        return false;
    }
    after_geometry->process({.flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
    });

    const erhe::primitive::Build_info           build_info      = make_geometry_edit_build_info(m_context, *mesh);
    std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(after_geometry);
    after_primitive->lod_settings = before_mesh_primitive.primitive->lod_settings; // the edit keeps the LOD request
    const bool renderable_ok = after_primitive->make_renderable_mesh(build_info, before_mesh_primitive.primitive->render_shape->get_normal_style());
    const bool raytrace_ok   = after_primitive->make_raytrace();
    if (!renderable_ok || !raytrace_ok) {
        error = "loop cut: building the result primitive failed";
        return false;
    }
    erhe::scene::Mesh_primitive after_mesh_primitive = before_mesh_primitive;
    after_mesh_primitive.primitive = after_primitive;

    // Swap the cut in place (D3: the topology step of the gesture). The
    // pre-cut selection entry goes dormant with the before geometry.
    {
        erhe::Item_host* const item_host = mesh->get_item_host();
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};
        std::vector<erhe::scene::Mesh_primitive> new_primitives = primitives;
        new_primitives[target.primitive_index] = after_mesh_primitive;
        swap_mesh_primitives(mesh, new_primitives);
    }
    m_context.app_message_bus->mesh_geometry_changed.send_message(Mesh_geometry_changed_message{.mesh = mesh});

    // Edge mode after the swap, so the conversion only touches live entries
    // and the dormant pre-cut entry stays as it was for a cancel or an undo;
    // then the inner edges (the new loops) are the selection.
    selection.set_mode(Mesh_component_mode::edge);
    std::size_t inner_edges = 0;
    if (!single_edge && !subdivide_result.inner_edges.empty()) {
        std::set<GEO::index_t>  vertices;
        std::set<Mesh_edge_key> edges;
        for (const std::pair<GEO::index_t, GEO::index_t>& inner_edge : subdivide_result.inner_edges) {
            edges.insert(make_edge_key(inner_edge.first, inner_edge.second));
            vertices.insert(inner_edge.first);
            vertices.insert(inner_edge.second);
        }
        selection.set_after_operation(mesh, target.primitive_index, after_geometry, vertices, std::set<GEO::index_t>{}, edges);
        inner_edges = edges.size();
    }

    out_step = Loop_cut_step{
        .topology = Scalar_topology_step{
            .mesh            = mesh,
            .primitive_index = target.primitive_index,
            .before          = before_mesh_primitive,
            .after           = after_mesh_primitive,
            .description     = "Loop Cut",
            .mode_before     = mode_before
        },
        .ring_length = m_loop_cut_ring.size(),
        .ring_shape  = shape,
        .inner_edges = inner_edges
    };
    log_selection->info(
        "Loop cut: '{}' ring of {} edges ({}), {} cuts -> {} vertices, {} facets, {} inner edges",
        mesh->get_name(), out_step.ring_length, (shape == erhe::geometry::Walk_shape::closed) ? "closed" : "open",
        cuts, after_geometry->get_mesh().vertices.nb(), after_geometry->get_mesh().facets.nb(), inner_edges
    );
    return true;
}

void Mesh_component_selection_tool::queue_loop_cut(const Scalar_topology_step& topology)
{
    m_context.operation_stack->queue_applied(
        std::make_shared<Fork_geometry_operation>(
            Fork_geometry_operation::Parameters{
                .mesh            = topology.mesh,
                .primitive_index = topology.primitive_index,
                .before          = topology.before,
                .after           = topology.after,
                .description     = topology.description
            }
        )
    );
}

auto Mesh_component_selection_tool::confirm_loop_cut() -> bool
{
    update_loop_cut_preview();
    if (!m_loop_cut_preview.valid) {
        return true; // nothing under the pointer: the mode keeps running
    }
    // From the button of the window there is no pointer to slide with: the cut stays in the middle.
    const bool        is_from_window = m_gesture_window.is_hovered;
    Scene_view* const scene_view     = is_from_window ? m_loop_cut_place.scene_view : get_hover_scene_view();
    const std::shared_ptr<erhe::scene::Mesh>        mesh     = m_loop_cut_preview.mesh.lock();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = m_loop_cut_preview.geometry.lock();
    if (
        (scene_view == nullptr) ||
        (scene_view != m_loop_cut_preview.scene_view) ||
        !m_mesh_component_selection.is_live(mesh, m_loop_cut_preview.primitive_index, geometry)
    ) {
        return true;
    }
    Viewport_scene_view* const viewport_scene_view = is_from_window ? nullptr : scene_view->as_viewport_scene_view();
    const Mesh_component_target target{
        .mesh            = mesh,
        .primitive_index = m_loop_cut_preview.primitive_index,
        .geometry        = geometry
    };
    const Mesh_edge_key edge_key   = m_loop_cut_preview.edge_key;
    const int           cuts       = m_loop_cut.cuts;
    const float         smoothness = m_loop_cut.smoothness;
    end_loop_cut();

    Loop_cut_step step;
    std::string   error;
    if (!perform_loop_cut(target, edge_key, cuts, smoothness, step, error)) {
        log_selection->warn("Loop cut refused: {}", error);
        return true;
    }
    // Chain into the edge slide of the new loops, from the pointer position
    // at the click; its confirm / cancel commit / cancel the whole gesture.
    if (
        (step.inner_edges > 0) &&
        (viewport_scene_view != nullptr) &&
        m_context.transform_tool->begin_scalar_drag(Scalar_edit_kind::edge_slide, *viewport_scene_view, &step.topology)
    ) {
        m_modal_confirm_click_command.set_ready();
        m_modal_cancel_click_command.set_ready();
        return true;
    }
    queue_loop_cut(step.topology);
    return true;
}

auto Mesh_component_selection_tool::loop_cut(
    const Mesh_component_target& target,
    const Mesh_edge_key          edge_key,
    const int                    cuts,
    const float                  smoothness,
    const Scalar_input&          slide,
    Loop_cut_result&             result,
    std::string&                 error
) -> bool
{
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        error = "Transform tool not available";
        return false;
    }
    if (is_modal_active() || transform_tool->is_component_edit_active()) {
        error = "another loop cut, slide or component edit is active";
        return false;
    }
    Loop_cut_step step;
    if (!perform_loop_cut(target, edge_key, cuts, smoothness, step, error)) {
        return false;
    }
    result = Loop_cut_result{
        .ring_length = step.ring_length,
        .ring_shape  = step.ring_shape,
        .inner_edges = step.inner_edges
    };
    if (step.inner_edges > 0) {
        Scalar_edit_result slide_result{};
        std::string        slide_error;
        if (transform_tool->run_scalar_edit(Scalar_edit_kind::edge_slide, slide, slide_result, slide_error, &step.topology)) {
            result.slide_vertices = slide_result.slide_vertices;
            result.moved_vertices = slide_result.moved_vertices;
            result.loops          = slide_result.loops;
            return true;
        }
        log_selection->warn("Loop cut: the slide was refused ({}); the cut is committed alone", slide_error);
    }
    queue_loop_cut(step.topology);
    return true;
}
#pragma endregion Loop cut

#pragma region Knife
namespace {

constexpr float c_knife_base_snap_radius_px     = 10.0f;
constexpr float c_knife_vertex_radius_factor    = 0.75f;          // the vertex radius, of the edge radius
constexpr float c_knife_angle_increment         = 0.52359877559f; // 30 degrees
constexpr float c_knife_double_click_distance   = 6.0f;
constexpr int64_t c_knife_double_click_time_ns   = 300'000'000;

[[nodiscard]] auto to_geo_vec3f(const glm::vec3& v) -> GEO::vec3f
{
    return GEO::vec3f{v.x, v.y, v.z};
}

[[nodiscard]] auto is_perspective(const erhe::scene::Projection::Type type) -> bool
{
    switch (type) {
        case erhe::scene::Projection::Type::orthographic_horizontal:
        case erhe::scene::Projection::Type::orthographic_vertical:
        case erhe::scene::Projection::Type::orthographic:
        case erhe::scene::Projection::Type::orthographic_rectangle: {
            return false;
        }
        default: {
            return true;
        }
    }
}

// The camera view of a viewport as a Knife_view in the mesh space of node.
[[nodiscard]] auto make_viewport_knife_view(
    const Viewport_scene_view&             view,
    const erhe::scene::Node&               node,
    erhe::geometry::operation::Knife_view& out_view
) -> bool
{
    const std::shared_ptr<erhe::scene::Camera> camera = view.get_camera();
    if (!camera || (camera->projection() == nullptr)) {
        return false;
    }
    const erhe::math::Viewport&                     viewport          = view.get_projection_viewport();
    const erhe::scene::Camera_projection_transforms transforms        = camera->projection_transforms(viewport, view.get_reverse_depth(), view.get_depth_range(), view.get_conventions());
    const glm::mat4                                 world_from_camera = camera->world_from_node();
    out_view = make_knife_view(
        transforms.clip_from_world.get_matrix(),
        glm::vec3{world_from_camera[3]},
        -glm::vec3{world_from_camera[2]},
        is_perspective(camera->projection()->projection_type) ? Knife_projection::perspective : Knife_projection::orthographic,
        static_cast<float>(viewport.width),
        static_cast<float>(viewport.height),
        node
    );
    return true;
}

// The pointer ray through a viewport position, from the near side.
[[nodiscard]] auto get_viewport_ray(
    const Viewport_scene_view& view,
    const glm::vec2            position_in_viewport,
    glm::vec3&                 out_origin,
    glm::vec3&                 out_direction
) -> bool
{
    const std::shared_ptr<erhe::scene::Camera> camera = view.get_camera();
    const std::optional<glm::vec3>             a      = view.unproject_to_world(glm::vec3{position_in_viewport, 0.0f});
    const std::optional<glm::vec3>             b      = view.unproject_to_world(glm::vec3{position_in_viewport, 1.0f});
    if (!camera || !a.has_value() || !b.has_value()) {
        return false;
    }
    const glm::vec3 eye       = glm::vec3{camera->world_from_node()[3]};
    const bool      a_is_near = (glm::distance2(a.value(), eye) <= glm::distance2(b.value(), eye));
    const glm::vec3 near_point = a_is_near ? a.value() : b.value();
    const glm::vec3 far_point  = a_is_near ? b.value() : a.value();
    const glm::vec3 direction  = far_point - near_point;
    const float     length     = glm::length(direction);
    if (length <= 0.0f) {
        return false;
    }
    out_origin    = near_point;
    out_direction = direction / length;
    return true;
}

} // anonymous namespace

auto make_knife_view(
    const glm::mat4&         clip_from_world,
    const glm::vec3&         eye_in_world,
    const glm::vec3&         view_direction_in_world,
    const Knife_projection   projection,
    const float              viewport_width,
    const float              viewport_height,
    const erhe::scene::Node& node
) -> erhe::geometry::operation::Knife_view
{
    const glm::mat4 clip_from_mesh  = clip_from_world * node.world_from_node();
    const glm::mat4 node_from_world = node.node_from_world();
    erhe::geometry::operation::Knife_view view;
    for (GEO::index_t row = 0; row < 4; ++row) {
        for (GEO::index_t column = 0; column < 4; ++column) {
            view.clip_from_mesh(row, column) = static_cast<double>(clip_from_mesh[column][row]);
        }
    }
    view.viewport_width  = viewport_width;
    view.viewport_height = viewport_height;
    const glm::vec3 eye_in_mesh       = glm::vec3{node_from_world * glm::vec4{eye_in_world, 1.0f}};
    const glm::vec3 direction_in_mesh = glm::mat3{node_from_world} * view_direction_in_world;
    const float     direction_length  = glm::length(direction_in_mesh);
    view.eye_in_mesh            = to_geo_vec3f(eye_in_mesh);
    view.view_direction_in_mesh = to_geo_vec3f((direction_length > 0.0f) ? (direction_in_mesh / direction_length) : direction_in_mesh);
    view.perspective            = (projection == Knife_projection::perspective);
    return view;
}

auto Mesh_component_selection_tool::is_knife_session_live() const -> bool
{
    return m_mesh_component_selection.is_live(m_knife.mesh.lock(), m_knife.primitive_index, m_knife.geometry);
}

auto Mesh_component_selection_tool::get_knife_snap_radius(const Viewport_scene_view& view, const glm::vec2 cursor) -> float
{
    const float ui_scale = (m_context.app_settings != nullptr) ? m_context.app_settings->get_ui_scale() : 1.0f;
    const float base     = c_knife_base_snap_radius_px * ui_scale;
    const std::shared_ptr<erhe::scene::Mesh> mesh = m_knife.mesh.lock();
    if (!mesh || m_knife_segments.empty()) {
        return base;
    }
    // The knife's cut vertices (the pending cut edges' ends) within twice the
    // base radius of the cursor: dense regions snap tighter.
    const glm::mat4 world_from_node = mesh->world_from_node();
    m_knife_nearby.clear();
    const auto count_end = [&](const GEO::vec3f& p) {
        const std::optional<glm::vec3> projected = view.project_to_viewport(glm::vec3{world_from_node * glm::vec4{to_glm_vec3(p), 1.0f}});
        if (!projected.has_value()) {
            return;
        }
        const glm::vec2 q{projected.value()};
        if (glm::distance(q, cursor) > (2.0f * base)) {
            return;
        }
        for (const glm::vec2& known : m_knife_nearby) {
            if (glm::distance(known, q) < 0.5f) {
                return;
            }
        }
        m_knife_nearby.push_back(q);
    };
    for (const std::pair<GEO::vec3f, GEO::vec3f>& segment : m_knife_segments) {
        count_end(segment.first);
        count_end(segment.second);
    }
    return Screen_snap::get_snap_radius(base, m_knife_nearby.size());
}

auto Mesh_component_selection_tool::raycast_knife_mesh(
    const Viewport_scene_view&                view,
    const glm::vec2                           position_in_viewport,
    const std::shared_ptr<erhe::scene::Mesh>& mesh,
    const std::size_t                         primitive_index,
    const erhe::geometry::Geometry&           geometry,
    GEO::index_t&                             out_facet,
    glm::vec3&                                out_position_in_world
) const -> bool
{
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f};
    if (!mesh || !get_viewport_ray(view, position_in_viewport, origin, direction)) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = view.get_scene_root();
    if (!scene_root) {
        return false;
    }
    erhe::raytrace::IScene& raytrace_scene = scene_root->get_raytrace_scene();
    erhe::raytrace::Ray ray{
        .origin    = origin,
        .t_near    = 0.0f,
        .direction = direction,
        .time      = 0.0f,
        .t_far     = 9999.0f,
        .mask      = Hover_entry::raytrace_slot_masks[Hover_entry::content_slot],
        .id        = 0,
        .flags     = 0
    };
    erhe::raytrace::Hit hit;
    raytrace_scene.intersect(ray, hit);
    if (hit.instance == nullptr) {
        return false;
    }
    const erhe::scene::Raytrace_primitive* const raytrace_primitive = static_cast<const erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data());
    if ((raytrace_primitive == nullptr) || (raytrace_primitive->mesh != mesh.get()) || (raytrace_primitive->primitive_index != primitive_index)) {
        return false;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if ((primitive_index >= primitives.size()) || !primitives[primitive_index].primitive) {
        return false;
    }
    const std::shared_ptr<erhe::primitive::Primitive_shape> shape = primitives[primitive_index].primitive->get_shape_for_raytrace();
    if (!shape || (shape->get_geometry_const().get() != &geometry)) {
        return false;
    }
    const GEO::index_t facet = shape->get_mesh_facet_from_triangle(hit.geometry, hit.triangle_id);
    if (facet == GEO::NO_INDEX) {
        return false;
    }
    out_facet             = facet;
    out_position_in_world = ray.origin + (ray.t_far * ray.direction);
    return true;
}

void Mesh_component_selection_tool::update_knife_candidate()
{
    m_knife_candidate = Knife_candidate{};
    if (!m_knife.active) {
        update_knife_preview();
        return;
    }
    // The mesh the session cuts was swapped, or left the scene.
    if (m_knife.cut && !is_knife_session_live()) {
        log_selection->warn("Knife cancelled: its mesh changed or left the scene");
        end_knife();
        return;
    }
    Scene_view* const          scene_view = get_hover_scene_view();
    Viewport_scene_view* const view       = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    const std::optional<glm::vec2> cursor_opt = (view != nullptr) ? view->get_position_in_viewport() : std::optional<glm::vec2>{};
    if (!cursor_opt.has_value()) {
        update_knife_preview();
        return;
    }
    const glm::vec2 cursor      = cursor_opt.value();
    const bool      ignore_snap = (m_context.input_state != nullptr) && m_context.input_state->control;
    const bool      midpoint    = (m_context.input_state != nullptr) && m_context.input_state->shift;
    const float     radius      = get_knife_snap_radius(*view, cursor);

    // The previous point of the open polyline, in world and viewport space.
    const std::shared_ptr<erhe::scene::Mesh> session_mesh = m_knife.mesh.lock();
    bool      has_previous      = m_knife.polyline_open && session_mesh && !m_knife.records.empty();
    glm::vec3 previous_world    {0.0f};
    glm::vec2 previous_viewport {0.0f, 0.0f};
    float     previous_depth    {0.0f};
    if (has_previous) {
        previous_world = glm::vec3{session_mesh->world_from_node() * glm::vec4{to_glm_vec3(m_knife.records.back().point.position), 1.0f}};
        const std::optional<glm::vec3> projected = view->project_to_viewport(previous_world);
        if (projected.has_value()) {
            previous_viewport = glm::vec2{projected.value()};
            previous_depth    = projected.value().z;
        } else {
            has_previous = false;
        }
    }

    // The constraints move the pointer's screen position (axis lock first).
    glm::vec2 target      = cursor;
    bool      constrained = false;
    if (has_previous && (m_knife.axis_lock != Knife_axis_lock::none)) {
        glm::vec3 axis{0.0f};
        axis[static_cast<int>(m_knife.axis_lock) - 1] = 1.0f;
        glm::vec3 origin{0.0f};
        glm::vec3 direction{0.0f};
        if (get_viewport_ray(*view, cursor, origin, direction)) {
            const std::optional<erhe::math::Closest_points<float>> closest = erhe::math::closest_points<float>(previous_world, previous_world + axis, origin, origin + direction);
            if (closest.has_value()) {
                const std::optional<glm::vec3> projected = view->project_to_viewport(closest.value().P);
                if (projected.has_value()) {
                    target      = glm::vec2{projected.value()};
                    constrained = true;
                }
            }
        }
    } else if (has_previous && (m_knife.angle_constraint != Knife_angle_constraint::off)) {
        const glm::vec2 delta = cursor - previous_viewport;
        if (glm::length(delta) > 0.0f) {
            float reference = 0.0f;
            const erhe::geometry::operation::Knife_point& previous_point = m_knife.records.back().point;
            if (
                (m_knife.angle_constraint == Knife_angle_constraint::relative) &&
                (previous_point.snap == erhe::geometry::operation::Knife_snap::edge) &&
                m_knife.geometry
            ) {
                const GEO::Mesh&               geo_mesh = m_knife.geometry->get_mesh();
                const glm::mat4                world_from_node = session_mesh->world_from_node();
                const std::optional<glm::vec3> a = view->project_to_viewport(glm::vec3{world_from_node * glm::vec4{to_glm_vec3(get_pointf(geo_mesh.vertices, previous_point.edge_v0)), 1.0f}});
                const std::optional<glm::vec3> b = view->project_to_viewport(glm::vec3{world_from_node * glm::vec4{to_glm_vec3(get_pointf(geo_mesh.vertices, previous_point.edge_v1)), 1.0f}});
                if (a.has_value() && b.has_value() && (glm::distance(glm::vec2{a.value()}, glm::vec2{b.value()}) > 0.0f)) {
                    reference = std::atan2(b.value().y - a.value().y, b.value().x - a.value().x);
                }
            }
            const float     angle     = std::atan2(delta.y, delta.x) - reference;
            const float     rounded   = (std::round(angle / c_knife_angle_increment) * c_knife_angle_increment) + reference;
            const glm::vec2 direction{std::cos(rounded), std::sin(rounded)};
            target      = previous_viewport + (direction * glm::dot(delta, direction));
            constrained = true;
        }
    }

    // The mesh point under the (constrained) pointer: the hover, or a ray
    // cast at the constrained position against the session mesh.
    std::shared_ptr<erhe::scene::Mesh>        mesh{};
    std::size_t                               primitive_index{0};
    std::shared_ptr<erhe::geometry::Geometry> geometry{};
    GEO::index_t                              facet{GEO::NO_INDEX};
    glm::vec3                                 hit_world{0.0f};
    bool                                      hit{false};
    if (!constrained) {
        const Pick_result pick_result = pick(*scene_view);
        const bool same_session =
            !m_knife.cut ||
            (
                (pick_result.mesh            == session_mesh)            &&
                (pick_result.primitive_index == m_knife.primitive_index) &&
                (pick_result.geometry        == m_knife.geometry)
            );
        const Hover_entry& content = scene_view->get_hover(Hover_entry::content_slot);
        if (pick_result.valid && same_session && content.position.has_value()) {
            mesh            = pick_result.mesh;
            primitive_index = pick_result.primitive_index;
            geometry        = pick_result.geometry;
            facet           = pick_result.facet;
            hit_world       = content.position.value();
            hit             = true;
        }
    } else if (session_mesh && m_knife.geometry) {
        hit = raycast_knife_mesh(*view, target, session_mesh, m_knife.primitive_index, *m_knife.geometry, facet, hit_world);
        if (hit) {
            mesh            = session_mesh;
            primitive_index = m_knife.primitive_index;
            geometry        = m_knife.geometry;
        }
    }

    if (hit) {
        const glm::mat4 world_from_node = mesh->world_from_node();
        Screen_snap_result snap_result{};
        if (!ignore_snap && !constrained) {
            static_cast<void>(
                m_screen_snap.snap(
                    Screen_snap_query{
                        .view             = view,
                        .world_from_node  = world_from_node,
                        .geometry         = geometry.get(),
                        .facet            = facet,
                        .cursor           = cursor,
                        .vertex_radius_px = radius * c_knife_vertex_radius_factor,
                        .edge_radius_px   = radius,
                        .edge_point       = midpoint ? Screen_snap_edge_point::midpoint : Screen_snap_edge_point::nearest
                    },
                    snap_result
                )
            );
        }
        erhe::geometry::operation::Knife_point point{};
        switch (snap_result.kind) {
            case Screen_snap_kind::vertex: {
                point.position = to_geo_vec3f(snap_result.position_in_mesh);
                point.snap     = erhe::geometry::operation::Knife_snap::vertex;
                point.vertex   = snap_result.vertex;
                m_knife_candidate.position_in_world    = snap_result.position_in_world;
                m_knife_candidate.position_in_viewport = snap_result.position_in_viewport;
                break;
            }
            case Screen_snap_kind::edge: {
                point.position = to_geo_vec3f(snap_result.position_in_mesh);
                point.snap     = erhe::geometry::operation::Knife_snap::edge;
                point.edge_v0  = snap_result.edge_v0;
                point.edge_v1  = snap_result.edge_v1;
                m_knife_candidate.position_in_world    = snap_result.position_in_world;
                m_knife_candidate.position_in_viewport = snap_result.position_in_viewport;
                break;
            }
            case Screen_snap_kind::none:
            default: {
                point.position = to_geo_vec3f(mesh->transform_point_from_world_to_local(hit_world));
                point.snap     = erhe::geometry::operation::Knife_snap::facet;
                point.facet    = facet;
                m_knife_candidate.position_in_world    = hit_world;
                m_knife_candidate.position_in_viewport = target;
                break;
            }
        }
        m_knife_candidate.valid           = true;
        m_knife_candidate.has_position    = true;
        m_knife_candidate.point           = point;
        m_knife_candidate.mesh            = mesh;
        m_knife_candidate.primitive_index = primitive_index;
        m_knife_candidate.geometry        = geometry;
    } else if (has_previous) {
        // Nothing of the mesh under the pointer: the rubber band ends on the
        // view plane through the previous point (no point can be added).
        const std::optional<glm::vec3> on_plane = view->unproject_to_world(glm::vec3{target, previous_depth});
        if (on_plane.has_value()) {
            m_knife_candidate.has_position         = true;
            m_knife_candidate.position_in_world    = on_plane.value();
            m_knife_candidate.position_in_viewport = target;
        }
    }
    update_knife_preview();

    // Drag-hold (cut through off): a point each time the pointer moved more
    // than the snap radius since the last point.
    if (m_knife.drag_held) {
        const bool held = (m_context.input_state != nullptr) && m_context.input_state->mouse_button[erhe::window::Mouse_button_left];
        if (!held) {
            m_knife.drag_held = false;
        } else if (
            !m_knife.options.cut_through &&
            m_knife_candidate.valid &&
            (glm::distance(m_knife_candidate.position_in_viewport, m_knife.last_added_position) > radius)
        ) {
            if (knife_add_candidate()) {
                update_knife_candidate();
            }
        }
    }
}

void Mesh_component_selection_tool::update_knife_preview()
{
    m_knife_lines.clear();
    m_knife_points.clear();
    m_knife_segments.clear();
    m_knife_preview_view = get_hover_scene_view();
    if (!m_knife.active) {
        return;
    }
    const std::shared_ptr<erhe::scene::Mesh> mesh = m_knife.mesh.lock();
    if (m_knife.cut && mesh) {
        const glm::mat4 world_from_node = mesh->world_from_node();
        const auto to_world = [&world_from_node](const GEO::vec3f& p) -> glm::vec3 {
            return glm::vec3{world_from_node * glm::vec4{to_glm_vec3(p), 1.0f}};
        };
        m_knife.cut->get_preview_segments(m_knife_segments);
        for (const std::pair<GEO::vec3f, GEO::vec3f>& segment : m_knife_segments) {
            m_knife_lines.push_back(erhe::renderer::Line{to_world(segment.first), to_world(segment.second)});
        }
        for (const Knife_record& record : m_knife.records) {
            if (record.kind == Knife_record_kind::point) {
                m_knife_points.push_back(to_world(record.point.position));
            }
        }
        if (m_knife.polyline_open && !m_knife.records.empty() && m_knife_candidate.has_position) {
            m_knife_lines.push_back(erhe::renderer::Line{to_world(m_knife.records.back().point.position), m_knife_candidate.position_in_world});
        }
    }
    if (m_knife_candidate.valid) {
        m_knife_points.push_back(m_knife_candidate.position_in_world);
    }
}

auto Mesh_component_selection_tool::begin_knife() -> bool
{
    if (m_context.operation_stack->refuse_gesture("Knife")) {
        return false;
    }
    if (m_knife.active) {
        return true;
    }
    if (!is_topology_edit_mode(m_mesh_component_selection.get_mode()) || (m_context.transform_tool == nullptr)) {
        return false;
    }
    if (is_modal_active() || m_context.transform_tool->is_component_edit_active()) {
        return false;
    }
    Scene_view* const scene_view = get_hover_scene_view();
    if ((scene_view == nullptr) || (scene_view->as_viewport_scene_view() == nullptr) || !pick(*scene_view).valid) {
        return false;
    }
    end_knife(); // a fresh session: default options, no record
    m_knife.active = true;
    // Ready for the length of the mode (gesture_update re-arms them after
    // each press): the clicks add points and end polylines.
    m_modal_confirm_click_command.set_ready();
    m_modal_cancel_click_command.set_ready();
    log_selection->info("Knife started");
    update_knife_candidate();
    return true;
}

void Mesh_component_selection_tool::end_knife()
{
    m_knife.active           = false;
    m_knife.options          = erhe::geometry::operation::Knife_options{};
    m_knife.angle_constraint = Knife_angle_constraint::off;
    m_knife.axis_lock        = Knife_axis_lock::none;
    m_knife.mesh.reset();
    m_knife.primitive_index  = 0;
    m_knife.geometry.reset();
    m_knife.view             = erhe::geometry::operation::Knife_view{};
    m_knife.destination.reset();
    m_knife.cut.reset();
    m_knife.records.clear();
    m_knife.polyline_open    = false;
    m_knife.drag_held        = false;
    m_knife.has_last_press   = false;
    m_knife_candidate        = Knife_candidate{};
    m_knife_lines.clear();
    m_knife_points.clear();
    m_knife_segments.clear();
    m_knife_preview_view     = nullptr;
    if (!is_modal_active()) {
        m_modal_confirm_click_command.set_inactive();
        m_modal_cancel_click_command.set_inactive();
    }
}

auto Mesh_component_selection_tool::cancel_knife() -> bool
{
    if (!m_knife.active) {
        return false;
    }
    log_selection->info("Knife cancelled");
    end_knife();
    return true;
}

auto Mesh_component_selection_tool::knife_add_candidate() -> bool
{
    if (!m_knife_candidate.valid) {
        log_selection->info("Knife: no point of the mesh under the pointer");
        return false;
    }
    if (!m_knife.cut) {
        // The first point: the session cuts this mesh, seen from this view.
        Scene_view* const          scene_view = get_hover_scene_view();
        Viewport_scene_view* const view       = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
        const std::shared_ptr<erhe::scene::Mesh> mesh = m_knife_candidate.mesh.lock();
        if (!mesh || !m_knife_candidate.geometry) {
            return false;
        }
        const erhe::geometry::Geometry& geometry = *m_knife_candidate.geometry;
        if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
            log_selection->warn("Knife: the geometry's connectivity is not built: {}", mesh->get_name());
            return false;
        }
        erhe::geometry::operation::Knife_view knife_view{};
        if ((view == nullptr) || !make_viewport_knife_view(*view, *mesh, knife_view)) {
            return false;
        }
        m_knife.mesh            = mesh;
        m_knife.primitive_index = m_knife_candidate.primitive_index;
        m_knife.geometry        = m_knife_candidate.geometry;
        m_knife.view            = knife_view;
        m_knife.destination     = std::make_shared<erhe::geometry::Geometry>(geometry.get_name());
        m_knife.cut             = std::make_unique<erhe::geometry::operation::Knife_cut>(*m_knife.geometry, *m_knife.destination, m_knife.view, m_knife.options);
    }
    const std::size_t point_count = m_knife.cut->get_point_count();
    m_knife.cut->add_point(m_knife_candidate.point);
    if (m_knife.cut->get_point_count() == point_count) {
        return false;
    }
    m_knife.records.push_back(
        Knife_record{
            .kind                 = Knife_record_kind::point,
            .point                = m_knife_candidate.point,
            .position_in_viewport = m_knife_candidate.position_in_viewport
        }
    );
    m_knife.polyline_open       = true;
    m_knife.last_added_position = m_knife_candidate.position_in_viewport;
    log_selection->trace("Knife: point {} added", m_knife.cut->get_point_count());
    update_knife_preview();
    return true;
}

void Mesh_component_selection_tool::knife_press()
{
    Scene_view* const              scene_view = get_hover_scene_view();
    Viewport_scene_view* const     view       = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    const std::optional<glm::vec2> cursor     = (view != nullptr) ? view->get_position_in_viewport() : std::optional<glm::vec2>{};
    if (!cursor.has_value()) {
        return;
    }
    const int64_t now_ns = m_context.time->get_frame_start_time_ns();
    const bool double_click =
        m_knife.has_last_press &&
        ((now_ns - m_knife.last_press_time_ns) <= c_knife_double_click_time_ns) &&
        (glm::distance(cursor.value(), m_knife.last_press_position) <= c_knife_double_click_distance);
    m_knife.has_last_press      = true;
    m_knife.last_press_time_ns  = now_ns;
    m_knife.last_press_position = cursor.value();

    // Double click: close the current polyline (the first press added the
    // point). A polyline of fewer than three points just ends.
    if (double_click && m_knife.polyline_open && m_knife.cut) {
        std::size_t polyline_points = 0;
        for (auto i = m_knife.records.rbegin(); (i != m_knife.records.rend()) && (i->kind == Knife_record_kind::point); ++i) {
            ++polyline_points;
        }
        if (polyline_points >= 3) {
            m_knife.records.push_back(Knife_record{.kind = Knife_record_kind::close_polyline});
            m_knife.cut->close_polyline();
            log_selection->info("Knife: polyline closed");
        } else {
            m_knife.records.push_back(Knife_record{.kind = Knife_record_kind::end_polyline});
            m_knife.cut->end_polyline();
        }
        m_knife.polyline_open  = false;
        m_knife.drag_held      = false;
        m_knife.has_last_press = false;
        update_knife_candidate();
        return;
    }
    update_knife_candidate();
    if (knife_add_candidate()) {
        m_knife.drag_held = true;
        update_knife_candidate();
    }
}

void Mesh_component_selection_tool::knife_end_polyline()
{
    if (!m_knife.polyline_open || !m_knife.cut) {
        return;
    }
    m_knife.records.push_back(Knife_record{.kind = Knife_record_kind::end_polyline});
    m_knife.cut->end_polyline();
    m_knife.polyline_open = false;
    m_knife.drag_held     = false;
    log_selection->trace("Knife: polyline ended");
    update_knife_candidate();
}

void Mesh_component_selection_tool::knife_undo_point()
{
    if (!m_knife.cut) {
        return;
    }
    while (!m_knife.records.empty() && (m_knife.records.back().kind != Knife_record_kind::point)) {
        m_knife.records.pop_back();
    }
    if (m_knife.records.empty()) {
        return;
    }
    m_knife.records.pop_back();
    m_knife.cut->undo_last_point();
    // The library reopens the polyline of the removed point when it keeps
    // points; a polyline that lost its only point is gone.
    m_knife.polyline_open = !m_knife.records.empty() && (m_knife.records.back().kind == Knife_record_kind::point);
    m_knife.drag_held     = false;
    log_selection->info("Knife: last point removed ({} left)", m_knife.cut->get_point_count());
    update_knife_candidate();
}

void Mesh_component_selection_tool::rebuild_knife_cut()
{
    if (!m_knife.cut || !m_knife.geometry) {
        return;
    }
    m_knife.destination = std::make_shared<erhe::geometry::Geometry>(m_knife.geometry->get_name());
    m_knife.cut         = std::make_unique<erhe::geometry::operation::Knife_cut>(*m_knife.geometry, *m_knife.destination, m_knife.view, m_knife.options);
    for (const Knife_record& record : m_knife.records) {
        switch (record.kind) {
            case Knife_record_kind::point:          m_knife.cut->add_point(record.point); break;
            case Knife_record_kind::end_polyline:   m_knife.cut->end_polyline();          break;
            case Knife_record_kind::close_polyline: m_knife.cut->close_polyline();        break;
            default: break;
        }
    }
}

void Mesh_component_selection_tool::knife_toggle_cut_through()
{
    m_knife.options.cut_through = !m_knife.options.cut_through;
    log_selection->info("Knife: cut through {}", m_knife.options.cut_through ? "on" : "off");
    // Occlusion changes every segment: replay the record with the option.
    rebuild_knife_cut();
    update_knife_candidate();
}

auto Mesh_component_selection_tool::run_knife_action(const Knife_action action) -> bool
{
    if (action == Knife_action::start) {
        return begin_knife();
    }
    if (!m_knife.active) {
        return false;
    }
    switch (action) {
        case Knife_action::confirm: {
            confirm_knife();
            break;
        }
        case Knife_action::undo_point: {
            knife_undo_point();
            break;
        }
        case Knife_action::cycle_angle: {
            m_knife.angle_constraint = static_cast<Knife_angle_constraint>((static_cast<unsigned int>(m_knife.angle_constraint) + 1u) % 3u);
            log_selection->info("Knife: angle constraint {}", c_str(m_knife.angle_constraint));
            update_knife_candidate();
            break;
        }
        case Knife_action::lock_x:
        case Knife_action::lock_y:
        case Knife_action::lock_z: {
            const Knife_axis_lock lock =
                (action == Knife_action::lock_x) ? Knife_axis_lock::x :
                (action == Knife_action::lock_y) ? Knife_axis_lock::y :
                Knife_axis_lock::z;
            m_knife.axis_lock = (m_knife.axis_lock == lock) ? Knife_axis_lock::none : lock;
            log_selection->info("Knife: axis lock {}", static_cast<unsigned int>(m_knife.axis_lock));
            update_knife_candidate();
            break;
        }
        case Knife_action::start:
        default: {
            break;
        }
    }
    return true;
}

void Mesh_component_selection_tool::confirm_knife()
{
    if (!m_knife.cut || m_knife.records.empty()) {
        log_selection->info("Knife: nothing to cut");
        end_knife();
        return;
    }
    if (!is_knife_session_live()) {
        log_selection->warn("Knife cancelled: its mesh changed or left the scene");
        end_knife();
        return;
    }
    const Mesh_component_target target{
        .mesh            = m_knife.mesh.lock(),
        .primitive_index = m_knife.primitive_index,
        .geometry        = m_knife.geometry
    };
    std::unique_ptr<erhe::geometry::operation::Knife_cut> cut         = std::move(m_knife.cut);
    std::shared_ptr<erhe::geometry::Geometry>             destination = m_knife.destination;
    end_knife();
    Knife_cut_result result{};
    std::string      error;
    if (!commit_knife_cut(target, *cut, destination, result, error)) {
        log_selection->warn("Knife refused: {}", error);
    }
}

auto Mesh_component_selection_tool::commit_knife_cut(
    const Mesh_component_target&                     target,
    erhe::geometry::operation::Knife_cut&            cut,
    const std::shared_ptr<erhe::geometry::Geometry>& destination,
    Knife_cut_result&                                result,
    std::string&                                     error
) -> bool
{
    result = Knife_cut_result{};
    Mesh_component_selection& selection = m_mesh_component_selection;
    if (!is_topology_edit_mode(selection.get_mode())) {
        error = "knife needs Point, Edge or Face mode";
        return false;
    }
    const std::shared_ptr<erhe::scene::Mesh>& mesh = target.mesh;
    if (!mesh || !target.geometry || !destination || (mesh->get_item_host() == nullptr) || (m_context.mesh_memory == nullptr)) {
        error = "knife needs a mesh in a scene";
        return false;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (
        (target.primitive_index >= primitives.size())               ||
        !primitives[target.primitive_index].primitive               ||
        !primitives[target.primitive_index].primitive->render_shape ||
        (primitives[target.primitive_index].primitive->render_shape->get_geometry_const() != target.geometry)
    ) {
        error = "knife target is not the mesh primitive's current geometry";
        return false;
    }
    const erhe::scene::Mesh_primitive before_mesh_primitive = primitives[target.primitive_index];

    erhe::geometry::operation::Knife_result knife_result{};
    cut.finish(&knife_result, nullptr);
    result.cut_vertices = knife_result.cut_vertices.size();
    result.cut_edges    = knife_result.cut_edges.size();
    if (knife_result.cut_edges.empty()) {
        log_selection->info("Knife: the points make no cut edge on '{}'; nothing changed", mesh->get_name());
        return true;
    }

    for (const std::string& warning : destination->sanitize()) {
        log_selection->warn("Knife on '{}' sanitized: {}", mesh->get_name(), warning);
    }
    const std::string validation_error = destination->validate();
    if (!validation_error.empty()) {
        error = "knife result failed validation: " + validation_error;
        return false;
    }
    destination->process({.flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
    });

    const erhe::primitive::Build_info           build_info      = make_geometry_edit_build_info(m_context, *mesh);
    std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(destination);
    after_primitive->lod_settings = before_mesh_primitive.primitive->lod_settings; // the edit keeps the LOD request
    const bool renderable_ok = after_primitive->make_renderable_mesh(build_info, before_mesh_primitive.primitive->render_shape->get_normal_style());
    const bool raytrace_ok   = after_primitive->make_raytrace();
    if (!renderable_ok || !raytrace_ok) {
        error = "knife: building the result primitive failed";
        return false;
    }
    erhe::scene::Mesh_primitive after_mesh_primitive = before_mesh_primitive;
    after_mesh_primitive.primitive = after_primitive;

    // Swap the cut in place; the pre-cut selection entry goes dormant with
    // the before geometry.
    {
        erhe::Item_host* const item_host = mesh->get_item_host();
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};
        std::vector<erhe::scene::Mesh_primitive> new_primitives = primitives;
        new_primitives[target.primitive_index] = after_mesh_primitive;
        swap_mesh_primitives(mesh, new_primitives);
    }
    m_context.app_message_bus->mesh_geometry_changed.send_message(Mesh_geometry_changed_message{.mesh = mesh});

    // Edge mode after the swap (the dormant pre-cut entry stays as it was
    // for an undo), then the cut edges are the selection.
    selection.set_mode(Mesh_component_mode::edge);
    std::set<GEO::index_t>  vertices;
    std::set<Mesh_edge_key> edges;
    for (const std::pair<GEO::index_t, GEO::index_t>& cut_edge : knife_result.cut_edges) {
        edges.insert(make_edge_key(cut_edge.first, cut_edge.second));
        vertices.insert(cut_edge.first);
        vertices.insert(cut_edge.second);
    }
    selection.set_after_operation(mesh, target.primitive_index, destination, vertices, std::set<GEO::index_t>{}, edges);

    m_context.operation_stack->queue_applied(
        std::make_shared<Fork_geometry_operation>(
            Fork_geometry_operation::Parameters{
                .mesh            = mesh,
                .primitive_index = target.primitive_index,
                .before          = before_mesh_primitive,
                .after           = after_mesh_primitive,
                .description     = "Knife"
            }
        )
    );
    result.changed = true;
    log_selection->info(
        "Knife: '{}' -> {} vertices, {} edges, {} facets, {} cut edges",
        mesh->get_name(), destination->get_mesh().vertices.nb(), destination->get_mesh().edges.nb(),
        destination->get_mesh().facets.nb(), result.cut_edges
    );
    return true;
}

auto Mesh_component_selection_tool::knife_cut(
    const Mesh_component_target&                                  target,
    const erhe::geometry::operation::Knife_view*                  view,
    const std::span<const erhe::geometry::operation::Knife_point> points,
    const erhe::geometry::operation::Knife_options&               options,
    Knife_cut_result&                                             result,
    std::string&                                                  error
) -> bool
{
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        error = "Transform tool not available";
        return false;
    }
    if (is_modal_active() || transform_tool->is_component_edit_active()) {
        error = "a loop cut, inset, knife, slide or other component edit is active";
        return false;
    }
    if (!target.mesh || !target.geometry) {
        error = "knife needs a mesh";
        return false;
    }
    if (!target.geometry->has_connectivity() || !target.geometry->has_edge_connectivity()) {
        error = "knife needs the geometry's connectivity, which is not built: " + target.mesh->get_name();
        return false;
    }
    erhe::geometry::operation::Knife_view knife_view{};
    if (view != nullptr) {
        knife_view = *view;
    } else {
        const Viewport_scene_view* const viewport_scene_view = get_debug_scene_view();
        if ((viewport_scene_view == nullptr) || !make_viewport_knife_view(*viewport_scene_view, *target.mesh, knife_view)) {
            error = "no viewport camera to cut from (give a view)";
            return false;
        }
    }
    const std::shared_ptr<erhe::geometry::Geometry> destination = std::make_shared<erhe::geometry::Geometry>(target.geometry->get_name());
    erhe::geometry::operation::Knife_cut cut{*target.geometry, *destination, knife_view, options};
    for (const erhe::geometry::operation::Knife_point& point : points) {
        cut.add_point(point);
    }
    return commit_knife_cut(target, cut, destination, result, error);
}
#pragma endregion Knife

#pragma region Inset
namespace {

// The inset of doc/plans/mesh_modeling.md section 4.8 into a new Geometry,
// processed like a loop cut result; out_selected_facets receives the remapped
// selection (the inset facets). Null (error set) when the result fails
// validation.
[[nodiscard]] auto build_inset_geometry(
    const erhe::geometry::Geometry&                       before,
    const std::set<GEO::index_t>&                         facets,
    const erhe::geometry::operation::Inset_faces_options& options,
    erhe::geometry::operation::Inset_faces_result&        result,
    std::set<GEO::index_t>&                               out_selected_facets,
    std::string&                                          error
) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry> after = std::make_shared<erhe::geometry::Geometry>(before.get_name());
    erhe::geometry::operation::Geometry_component_selection remap_source;
    erhe::geometry::operation::Geometry_component_selection remap_destination;
    remap_source.facets = facets;
    erhe::geometry::operation::Component_remap remap{&remap_source, &remap_destination};
    erhe::geometry::operation::inset_faces(before, *after, facets, options, &result, &remap);
    for (const std::string& warning : after->sanitize()) {
        log_selection->warn("Inset on '{}' sanitized: {}", before.get_name(), warning);
    }
    const std::string validation_error = after->validate();
    if (!validation_error.empty()) {
        error = "inset result failed validation: " + validation_error;
        return {};
    }
    after->process({.flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
    });
    out_selected_facets = remap_destination.facets;
    return after;
}

[[nodiscard]] auto to_glm(const GEO::vec3f& v) -> glm::vec3
{
    return glm::vec3{v.x, v.y, v.z};
}

// The limit of the thickness; the drag asks where a thickness at it stops (Scalar_topology_step::stop_at_limit).
[[nodiscard]] auto make_inset_limit(const erhe::geometry::operation::Inset_faces_result& result) -> Component_edit_limit
{
    return Component_edit_limit{
        .limit       = result.thickness_limit,
        .stop        = result.thickness_limit,
        .cause       = result.limit_cause,
        .edge_length = result.limit_edge_length,
        .facet       = result.limit_facet
    };
}

} // anonymous namespace

auto Mesh_component_selection_tool::find_inset_target(Mesh_component_target& out_target, std::set<GEO::index_t>& out_facets) const -> bool
{
    if (m_mesh_component_selection.get_mode() != Mesh_component_mode::face) {
        return false;
    }
    for (const Mesh_component_entry& entry : m_mesh_component_selection.get_entries()) {
        if (entry.facets.empty() || !m_mesh_component_selection.is_live(entry)) {
            continue;
        }
        out_target = Mesh_component_target{
            .mesh            = entry.mesh.lock(),
            .primitive_index = entry.primitive_index,
            .geometry        = entry.geometry.lock()
        };
        out_facets.clear();
        out_facets.insert(entry.facets.begin(), entry.facets.end());
        return static_cast<bool>(out_target.mesh) && static_cast<bool>(out_target.geometry);
    }
    return false;
}

auto Mesh_component_selection_tool::perform_inset(
    const Mesh_component_target&                          target,
    const std::set<GEO::index_t>&                         facets,
    const erhe::geometry::operation::Inset_faces_options& options,
    Scalar_topology_step&                                 out_step,
    Inset_result&                                         out_result,
    std::string&                                          error
) -> bool
{
    out_result = Inset_result{};
    Mesh_component_selection& selection   = m_mesh_component_selection;
    const Mesh_component_mode mode_before = selection.get_mode();
    if (mode_before != Mesh_component_mode::face) {
        error = "inset needs face mode";
        return false;
    }
    const std::shared_ptr<erhe::scene::Mesh>& mesh = target.mesh;
    if (!mesh || !target.geometry || (mesh->get_item_host() == nullptr) || (m_context.mesh_memory == nullptr)) {
        error = "inset needs a mesh in a scene";
        return false;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (
        (target.primitive_index >= primitives.size())               ||
        !primitives[target.primitive_index].primitive               ||
        !primitives[target.primitive_index].primitive->render_shape ||
        (primitives[target.primitive_index].primitive->render_shape->get_geometry_const() != target.geometry)
    ) {
        error = "inset target is not the mesh primitive's current geometry";
        return false;
    }
    const erhe::scene::Mesh_primitive before_mesh_primitive = primitives[target.primitive_index];
    const std::shared_ptr<erhe::geometry::Geometry> before_geometry = target.geometry;
    if (!before_geometry->has_connectivity() || !before_geometry->has_edge_connectivity()) {
        error = "inset needs the geometry's connectivity, which is not built: " + mesh->get_name();
        return false;
    }

    erhe::geometry::operation::Inset_faces_result inset_result;
    std::set<GEO::index_t>                        selected_facets;
    const std::shared_ptr<erhe::geometry::Geometry> after_geometry = build_inset_geometry(*before_geometry, facets, options, inset_result, selected_facets, error);
    if (!after_geometry) {
        return false;
    }
    out_result.inset_vertices = inset_result.inset_vertices.size();
    out_result.inset_facets   = inset_result.inset_facets.size();
    out_result.rim_facets     = inset_result.rim_facets.size();
    out_result.changed        = !inset_result.rim_facets.empty();
    out_result.thickness_used = inset_result.thickness_used;
    out_result.limit          = Amount_limit{
        .name        = "thickness",
        .asked       = options.thickness,
        .limit       = inset_result.thickness_limit,
        .cause       = inset_result.limit_cause,
        .edge_length = inset_result.limit_edge_length,
        .facet       = inset_result.limit_facet
    };
    if (!out_result.changed) {
        log_selection->info("Inset: the selected region of '{}' has no boundary edges, or thickness and depth are 0; nothing to inset", mesh->get_name());
        return true;
    }

    const erhe::primitive::Build_info           build_info      = make_geometry_edit_build_info(m_context, *mesh);
    std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(after_geometry);
    after_primitive->lod_settings = before_mesh_primitive.primitive->lod_settings; // the edit keeps the LOD request
    const bool renderable_ok = after_primitive->make_renderable_mesh(build_info, before_mesh_primitive.primitive->render_shape->get_normal_style());
    const bool raytrace_ok   = after_primitive->make_raytrace();
    if (!renderable_ok || !raytrace_ok) {
        error = "inset: building the result primitive failed";
        return false;
    }
    erhe::scene::Mesh_primitive after_mesh_primitive = before_mesh_primitive;
    after_mesh_primitive.primitive = after_primitive;

    // Swap the inset in place (D3: the topology step of the gesture). The
    // pre-inset selection entry goes dormant with the before geometry; the
    // inset facets become the selection.
    {
        erhe::Item_host* const item_host = mesh->get_item_host();
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};
        std::vector<erhe::scene::Mesh_primitive> new_primitives = primitives;
        new_primitives[target.primitive_index] = after_mesh_primitive;
        swap_mesh_primitives(mesh, new_primitives);
    }
    m_context.app_message_bus->mesh_geometry_changed.send_message(Mesh_geometry_changed_message{.mesh = mesh});
    selection.set_after_operation(mesh, target.primitive_index, after_geometry, std::set<GEO::index_t>{}, selected_facets, std::set<Mesh_edge_key>{});

    out_step = Scalar_topology_step{
        .mesh            = mesh,
        .primitive_index = target.primitive_index,
        .before          = before_mesh_primitive,
        .after           = after_mesh_primitive,
        .description     = "Inset",
        .mode_before     = mode_before
    };
    out_step.inset_vertices = inset_result.inset_vertices;
    out_step.inset_directions.reserve(inset_result.inset_directions.size());
    out_step.inset_depth_directions.reserve(inset_result.depth_directions.size());
    for (std::size_t i = 0, end = inset_result.inset_vertices.size(); i < end; ++i) {
        out_step.inset_directions      .push_back(to_glm(inset_result.inset_directions[i]));
        out_step.inset_depth_directions.push_back(to_glm(inset_result.depth_directions[i]));
    }
    // The depth changes the limit where it moves vertices in other directions than one, a region over a fold:
    // there one inset of thickness 0 per depth, for its report alone.
    out_step.limit = make_inset_limit(inset_result);
    out_step.stop_at_limit = [before_geometry, facets, options](const float limit, const float depth) -> float {
        erhe::geometry::operation::Inset_faces_options over = options;
        over.thickness = (2.0f * limit) + 1.0f;
        over.depth     = depth;
        over.overlap   = erhe::geometry::operation::Inset_overlap::clamp;
        erhe::geometry::Geometry                      unused{before_geometry->get_name()};
        erhe::geometry::operation::Inset_faces_result report;
        erhe::geometry::operation::inset_faces(*before_geometry, unused, facets, over, &report);
        return report.thickness_used;
    };
    // Each flat face of an individual inset sinks along its own normal, which changes no limit.
    const bool is_one_direction = options.individual || std::all_of(
        inset_result.depth_directions.begin(), inset_result.depth_directions.end(),
        [&inset_result](const GEO::vec3f& direction) {
            const GEO::vec3f& first = inset_result.depth_directions.front();
            return (direction.x == first.x) && (direction.y == first.y) && (direction.z == first.z);
        }
    );
    if (!is_one_direction) {
        out_step.limit_at_depth = [before_geometry, facets, options, report = std::make_shared<erhe::geometry::operation::Inset_faces_result>()](const float depth) -> Component_edit_limit {
            erhe::geometry::operation::Inset_faces_options at_depth = options;
            at_depth.thickness = 0.0f;
            at_depth.depth     = depth;
            at_depth.overlap   = erhe::geometry::operation::Inset_overlap::allow;
            erhe::geometry::Geometry unused{before_geometry->get_name()};
            erhe::geometry::operation::inset_faces(*before_geometry, unused, facets, at_depth, report.get());
            return make_inset_limit(*report);
        };
    }
    // The commit re-runs the inset from the before geometry with the final thickness and depth and
    // the clamp, so the committed result equals the numeric form's.
    const std::string mesh_name = mesh->get_name();
    out_step.rebuild = [before_geometry, facets, options, mesh_name](const Scalar_input& input) -> Scalar_rebuild {
        erhe::geometry::operation::Inset_faces_options final_options = options;
        final_options.thickness = input.factor;
        final_options.depth     = input.depth;
        final_options.overlap   = erhe::geometry::operation::Inset_overlap::clamp;
        erhe::geometry::operation::Inset_faces_result result;
        Scalar_rebuild                                made;
        std::string                                   rebuild_error;
        made.geometry = build_inset_geometry(*before_geometry, facets, final_options, result, made.facets, rebuild_error);
        if (!made.geometry) {
            log_selection->warn("Inset on '{}': {}", mesh_name, rebuild_error);
        }
        return made;
    };
    log_selection->info(
        "Inset: '{}' {} facets (thickness {}, depth {}{}{}) -> {} vertices, {} facets, {} rim facets",
        mesh->get_name(), facets.size(), options.thickness, options.depth,
        options.individual ? ", individual" : "", options.outset ? ", outset" : "",
        after_geometry->get_mesh().vertices.nb(), after_geometry->get_mesh().facets.nb(), out_result.rim_facets
    );
    return true;
}

auto Mesh_component_selection_tool::start_inset_step() -> bool
{
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return false;
    }
    // A running step is dropped first: its before primitive comes back, and
    // with it the pre-inset selection entry.
    if (transform_tool->is_scalar_edit_active()) {
        transform_tool->cancel_component_edit();
    }
    m_inset.step = Scalar_topology_step{};
    erhe::geometry::operation::Inset_faces_options topology_options = m_inset.options;
    topology_options.thickness = 0.0f;
    topology_options.depth     = 0.0f;
    Inset_result result;
    std::string  error;
    if (!perform_inset(m_inset.target, m_inset.facets, topology_options, m_inset.step, result, error)) {
        log_selection->warn("Inset refused: {}", error);
        return false;
    }
    if (!result.changed) {
        return false;
    }
    if (!transform_tool->begin_scalar_edit(Scalar_edit_kind::inset, m_inset.step)) {
        // Put the before primitive back: nothing edits the swapped-in step.
        const std::shared_ptr<erhe::scene::Mesh>& mesh = m_inset.step.mesh;
        std::vector<erhe::scene::Mesh_primitive> primitives = mesh->get_primitives();
        if (m_inset.step.primitive_index < primitives.size()) {
            primitives[m_inset.step.primitive_index] = m_inset.step.before;
            swap_mesh_primitives(mesh, primitives);
        }
        log_selection->warn("Inset refused: another transform or component edit is active");
        return false;
    }
    apply_inset_values();
    return true;
}

namespace {

// Half the width of the viewport in units of the mesh, at the middle of the vertices that the step moves; 0 behind the camera.
[[nodiscard]] auto get_visible_size(const Viewport_scene_view& view, const Scalar_topology_step& step) -> float
{
    const std::shared_ptr<erhe::scene::Camera>      camera   = view.get_camera();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = step.after.primitive->render_shape->get_geometry_const();
    if (!camera || !step.mesh || !geometry || step.inset_vertices.empty()) {
        return 0.0f;
    }
    const glm::mat4  world_from_node = step.mesh->world_from_node();
    const GEO::Mesh& geo_mesh        = geometry->get_mesh();
    glm::vec3        middle{0.0f};
    for (const GEO::index_t vertex : step.inset_vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(geo_mesh.vertices, vertex);
        middle += glm::vec3{world_from_node * glm::vec4{p.x, p.y, p.z, 1.0f}};
    }
    middle /= static_cast<float>(step.inset_vertices.size());
    const glm::vec3                right = glm::normalize(glm::vec3{camera->world_from_node() * glm::vec4{1.0f, 0.0f, 0.0f, 0.0f}});
    const std::optional<glm::vec3> a     = view.project_to_viewport(middle);
    const std::optional<glm::vec3> b     = view.project_to_viewport(middle + right);
    if (!a.has_value() || !b.has_value()) {
        return 0.0f;
    }
    const float pixels_per_world_unit = glm::length(glm::vec2{b.value()} - glm::vec2{a.value()});
    const float node_scale            = get_mean_scale(world_from_node);
    if (!(pixels_per_world_unit > 0.0f) || !(node_scale > 0.0f)) {
        return 0.0f;
    }
    return (0.5f * static_cast<float>(view.get_projection_viewport().width)) / (pixels_per_world_unit * node_scale);
}

// From 0 to the limit, or to what the view shows where that is less.
[[nodiscard]] auto make_amount_scale(
    const char* const          label,
    const Viewport_scene_view& view,
    const glm::vec2            pointer,
    const float                value,
    const float                limit,
    const float                visible_size
) -> Amount_scale
{
    const Amount_scale_room room    = get_amount_scale_room(pointer.x, static_cast<float>(view.get_projection_viewport().width));
    const float             visible = (visible_size > 0.0f) ? visible_size : std::isfinite(limit) ? limit : 1.0f;
    const float             least   = std::min(limit, visible);
    const float             end     = (least > 0.0f) ? least : (visible > 0.0f) ? visible : 1.0f;
    return Amount_scale{Amount_scale_parameters{
        .label = label, .pointer = pointer, .value = value, .end = end, .greatest = end, .length = room.length, .direction = room.direction
    }};
}

[[nodiscard]] auto make_signed_amount_scale(
    const char* const          label,
    const Viewport_scene_view& view,
    const glm::vec2            pointer,
    const float                value,
    const float                visible_size
) -> Amount_scale
{
    const Amount_scale_room room = get_signed_amount_scale_room(pointer.x, static_cast<float>(view.get_projection_viewport().width));
    const float             end  = (visible_size > 0.0f) ? visible_size : 1.0f;
    return Amount_scale{Amount_scale_parameters{
        .label = label, .pointer = pointer, .value = value, .end = end, .least = -end, .greatest = end, .length = room.length, .direction = room.direction
    }};
}

} // anonymous namespace

auto Mesh_component_selection_tool::get_amount_scale() const -> const Amount_scale*
{
    const Amount_scale* const scale = m_bevel.active ? &m_bevel.scale
        : m_inset.active                             ? &m_inset.scale
        : (m_context.transform_tool != nullptr)      ? &m_context.transform_tool->get_slide_scale()
        :                                              nullptr;
    return ((scale != nullptr) && scale->is_active()) ? scale : nullptr;
}

auto Mesh_component_selection_tool::get_amount_scale_state() const -> Amount_scale_state
{
    Amount_scale_state state{.limit = std::numeric_limits<float>::infinity()};
    if (m_context.transform_tool == nullptr) {
        return state;
    }
    if (!m_bevel.active && !m_inset.active) {
        state.value = m_context.transform_tool->get_slide_factor();
        return state;
    }
    const Component_edit_state* const edit_state = m_context.transform_tool->get_component_edit_state();
    if (edit_state == nullptr) {
        return state;
    }
    if (m_inset.active && m_inset.depth_mode) {
        state.value = edit_state->depth; // the limit is that of the thickness
    } else {
        state.value      = edit_state->value;
        state.limit      = edit_state->limit.stop;
        state.limit_text = edit_state->limit_text.c_str();
    }
    return state;
}

void Mesh_component_selection_tool::apply_inset_values()
{
    if (m_context.transform_tool == nullptr) {
        return;
    }
    Scalar_input input{};
    input.factor = m_inset.options.thickness;
    input.depth  = m_inset.options.depth;
    m_context.transform_tool->apply_scalar_edit(input);
}

void Mesh_component_selection_tool::start_inset_scale(const glm::vec2 pointer)
{
    m_inset.scale = m_inset.depth_mode
        ? make_signed_amount_scale("Depth", *m_inset.view, pointer, m_inset.options.depth, m_inset.visible_size)
        : make_amount_scale("Inset", *m_inset.view, pointer, m_inset.options.thickness, m_inset.step.limit.stop, m_inset.visible_size);
}

auto Mesh_component_selection_tool::begin_inset() -> bool
{
    if (m_context.operation_stack->refuse_gesture("Inset")) {
        return false;
    }
    if (m_inset.active || m_bevel.active || m_loop_cut.active || m_knife.active || (m_context.transform_tool == nullptr)) {
        return false;
    }
    if (is_slide_active() || m_context.transform_tool->is_component_edit_active()) {
        return false;
    }
    Scene_view* const scene_view = get_hover_scene_view();
    Viewport_scene_view* const viewport_scene_view = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    if (viewport_scene_view == nullptr) {
        return false;
    }
    const std::optional<glm::vec2> position = viewport_scene_view->get_position_in_viewport();
    if (!position.has_value()) {
        return false;
    }
    Inset_state state{};
    if (!find_inset_target(state.target, state.facets)) {
        return false;
    }
    state.active         = true;
    state.options        = erhe::geometry::operation::Inset_faces_options{};
    state.view           = viewport_scene_view;
    m_inset = std::move(state);
    if (!start_inset_step()) {
        end_inset();
        return true; // the key was for the inset: consumed
    }

    m_inset.visible_size = get_visible_size(*viewport_scene_view, m_inset.step);
    start_inset_scale(position.value());

    // Ready for the length of the mode: the click commands out-rank the other
    // press commands of their buttons.
    m_modal_confirm_click_command.set_ready();
    m_modal_cancel_click_command.set_ready();
    log_selection->info("Inset started on '{}': {} facets", m_inset.step.mesh->get_name(), m_inset.facets.size());
    return true;
}

auto Mesh_component_selection_tool::run_inset_action(const Inset_action action) -> bool
{
    if (!m_inset.active) {
        return false;
    }
    erhe::geometry::operation::Inset_faces_options& options = m_inset.options;
    switch (action) {
        case Inset_action::toggle_outset:     options.outset          = !options.outset;          break;
        case Inset_action::toggle_individual: options.individual      = !options.individual;      break;
        case Inset_action::toggle_boundary:   options.boundary        = !options.boundary;        break;
        case Inset_action::toggle_relative:   options.relative_offset = !options.relative_offset; break;
        case Inset_action::start:
        default: {
            return false;
        }
    }
    log_selection->info(
        "Inset: {} (outset {}, individual {}, boundary {}, relative {})",
        c_str(action), options.outset, options.individual, options.boundary, options.relative_offset
    );
    // The option changes the topology or the directions: the step is re-run
    // from the before primitive.
    if (!start_inset_step()) {
        end_inset();
    }
    return true;
}

void Mesh_component_selection_tool::update_inset_drag()
{
    if (!m_inset.active) {
        return;
    }
    Transform_tool* const transform_tool = m_context.transform_tool;
    if ((transform_tool == nullptr) || !transform_tool->is_scalar_edit_active()) {
        // Ended elsewhere (a scene close or MCP cancel_component_edit
        // cancelled the edit). Checked here, where the drag already runs
        // once per frame while the mode is active, like the pointer slide's
        // update_scalar_drag().
        log_selection->info("Inset ended: its edit is no longer active");
        end_inset();
        return;
    }
    if (m_gesture_window.is_held) {
        return;
    }
    // The start view is dereferenced only while it is the hovered view.
    Viewport_scene_view* const view = m_inset.view;
    if ((view == nullptr) || (get_hover_scene_view() != static_cast<Scene_view*>(view))) {
        return;
    }
    const std::optional<glm::vec2> position = view->get_position_in_viewport();
    if (!position.has_value()) {
        return;
    }
    const bool depth_mode = (m_context.input_state != nullptr) && m_context.input_state->control;
    if (m_inset.applied && (m_inset.last_position == position.value()) && (m_inset.depth_mode == depth_mode)) {
        return; // nothing changed since the last step
    }
    if (depth_mode != m_inset.depth_mode) {
        // The thickness goes on from where its limit left it.
        const Component_edit_state* const edit_state = transform_tool->get_component_edit_state();
        if (depth_mode && (edit_state != nullptr)) {
            m_inset.options.thickness = edit_state->value;
        }
        m_inset.depth_mode = depth_mode;
        start_inset_scale(position.value());
    }
    m_inset.applied       = true;
    m_inset.last_position = position.value();
    (depth_mode ? m_inset.options.depth : m_inset.options.thickness) = m_inset.scale.get_value(position.value());
    apply_inset_values();
}

void Mesh_component_selection_tool::confirm_inset()
{
    if (!m_inset.active) {
        return;
    }
    update_inset_drag();
    if (m_inset.active && (m_context.transform_tool != nullptr)) {
        log_selection->info("Inset confirmed: thickness {}, depth {}", m_inset.options.thickness, m_inset.options.depth);
        m_context.transform_tool->commit_scalar_edit();
    }
    end_inset();
}

void Mesh_component_selection_tool::cancel_inset()
{
    if (!m_inset.active) {
        return;
    }
    if (m_context.transform_tool != nullptr) {
        m_context.transform_tool->cancel_component_edit();
    }
    log_selection->info("Inset cancelled");
    end_inset();
}

void Mesh_component_selection_tool::end_inset()
{
    // Drops the references to the mesh, its geometries and the view.
    m_inset = Inset_state{};
}

auto Mesh_component_selection_tool::inset(
    const erhe::geometry::operation::Inset_faces_options& options,
    Inset_result&                                         result,
    std::string&                                          error
) -> bool
{
    if ((m_context.transform_tool == nullptr) || (m_context.operation_stack == nullptr)) {
        error = "Transform tool not available";
        return false;
    }
    if (is_modal_active() || m_context.transform_tool->is_component_edit_active()) {
        error = "another loop cut, inset, slide or component edit is active";
        return false;
    }
    if (m_mesh_component_selection.get_mode() != Mesh_component_mode::face) {
        error = "inset needs face mode";
        return false;
    }
    Mesh_component_target  target;
    std::set<GEO::index_t> facets;
    if (!find_inset_target(target, facets)) {
        error = "inset needs a live face selection";
        return false;
    }
    erhe::geometry::operation::Inset_faces_options clamped = options;
    clamped.overlap = erhe::geometry::operation::Inset_overlap::clamp;
    Scalar_topology_step step;
    if (!perform_inset(target, facets, clamped, step, result, error)) {
        return false;
    }
    if (!result.changed) {
        return true;
    }
    m_context.operation_stack->queue_applied(
        std::make_shared<Fork_geometry_operation>(
            Fork_geometry_operation::Parameters{
                .mesh            = step.mesh,
                .primitive_index = step.primitive_index,
                .before          = step.before,
                .after           = step.after,
                .description     = step.description
            }
        )
    );
    return true;
}
#pragma endregion Inset

#pragma region Bevel
namespace {

// The bevel mode's segment count range and profile step (the keys and the
// wheel).
constexpr int   c_bevel_min_segments = 1;
constexpr float c_bevel_profile_step = 0.05f;
constexpr float c_bevel_spread_step  = 0.25f;

// The bevel of doc/plans/mesh_modeling.md section 4.9 (M13a, M13b) into a new
// Geometry, processed like an inset result; out_selection receives the
// remapped selection (the edge facets with their edges and vertices). Null
// (error set) when the result fails validation.
[[nodiscard]] auto build_bevel_geometry(
    const erhe::geometry::Geometry&                          before,
    const std::set<std::pair<GEO::index_t, GEO::index_t>>&   edges,
    const erhe::geometry::operation::Bevel_edges_options&    options,
    erhe::geometry::operation::Bevel_edges_result&           result,
    erhe::geometry::operation::Geometry_component_selection& out_selection,
    std::string&                                             error
) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry> after = std::make_shared<erhe::geometry::Geometry>(before.get_name());
    erhe::geometry::operation::Geometry_component_selection remap_source;
    remap_source.edges = edges;
    out_selection = erhe::geometry::operation::Geometry_component_selection{};
    erhe::geometry::operation::Component_remap remap{&remap_source, &out_selection};
    erhe::geometry::operation::bevel_edges(before, *after, edges, options, &result, &remap);
    for (const std::string& warning : after->sanitize()) {
        log_selection->warn("Bevel on '{}' sanitized: {}", before.get_name(), warning);
    }
    const std::string validation_error = after->validate();
    if (!validation_error.empty()) {
        error = "bevel result failed validation: " + validation_error;
        return {};
    }
    after->process({.flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
    });
    return after;
}

// What a bevel with a shading starts from: the Geometry, and the normal style of the result.
class Bevel_source
{
public:
    std::shared_ptr<const erhe::geometry::Geometry> geometry;
    erhe::geometry::Normal_style                    normal_style{erhe::geometry::Normal_style::corner_normals};
};

// Smooth strips beside flat faces need corner normals: a mesh that shows other ones is copied, with what it shows on its
// corners. Flat facets need no copy where every facet shows its own normal.
[[nodiscard]] auto make_bevel_source(
    const std::shared_ptr<erhe::geometry::Geometry>& before,
    const erhe::geometry::Normal_style               normal_style,
    const erhe::geometry::operation::Bevel_shading   shading
) -> Bevel_source
{
    using erhe::geometry::Normal_style;
    using erhe::geometry::operation::Bevel_shading;
    const erhe::geometry::Mesh_attributes& attributes = before->get_attributes();
    const auto has_corner_normals = [&before, &attributes]() -> bool {
        for (const GEO::index_t corner : before->get_mesh().facet_corners) {
            if (!attributes.corner_normal.has(corner)) {
                return false;
            }
        }
        return true;
    };
    const bool is_kept =
        (normal_style == Normal_style::none)     ||
        (shading      == Bevel_shading::carried) ||
        ((shading == Bevel_shading::flat) && (normal_style == Normal_style::polygon_normals)) ||
        ((normal_style == Normal_style::corner_normals) && has_corner_normals());
    if (is_kept) {
        return Bevel_source{.geometry = before, .normal_style = normal_style};
    }
    const std::shared_ptr<erhe::geometry::Geometry> copy = std::make_shared<erhe::geometry::Geometry>(before->get_name());
    copy->copy_with_transform(*before, GEO::create_scaling_matrix(1.0f));
    erhe::geometry::store_shown_frames(*copy, normal_style);
    return Bevel_source{.geometry = copy, .normal_style = Normal_style::corner_normals};
}

[[nodiscard]] auto bevel_vec3(const GEO::vec3f& v) -> glm::vec3
{
    return glm::vec3{v.x, v.y, v.z};
}

[[nodiscard]] auto c_str(const erhe::geometry::operation::Bevel_offset_type offset_type) -> const char*
{
    switch (offset_type) {
        case erhe::geometry::operation::Bevel_offset_type::offset: return "offset";
        case erhe::geometry::operation::Bevel_offset_type::width:  return "width";
        default:                                                   return "?";
    }
}

[[nodiscard]] auto c_str(const erhe::geometry::operation::Bevel_shading shading) -> const char*
{
    switch (shading) {
        case erhe::geometry::operation::Bevel_shading::carried: return "carried";
        case erhe::geometry::operation::Bevel_shading::smooth:  return "smooth";
        case erhe::geometry::operation::Bevel_shading::flat:    return "flat";
        default:                                                return "?";
    }
}

[[nodiscard]] auto c_str(const erhe::geometry::operation::Bevel_corner corner) -> const char*
{
    return (corner == erhe::geometry::operation::Bevel_corner::round) ? "round" : "sharp";
}

} // anonymous namespace

auto make_bevel_options() -> erhe::geometry::operation::Bevel_edges_options
{
    return {.shading = erhe::geometry::operation::Bevel_shading::smooth};
}

auto Mesh_component_selection_tool::find_bevel_target(
    Mesh_component_target&                           out_target,
    std::set<std::pair<GEO::index_t, GEO::index_t>>& out_edges
) const -> bool
{
    const Mesh_component_mode mode = m_mesh_component_selection.get_mode();
    if (!is_topology_edit_mode(mode)) {
        return false;
    }
    for (const Mesh_component_entry& entry : m_mesh_component_selection.get_entries()) {
        if (!m_mesh_component_selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!geometry || !geometry->has_connectivity() || !geometry->has_edge_connectivity()) {
            continue;
        }
        // The active mode's set only.
        if (mode == Mesh_component_mode::face) {
            erhe::geometry::get_outline_edges(*geometry, entry.facets, out_edges);
        } else {
            erhe::geometry::operation::Geometry_component_selection selection;
            if (mode == Mesh_component_mode::edge) {
                selection.edges.insert(entry.edges.begin(), entry.edges.end());
            } else {
                selection.vertices.insert(entry.vertices.begin(), entry.vertices.end());
            }
            erhe::geometry::operation::get_selection_edges(*geometry, selection, out_edges);
        }
        if (out_edges.empty()) {
            continue;
        }
        out_target = Mesh_component_target{
            .mesh            = entry.mesh.lock(),
            .primitive_index = entry.primitive_index,
            .geometry        = geometry
        };
        return static_cast<bool>(out_target.mesh);
    }
    return false;
}

auto Mesh_component_selection_tool::perform_bevel(
    const Mesh_component_target&                           target,
    const std::set<std::pair<GEO::index_t, GEO::index_t>>& edges,
    const erhe::geometry::operation::Bevel_edges_options&  options,
    Scalar_topology_step&                                  out_step,
    Bevel_result&                                          out_result,
    std::string&                                           error
) -> bool
{
    out_result = Bevel_result{};
    Mesh_component_selection& selection   = m_mesh_component_selection;
    const Mesh_component_mode mode_before = selection.get_mode();
    if (!is_topology_edit_mode(mode_before)) {
        error = "needs Point, Edge or Face mode";
        return false;
    }
    const std::shared_ptr<erhe::scene::Mesh>& mesh = target.mesh;
    if (!mesh || !target.geometry || (mesh->get_item_host() == nullptr) || (m_context.mesh_memory == nullptr)) {
        error = "bevel needs a mesh in a scene";
        return false;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (
        (target.primitive_index >= primitives.size())               ||
        !primitives[target.primitive_index].primitive               ||
        !primitives[target.primitive_index].primitive->render_shape ||
        (primitives[target.primitive_index].primitive->render_shape->get_geometry_const() != target.geometry)
    ) {
        error = "bevel target is not the mesh primitive's current geometry";
        return false;
    }
    const erhe::scene::Mesh_primitive               before_mesh_primitive = primitives[target.primitive_index];
    const std::shared_ptr<erhe::geometry::Geometry> before_geometry       = target.geometry;
    if (!before_geometry->has_connectivity() || !before_geometry->has_edge_connectivity()) {
        error = "bevel needs the geometry's connectivity, which is not built: " + mesh->get_name();
        return false;
    }

    erhe::geometry::operation::Bevel_edges_result           bevel_result;
    erhe::geometry::operation::Geometry_component_selection selected;
    const Bevel_source bevel_source = make_bevel_source(before_geometry, before_mesh_primitive.primitive->render_shape->get_normal_style(), options.shading);
    const std::shared_ptr<erhe::geometry::Geometry> after_geometry = build_bevel_geometry(*bevel_source.geometry, edges, options, bevel_result, selected, error);
    if (!after_geometry) {
        return false;
    }
    out_result.beveled_edges     = bevel_result.beveled_edges;
    out_result.boundary_vertices = bevel_result.boundary_vertices.size();
    out_result.edge_facets       = bevel_result.edge_facets.size();
    out_result.vertex_facets     = bevel_result.vertex_facets.size();
    out_result.round_corners     = bevel_result.round_corners;
    out_result.changed           = (bevel_result.beveled_edges > 0); // at the limit the weld can use up every edge facet
    out_result.amount_used       = bevel_result.amount_used;
    out_result.limit             = Amount_limit{
        .name        = "amount",
        .asked       = options.amount,
        .limit       = bevel_result.amount_limit,
        .cause       = bevel_result.limit_cause,
        .edge_length = bevel_result.limit_edge_length,
        .facet       = bevel_result.limit_facet
    };
    if (!out_result.changed) {
        log_selection->info("Bevel: no selected edge of '{}' can be beveled (boundary or non-manifold)", mesh->get_name());
        m_context.operation_stack->set_notice("Bevel: none of the edges lies between two faces");
        return true;
    }

    const erhe::primitive::Build_info           build_info      = make_geometry_edit_build_info(m_context, *mesh);
    std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(after_geometry);
    after_primitive->lod_settings = before_mesh_primitive.primitive->lod_settings; // the edit keeps the LOD request
    const bool renderable_ok = after_primitive->make_renderable_mesh(build_info, bevel_source.normal_style);
    const bool raytrace_ok   = after_primitive->make_raytrace();
    if (!renderable_ok || !raytrace_ok) {
        error = "bevel: building the result primitive failed";
        return false;
    }
    erhe::scene::Mesh_primitive after_mesh_primitive = before_mesh_primitive;
    after_mesh_primitive.primitive = after_primitive;

    // Swap the bevel in place (D3: the topology step of the gesture). The
    // pre-bevel selection entry goes dormant with the before geometry; the
    // edge facets (with their edges and vertices) become the selection.
    {
        erhe::Item_host* const item_host = mesh->get_item_host();
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};
        std::vector<erhe::scene::Mesh_primitive> new_primitives = primitives;
        new_primitives[target.primitive_index] = after_mesh_primitive;
        swap_mesh_primitives(mesh, new_primitives);
    }
    m_context.app_message_bus->mesh_geometry_changed.send_message(Mesh_geometry_changed_message{.mesh = mesh});
    std::set<Mesh_edge_key> selected_edges;
    for (const std::pair<GEO::index_t, GEO::index_t>& edge : selected.edges) {
        selected_edges.insert(make_edge_key(edge.first, edge.second));
    }
    selection.set_after_operation(mesh, target.primitive_index, after_geometry, selected.vertices, selected.facets, selected_edges);

    out_step = Scalar_topology_step{
        .mesh            = mesh,
        .primitive_index = target.primitive_index,
        .before          = before_mesh_primitive,
        .after           = after_mesh_primitive,
        .description     = "Bevel",
        .mode_before     = mode_before
    };
    out_step.inset_vertices = bevel_result.boundary_vertices;
    out_step.inset_directions.reserve(bevel_result.boundary_directions.size());
    out_step.inset_depth_directions.assign(bevel_result.boundary_vertices.size(), glm::vec3{0.0f});
    for (const GEO::vec3f& direction : bevel_result.boundary_directions) {
        out_step.inset_directions.push_back(bevel_vec3(direction));
    }
    out_step.limit = Component_edit_limit{
        .limit       = bevel_result.amount_limit,
        .stop        = bevel_result.amount_limit,
        .cause       = bevel_result.limit_cause,
        .edge_length = bevel_result.limit_edge_length,
        .facet       = bevel_result.limit_facet
    };
    out_step.stop_at_limit = [source_geometry = bevel_source.geometry, edges, options](const float limit, const float) -> float {
        erhe::geometry::operation::Bevel_edges_options over = options;
        over.amount  = (2.0f * limit) + 1.0f;
        over.overlap = erhe::geometry::operation::Bevel_overlap::clamp;
        erhe::geometry::Geometry                      unused{source_geometry->get_name()};
        erhe::geometry::operation::Bevel_edges_result report;
        erhe::geometry::operation::bevel_edges(*source_geometry, unused, edges, over, &report);
        return report.amount_used;
    };
    // The directions are exact for any segments and profile (every new
    // vertex is linear in the amount), so the drag moves the vertices along
    // them. The commit re-runs the bevel from the before geometry with the
    // final amount and the clamp, so the committed result (corner attributes
    // included) equals the numeric form's.
    const std::string mesh_name = mesh->get_name();
    out_step.rebuild = [source_geometry = bevel_source.geometry, edges, options, mesh_name](const Scalar_input& input) -> Scalar_rebuild {
        erhe::geometry::operation::Bevel_edges_options final_options = options;
        final_options.amount  = input.factor;
        final_options.overlap = erhe::geometry::operation::Bevel_overlap::clamp;
        erhe::geometry::operation::Bevel_edges_result           result;
        erhe::geometry::operation::Geometry_component_selection rebuild_selection;
        std::string                                             rebuild_error;
        Scalar_rebuild                                          made;
        made.geometry = build_bevel_geometry(*source_geometry, edges, final_options, result, rebuild_selection, rebuild_error);
        if (!made.geometry) {
            log_selection->warn("Bevel on '{}': {}", mesh_name, rebuild_error);
            return made;
        }
        made.vertices = std::move(rebuild_selection.vertices);
        made.facets   = std::move(rebuild_selection.facets);
        for (const std::pair<GEO::index_t, GEO::index_t>& edge : rebuild_selection.edges) {
            made.edges.insert(make_edge_key(edge.first, edge.second));
        }
        return made;
    };
    log_selection->info(
        "Bevel: '{}' {} edges (amount {}, {}, loop slide {}, segments {}, profile {}, {}) -> {} vertices, {} facets, {} edge facets, {} vertex facets",
        mesh->get_name(), edges.size(), options.amount, c_str(options.offset_type), options.loop_slide ? "on" : "off", options.segments, options.profile, c_str(options.shading),
        after_geometry->get_mesh().vertices.nb(), after_geometry->get_mesh().facets.nb(), out_result.edge_facets, out_result.vertex_facets
    );
    return true;
}

auto Mesh_component_selection_tool::start_bevel_step() -> bool
{
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return false;
    }
    // A running step is dropped first: its before primitive comes back, and
    // with it the pre-bevel selection entry.
    if (transform_tool->is_scalar_edit_active()) {
        transform_tool->cancel_component_edit();
    }
    m_bevel.step = Scalar_topology_step{};
    erhe::geometry::operation::Bevel_edges_options topology_options = m_bevel.options;
    topology_options.amount = 0.0f;
    Bevel_result result;
    std::string  error;
    if (!perform_bevel(m_bevel.target, m_bevel.edges, topology_options, m_bevel.step, result, error)) {
        log_selection->warn("Bevel refused: {}", error);
        return false;
    }
    if (!result.changed) {
        return false;
    }
    if (!transform_tool->begin_scalar_edit(Scalar_edit_kind::bevel, m_bevel.step)) {
        // Put the before primitive back: nothing edits the swapped-in step.
        const std::shared_ptr<erhe::scene::Mesh>& mesh = m_bevel.step.mesh;
        std::vector<erhe::scene::Mesh_primitive> primitives = mesh->get_primitives();
        if (m_bevel.step.primitive_index < primitives.size()) {
            primitives[m_bevel.step.primitive_index] = m_bevel.step.before;
            swap_mesh_primitives(mesh, primitives);
        }
        log_selection->warn("Bevel refused: another transform or component edit is active");
        return false;
    }
    apply_bevel_values();
    return true;
}

void Mesh_component_selection_tool::apply_bevel_values()
{
    if (m_context.transform_tool == nullptr) {
        return;
    }
    Scalar_input input{};
    input.factor = m_bevel.options.amount;
    m_context.transform_tool->apply_scalar_edit(input);
}

auto Mesh_component_selection_tool::begin_bevel() -> bool
{
    if (m_context.operation_stack->refuse_gesture("Bevel")) {
        return false;
    }
    if (m_bevel.active || m_inset.active || m_loop_cut.active || m_knife.active || (m_context.transform_tool == nullptr)) {
        return false;
    }
    if (is_slide_active() || m_context.transform_tool->is_component_edit_active()) {
        return false;
    }
    Scene_view* const scene_view = get_hover_scene_view();
    Viewport_scene_view* const viewport_scene_view = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
    if (viewport_scene_view == nullptr) {
        return false;
    }
    const std::optional<glm::vec2> position = viewport_scene_view->get_position_in_viewport();
    if (!position.has_value()) {
        return false;
    }
    Bevel_state state{};
    if (!find_bevel_target(state.target, state.edges)) {
        if ((m_mesh_component_selection.get_mode() != Mesh_component_mode::face) || !m_mesh_component_selection.has_live_mode_selection()) {
            return false;
        }
        m_context.operation_stack->set_notice(fmt::format("Bevel: {}; Edge mode bevels every edge that is selected", c_no_outline));
        return true; // the key was for the bevel: consumed
    }
    state.active         = true;
    state.options        = make_bevel_options();
    state.view           = viewport_scene_view;
    m_bevel = std::move(state);
    if (!start_bevel_step()) {
        end_bevel();
        return true; // the key was for the bevel: consumed
    }

    const float visible_size = get_visible_size(*viewport_scene_view, m_bevel.step);
    m_bevel.scale = make_amount_scale("Bevel", *viewport_scene_view, position.value(), 0.0f, m_bevel.step.limit.stop, visible_size);

    // Ready for the length of the mode: the click commands out-rank the other
    // press commands of their buttons.
    m_modal_confirm_click_command.set_ready();
    m_modal_cancel_click_command.set_ready();
    m_bevel_wheel_command.set_ready();
    log_selection->info("Bevel started on '{}': {} edges", m_bevel.step.mesh->get_name(), m_bevel.edges.size());
    return true;
}

auto Mesh_component_selection_tool::run_bevel_action(const Bevel_action action) -> bool
{
    if (!m_bevel.active) {
        return false;
    }
    erhe::geometry::operation::Bevel_edges_options& options = m_bevel.options;
    switch (action) {
        case Bevel_action::cycle_offset_type: {
            options.offset_type = (options.offset_type == erhe::geometry::operation::Bevel_offset_type::offset)
                ? erhe::geometry::operation::Bevel_offset_type::width
                : erhe::geometry::operation::Bevel_offset_type::offset;
            break;
        }
        case Bevel_action::toggle_loop_slide: {
            options.loop_slide = !options.loop_slide;
            break;
        }
        case Bevel_action::toggle_shading: {
            options.shading = (options.shading == erhe::geometry::operation::Bevel_shading::smooth)
                ? erhe::geometry::operation::Bevel_shading::flat
                : erhe::geometry::operation::Bevel_shading::smooth;
            break;
        }
        case Bevel_action::toggle_corner: {
            options.corner = (options.corner == erhe::geometry::operation::Bevel_corner::round)
                ? erhe::geometry::operation::Bevel_corner::sharp
                : erhe::geometry::operation::Bevel_corner::round;
            break;
        }
        case Bevel_action::more_spread:
        case Bevel_action::less_spread: {
            const float step   = (action == Bevel_action::more_spread) ? c_bevel_spread_step : -c_bevel_spread_step;
            const float spread = std::clamp(options.spread + step, c_bevel_spread_step, c_bevel_max_spread);
            if ((spread == options.spread) || (options.corner != erhe::geometry::operation::Bevel_corner::round)) {
                return true; // no round corner: the wheel does nothing
            }
            options.spread = spread;
            break;
        }
        case Bevel_action::segments_wheel: {
            m_bevel.segments_wheel = true;
            log_selection->info("Bevel: the wheel changes the segment count ({})", options.segments);
            return true;
        }
        case Bevel_action::more_segments:
        case Bevel_action::fewer_segments: {
            set_bevel_shape(options.segments + ((action == Bevel_action::more_segments) ? 1 : -1), options.profile);
            return true;
        }
        case Bevel_action::more_profile:
        case Bevel_action::less_profile: {
            set_bevel_shape(options.segments, options.profile + ((action == Bevel_action::more_profile) ? c_bevel_profile_step : -c_bevel_profile_step));
            return true;
        }
        case Bevel_action::start:
        default: {
            return false;
        }
    }
    log_selection->info(
        "Bevel: {} (offset type {}, loop slide {}, {}, {} corners, spread {})",
        c_str(action), c_str(options.offset_type), options.loop_slide ? "on" : "off", c_str(options.shading), c_str(options.corner), options.spread
    );
    // The option changes the directions: the step is re-run from the before
    // primitive.
    if (!start_bevel_step()) {
        end_bevel();
    }
    return true;
}

auto Mesh_component_selection_tool::adjust_bevel_wheel(const float wheel_delta, const uint32_t modifier_mask) -> bool
{
    if (!m_bevel.active) {
        return false;
    }
    const bool shift = (modifier_mask & erhe::window::Key_modifier_bit_shift) != 0;
    const bool ctrl  = (modifier_mask & erhe::window::Key_modifier_bit_ctrl)  != 0;
    if (!shift && !ctrl && !m_bevel.segments_wheel) {
        return false; // the camera zooms
    }
    if (wheel_delta == 0.0f) {
        return true;
    }
    const bool up = (wheel_delta > 0.0f);
    if (ctrl) {
        return run_bevel_action(up ? Bevel_action::more_spread : Bevel_action::less_spread);
    }
    if (shift) {
        return run_bevel_action(up ? Bevel_action::more_profile : Bevel_action::less_profile);
    }
    return run_bevel_action(up ? Bevel_action::more_segments : Bevel_action::fewer_segments);
}

void Mesh_component_selection_tool::set_bevel_shape(const int segments, const float profile)
{
    if (!m_bevel.active) {
        return;
    }
    erhe::geometry::operation::Bevel_edges_options& options = m_bevel.options;
    const int   clamped_segments = std::clamp(segments, c_bevel_min_segments, c_bevel_max_segments);
    // Round to the step so repeated steps land on 0, 0.05, ... 1 exactly.
    const float clamped_profile  = std::clamp(std::round(profile / c_bevel_profile_step) * c_bevel_profile_step, 0.0f, 1.0f);
    if ((clamped_segments == options.segments) && (clamped_profile == options.profile)) {
        return;
    }
    options.segments = clamped_segments;
    options.profile  = clamped_profile;
    log_selection->info("Bevel: segments {}, profile {}", options.segments, options.profile);
    // The segment count and the profile change the topology and the
    // directions: the step is re-run from the before primitive, the amount
    // kept.
    if (!start_bevel_step()) {
        end_bevel();
    }
}

void Mesh_component_selection_tool::update_bevel_drag()
{
    if (!m_bevel.active) {
        return;
    }
    Transform_tool* const transform_tool = m_context.transform_tool;
    if ((transform_tool == nullptr) || !transform_tool->is_scalar_edit_active()) {
        // Ended elsewhere (a scene close or MCP cancel_component_edit
        // cancelled the edit), checked where the drag already runs once per
        // frame while the mode is active, like update_inset_drag().
        log_selection->info("Bevel ended: its edit is no longer active");
        end_bevel();
        return;
    }
    if (m_gesture_window.is_held) {
        return;
    }
    // The start view is dereferenced only while it is the hovered view.
    Viewport_scene_view* const view = m_bevel.view;
    if ((view == nullptr) || (get_hover_scene_view() != static_cast<Scene_view*>(view))) {
        return;
    }
    const std::optional<glm::vec2> position = view->get_position_in_viewport();
    if (!position.has_value()) {
        return;
    }
    if (m_bevel.applied && (m_bevel.last_position == position.value())) {
        return; // nothing changed since the last step
    }
    m_bevel.applied        = true;
    m_bevel.last_position  = position.value();
    m_bevel.options.amount = m_bevel.scale.get_value(position.value());
    apply_bevel_values();
}

void Mesh_component_selection_tool::confirm_bevel()
{
    if (!m_bevel.active) {
        return;
    }
    update_bevel_drag();
    if (m_bevel.active && (m_context.transform_tool != nullptr)) {
        log_selection->info("Bevel confirmed: amount {} ({})", m_bevel.options.amount, c_str(m_bevel.options.offset_type));
        m_context.transform_tool->commit_scalar_edit();
    }
    end_bevel();
}

void Mesh_component_selection_tool::cancel_bevel()
{
    if (!m_bevel.active) {
        return;
    }
    if (m_context.transform_tool != nullptr) {
        m_context.transform_tool->cancel_component_edit();
    }
    log_selection->info("Bevel cancelled");
    end_bevel();
}

void Mesh_component_selection_tool::end_bevel()
{
    // Drops the references to the mesh, its geometries and the view.
    m_bevel = Bevel_state{};
    m_bevel_wheel_command.set_inactive();
}

auto Mesh_component_selection_tool::bevel(
    const erhe::geometry::operation::Bevel_edges_options& options,
    Bevel_result&                                         result,
    std::string&                                          error
) -> bool
{
    if ((m_context.transform_tool == nullptr) || (m_context.operation_stack == nullptr)) {
        error = "Transform tool not available";
        return false;
    }
    if (is_modal_active() || m_context.transform_tool->is_component_edit_active()) {
        error = "a loop cut, inset, bevel, knife, slide or other component edit is active";
        return false;
    }
    const Mesh_component_mode mode = m_mesh_component_selection.get_mode();
    if (!is_topology_edit_mode(mode)) {
        error = "needs Point, Edge or Face mode";
        return false;
    }
    Mesh_component_target                           target;
    std::set<std::pair<GEO::index_t, GEO::index_t>> edges;
    if (!find_bevel_target(target, edges)) {
        error = (mode == Mesh_component_mode::face) && m_mesh_component_selection.has_live_mode_selection()
            ? fmt::format("{}; Edge mode bevels every edge that is selected", c_no_outline)
            : "needs a live selection of edges, of points with an edge between them, or of faces";
        return false;
    }
    erhe::geometry::operation::Bevel_edges_options clamped = options;
    clamped.overlap = erhe::geometry::operation::Bevel_overlap::clamp;
    Scalar_topology_step step;
    if (!perform_bevel(target, edges, clamped, step, result, error)) {
        return false;
    }
    if (!result.changed) {
        return true;
    }
    m_context.operation_stack->queue_applied(
        std::make_shared<Fork_geometry_operation>(
            Fork_geometry_operation::Parameters{
                .mesh            = step.mesh,
                .primitive_index = step.primitive_index,
                .before          = step.before,
                .after           = step.after,
                .description     = step.description
            }
        )
    );
    return true;
}
#pragma endregion Bevel

#pragma region Gesture window
auto Mesh_component_selection_tool::is_gesture_held() const -> bool
{
    return m_gesture_window.is_held || ((m_context.transform_tool != nullptr) && m_context.transform_tool->is_slide_held());
}

// What the window asked for in the last ImGui frame.
void Mesh_component_selection_tool::update_gesture_window()
{
    Gesture_window& window = m_gesture_window;
    if (!is_modal_active()) {
        window = Gesture_window{.options_size = window.options_size};
        return;
    }
    if (m_bevel.active && window.bevel.has_value()) {
        m_bevel.options = window.bevel.value();
        if (!window.has_new_options) {
            apply_bevel_values();
        } else if (!start_bevel_step()) {
            end_bevel();
        }
    }
    if (m_inset.active && window.inset.has_value()) {
        m_inset.options = window.inset.value();
        if (!window.has_new_options) {
            apply_inset_values();
        } else if (!start_inset_step()) {
            end_inset();
        }
    }
    if (window.slide.has_value()) {
        m_context.transform_tool->set_slide_input(window.slide.value(), window.is_held ? Slide_driver::window : Slide_driver::pointer);
    }
    if (m_loop_cut.active && window.loop_cut.has_value()) {
        m_loop_cut.typed_cuts = 0;
        m_loop_cut.smoothness = window.loop_cut->smoothness;
        set_loop_cut_cuts(window.loop_cut->cuts);
    }
    const Gesture_end end = window.end;
    window.bevel          .reset();
    window.inset          .reset();
    window.slide          .reset();
    window.loop_cut       .reset();
    window.has_new_options = false;
    window.end             = Gesture_end::none;
    if (end != Gesture_end::none) {
        static_cast<void>(run_modal_action((end == Gesture_end::commit) ? Component_modal_action::confirm : Component_modal_action::cancel));
    }
}

void Mesh_component_selection_tool::set_gesture_amount(const float amount)
{
    if (m_bevel.active) {
        erhe::geometry::operation::Bevel_edges_options options = m_gesture_window.bevel.value_or(m_bevel.options);
        options.amount         = amount;
        m_gesture_window.bevel = options;
    } else if (m_inset.active) {
        erhe::geometry::operation::Inset_faces_options options = m_gesture_window.inset.value_or(m_inset.options);
        (m_inset.depth_mode ? options.depth : options.thickness) = amount;
        m_gesture_window.inset = options;
    } else {
        Scalar_input input = m_context.transform_tool->get_slide_input();
        input.factor = amount;
        m_gesture_window.slide = input;
    }
}

// The rows of the running gesture, with the values that it has.
void Mesh_component_selection_tool::draw_gesture_options()
{
    const Component_edit_state* const edit_state = m_context.transform_tool->get_component_edit_state();
    const float                       limit      = (edit_state != nullptr) ? edit_state->limit.stop : std::numeric_limits<float>::infinity();
    if (m_bevel.active) {
        erhe::geometry::operation::Bevel_edges_options options = m_bevel.options;
        options.amount = (edit_state != nullptr) ? edit_state->value : options.amount;
        const Option_changes changes = bevel_options_imgui(options, limit, Option_keys::shown);
        if (changes.amount || changes.options) {
            options.amount = changes.amount ? options.amount : m_bevel.options.amount; // what was asked for, where a limit holds it
            m_gesture_window.bevel           = options;
            m_gesture_window.has_new_options = changes.options;
        }
        return;
    }
    if (m_inset.active) {
        erhe::geometry::operation::Inset_faces_options options = m_inset.options;
        options.thickness = (edit_state != nullptr) ? edit_state->value : options.thickness;
        const Option_changes changes = inset_options_imgui(options, limit, Option_keys::shown);
        if (changes.amount || changes.options) {
            options.thickness = changes.amount ? options.thickness : m_inset.options.thickness;
            m_gesture_window.inset           = options;
            m_gesture_window.has_new_options = changes.options;
        }
        return;
    }
    if (m_loop_cut.active) {
        Loop_cut_values values{.cuts = m_loop_cut.cuts, .smoothness = m_loop_cut.smoothness};
        bool is_changed = ImGui::SliderInt("Cuts", &values.cuts, c_loop_cut_min_cuts, c_loop_cut_max_cuts, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        option_key_imgui(Option_keys::shown, "wheel, digits");
        is_changed = ImGui::DragFloat("Smoothness", &values.smoothness, 0.01f, -c_loop_cut_smoothness_limit, c_loop_cut_smoothness_limit, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        option_key_imgui(Option_keys::shown, "Alt + wheel");
        if (is_changed) {
            m_gesture_window.loop_cut = values;
        }
        return;
    }
    Scalar_input        input   = m_context.transform_tool->get_slide_input();
    const Amount_scale& scale   = m_context.transform_tool->get_slide_scale();
    const float         least   = scale.is_active() ? scale.get_parameters().least    : 0.0f;
    const float         most    = scale.is_active() ? scale.get_parameters().greatest : 1.0f;
    float               percent = 100.0f * input.factor;
    bool is_changed = input.clamp
        ? ImGui::DragFloat("Slide", &percent, 0.25f, 100.0f * least, 100.0f * most, "%.1f %%", ImGuiSliderFlags_AlwaysClamp)
        : ImGui::DragFloat("Slide", &percent, 0.25f, 0.0f, 0.0f, "%.1f %%");
    input.factor = is_changed ? (0.01f * percent) : input.factor;
    is_changed = ImGui::Checkbox("Even", &input.even) || is_changed;
    option_key_imgui(Option_keys::shown, "E");
    is_changed = ImGui::Checkbox("Flipped", &input.flipped) || is_changed;
    option_key_imgui(Option_keys::shown, "F");
    is_changed = ImGui::Checkbox("Clamp", &input.clamp) || is_changed;
    option_key_imgui(Option_keys::shown, "C, Alt");
    if (is_changed) {
        m_gesture_window.slide = input;
    }
}

void Mesh_component_selection_tool::draw_gesture_window(const Viewport_scene_view* const viewport_scene_view)
{
    const bool is_slide = is_slide_active();
    if (!m_bevel.active && !m_inset.active && !is_slide && !m_loop_cut.active) {
        return;
    }
    // The views are compared only: one can be gone. That of a loop cut is where the pointer last found an edge.
    const Scene_view* const view_of_gesture =
        m_bevel.active ? m_bevel.view                               :
        m_inset.active ? m_inset.view                               :
        is_slide       ? m_context.transform_tool->get_slide_view() :
                         m_loop_cut_place.scene_view;
    if ((view_of_gesture == nullptr) || (view_of_gesture != viewport_scene_view)) {
        return;
    }
    const Viewport_scene_view* const view = viewport_scene_view;
    const Amount_scale* const scale         = get_amount_scale();
    const Amount_scale_state  scale_state   = get_amount_scale_state();
    const bool                is_horizontal = (scale != nullptr) && (scale->get_parameters().axis == Amount_scale_axis::horizontal);
    const float               font          = ImGui::GetFontSize();
    const float               padding       = 0.5f * font;
    const ImVec2              view_min      = ImGui::GetWindowPos();
    const ImVec2              view_max{view_min.x + ImGui::GetWindowSize().x, view_min.y + ImGui::GetWindowSize().y};
    const ImVec2              options_size{std::max(m_gesture_window.options_size.x, 20.0f * font), std::max(m_gesture_window.options_size.y, 8.0f * font)};

    // Beside the place where the edit started, so close that the way into the window changes the amount by little; where the view
    // has no room there, on the other side. Without a scale in the corner of the view.
    Amount_scale_area area{};
    ImVec2            position{view_min.x + padding, view_min.y + padding};
    if (scale != nullptr) {
        area = get_amount_scale_area(*scale, scale_state, *view);
        if (!m_gesture_window.start.has_value()) {
            m_gesture_window.start = glm::vec2{area.start.x, area.start.y};
        }
        const glm::vec2 start = m_gesture_window.start.value();
        const ImVec2    size  = is_horizontal
            ? ImVec2{std::max(area.size.x, options_size.x) + (2.0f * padding), area.size.y + options_size.y + (3.0f * padding)}
            : ImVec2{area.size.x + options_size.x + (3.0f * padding), std::max(area.size.y, options_size.y) + (2.0f * padding)};
        const float     apart = 1.25f * font;
        const auto get_beside = [apart](const float place, const float extent, const float low, const float high) -> float {
            const float after  = place + apart;
            const float before = place - apart - extent;
            const bool  is_after = ((after + extent) <= high) || ((high - place) >= (place - low));
            return is_after ? after : before;
        };
        const auto get_inside = [](const float place, const float extent, const float low, const float high) -> float {
            return std::max(low, std::min(place, high - extent));
        };
        position = is_horizontal
            ? ImVec2{get_inside(area.min.x - padding, size.x, view_min.x, view_max.x), get_beside(start.y, size.y, view_min.y, view_max.y)}
            : ImVec2{get_beside(start.x, size.x, view_min.x, view_max.x), get_inside(area.min.y - padding, size.y, view_min.y, view_max.y)};
        if (!is_gesture_held()) {
            draw_amount_scale_pointer(*scale, *view, ImVec2{position.x + padding, position.y + padding});
        }
    }
    ImGui::SetNextWindowPos(position, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{padding, padding});
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("Gesture###gesture_window", nullptr, flags)) {
        m_gesture_window.is_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        if (scale != nullptr) {
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            const ImVec2 min    = is_horizontal ? ImVec2{area.min.x, cursor.y} : ImVec2{cursor.x, area.min.y};
            ImGui::SetCursorScreenPos(min);
            ImGui::InvisibleButton("scale", area.size);
            // Over the scale the pointer goes on driving the amount, over the rest of the window it does not.
            const ImVec2 mouse         = ImGui::GetMousePos();
            const bool   is_over_scale = m_gesture_window.is_hovered && (is_horizontal ? (mouse.y < (min.y + area.size.y)) : (mouse.x < (min.x + area.size.x)));
            if (ImGui::IsItemActive() || (!is_gesture_held() && is_over_scale)) {
                const Amount_scale_parameters& parameters = scale->get_parameters();
                const float value = scale->get_value(get_amount_scale_pointer(*view, mouse));
                set_gesture_amount(std::clamp(value, parameters.least, parameters.greatest));
            }
            draw_amount_scale(*scale, scale_state, *view, min);
            if (!is_horizontal) {
                ImGui::SameLine();
            }
        } else {
            ImGui::TextUnformatted(m_loop_cut.active ? "Loop Cut" : "Slide");
        }
        ImGui::BeginGroup();
        ImGui::PushItemWidth(8.0f * font);
        draw_gesture_options();
        ImGui::PopItemWidth();
        ImGui::Spacing();
        const ImVec2 button_size{6.0f * font, 0.0f};
        if (ImGui::Button("Commit", button_size)) {
            m_gesture_window.end = Gesture_end::commit;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Enter, or a click in the view");
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", button_size)) {
            m_gesture_window.end = Gesture_end::cancel;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Esc, or a right click in the view");
        }
        ImGui::EndGroup();
        m_gesture_window.options_size = glm::vec2{ImGui::GetItemRectSize().x, ImGui::GetItemRectSize().y};
        // A click in the window takes the amount from the pointer. A loop cut goes on following it: the pointer picks the edge.
        if (m_gesture_window.is_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_loop_cut.active) {
            m_gesture_window.is_held = true;
            if (is_slide && !m_gesture_window.slide.has_value()) {
                m_gesture_window.slide = m_context.transform_tool->get_slide_input();
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}
#pragma endregion Gesture window

auto Mesh_component_selection_tool::try_ready() const -> bool
{
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    // A running slide or loop cut owns the clicks (confirm / cancel).
    if (is_modal_active()) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    if (scene_view->as_viewport_scene_view() == nullptr) {
        // The headset has no Box or Paint gesture. It selects at the press, which a hovered handle takes.
        return !scene_view->get_hover(Hover_entry::tool_slot).valid && pick(*scene_view).valid;
    }
    // In Paint gesture sub-mode the paint command handles clicks (one dab); the
    // single-click select must not also fire (it would double-select). Box mode
    // keeps single-click for a click-without-motion (Blender-like).
    if (m_gesture_mode == Component_gesture_mode::paint) {
        return false;
    }
    return pick(*scene_view).valid;
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
void Mesh_component_selection_tool::setup_xr_bindings(erhe::commands::Commands& commands, Headset_view& headset_view)
{
    erhe::xr::Headset* const    headset  = headset_view.get_headset();
    erhe::xr::Xr_actions* const xr_right = (headset != nullptr) ? headset->get_actions_right() : nullptr;
    if (xr_right == nullptr) {
        return;
    }
    commands.bind_command_to_xr_boolean_action(&m_select_command,        xr_right->trigger_click, erhe::commands::Button_trigger::Button_pressed);
    commands.bind_command_to_xr_boolean_action(&m_select_toggle_command, xr_right->a_click,       erhe::commands::Button_trigger::Button_pressed);
}
#endif

auto Mesh_component_selection_tool::on_select(const Component_click click) -> bool
{
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    const Pick_result pick_result = pick(*scene_view);
    if (!pick_result.valid) {
        return false;
    }

    Mesh_component_selection& selection = m_mesh_component_selection;

    // Plain click replaces the whole selection (single mesh); Ctrl/Shift extend
    // toggles within the picked mesh's entry and may accumulate across meshes.
    const bool extend =
        (click == Component_click::toggle) ||
        ((m_context.input_state != nullptr) && (m_context.input_state->control || m_context.input_state->shift));
    if (!extend) {
        selection.clear_all();
    }
    Mesh_component_entry& entry = selection.find_or_create_entry(
        pick_result.mesh, pick_result.primitive_index, pick_result.geometry
    );

    switch (selection.get_mode()) {
        case Mesh_component_mode::vertex: {
            if (extend) {
                entry.toggle_vertex(pick_result.vertex);
            } else {
                entry.add_vertex(pick_result.vertex);
            }
            break;
        }
        case Mesh_component_mode::corner: {
            if (extend) {
                entry.toggle_corner(pick_result.corner);
            } else {
                entry.add_corner(pick_result.corner);
            }
            break;
        }
        case Mesh_component_mode::edge: {
            if (extend) {
                entry.toggle_edge(pick_result.edge_v0, pick_result.edge_v1);
            } else {
                entry.add_edge(pick_result.edge_v0, pick_result.edge_v1);
            }
            break;
        }
        case Mesh_component_mode::face: {
            if (extend) {
                entry.toggle_facet(pick_result.facet);
            } else {
                entry.add_facet(pick_result.facet);
            }
            break;
        }
        case Mesh_component_mode::object:
        default: {
            return false;
        }
    }
    selection.flush();
    return true;
}

void Mesh_component_selection_tool::append_facet_triangles(const erhe::geometry::Geometry& geometry, const GEO::index_t facet)
{
    const GEO::Mesh&   geo_mesh     = geometry.get_mesh();
    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
    const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
    const GEO::index_t corner_count = corner_end - corner_begin;
    if (corner_count < 3) {
        return;
    }
    const uint32_t base = static_cast<uint32_t>(m_scratch_positions.size());
    for (GEO::index_t corner = corner_begin; corner < corner_end; ++corner) {
        const GEO::index_t vertex = geo_mesh.facet_corners.vertex(corner);
        m_scratch_positions.push_back(to_glm_vec3(get_pointf(geo_mesh.vertices, vertex)));
    }
    // Triangle fan from the first corner.
    for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
        m_scratch_indices.push_back(base);
        m_scratch_indices.push_back(base + i);
        m_scratch_indices.push_back(base + i + 1);
    }
}

auto Mesh_component_selection_tool::make_mark_view(const Render_context& context, const glm::vec3& camera_position) const -> Mark_view
{
    Mark_view view{.dots = make_dot_view(m_context, context)};
    view.transform.camera_position = camera_position;
    return view;
}

void Mesh_component_selection_tool::append_cut_point(const Mark_view& view, const glm::vec3& position, const float mark_size)
{
    // Moved toward the camera by its radius: a preview point is on a surface or an edge.
    view.dots.append(position + (mark_size * (view.transform.camera_position - position)), mark_size * glm::distance(view.transform.camera_position, position), m_scratch_dots);
}

void Mesh_component_selection_tool::append_mark(const Mark_view& view, const glm::vec3& position, const glm::vec3& normal, const float radius, const Corner_mark_facing facing)
{
    // A facet facing away keeps hiding the disc.
    const glm::vec3 to_camera = view.transform.camera_position - position;
    if ((facing == Corner_mark_facing::front) && !(glm::dot(normal, to_camera) > 0.0f)) {
        return;
    }
    const float lift = get_surface_lift(to_camera, normal, radius);
    view.dots.append(position + (lift * to_camera), (1.0f - lift) * radius, m_scratch_dots);
}

void Mesh_component_selection_tool::append_vertex_mark(const Mark_view& view, const erhe::geometry::Geometry& geometry, const GEO::index_t vertex, const float scale)
{
    // Lifted off the facet that faces the camera most.
    const GEO::Mesh& geo_mesh  = geometry.get_mesh();
    const glm::vec3  position  = glm::vec3{view.transform.world_from_node * glm::vec4{to_glm_vec3(get_pointf(geo_mesh.vertices, vertex)), 1.0f}};
    const glm::vec3  to_camera = view.transform.camera_position - position;
    glm::vec3        normal     {0.0f};
    float            best_cosine{std::numeric_limits<float>::lowest()};
    if (geometry.has_connectivity()) {
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            const glm::vec3 area   = view.transform.normal_from_node * to_glm_vec3(mesh_facet_normalf(geo_mesh, geometry.get_corner_facet(corner)));
            const float     length = glm::length(area);
            const float     cosine = (length > 0.0f) ? (glm::dot(area, to_camera) / length) : 0.0f;
            if ((length > 0.0f) && (cosine > best_cosine)) {
                best_cosine = cosine;
                normal      = area / length;
            }
        }
    }
    append_mark(view, position, normal, scale * view.transform.mark_size * glm::distance(view.transform.camera_position, position), Corner_mark_facing::any);
}

void Mesh_component_selection_tool::append_corner_mark(
    const Mark_view&         view,
    const GEO::Mesh&         geo_mesh,
    const GEO::index_t       facet,
    const GEO::index_t       corner,
    const float              scale,
    const Corner_mark_facing facing
)
{
    const Corner_mark mark = make_corner_mark(geo_mesh, facet, corner, view.transform);
    append_mark(view, mark.position, mark.normal, scale * mark.radius, facing);
}

void Mesh_component_selection_tool::append_group_mark(
    const Mark_view&                  view,
    const GEO::Mesh&                  geo_mesh,
    const erhe::geometry::Weld_state& weld_state,
    const std::size_t                 group,
    const float                       scale,
    const Corner_mark_facing          facing
)
{
    const Corner_mark mark = make_group_mark(geo_mesh, weld_state, weld_state.groups[group], view.transform);
    append_mark(view, mark.position, mark.normal, scale * mark.radius, facing);
}

namespace {

[[nodiscard]] auto is_group_selected(const erhe::geometry::Weld_state& weld_state, const std::size_t group, const Component_set<GEO::index_t>& selected) -> bool
{
    const std::vector<GEO::index_t>::const_iterator first = weld_state.corners.begin() + static_cast<std::ptrdiff_t>(weld_state.groups[group].first);
    return std::all_of(first, first + static_cast<std::ptrdiff_t>(weld_state.groups[group].count), [&selected](const GEO::index_t corner) { return selected.contains(corner); });
}

} // anonymous namespace

void Mesh_component_selection_tool::append_unselected_marks(
    const Mark_view&                         view,
    const GEO::Mesh&                         geo_mesh,
    const erhe::geometry::Weld_state&        weld_state,
    const Component_set<GEO::index_t>* const selected
)
{
    for (std::size_t group = 0, end = weld_state.groups.size(); group < end; ++group) {
        if ((selected == nullptr) || !is_group_selected(weld_state, group, *selected)) {
            append_group_mark(view, geo_mesh, weld_state, group, c_unselected_corner_scale, Corner_mark_facing::front);
        }
    }
}

void Mesh_component_selection_tool::append_unselected_marks_of_facet(
    const Mark_view&                         view,
    const erhe::geometry::Geometry&          geometry,
    const erhe::geometry::Weld_state&        weld_state,
    const GEO::index_t                       facet,
    const Component_set<GEO::index_t>* const selected
)
{
    if (!geometry.has_connectivity()) {
        return;
    }
    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    for (const GEO::index_t facet_corner : geo_mesh.facets.corners(facet)) {
        for (const GEO::index_t corner : geometry.get_vertex_corners(geo_mesh.facet_corners.vertex(facet_corner))) {
            const std::size_t group    = weld_state.corner_groups[corner];
            const bool        is_first = weld_state.corners[weld_state.groups[group].first] == corner;
            if (is_first && ((selected == nullptr) || !is_group_selected(weld_state, group, *selected))) {
                append_group_mark(view, geo_mesh, weld_state, group, c_unselected_corner_scale, Corner_mark_facing::front);
            }
        }
    }
}

void Mesh_component_selection_tool::append_selected_marks(
    const Mark_view&                   view,
    const GEO::Mesh&                   geo_mesh,
    const erhe::geometry::Weld_state&  weld_state,
    const Component_set<GEO::index_t>& selected
)
{
    for (const GEO::index_t corner : selected) {
        const std::size_t group = weld_state.corner_groups[corner];
        if (!is_group_selected(weld_state, group, selected)) {
            append_corner_mark(view, geo_mesh, find_corner_facet(geo_mesh, corner), corner, 1.0f, Corner_mark_facing::any);
        } else if (weld_state.corners[weld_state.groups[group].first] == corner) {
            append_group_mark(view, geo_mesh, weld_state, group, 1.0f, Corner_mark_facing::any);
        }
    }
}

void Mesh_component_selection_tool::begin_surface_lines()
{
    m_scratch_lines.clear();
    m_scratch_face_normals_a.clear();
    m_scratch_face_normals_b.clear();
    m_scratch_signs_a.clear();
}

void Mesh_component_selection_tool::append_surface_line(
    const erhe::geometry::Geometry& geometry,
    const glm::mat4&                world_from_node,
    const glm::mat3&                normal_matrix,
    const GEO::index_t              v0,
    const GEO::index_t              v1
)
{
    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    m_scratch_lines.push_back(erhe::renderer::Line{to_glm_vec3(get_pointf(geo_mesh.vertices, v0)), to_glm_vec3(get_pointf(geo_mesh.vertices, v1))});
    const Edge_surface_frame frame = compute_edge_surface_frame(geometry, world_from_node, normal_matrix, v0, v1);
    m_scratch_face_normals_a.push_back(frame.normal_a);
    m_scratch_face_normals_b.push_back(frame.normal_b);
    m_scratch_signs_a.push_back(frame.sign_a);
}

void Mesh_component_selection_tool::submit_surface_lines(erhe::renderer::Primitive_renderer& line_renderer, const glm::mat4& world_from_node, const glm::vec4& color, const float thickness)
{
    if (m_scratch_lines.empty()) {
        return;
    }
    line_renderer.set_thickness(thickness);
    line_renderer.add_surface_lines(
        world_from_node, color,
        std::span<const erhe::renderer::Line>{m_scratch_lines},
        std::span<const glm::vec3>{m_scratch_face_normals_a},
        std::span<const glm::vec3>{m_scratch_face_normals_b},
        std::span<const float>{m_scratch_signs_a}
    );
}

void Mesh_component_selection_tool::draw_hard_edges(
    erhe::renderer::Primitive_renderer& line_renderer,
    const erhe::scene::Mesh&            mesh,
    const erhe::geometry::Geometry&     geometry,
    const std::size_t                   primitive_index,
    const Mesh_component_entry* const   entry,
    std::size_t&                        budget
)
{
    const std::vector<GEO::index_t>&    all_hard_edges = get_weld_state(mesh, primitive_index).hard_edges;
    const std::span<const GEO::index_t> hard_edges     = (all_hard_edges.size() <= budget)
        ? std::span<const GEO::index_t>{all_hard_edges}
        : get_hard_edge_choice(geometry, all_hard_edges, entry, budget);
    if (hard_edges.empty()) {
        return;
    }
    budget -= hard_edges.size();
    const Mesh_component_style& style           = m_context.editor_settings->mesh_component_style;
    const glm::mat4             world_from_node = mesh.world_from_node();
    const glm::mat3             normal_matrix   = glm::transpose(glm::inverse(glm::mat3(world_from_node)));
    const GEO::Mesh&            geo_mesh        = geometry.get_mesh();
    begin_surface_lines();
    for (const GEO::index_t edge : hard_edges) {
        append_surface_line(geometry, world_from_node, normal_matrix, geo_mesh.edges.vertex(edge, 0), geo_mesh.edges.vertex(edge, 1));
    }
    submit_surface_lines(line_renderer, world_from_node, style.hard_edge_color, style.edge_thickness - c_hard_edge_extra_thickness);
}

auto Mesh_component_selection_tool::get_hard_edge_choice(
    const erhe::geometry::Geometry&  geometry,
    const std::vector<GEO::index_t>& hard_edges,
    const Mesh_component_entry*      entry,
    const std::size_t                budget
) -> std::span<const GEO::index_t>
{
    if (budget == 0) {
        return {};
    }
    for (const Hard_edge_choice& choice : m_hard_edge_choices) {
        if ((choice.geometry == &geometry) && (choice.budget == budget)) {
            return choice.edges;
        }
    }
    Hard_edge_choice& choice = m_hard_edge_choices.emplace_back(Hard_edge_choice{.geometry = &geometry, .budget = budget});
    const GEO::Mesh&  mesh   = geometry.get_mesh();
    m_edge_marks.assign(mesh.edges.nb(), 0);
    for (const GEO::index_t edge : hard_edges) {
        m_edge_marks[edge] = 1;
    }
    const auto take = [&](const GEO::index_t edge) {
        if ((edge != GEO::NO_EDGE) && (m_edge_marks[edge] != 0) && (choice.edges.size() < budget)) {
            m_edge_marks[edge] = 0;
            choice.edges.push_back(edge);
        }
    };
    GEO::index_t seed = 0;
    if (entry != nullptr) {
        for (const Mesh_edge_key& key : entry->edges) {
            take(geometry.get_edge(key.first, key.second));
        }
        seed = entry->vertices.empty() ? seed : *entry->vertices.begin();
    }
    m_vertex_walk.run(geometry, m_frame_overlay.get_focus_vertex(geometry).value_or(seed), [&](const GEO::index_t vertex) {
        for (const GEO::index_t edge : geometry.get_vertex_edges(vertex)) {
            take(edge);
        }
        return (choice.edges.size() < budget) ? Walk_step::proceed : Walk_step::stop;
    });
    return choice.edges;
}

auto Mesh_component_selection_tool::get_weld_state(const erhe::scene::Mesh& mesh, const std::size_t primitive_index) -> const erhe::geometry::Weld_state&
{
    return m_weld_states.get(mesh, primitive_index);
}

void Mesh_component_selection_tool::tool_render(const Render_context& context)
{
    // Null for previews, and for the headset, whose render phase runs beside the ImGui windows that change the lists.
    if (context.viewport_scene_view != nullptr) {
        render_components(context);
    }
}

void Mesh_component_selection_tool::render_components(const Render_context& context)
{
    const Mesh_component_mode mode           = m_mesh_component_selection.get_mode();
    const bool                component_mode = is_mesh_component_mode(mode);
    const bool                external_hover = is_mesh_component_mode(m_external_hover.mode);
    if (!component_mode && !external_hover) {
        return;
    }

    // stencil_reference must be non-zero: the debug pipeline's stencil test is
    // function=greater against the (zero-cleared) stencil buffer, so reference 0
    // would reject every fragment. 2 matches the other debug tools (Paint/Hover).
    // Below every line: a translucent fill drawn over one would tint it.
    erhe::renderer::Primitive_renderer fill_renderer     = context.get({erhe::graphics::Primitive_type::triangle, 1, true, false});
    // The point and corner marks: over the edges that meet at them (2), under the frame vectors (4).
    erhe::renderer::Primitive_renderer mark_renderer     = context.get({erhe::graphics::Primitive_type::line,     3, true, false});
    // TEMP: draw_hidden set to false to isolate rendering issues in the
    // surface-aligned edge "tent" (the hidden/xray pass otherwise overlays the
    // visible pass). Restore to true once the tent is verified.
    erhe::renderer::Primitive_renderer line_renderer     = context.get({erhe::graphics::Primitive_type::line,     2, true, false});

    // Editor-global visual style (Editor_settings_config.mesh_component_style,
    // edited in the Settings window), shared by all scene views.
    const Mesh_component_style& style = context.app_context.editor_settings->mesh_component_style;

    // Surface-line depth bias is a single global on the debug renderer (it is
    // written to the view UBO when the line bucket flushes, after all tools have
    // queued). Push the per-viewport config value here so the selected-edge
    // "tent" lines bias correctly for this view.
    if (m_context.debug_renderer != nullptr) {
        m_context.debug_renderer->set_line_bias_margin(style.edge_depth_bias);
    }

    // Camera basis for billboarded vertex handles.
    glm::vec3       camera_position{0.0f};
    const erhe::scene::Node* camera_node = context.get_camera_node();
    if (camera_node != nullptr) {
        const glm::mat4 world_from_camera = camera_node->world_from_node();
        camera_position = glm::vec3{world_from_camera[3]};
    }

    // The pointer hover, only in the view the pointer is over: get_hover_scene_view() is null once it leaves every
    // viewport. A loop cut or knife draws its own preview instead.
    Pick_result hover = (component_mode && !m_loop_cut.active && !m_knife.active && (get_hover_scene_view() == &context.scene_view))
        ? pick(context.scene_view)
        : Pick_result{};

    // A swapped geometry reaches the hover with the next pick, which announces nothing.
    if (m_hover_is_behind && (get_hover_scene_view() == &context.scene_view)) {
        update_hovered_component();
    }

    // No point or corner mark is in the way of an edit that is held, by a pointer or a script.
    const bool shows_marks        = !m_context.transform_tool->is_component_edit_active();
    const bool shows_corner_marks = shows_marks && (mode == Mesh_component_mode::corner);

    // Corner mode marks: unselected ones for the meshes with a selection and the hovered mesh.
    Mark_view   mark_view            = make_mark_view(context, camera_position);
    std::size_t unselected_budget    = c_max_unselected_corners;
    bool        hover_mesh_marked    = false;
    const bool  shows_hard_edges     = (mode == Mesh_component_mode::corner) || (mode == Mesh_component_mode::edge);
    std::size_t hard_edge_budget     = c_max_hard_edges;
    bool        hover_mesh_has_entry = false;

    // Render every live entry (multi-mesh). is_live() guarantees the mesh is in
    // the scene and the primitive still carries the exact Geometry the indices
    // address, so a geometry swap (dormant entry) or a scene removal (mesh out of
    // scene) draws nothing - no stale ghost, no poll needed.
    m_mesh_component_selection.prune();
    for (const Mesh_component_entry& entry : m_mesh_component_selection.get_entries()) {
        if (!component_mode) {
            break;
        }
        if (!m_mesh_component_selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        const erhe::scene::Node*                        node     = mesh.get();

        const glm::mat4  world_from_node = node->world_from_node();
        const glm::mat3  normal_matrix   = glm::transpose(glm::inverse(glm::mat3(world_from_node)));
        const GEO::Mesh& geo_mesh        = geometry->get_mesh();
        const bool       is_hovered      = (mesh == hover.mesh) && (geometry == hover.geometry) && (entry.primitive_index == hover.primitive_index);
        hover_mesh_has_entry = hover_mesh_has_entry || is_hovered;

        // Faces.
        m_scratch_positions.clear();
        m_scratch_indices.clear();
        for (const GEO::index_t facet : entry.facets) {
            append_facet_triangles(*geometry, facet);
        }
        if (!m_scratch_indices.empty()) {
            fill_renderer.add_triangles(world_from_node, style.face_color, m_scratch_positions, m_scratch_indices);
        }

        // Below the creases and the selected edges, which keep a rim of its color.
        if (shows_hard_edges) {
            draw_hard_edges(line_renderer, *mesh, *geometry, entry.primitive_index, &entry, hard_edge_budget);
        }

        // Crease sharpness overlay (doc/erhe/subdivision_crease_edges.md): every
        // edge carrying an edge_sharpness value is drawn colored by a viridis
        // gradient mapped over the min..max of the present finite values
        // (values are unclamped floats; infinity renders at the top of the
        // range). Drawn before the selected edges so selection stays on top.
        {
            const erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
            float crease_min = std::numeric_limits<float>::max();
            float crease_max = std::numeric_limits<float>::lowest();
            bool  any_crease = false;
            for (GEO::index_t edge = 0, end = geo_mesh.edges.nb(); edge < end; ++edge) {
                const std::optional<float> sharpness = attributes.edge_sharpness.try_get(edge);
                if (!sharpness.has_value()) {
                    continue;
                }
                any_crease = true;
                if (!std::isinf(sharpness.value())) {
                    crease_min = std::min(crease_min, sharpness.value());
                    crease_max = std::max(crease_max, sharpness.value());
                }
            }
            if (any_crease) {
                const bool  has_range = crease_max > crease_min;
                line_renderer.set_thickness(style.edge_thickness);
                for (GEO::index_t edge = 0, end = geo_mesh.edges.nb(); edge < end; ++edge) {
                    const std::optional<float> sharpness = attributes.edge_sharpness.try_get(edge);
                    if (!sharpness.has_value()) {
                        continue;
                    }
                    const float t = std::isinf(sharpness.value())
                        ? 1.0f
                        : (has_range ? std::clamp((sharpness.value() - crease_min) / (crease_max - crease_min), 0.0f, 1.0f) : 1.0f);
                    const glm::vec4 color{gradient::viridis.get(t), 1.0f};
                    const GEO::index_t v0 = geo_mesh.edges.vertex(edge, 0);
                    const GEO::index_t v1 = geo_mesh.edges.vertex(edge, 1);
                    const erhe::renderer::Line line{
                        to_glm_vec3(get_pointf(geo_mesh.vertices, v0)),
                        to_glm_vec3(get_pointf(geo_mesh.vertices, v1))
                    };
                    const Edge_surface_frame frame = compute_edge_surface_frame(*geometry, world_from_node, normal_matrix, v0, v1);
                    line_renderer.add_surface_lines(
                        world_from_node, color,
                        std::span<const erhe::renderer::Line>{&line, 1},
                        std::span<const glm::vec3>{&frame.normal_a, 1},
                        std::span<const glm::vec3>{&frame.normal_b, 1},
                        std::span<const float>{&frame.sign_a, 1}
                    );
                }
            }
        }

        // Edges. Each carries its two adjacent face normals (plus an interior-
        // tangent sign) so the compute line shader makes each side of the
        // wide-line ribbon coplanar with its face (the two-face "tent"),
        // eliminating z-fight with both faces.
        begin_surface_lines();
        for (const Mesh_edge_key& edge : entry.edges) {
            append_surface_line(*geometry, world_from_node, normal_matrix, edge.first, edge.second);
        }
        submit_surface_lines(line_renderer, world_from_node, style.edge_color, style.edge_thickness);

        // Corner mode draws its corners in place of the vertices.
        if (mode == Mesh_component_mode::corner) {
            if (!shows_marks) {
                continue;
            }
            mark_view.transform = Corner_mark_transform{world_from_node, camera_position, style.mark_size};
            const erhe::geometry::Weld_state& weld_state   = get_weld_state(*mesh, entry.primitive_index);
            const std::size_t                 corner_count = geo_mesh.facet_corners.nb();
            if (corner_count <= unselected_budget) {
                unselected_budget -= corner_count;
                m_scratch_dots.clear();
                append_unselected_marks(mark_view, geo_mesh, weld_state, &entry.corners);
                mark_renderer.add_dots(style.corner_color, m_scratch_dots);
                hover_mesh_marked = hover_mesh_marked || is_hovered;
            }
            m_scratch_dots.clear();
            append_selected_marks(mark_view, geo_mesh, weld_state, entry.corners);
            mark_renderer.add_dots(style.vertex_color, m_scratch_dots);
            continue;
        }

        if (shows_marks) {
            mark_view.transform = Corner_mark_transform{world_from_node, camera_position, style.mark_size};
            m_scratch_dots.clear();
            for (const GEO::index_t vertex : entry.vertices) {
                append_vertex_mark(mark_view, *geometry, vertex, 1.0f);
            }
            mark_renderer.add_dots(style.vertex_color, m_scratch_dots);
        }
    }

    if (shows_hard_edges && hover.valid && !hover_mesh_has_entry) {
        draw_hard_edges(line_renderer, *hover.mesh, *hover.geometry, hover.primitive_index, nullptr, hard_edge_budget);
    }

    if (component_mode) {
        m_frame_overlay.render(context, make_frame_overlay_view(context.scene_view));
    }

    // The unselected corners of a hovered mesh without them: all, or on a large mesh those of the hovered face's points.
    if (shows_corner_marks && hover.valid && !hover_mesh_marked) {
        const Mesh_component_entry* const        entry    = m_mesh_component_selection.find_entry(hover.mesh, hover.primitive_index, hover.geometry);
        const Component_set<GEO::index_t>* const selected = (entry != nullptr) ? &entry->corners : nullptr;
        const GEO::Mesh&                         geo_mesh = hover.geometry->get_mesh();
        const erhe::geometry::Weld_state&        weld_state = get_weld_state(*hover.mesh, hover.primitive_index);
        mark_view.transform = Corner_mark_transform{hover.mesh->world_from_node(), camera_position, style.mark_size};
        m_scratch_dots.clear();
        if (geo_mesh.facet_corners.nb() <= unselected_budget) {
            append_unselected_marks(mark_view, geo_mesh, weld_state, selected);
        } else {
            append_unselected_marks_of_facet(mark_view, *hover.geometry, weld_state, hover.facet, selected);
        }
        mark_renderer.add_dots(style.corner_color, m_scratch_dots);
    }

    // Hover highlight for the component under the pointer. The pointer hover
    // wins; otherwise the external hover (a Geometry Spreadsheet row) is
    // drawn, in its own component kind.
    Mesh_component_mode hover_mode = mode;
    if (!hover.valid && external_hover) {
        hover      = resolve_external_hover();
        hover_mode = m_external_hover.mode;
    }
    if (hover.valid && !m_context.mesh_frame_tip_tool->is_dragging() && !m_context.mesh_frame_gizmo_tool->is_dragging()) {
        const erhe::scene::Node* hover_node = hover.mesh.get();
        if (hover_node != nullptr) {
            const glm::mat4  world_from_node = hover_node->world_from_node();
            const GEO::Mesh& geo_mesh        = hover.geometry->get_mesh();
            switch (hover_mode) {
                case Mesh_component_mode::face: {
                    m_scratch_positions.clear();
                    m_scratch_indices.clear();
                    append_facet_triangles(*hover.geometry, hover.facet);
                    if (!m_scratch_indices.empty()) {
                        fill_renderer.add_triangles(world_from_node, style.hover_color, m_scratch_positions, m_scratch_indices);
                    }
                    break;
                }
                case Mesh_component_mode::edge: {
                    const glm::vec3 p0 = to_glm_vec3(get_pointf(geo_mesh.vertices, hover.edge_v0));
                    const glm::vec3 p1 = to_glm_vec3(get_pointf(geo_mesh.vertices, hover.edge_v1));
                    const glm::mat3 normal_matrix = glm::transpose(glm::inverse(glm::mat3(world_from_node)));
                    m_scratch_lines.clear();
                    m_scratch_normals.clear();
                    m_scratch_lines.push_back(erhe::renderer::Line{p0, p1});
                    m_scratch_normals.push_back(edge_world_normal(*hover.geometry, normal_matrix, hover.edge_v0, hover.edge_v1));
                    line_renderer.set_thickness(style.edge_thickness - 1.0f); // 1px thicker (negative = screen-space, so more negative = thicker)
                    line_renderer.add_lines(
                        world_from_node, style.hover_color,
                        std::span<const erhe::renderer::Line>{m_scratch_lines},
                        std::span<const glm::vec3>{m_scratch_normals}
                    );
                    break;
                }
                case Mesh_component_mode::corner: {
                    if (shows_marks) {
                        mark_view.transform = Corner_mark_transform{world_from_node, camera_position, style.mark_size};
                        m_scratch_dots.clear();
                        append_corner_mark(mark_view, geo_mesh, find_corner_facet(geo_mesh, hover.corner), hover.corner, c_hovered_mark_scale, Corner_mark_facing::any);
                        mark_renderer.add_dots(style.hover_color, m_scratch_dots);
                    }
                    break;
                }
                case Mesh_component_mode::vertex: {
                    if (shows_marks) {
                        mark_view.transform = Corner_mark_transform{world_from_node, camera_position, style.mark_size};
                        m_scratch_dots.clear();
                        append_vertex_mark(mark_view, *hover.geometry, hover.vertex, c_hovered_mark_scale);
                        mark_renderer.add_dots(style.hover_color, m_scratch_dots);
                    }
                    break;
                }
                case Mesh_component_mode::object:
                default: {
                    break;
                }
            }
        }
    }

    // Loop select preview: what an Alt / Ctrl+Alt click would select,
    // computed by update_loop_preview() on change; drawn only in the view it
    // was picked in and only while its target is live.
    if (component_mode && m_loop_preview.valid && (m_loop_preview.scene_view == &context.scene_view)) {
        const std::shared_ptr<erhe::scene::Mesh>        preview_mesh     = m_loop_preview.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> preview_geometry = m_loop_preview.geometry.lock();
        if (m_mesh_component_selection.is_live(preview_mesh, m_loop_preview.primitive_index, preview_geometry)) {
            const glm::mat4  world_from_node = preview_mesh->world_from_node();
            const GEO::Mesh& geo_mesh        = preview_geometry->get_mesh();
            if (m_loop_preview.kind == Loop_kind::face_loop) {
                m_scratch_positions.clear();
                m_scratch_indices.clear();
                for (const GEO::index_t facet : m_loop_preview_elements) {
                    append_facet_triangles(*preview_geometry, facet);
                }
                if (!m_scratch_indices.empty()) {
                    fill_renderer.add_triangles(world_from_node, style.hover_color, m_scratch_positions, m_scratch_indices);
                }
            } else {
                const glm::mat3 normal_matrix = glm::transpose(glm::inverse(glm::mat3(world_from_node)));
                m_scratch_lines.clear();
                m_scratch_normals.clear();
                for (const GEO::index_t edge : m_loop_preview_elements) {
                    const GEO::index_t v0 = geo_mesh.edges.vertex(edge, 0);
                    const GEO::index_t v1 = geo_mesh.edges.vertex(edge, 1);
                    m_scratch_lines.push_back(
                        erhe::renderer::Line{
                            to_glm_vec3(get_pointf(geo_mesh.vertices, v0)),
                            to_glm_vec3(get_pointf(geo_mesh.vertices, v1))
                        }
                    );
                    m_scratch_normals.push_back(edge_world_normal(*preview_geometry, normal_matrix, v0, v1));
                }
                if (!m_scratch_lines.empty()) {
                    line_renderer.set_thickness(style.edge_thickness - 1.0f);
                    line_renderer.add_lines(
                        world_from_node, style.hover_color,
                        std::span<const erhe::renderer::Line>{m_scratch_lines},
                        std::span<const glm::vec3>{m_scratch_normals}
                    );
                }
            }
        }
    }

    // Loop cut preview: the cut segments and cut points of the ring under the
    // pointer, computed by update_loop_cut_preview() on change; drawn only in
    // the view it was picked in and only while its target is live.
    if (component_mode && m_loop_cut.active && m_loop_cut_preview.valid && (m_loop_cut_preview.scene_view == &context.scene_view)) {
        const std::shared_ptr<erhe::scene::Mesh>        preview_mesh     = m_loop_cut_preview.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> preview_geometry = m_loop_cut_preview.geometry.lock();
        if (m_mesh_component_selection.is_live(preview_mesh, m_loop_cut_preview.primitive_index, preview_geometry)) {
            const glm::mat4 world_from_node = preview_mesh->world_from_node();
            const glm::mat3 normal_matrix   = glm::transpose(glm::inverse(glm::mat3(world_from_node)));
            m_scratch_normals.clear();
            for (const glm::vec3& normal : m_loop_cut_line_normals) {
                const glm::vec3 world  = normal_matrix * normal;
                const float     length = glm::length(world);
                m_scratch_normals.push_back((length > 1e-6f) ? (world / length) : glm::vec3{0.0f});
            }
            if (!m_loop_cut_lines.empty()) {
                line_renderer.set_thickness(style.edge_thickness - 1.0f);
                line_renderer.add_lines(
                    world_from_node, style.hover_color,
                    std::span<const erhe::renderer::Line>{m_loop_cut_lines},
                    std::span<const glm::vec3>{m_scratch_normals}
                );
            }
            m_scratch_dots.clear();
            for (const glm::vec3& point_local : m_loop_cut_points) {
                append_cut_point(mark_view, glm::vec3{world_from_node * glm::vec4{point_local, 1.0f}}, style.mark_size);
            }
            mark_renderer.add_dots(style.hover_color, m_scratch_dots);
        }
    }

    // Knife preview: the pending cut edges, the rubber band from the last
    // point to the point under the pointer and the cut points, in world
    // space, computed by update_knife_preview() on change; drawn only in the
    // view it was computed in.
    if (component_mode && m_knife.active && (m_knife_preview_view == &context.scene_view)) {
        if (!m_knife_lines.empty()) {
            line_renderer.set_thickness(style.edge_thickness - 1.0f);
            line_renderer.add_lines(glm::mat4{1.0f}, style.hover_color, m_knife_lines);
        }
        m_scratch_dots.clear();
        for (const glm::vec3& point_world : m_knife_points) {
            append_cut_point(mark_view, point_world, style.mark_size);
        }
        mark_renderer.add_dots(style.hover_color, m_scratch_dots);
    }
}

void Mesh_component_selection_tool::set_external_hover(
    const std::shared_ptr<erhe::scene::Mesh>&        mesh,
    const std::shared_ptr<erhe::geometry::Geometry>& geometry,
    const Mesh_component_mode                        mode,
    const GEO::index_t                               element,
    const GEO::index_t                               edge_v0,
    const GEO::index_t                               edge_v1
)
{
    m_external_hover = External_hover{
        .mesh     = mesh,
        .geometry = geometry,
        .mode     = mode,
        .element  = element,
        .edge_v0  = edge_v0,
        .edge_v1  = edge_v1
    };
}

auto Mesh_component_selection_tool::get_hovered_content_position() const -> std::optional<glm::vec3>
{
    Scene_view* const scene_view = get_last_hover_scene_view();
    if (scene_view == nullptr) {
        return std::nullopt;
    }
    const Hover_entry& content = scene_view->get_hover(Hover_entry::content_slot);
    if (!content.valid || !content.position.has_value()) {
        return std::nullopt;
    }
    return content.position.value();
}

void Mesh_component_selection_tool::clear_external_hover()
{
    m_external_hover = External_hover{};
}

auto Mesh_component_selection_tool::resolve_external_hover() const -> Pick_result
{
    Pick_result result{};
    const std::shared_ptr<erhe::scene::Mesh>        mesh     = m_external_hover.mesh.lock();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = m_external_hover.geometry.lock();
    if (!mesh || !geometry || (mesh->get_item_host() == nullptr)) {
        return result;
    }
    const GEO::Mesh& geo_mesh = geometry->get_mesh();
    switch (m_external_hover.mode) {
        case Mesh_component_mode::vertex: {
            if (m_external_hover.element >= geo_mesh.vertices.nb()) {
                return result;
            }
            result.vertex = m_external_hover.element;
            break;
        }
        case Mesh_component_mode::corner: {
            if (m_external_hover.element >= geo_mesh.facet_corners.nb()) {
                return result;
            }
            result.corner = m_external_hover.element;
            break;
        }
        case Mesh_component_mode::face: {
            if (m_external_hover.element >= geo_mesh.facets.nb()) {
                return result;
            }
            result.facet = m_external_hover.element;
            break;
        }
        case Mesh_component_mode::edge: {
            if ((m_external_hover.edge_v0 >= geo_mesh.vertices.nb()) || (m_external_hover.edge_v1 >= geo_mesh.vertices.nb())) {
                return result;
            }
            result.edge_v0 = m_external_hover.edge_v0;
            result.edge_v1 = m_external_hover.edge_v1;
            break;
        }
        default: {
            return result;
        }
    }
    result.valid    = true;
    result.mesh     = mesh;
    result.geometry = geometry;
    return result;
}

void Mesh_component_selection_tool::viewport_toolbar()
{
    ImGui::PushID("Mesh_component_selection_tool::viewport_toolbar");
    // One mode for the whole frame: a click takes effect in the next one.
    const Mesh_component_mode mode = m_mesh_component_selection.get_mode();
    mode_toolbar();
    if (is_mesh_component_mode(mode)) {
        ImGui::Separator();
        weld_toolbar();
        gesture_toolbar();
        edit_mode_toolbar();
        transform_toolbar();
        ImGui::Separator();
        select_menu();
        if (is_frame_transform_mode(get_component_transform_mode(m_context))) {
            vectors_menu(); // the other modes show no vectors
        }
        if (mode == Mesh_component_mode::edge) {
            crease_menu();
        }
        ImGui::Separator();
    }
    ImGui::PopID();
}

void Mesh_component_selection_tool::mode_toolbar()
{
    Mesh_component_selection& selection = m_mesh_component_selection;

    class Mode_button
    {
    public:
        Mesh_component_mode mode;
        const char*         tooltip;
    };
    static constexpr Mode_button mode_buttons[] = {
        {Mesh_component_mode::object, "Object mode: select whole objects"},
        {Mesh_component_mode::vertex, "Point mode: select mesh points\nCtrl+click: expand the selection to every point it touches, or shrink it to the points it surrounds"},
        {Mesh_component_mode::corner, "Corner mode: select face corners, each with its own normal; the face under the pointer tells the corners of one point apart\nCtrl+click: keep only the corners the selection surrounds"},
        {Mesh_component_mode::edge,   "Edge mode: select mesh edges\nCtrl+click: expand the selection to every edge it touches, or shrink it to the edges it surrounds"},
        {Mesh_component_mode::face,   "Face mode: select mesh faces\nCtrl+click: expand the selection to every face it touches"},
        {Mesh_component_mode::bone,   "Bone mode: select skeleton bones"}
    };
    const Mesh_component_mode active_mode = selection.get_mode();
    for (const Mode_button& button : mode_buttons) {
        const erhe::imgui::Flow_item flow_item{c_str(button.mode)};
        const erhe::imgui::Item_mode item_mode = (button.mode == active_mode) ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
        if (erhe::imgui::make_button(c_str(button.mode), item_mode)) {
            // Blender's Ctrl+click on a mode button.
            selection.set_mode(button.mode, ImGui::GetIO().KeyCtrl ? Mode_conversion::expand : Mode_conversion::flush);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", button.tooltip);
        }
    }
}

void Mesh_component_selection_tool::weld_toolbar()
{
    using erhe::geometry::Weld_action;
    const Mesh_component_mode    mode      = m_mesh_component_selection.get_mode();
    const erhe::imgui::Item_mode item_mode = can_edit_selected_normals(m_context) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    for (const Weld_action action : {Weld_action::weld, Weld_action::unweld}) {
        const erhe::imgui::Flow_item flow_item{(action == Weld_action::weld) ? "weld" : "unweld"};
        if (erhe::imgui::make_button((action == Weld_action::weld) ? "Weld" : "Unweld", item_mode)) {
            m_context.operations->weld_normals(action);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", get_normal_weld_tooltip(action, mode));
        }
    }
}

void Mesh_component_selection_tool::gesture_toolbar()
{
    const erhe::imgui::Flow_item flow_item{"gesture_toolbar"};
    // Gesture sub-mode (Click / Box / Paint). Box and Paint select the
    // components in a screen region: the id-buffer scan in Face mode, the CPU
    // projection in the other modes. The B / C hotkeys switch to Box / Paint as a shortcut for this combo.
    int               gesture_index   = static_cast<int>(m_gesture_mode);
    const char* const gesture_items[] = {"Click", "Box", "Paint"};
    if (erhe::imgui::combo_fit_width("##mesh_component_gesture", &gesture_index, gesture_items, IM_ARRAYSIZE(gesture_items))) {
        m_gesture_mode = static_cast<Component_gesture_mode>(gesture_index);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Selection gesture: Click picks one component; Box drags a rectangle; Paint drags a brush (B / C hotkeys)");
    }

    // Brush radius (paint mode), in viewport pixels. Also adjustable with the
    // mouse wheel while painting.
    if (m_gesture_mode == Component_gesture_mode::paint) {
        ImGui::SetNextItemWidth(56.0f);
        ImGui::DragFloat("##brush_radius", &m_brush_radius, 1.0f, 4.0f, 512.0f, "%.0f px");
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Paint brush radius in pixels (mouse wheel resizes it while painting)");
        }
    }
}

// Geometry edit mode: Shared edits a Geometry other meshes share in place, Fork copies it for this instance at the first edit.
void Mesh_component_selection_tool::edit_mode_toolbar()
{
    const erhe::imgui::Flow_item flow_item{"edit_mode_toolbar"};
    int               edit_index    = static_cast<int>(m_context.editor_settings->geometry_edit_mode);
    const char* const edit_items[]  = {"Shared", "Fork"};
    if (erhe::imgui::combo_fit_width("##geometry_edit_mode", &edit_index, edit_items, IM_ARRAYSIZE(edit_items))) {
        m_context.editor_settings->geometry_edit_mode = static_cast<Geometry_edit_mode>(edit_index);
        m_context.app_settings->settings_store().touch();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Shared: edit shared geometry (all instances change). Fork: copy geometry on edit (only this instance changes).");
    }
}

void Mesh_component_selection_tool::transform_toolbar()
{
    const erhe::imgui::Flow_item flow_item{"transform_toolbar"};
    // What the gizmo does to the selected components. Corner mode has the frame rotations only, and its own setting, so
    // the mode of the other component modes stays (doc/editor/transform.md "Frame rotation").
    class Mode_item
    {
    public:
        Mesh_transform_mode mode;
        const char*         label;
    };
    static constexpr Mode_item mode_items[] = {
        {Mesh_transform_mode::move,                  "Move"},
        {Mesh_transform_mode::extrude,               "Extrude"},
        {Mesh_transform_mode::extrude_group_normal,  "Extrude (Group Normal)"},
        {Mesh_transform_mode::extrude_vertex_normal, "Extrude (Vertex Normal)"},
        {Mesh_transform_mode::edge_slide,            "Edge Slide"},
        {Mesh_transform_mode::vertex_slide,          "Vertex Slide"},
        {Mesh_transform_mode::rotate_normals,        "Rotate Normals"},
        {Mesh_transform_mode::rotate_frames,         "Rotate Frames"}
    };
    const bool                         is_corner_mode = m_mesh_component_selection.get_mode() == Mesh_component_mode::corner;
    const Mesh_transform_mode          active_mode    = get_component_transform_mode(m_context);
    std::array<Mesh_transform_mode, 8> modes {};
    std::array<const char*, 8>         labels{};
    int                                item_count{0};
    int                                item_index{0};
    for (const Mode_item& item : mode_items) {
        if (is_corner_mode && !is_frame_transform_mode(item.mode)) {
            continue;
        }
        item_index = (item.mode == active_mode) ? item_count : item_index;
        modes [item_count] = item.mode;
        labels[item_count] = item.label;
        ++item_count;
    }
    if (erhe::imgui::combo_fit_width("##mesh_transform_mode", &item_index, labels.data(), item_count)) {
        (is_corner_mode ? m_context.editor_settings->corner_transform_mode : m_context.editor_settings->transform_mode) = modes[item_index];
        m_context.app_settings->settings_store().touch();
        m_context.transform_tool->on_component_transform_mode_changed();
    }
    const bool transform_mode_hovered = ImGui::IsItemHovered();
    // The move mode's vertex / edge snap (doc/editor/transform.md "Snap
    // to vertices / edges").
    if ((active_mode == Mesh_transform_mode::move) && (m_context.transform_tool != nullptr)) {
        ImGui::Checkbox("Snap", &m_context.transform_tool->shared.settings.snap_to_components);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Snap to vertices / edges: while a move drag of mesh components runs, the anchor snaps to the nearest vertex or edge of the facet under the pointer (within 10 px; the dragged vertices excluded)");
        }
    }
    if (transform_mode_hovered) {
        ImGui::SetTooltip("Rotate Normals: turns the normal of every selected corner by the same rotation; tangents stay square to them. Rotate Frames: turns normals and tangents together. Both show the normals.%s", is_corner_mode ? "" : " Move: drag moves the selected components. Extrude: drag extrudes them (new faces) then moves. Extrude (Group Normal): extrudes, then each disjoint subset slides along its own average normal by the drag amount. Extrude (Vertex Normal): extrudes, then each vertex slides along its own normal. Edge Slide: the selected edge loops slide along their rails by the drag along the nearest vertex's rail. Vertex Slide: each selected vertex slides toward the neighbour the drag points at. G starts a slide from the pointer in any transform mode (Enter / click confirms, Escape / right click cancels, E even, F flipped, C or Alt unclamped).");
    }
}

void Mesh_component_selection_tool::select_menu()
{
    const erhe::imgui::Flow_item flow_item{"select_menu"};
    const bool is_open = ImGui::BeginMenu("Select");
    if (ImGui::IsItemHovered() && !is_open) {
        ImGui::SetTooltip("Select all, none, invert, linked, outline");
    }
    if (!is_open) {
        return;
    }
    class Selection_item
    {
    public:
        const char*                label;
        const char*                shortcut;
        Component_selection_action action;
        const char*                tooltip{nullptr};
    };
    static constexpr Selection_item selection_items[] = {
        {"All",    "Ctrl+A", Component_selection_action::select_all},
        {"None",   "Alt+A",  Component_selection_action::select_none},
        {"Invert", "Ctrl+I", Component_selection_action::invert},
        {"Linked", "Ctrl+L", Component_selection_action::select_linked_from_selection},
        {"Outline", nullptr, Component_selection_action::select_outline, "Edge mode with the edges around the selected faces, to bevel, slide or crease them"}
    };
    for (const Selection_item& item : selection_items) {
        if (ImGui::MenuItem(item.label, item.shortcut)) {
            static_cast<void>(run_selection_action(item.action));
        }
        if ((item.tooltip != nullptr) && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", item.tooltip);
        }
    }
    ImGui::EndMenu();
}

// The quick settings of the frame vectors; the others are in the Settings window, "Mesh Component Style".
void Mesh_component_selection_tool::vectors_menu()
{
    const erhe::imgui::Flow_item flow_item{"vectors_menu"};
    const bool is_capped = m_frame_overlay.is_capped(get_shown_gizmos());
    const bool is_open   = ImGui::BeginMenu(is_capped ? "Vectors*###vectors" : "Vectors###vectors");
    if (ImGui::IsItemHovered() && !is_open) {
        ImGui::SetTooltip("%s", is_capped ? "Normals, tangents and bitangents of the corners; not all fit the limit" : "Normals, tangents and bitangents of the corners, shown with Rotate Normals and Rotate Frames\nA selected normal has a gizmo that grows under the pointer to the length of the line: drag its disc to swing the normal, a ring to turn about the normal (blue), the tangent (red) or the bitangent (green)\nDrag the tip of another line to turn the selection: a normal's swings the normals (whole frames with Rotate Frames), a tangent's or bitangent's twists about the normal\nShift: only the corners of that gizmo or vector; Ctrl: snap the angle");
    }
    if (!is_open) {
        return;
    }
    Mesh_component_style& style   = m_context.editor_settings->mesh_component_style;
    bool                  changed = false;
    bool                  all     = style.vectors_of == Mesh_vector_elements::all;
    changed = ImGui::Checkbox("Normals",    &style.show_normals)    || changed;
    changed = ImGui::Checkbox("Tangents",   &style.show_tangents)   || changed;
    changed = ImGui::Checkbox("Bitangents", &style.show_bitangents) || changed;
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Magenta where the handedness is -1");
    }
    ImGui::Separator();
    if (ImGui::Checkbox("Unselected Too", &all)) {
        style.vectors_of = all ? Mesh_vector_elements::all : Mesh_vector_elements::selected;
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Also the vectors of the unselected elements, dimmed: of the meshes with a selection and the one under the pointer");
    }
    ImGui::SetNextItemWidth(110.0f);
    const bool length_changed = ImGui::SliderFloat("##vector_length", &style.vector_length, 0.05f, 4.0f, "Length %.2f");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Length as a multiple of the mean edge length of the mesh");
    }
    if (changed) {
        on_frame_vectors_changed();
    }
    if (changed || length_changed) {
        m_context.app_settings->settings_store().touch();
    }
    if (is_capped) {
        const Frame_overlay_statistics statistics = get_frame_overlay_statistics();
        ImGui::Separator();
        ImGui::Text("Limit of %zu vectors", Mesh_frame_overlay::c_max_vectors);
        ImGui::Text("Left out: %zu selected, %zu others", statistics.selected_left_out, statistics.other_left_out);
        if (statistics.gizmos_left_out > 0) {
            ImGui::Text("Limit of %zu gizmos: %zu selected normals are lines alone", Mesh_frame_overlay::c_max_gizmos, statistics.gizmos_left_out);
        }
    }
    ImGui::EndMenu();
}

// Edge mode: the edge loop's crease delimit and the sharpness of the selected edges (doc/erhe/subdivision_crease_edges.md).
void Mesh_component_selection_tool::crease_menu()
{
    const erhe::imgui::Flow_item flow_item{"crease_menu"};
    const bool is_open = ImGui::BeginMenu("Crease");
    if (ImGui::IsItemHovered() && !is_open) {
        ImGui::SetTooltip("Loop select at creases; crease sharpness of the selected edges");
    }
    if (!is_open) {
        return;
    }
    if (ImGui::Checkbox("Loop stops at creases", &m_loop_delimit_crease)) {
        invalidate_loop_preview();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Alt+click edge loop select: a crease edge continues only onto crease edges, a plain edge stops at a vertex with a crease edge");
    }
    ImGui::Separator();
    ImGui::SetNextItemWidth(110.0f);
    ImGui::BeginDisabled(m_crease_infinite);
    ImGui::DragFloat("##crease_sharpness", &m_crease_sharpness, 0.05f, 0.0f, 100.0f, "Crease %.2f");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Crease sharpness: number of Catmull-Clark levels subdivided with the sharp rules (fractional part blends)");
    }
    ImGui::Checkbox("Inf##crease_infinite", &m_crease_infinite);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Infinitely sharp crease");
    }
    if (ImGui::Button("Set Crease")) {
        const float value = m_crease_infinite ? std::numeric_limits<float>::infinity() : m_crease_sharpness;
        apply_crease_sharpness(value);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Set crease sharpness on the selected edges");
    }
    if (ImGui::Button("Clear Crease")) {
        apply_crease_sharpness(std::optional<float>{});
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Remove crease sharpness from the selected edges");
    }
    crease_range_text();
    ImGui::EndMenu();
}

// The value range the crease overlay maps to colors; infinite values are at its top and counted apart.
void Mesh_component_selection_tool::crease_range_text()
{
    const Mesh_component_selection& selection = m_mesh_component_selection;
    std::size_t crease_count   = 0;
    std::size_t infinite_count = 0;
    float       crease_min     = std::numeric_limits<float>::max();
    float       crease_max     = std::numeric_limits<float>::lowest();
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!geometry) {
            continue;
        }
        const erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
        for (GEO::index_t edge = 0, end = geometry->get_mesh().edges.nb(); edge < end; ++edge) {
            const std::optional<float> sharpness = attributes.edge_sharpness.try_get(edge);
            if (!sharpness.has_value()) {
                continue;
            }
            ++crease_count;
            if (std::isinf(sharpness.value())) {
                ++infinite_count;
            } else {
                crease_min = std::min(crease_min, sharpness.value());
                crease_max = std::max(crease_max, sharpness.value());
            }
        }
    }
    if (crease_count > 0) {
        if (crease_count > infinite_count) {
            ImGui::Text("Crease %.2f .. %.2f (%zu edges, %zu inf)", crease_min, crease_max, crease_count, infinite_count);
        } else {
            ImGui::Text("Crease (%zu inf edges)", infinite_count);
        }
    }
}

void Mesh_component_selection_tool::apply_crease_sharpness(const std::optional<float>& value)
{
    Mesh_component_selection& selection = m_mesh_component_selection;

    std::vector<std::shared_ptr<Operation>> operations;
    for (Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry) || entry.edges.empty()) {
            continue;
        }
        std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!geometry) {
            continue;
        }
        Set_edge_sharpness_operation::Parameters parameters{};
        parameters.geometry = geometry;
        parameters.after    = value;
        const erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
        for (const Mesh_edge_key& key : entry.edges) {
            const GEO::index_t edge = geometry->get_edge(key.first, key.second);
            if (edge == GEO::NO_EDGE) {
                continue;
            }
            parameters.edges .push_back(key);
            parameters.before.push_back(attributes.edge_sharpness.try_get(edge));
        }
        if (parameters.edges.empty()) {
            continue;
        }
        operations.push_back(std::make_shared<Set_edge_sharpness_operation>(std::move(parameters)));
    }

    if (operations.empty()) {
        return;
    }
    if (operations.size() == 1) {
        m_context.operation_stack->queue(operations.front());
    } else {
        m_context.operation_stack->queue(
            std::make_shared<Compound_operation>(
                Compound_operation::Parameters{.operations = std::move(operations)}
            )
        );
    }
}

namespace {

// Map each scanned (mesh, primitive, triangle) hit to a facet and add it to (or
// erase it from) the component selection. Shared by box-commit and paint-apply.
// Applies the single-click path's rejections (skinned / edit-locked meshes,
// missing triangle->facet mapping).
void apply_scan_hits_to_selection(
    Mesh_component_selection&         selection,
    const Id_renderer::Scan_result&   result,
    const bool                        subtract
)
{
    for (const Id_renderer::Scan_hit& hit : result.hits) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = hit.mesh;
        if (!mesh) {
            continue;
        }
        if (!is_content_mesh(*mesh)) {
            continue; // only scene content is component-selectable
        }
        if (get_component_edit_block(*mesh) != Component_edit_block::none) {
            continue;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
        if (hit.primitive_index >= primitives.size()) {
            continue;
        }
        const erhe::scene::Mesh_primitive& mesh_primitive = primitives[hit.primitive_index];
        if (!mesh_primitive.primitive) {
            continue;
        }
        const erhe::primitive::Primitive&                       primitive = *mesh_primitive.primitive.get();
        const std::shared_ptr<erhe::primitive::Primitive_shape> shape     = primitive.get_shape_for_raytrace();
        if (!shape) {
            continue;
        }
        // Non-blocking: a null geometry is skipped below, so do not build one.
        const std::shared_ptr<erhe::geometry::Geometry> geometry = shape->get_geometry_const();
        if (!geometry) {
            continue;
        }
        // The GPU id pass emits the GEO facet index per vertex, so hit.facet_id is
        // the facet directly (same index space as geometry's GEO mesh facets).
        const GEO::index_t facet_count = static_cast<GEO::index_t>(geometry->get_mesh().facets.nb());
        if (hit.facet_id >= facet_count) {
            continue; // out of range (identity-only mesh writes facet id 0 with no geometry)
        }
        const GEO::index_t facet = static_cast<GEO::index_t>(hit.facet_id);
        Mesh_component_entry& entry = selection.find_or_create_entry(mesh, hit.primitive_index, geometry);
        if (subtract) {
            entry.facets.erase(facet);
        } else {
            entry.add_facet(facet);
        }
    }
    selection.flush();
}

} // anonymous namespace

#pragma region Gesture selection (box / paint)

auto Mesh_component_selection_tool::try_set_gesture_hotkey(const Component_gesture_mode mode) -> bool
{
    // Only act (and consume the key) while in a mesh component mode; otherwise
    // the key falls through to other bindings (e.g. brush preview on C).
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    m_gesture_mode = mode;
    return true;
}

auto Mesh_component_selection_tool::grow_selection() -> bool
{
    // Only act (and consume the key) while a component mode is active; in Object
    // mode the key falls through to other bindings.
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    m_mesh_component_selection.grow();
    return true;
}

auto Mesh_component_selection_tool::shrink_selection() -> bool
{
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    m_mesh_component_selection.shrink();
    return true;
}

void Mesh_component_selection_tool::collect_select_all_targets(std::vector<Mesh_component_target>& out_targets)
{
    out_targets.clear();
    const auto append_mesh = [&out_targets](const std::shared_ptr<erhe::scene::Mesh>& mesh) {
        const std::size_t first = out_targets.size();
        append_mesh_component_targets(mesh, out_targets);
        // Drop the new targets already present (a mesh reached both as a
        // live entry and through the object Selection). The targets of one
        // mesh differ in primitive index, so only [0, first) is searched.
        std::size_t write = first;
        for (std::size_t read = first; read < out_targets.size(); ++read) {
            bool duplicate = false;
            for (std::size_t i = 0; i < first; ++i) {
                if (
                    (out_targets[i].mesh            == out_targets[read].mesh)            &&
                    (out_targets[i].primitive_index == out_targets[read].primitive_index) &&
                    (out_targets[i].geometry        == out_targets[read].geometry)
                ) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                if (write != read) {
                    out_targets[write] = std::move(out_targets[read]);
                }
                ++write;
            }
        }
        out_targets.resize(write);
    };

    for (const Mesh_component_entry& entry : m_mesh_component_selection.get_entries()) {
        if (!m_mesh_component_selection.is_live(entry)) {
            continue;
        }
        append_mesh(entry.mesh.lock());
    }
    if (m_context.selection != nullptr) {
        for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
            append_mesh(erhe::scene::get_mesh(item));
        }
    }
    if (out_targets.empty()) {
        Scene_view* const scene_view = get_hover_scene_view();
        if (scene_view != nullptr) {
            const Pick_result pick_result = pick(*scene_view);
            if (pick_result.valid) {
                append_mesh(pick_result.mesh);
            }
        }
    }
}

auto Mesh_component_selection_tool::deselect_all() -> bool
{
    // An in-flight gesture scan must not re-populate the selection after this.
    cancel_pending_scans();
    const bool had_components = !m_mesh_component_selection.is_empty();
    m_mesh_component_selection.select_none();
    return had_components;
}

auto Mesh_component_selection_tool::run_selection_action(const Component_selection_action action) -> bool
{
    Mesh_component_selection& selection = m_mesh_component_selection;
    if (!is_mesh_component_mode(selection.get_mode())) {
        return false;
    }
    switch (action) {
        case Component_selection_action::select_all: {
            collect_select_all_targets(m_select_all_targets);
            selection.select_all(m_select_all_targets);
            m_select_all_targets.clear();
            return true;
        }
        case Component_selection_action::select_none: {
            Selection_snapshot before = m_context.selection->make_snapshot();
            static_cast<void>(deselect_all());
            m_context.selection->remember_deselected(std::move(before));
            return true;
        }
        case Component_selection_action::invert: {
            selection.invert();
            return true;
        }
        case Component_selection_action::select_linked_under_cursor: {
            Scene_view* const scene_view = get_hover_scene_view();
            if (scene_view == nullptr) {
                return false;
            }
            const Pick_result pick_result = pick(*scene_view);
            if (!pick_result.valid) {
                return false;
            }
            const GEO::Mesh& geo_mesh = pick_result.geometry->get_mesh();
            m_linked_seed_vertices.clear();
            for (GEO::index_t i = 0, corner_count = geo_mesh.facets.nb_corners(pick_result.facet); i < corner_count; ++i) {
                m_linked_seed_vertices.push_back(geo_mesh.facet_corners.vertex(geo_mesh.facets.corner(pick_result.facet, i)));
            }
            static_cast<void>(
                selection.select_linked(
                    Mesh_component_target{
                        .mesh            = pick_result.mesh,
                        .primitive_index = pick_result.primitive_index,
                        .geometry        = pick_result.geometry
                    },
                    m_linked_seed_vertices
                )
            );
            return true;
        }
        case Component_selection_action::select_linked_from_selection: {
            selection.select_linked_from_selection();
            return true;
        }
        case Component_selection_action::select_outline: {
            if (is_modal_active()) {
                return false; // its mode and selection are in use
            }
            if (selection.select_outline() == 0) {
                m_context.operation_stack->set_notice(fmt::format("Select Outline: {}", c_no_outline));
            }
            return true;
        }
        default: {
            return false;
        }
    }
}

auto Mesh_component_selection_tool::box_select_try_ready() const -> bool
{
    if ((m_gesture_mode != Component_gesture_mode::box) || is_modal_active()) {
        return false;
    }
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    if (is_on_frame_handle() || scene_view->is_pointer_on_hotbar()) {
        return false; // the drag turns the frame, the press is the Hotbar's
    }
    // Desktop viewport only (the id-buffer scan and the CPU projection need a
    // Viewport_scene_view).
    return scene_view->as_viewport_scene_view() != nullptr;
}

auto Mesh_component_selection_tool::is_gesture_box_mode() const -> bool
{
    return (m_gesture_mode == Component_gesture_mode::box) &&
           is_mesh_component_mode(m_mesh_component_selection.get_mode());
}

void Mesh_component_selection_tool::box_select_update(const glm::vec2 window_position, const bool real_motion)
{
    if (real_motion) {
        if (!m_box_active) {
            // Drag just started: anchor here, lock to the starting view, and
            // drop any commit still pending from a previous box.
            m_box_active         = true;
            m_box_scene_view     = get_hover_scene_view();
            m_box_anchor_window  = window_position;
            m_box_commit_pending = false;
        }
        m_box_current_window = window_position;
    }
    // Face mode keeps the id-buffer scan warm while dragging; Vertex / Edge
    // mode projects once, at the commit after release.
    if (m_box_active && (m_mesh_component_selection.get_mode() == Mesh_component_mode::face)) {
        request_box_scan();
    }
}

void Mesh_component_selection_tool::request_box_scan()
{
    if ((m_box_scene_view == nullptr) || (m_context.id_renderer == nullptr)) {
        return;
    }
    const Viewport_scene_view* viewport_scene_view = m_box_scene_view->as_viewport_scene_view();
    if (viewport_scene_view == nullptr) {
        return;
    }
    const glm::vec2 a = viewport_scene_view->get_viewport_from_window(m_box_anchor_window);
    const glm::vec2 b = viewport_scene_view->get_viewport_from_window(m_box_current_window);
    const int x0 = static_cast<int>(std::floor(std::min(a.x, b.x)));
    const int y0 = static_cast<int>(std::floor(std::min(a.y, b.y)));
    const int x1 = static_cast<int>(std::ceil (std::max(a.x, b.x)));
    const int y1 = static_cast<int>(std::ceil (std::max(a.y, b.y)));
    if ((x1 <= x0) || (y1 <= y0)) {
        return;
    }
    Id_renderer::Scan_request request;
    request.x        = x0;
    request.y        = y0;
    request.width    = x1 - x0;
    request.height   = y1 - y0;
    request.is_brush = false;
    m_context.id_renderer->request_scan(request);
}

void Mesh_component_selection_tool::box_select_release()
{
    if (!m_box_active) {
        return; // click without motion -> handled by the single-click command
    }
    m_box_active = false;
    // Capture modifiers at release (Blender: plain = replace, Shift = add,
    // Ctrl = subtract).
    m_box_modifier_shift = (m_context.input_state != nullptr) && m_context.input_state->shift;
    m_box_modifier_ctrl  = (m_context.input_state != nullptr) && m_context.input_state->control;
    m_box_commit_pending       = true;
    m_box_commit_request_frame = 0; // a fresh post-release scan is requested in gesture_update()
}

auto Mesh_component_selection_tool::paint_select_try_ready() const -> bool
{
    if ((m_gesture_mode != Component_gesture_mode::paint) || is_modal_active()) {
        return false;
    }
    if (!is_mesh_component_mode(m_mesh_component_selection.get_mode())) {
        return false;
    }
    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    return (scene_view->as_viewport_scene_view() != nullptr) && !scene_view->is_pointer_on_hotbar();
}

auto Mesh_component_selection_tool::is_gesture_paint_mode() const -> bool
{
    return (m_gesture_mode == Component_gesture_mode::paint) &&
           is_mesh_component_mode(m_mesh_component_selection.get_mode());
}

void Mesh_component_selection_tool::paint_select_update(const glm::vec2 window_position, const bool real_motion)
{
    if (real_motion) {
        if (!m_paint_active) {
            // Stroke just started: lock to the starting view, capture modifiers,
            // and (for a plain stroke) clear the selection once before adding.
            // Only the face path drains async scan results after release.
            m_paint_active               = true;
            m_paint_pending              = (m_mesh_component_selection.get_mode() == Mesh_component_mode::face);
            m_paint_scene_view           = get_hover_scene_view();
            m_paint_last_applied_frame   = 0;
            m_paint_commit_request_frame = 0;
            // Gate frame for this stroke: ignore any scan result that predates it
            // (leftovers from a previous stroke's drain) so the new stroke does
            // not start with the previous stroke's last brush position.
            m_paint_stroke_start_frame   = (m_context.graphics_device != nullptr)
                ? m_context.graphics_device->get_frame_index()
                : 0;
            const bool shift = (m_context.input_state != nullptr) && m_context.input_state->shift;
            m_paint_subtract = (m_context.input_state != nullptr) && m_context.input_state->control;
            m_replaced_selection.reset();
            if (!m_paint_subtract && !shift) {
                begin_replacing_gesture();
            }
        }
        m_brush_center_window = window_position;
    }
    if (!m_paint_active) {
        return;
    }
    if (m_mesh_component_selection.get_mode() == Mesh_component_mode::face) {
        request_paint_scan();
        return;
    }
    // Vertex / Edge mode: project and apply the brush now, once per gesture
    // frame while the button is held.
    const Viewport_scene_view* viewport_scene_view = (m_paint_scene_view != nullptr)
        ? m_paint_scene_view->as_viewport_scene_view()
        : nullptr;
    if (viewport_scene_view == nullptr) {
        return;
    }
    select_components_in_region(
        *viewport_scene_view,
        make_brush_region(*viewport_scene_view),
        m_paint_subtract ? Region_select_operation::subtract : Region_select_operation::add
    );
}

void Mesh_component_selection_tool::request_paint_scan()
{
    if ((m_paint_scene_view == nullptr) || (m_context.id_renderer == nullptr)) {
        return;
    }
    const Viewport_scene_view* viewport_scene_view = m_paint_scene_view->as_viewport_scene_view();
    if (viewport_scene_view == nullptr) {
        return;
    }
    const glm::vec2 center = viewport_scene_view->get_viewport_from_window(m_brush_center_window);
    const float     radius = m_brush_radius;
    Id_renderer::Scan_request request;
    request.x            = static_cast<int>(std::floor(center.x - radius));
    request.y            = static_cast<int>(std::floor(center.y - radius));
    request.width        = static_cast<int>(std::ceil (2.0f * radius)) + 1;
    request.height       = static_cast<int>(std::ceil (2.0f * radius)) + 1;
    request.is_brush     = true;
    request.brush_center = center;
    request.brush_radius = radius;
    m_context.id_renderer->request_scan(request);
}

void Mesh_component_selection_tool::paint_select_release()
{
    if (!m_paint_active) {
        return;
    }
    m_paint_active = false; // m_paint_pending stays set so gesture_update drains the last results
    if (!m_paint_pending) {
        end_replacing_gesture();
    }
}

void Mesh_component_selection_tool::begin_replacing_gesture()
{
    m_replaced_selection = m_context.selection->make_snapshot();
    m_mesh_component_selection.clear_all();
}

void Mesh_component_selection_tool::end_replacing_gesture()
{
    if (m_replaced_selection.has_value()) {
        m_context.selection->remember_deselected(std::move(m_replaced_selection.value()));
        m_replaced_selection.reset();
    }
}

void Mesh_component_selection_tool::on_scene_view_destroyed(const Scene_view* const destroyed_scene_view)
{
    if (destroyed_scene_view == nullptr) {
        return;
    }
    if (m_box_scene_view == destroyed_scene_view) {
        m_box_scene_view     = nullptr;
        m_box_commit_pending = false;
    }
    if (m_paint_scene_view == destroyed_scene_view) {
        m_paint_scene_view = nullptr;
        m_paint_pending    = false;
    }
    if (m_knife_preview_view == destroyed_scene_view) {
        m_knife_preview_view = nullptr;
    }
}

void Mesh_component_selection_tool::cancel_pending_scans()
{
    // Drop any in-flight async region-scan drains so their (already-rendered)
    // results are not applied on a later frame. Only the pending/target
    // bookkeeping is reset; the *_active gesture lifecycle is owned by the input
    // commands and left untouched (a genuinely active drag is not interrupted by
    // a toolbar button press).
    m_box_commit_pending         = false;
    m_box_commit_request_frame   = 0;
    m_paint_pending              = false;
    m_paint_commit_request_frame = 0;
    m_debug_pending              = false;
    m_debug_request_frame        = 0;
}

void Mesh_component_selection_tool::adjust_brush_radius(const float wheel_delta)
{
    if (wheel_delta == 0.0f) {
        return;
    }
    // Wheel up grows the brush, ~10% per notch.
    const float factor = std::pow(1.1f, wheel_delta);
    m_brush_radius = std::clamp(m_brush_radius * factor, 4.0f, 512.0f);
}

void Mesh_component_selection_tool::gesture_update()
{
    update_gesture_window();
    // The pointer slide follows the pointer (a no-op unless a slide runs and
    // the pointer or an option changed).
    if (m_context.transform_tool != nullptr) {
        m_context.transform_tool->update_scalar_drag();
    }
    // The inset thickness / depth follow the pointer (a no-op unless the
    // inset mode runs and the pointer or Ctrl changed).
    update_inset_drag();
    // The bevel amount follows the pointer (a no-op unless the bevel mode
    // runs and the pointer changed).
    update_bevel_drag();
    // The knife takes many clicks: a press leaves the click commands
    // inactive, so they are re-armed Ready (ranking them above the other
    // press commands of their buttons) for the length of the mode.
    if (m_knife.active) {
        if (m_modal_confirm_click_command.get_command_state() == erhe::commands::State::Inactive) {
            m_modal_confirm_click_command.set_ready();
        }
        if (m_modal_cancel_click_command.get_command_state() == erhe::commands::State::Inactive) {
            m_modal_cancel_click_command.set_ready();
        }
    }
    const bool have_devices = (m_context.id_renderer != nullptr) && (m_context.graphics_device != nullptr);

    // Debug/test (MCP debug_region_select): drive a region scan over an explicit
    // viewport rectangle / disk and commit when it completes. Exclusive with the
    // mouse gestures below (only one is ever pending at a time).
    if (m_debug_pending && (m_mesh_component_selection.get_mode() != Mesh_component_mode::face)) {
        // Not Face mode: the CPU projection, committed on this frame.
        m_debug_pending = false;
        const Viewport_scene_view* viewport_scene_view = get_debug_scene_view();
        if (viewport_scene_view == nullptr) {
            log_selection->warn("debug_region_select: no viewport to project in");
        } else {
            Component_region region{};
            if (m_debug_is_brush) {
                region.shape  = Region_shape::disk;
                region.center = glm::vec2{
                    static_cast<float>(m_debug_x) + (0.5f * static_cast<float>(m_debug_w)),
                    static_cast<float>(m_debug_y) + (0.5f * static_cast<float>(m_debug_h))
                };
                region.radius = m_debug_brush_radius;
            } else {
                region.shape = Region_shape::rectangle;
                region.min   = glm::vec2{static_cast<float>(m_debug_x), static_cast<float>(m_debug_y)};
                region.max   = glm::vec2{static_cast<float>(m_debug_x + m_debug_w), static_cast<float>(m_debug_y + m_debug_h)};
            }
            if (m_debug_replace) {
                m_mesh_component_selection.clear_all();
            }
            select_components_in_region(
                *viewport_scene_view,
                region,
                m_debug_subtract ? Region_select_operation::subtract : Region_select_operation::add
            );
        }
    }
    if (m_debug_pending && have_devices) {
        Id_renderer::Scan_request request;
        request.x        = m_debug_x;
        request.y        = m_debug_y;
        request.width    = m_debug_w;
        request.height   = m_debug_h;
        request.is_brush = m_debug_is_brush;
        if (m_debug_is_brush) {
            request.brush_center = glm::vec2{static_cast<float>(m_debug_x) + 0.5f * static_cast<float>(m_debug_w),
                                             static_cast<float>(m_debug_y) + 0.5f * static_cast<float>(m_debug_h)};
            request.brush_radius = m_debug_brush_radius;
        }
        m_context.id_renderer->request_scan(request);
        if (m_debug_request_frame == 0) {
            m_debug_request_frame = m_context.graphics_device->get_frame_index();
        }
        const Id_renderer::Scan_result& result = m_context.id_renderer->take_scan_result();
        if (result.ready && (result.frame_number >= m_debug_request_frame)) {
            if (m_debug_replace) {
                m_mesh_component_selection.clear_all();
            }
            apply_scan_hits_to_selection(m_mesh_component_selection, result, m_debug_subtract);
            m_debug_pending = false;
        }
    }

    // Box: deferred single commit after release. Face mode waits for a scan
    // whose pixels are from at-or-after the first post-release request; Vertex /
    // Edge mode projects once, now.
    if (m_box_commit_pending) {
        const Mesh_component_mode mode = m_mesh_component_selection.get_mode();
        if ((m_gesture_mode != Component_gesture_mode::box) || !is_mesh_component_mode(mode)) {
            m_box_commit_pending = false;
        } else if (mode != Mesh_component_mode::face) {
            m_box_commit_pending = false;
            const Viewport_scene_view* viewport_scene_view = (m_box_scene_view != nullptr)
                ? m_box_scene_view->as_viewport_scene_view()
                : nullptr;
            if (viewport_scene_view != nullptr) {
                const bool replace = !m_box_modifier_shift && !m_box_modifier_ctrl;
                if (replace) {
                    begin_replacing_gesture();
                }
                select_components_in_region(
                    *viewport_scene_view,
                    make_box_region(*viewport_scene_view),
                    m_box_modifier_ctrl ? Region_select_operation::subtract : Region_select_operation::add
                );
                end_replacing_gesture();
            }
        } else if (!have_devices) {
            m_box_commit_pending = false;
        } else {
            // Re-request the final box every frame until its scan completes; this
            // guards against all region slots being busy on the release frame.
            request_box_scan();
            if (m_box_commit_request_frame == 0) {
                m_box_commit_request_frame = m_context.graphics_device->get_frame_index();
            }
            const Id_renderer::Scan_result& result = m_context.id_renderer->take_scan_result();
            if (result.ready && (result.frame_number >= m_box_commit_request_frame)) {
                const bool replace  = !m_box_modifier_shift && !m_box_modifier_ctrl;
                const bool subtract = m_box_modifier_ctrl;
                if (replace) {
                    begin_replacing_gesture();
                }
                apply_scan_hits_to_selection(m_mesh_component_selection, result, subtract);
                end_replacing_gesture();
                m_box_commit_pending = false;
            }
        }
    }

    // Paint: apply scan results continuously while painting, and drain the last
    // results for a few frames after release.
    if (m_paint_pending) {
        // The drain applies facet hits: drop it when the mode left Face.
        if (!have_devices || (m_mesh_component_selection.get_mode() != Mesh_component_mode::face)) {
            m_paint_pending = false;
        } else {
            // After release, re-request the final brush so its faces are not
            // missed if the release-frame scan was dropped (all slots busy), and
            // freeze the drain target to the first post-release frame. The target
            // must be captured once and not advance: because we re-request the
            // scan every drain frame, a target that tracked the latest request
            // would forever outrun the readback-lagged applied frame, so the
            // drain would never end and the last dab would be re-applied every
            // frame -- which, among other things, undid the Clear button. Mirrors
            // the box path's m_box_commit_request_frame.
            if (!m_paint_active) {
                if (m_paint_commit_request_frame == 0) {
                    m_paint_commit_request_frame = m_context.graphics_device->get_frame_index();
                }
                request_paint_scan();
            }
            // Apply only results from this stroke (frame_number >= the stroke's
            // gate); a result older than the gate is a leftover from a previous
            // stroke's drain and must not be applied to this one.
            const Id_renderer::Scan_result& result = m_context.id_renderer->take_scan_result();
            if (
                result.ready &&
                (result.frame_number >= m_paint_stroke_start_frame) &&
                (result.frame_number >  m_paint_last_applied_frame)
            ) {
                apply_scan_hits_to_selection(m_mesh_component_selection, result, m_paint_subtract);
                m_paint_last_applied_frame = result.frame_number;
            }
            if (
                !m_paint_active &&
                (m_paint_commit_request_frame != 0) &&
                (m_paint_last_applied_frame >= m_paint_commit_request_frame)
            ) {
                m_paint_pending              = false;
                m_paint_commit_request_frame = 0;
                end_replacing_gesture();
            }
        }
    }

    // Keep the brush-radius wheel command Ready while paint-selecting + hovering
    // a viewport, so it out-ranks the fly-camera zoom for the wheel (priority is
    // state-dominated, and sort_mouse_wheel_bindings orders by priority). It is
    // set Inactive otherwise so the wheel zooms the camera as usual.
    Scene_view* const hover_scene_view = get_hover_scene_view();
    const bool paint_wheel_active =
        !m_loop_cut.active &&
        !m_bevel.active &&
        (m_gesture_mode == Component_gesture_mode::paint) &&
        is_mesh_component_mode(m_mesh_component_selection.get_mode()) &&
        (hover_scene_view != nullptr) &&
        (hover_scene_view->as_viewport_scene_view() != nullptr);
    if (paint_wheel_active) {
        m_brush_radius_command.set_ready();
    } else {
        m_brush_radius_command.set_inactive();
    }
    // The loop cut wheel (cut count / smoothness) out-ranks the fly-camera
    // zoom the same way while the loop cut mode runs.
    if (m_loop_cut.active) {
        m_loop_cut_wheel_command.set_ready();
    } else {
        m_loop_cut_wheel_command.set_inactive();
    }
    // The bevel wheel (segments after S, Shift: profile) likewise.
    if (m_bevel.active) {
        m_bevel_wheel_command.set_ready();
    } else {
        m_bevel_wheel_command.set_inactive();
    }
}

void Mesh_component_selection_tool::debug_region_select(
    const int   x,
    const int   y,
    const int   width,
    const int   height,
    const bool  is_brush,
    const float brush_radius,
    const bool  replace,
    const bool  subtract
)
{
    m_debug_x             = x;
    m_debug_y             = y;
    m_debug_w             = width;
    m_debug_h             = height;
    m_debug_is_brush      = is_brush;
    m_debug_brush_radius  = brush_radius;
    m_debug_replace       = replace;
    m_debug_subtract      = subtract;
    m_debug_request_frame = 0;
    m_debug_pending       = true;
}

auto Mesh_component_selection_tool::Component_region::contains(const glm::vec2 position_in_viewport) const -> bool
{
    switch (shape) {
        case Region_shape::rectangle: {
            return
                (position_in_viewport.x >= min.x) && (position_in_viewport.x <= max.x) &&
                (position_in_viewport.y >= min.y) && (position_in_viewport.y <= max.y);
        }
        case Region_shape::disk: {
            return glm::distance2(position_in_viewport, center) <= (radius * radius);
        }
        default: {
            return false;
        }
    }
}

auto Mesh_component_selection_tool::make_box_region(const Viewport_scene_view& viewport_scene_view) const -> Component_region
{
    const glm::vec2 a = viewport_scene_view.get_viewport_from_window(m_box_anchor_window);
    const glm::vec2 b = viewport_scene_view.get_viewport_from_window(m_box_current_window);
    Component_region region{};
    region.shape = Region_shape::rectangle;
    region.min   = glm::min(a, b);
    region.max   = glm::max(a, b);
    return region;
}

auto Mesh_component_selection_tool::make_brush_region(const Viewport_scene_view& viewport_scene_view) const -> Component_region
{
    Component_region region{};
    region.shape  = Region_shape::disk;
    region.center = viewport_scene_view.get_viewport_from_window(m_brush_center_window);
    region.radius = m_brush_radius;
    return region;
}

auto Mesh_component_selection_tool::get_debug_scene_view() const -> Viewport_scene_view*
{
    // The view the pointer was last over, as the interactive gestures use;
    // with no hover yet (a fresh headless run), the first viewport window.
    Scene_view* const last_hover_scene_view = get_last_hover_scene_view();
    if (last_hover_scene_view != nullptr) {
        Viewport_scene_view* const viewport_scene_view = last_hover_scene_view->as_viewport_scene_view();
        if (viewport_scene_view != nullptr) {
            return viewport_scene_view;
        }
    }
    if (m_context.scene_views == nullptr) {
        return nullptr;
    }
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        const std::shared_ptr<Viewport_scene_view> viewport_scene_view = viewport_window->viewport_scene_view();
        if (viewport_scene_view) {
            return viewport_scene_view.get();
        }
    }
    return nullptr;
}

void Mesh_component_selection_tool::select_components_in_region(
    const Viewport_scene_view&    viewport_scene_view,
    const Component_region&       region,
    const Region_select_operation operation
)
{
    Mesh_component_selection& selection = m_mesh_component_selection;
    const Mesh_component_mode mode = selection.get_mode();
    if (!is_mesh_component_mode(mode) || (mode == Mesh_component_mode::face)) {
        return;
    }
    const std::shared_ptr<Scene_root>          scene_root = viewport_scene_view.get_scene_root();
    const std::shared_ptr<erhe::scene::Camera> camera     = viewport_scene_view.get_camera();
    if (!scene_root || !camera) {
        return;
    }

    // Candidates: the visible content meshes of the view's scene that component
    // selection can address (the same filters as select all).
    m_region_targets.clear();
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};
        const erhe::scene::Mesh_layer* const content_layer = scene_root->layers().content();
        if (content_layer != nullptr) {
            for (const std::shared_ptr<erhe::scene::Mesh>& mesh : content_layer->meshes) {
                if (mesh && mesh->is_visible()) {
                    static_cast<void>(append_mesh_component_targets(mesh, m_region_targets));
                }
            }
        }
    }

    // The projection of Viewport_scene_view::project_to_viewport, with the
    // camera transforms computed once instead of once per vertex.
    const erhe::math::Viewport&                     projection_viewport = viewport_scene_view.get_projection_viewport();
    const erhe::math::Coordinate_conventions        conventions         = viewport_scene_view.get_conventions();
    const erhe::scene::Camera_projection_transforms transforms          = camera->projection_transforms(
        projection_viewport,
        viewport_scene_view.get_reverse_depth(),
        viewport_scene_view.get_depth_range(),
        conventions
    );
    const glm::mat4 clip_from_world = transforms.clip_from_world.get_matrix();
    const auto is_inside = [&](const glm::mat4& clip_from_space, const glm::vec3& position) -> bool {
        const glm::vec4 clip = clip_from_space * glm::vec4{position, 1.0f};
        if (!(clip.w > 0.0f)) {
            return false; // behind the camera
        }
        const glm::vec3 position_in_viewport = erhe::math::project_to_screen_space<float>(
            clip_from_space,
            position,
            0.0f,
            1.0f,
            static_cast<float>(projection_viewport.x),
            static_cast<float>(projection_viewport.y),
            static_cast<float>(projection_viewport.width),
            static_cast<float>(projection_viewport.height),
            conventions
        );
        return region.contains(glm::vec2{position_in_viewport});
    };

    for (const Mesh_component_target& target : m_region_targets) {
        const GEO::Mesh& geo_mesh = target.geometry->get_mesh();
        if (mode == Mesh_component_mode::corner) {
            // A corner is inside where its mark is, which welded corners share.
            const Corner_mark_transform transform{target.mesh->world_from_node(), glm::vec3{camera->world_from_node()[3]}, m_context.editor_settings->mesh_component_style.mark_size};
            m_region_corners.clear();
            const erhe::geometry::Weld_state& weld_state = get_weld_state(*target.mesh, target.primitive_index);
            for (const erhe::geometry::Weld_state::Group& group : weld_state.groups) {
                const Corner_mark mark = make_group_mark(geo_mesh, weld_state, group, transform);
                if (is_inside(clip_from_world, mark.position)) {
                    const std::vector<GEO::index_t>::const_iterator first = weld_state.corners.begin() + static_cast<std::ptrdiff_t>(group.first);
                    m_region_corners.insert(m_region_corners.end(), first, first + static_cast<std::ptrdiff_t>(group.count));
                }
            }
            if (m_region_corners.empty()) {
                continue;
            }
            if (operation == Region_select_operation::subtract) {
                Mesh_component_entry* const entry = selection.find_entry(target.mesh, target.primitive_index, target.geometry);
                for (const GEO::index_t corner : m_region_corners) {
                    if (entry != nullptr) {
                        static_cast<void>(entry->corners.erase(corner));
                    }
                }
            } else {
                Mesh_component_entry& entry = selection.find_or_create_entry(target.mesh, target.primitive_index, target.geometry);
                for (const GEO::index_t corner : m_region_corners) {
                    entry.add_corner(corner);
                }
            }
            continue;
        }

        const glm::mat4    clip_from_node = clip_from_world * target.mesh->world_from_node();
        const GEO::index_t vertex_count   = geo_mesh.vertices.nb();
        m_region_vertex_inside.assign(vertex_count, std::uint8_t{0});
        bool any_inside = false;
        for (GEO::index_t vertex = 0; vertex < vertex_count; ++vertex) {
            if (is_inside(clip_from_node, to_glm_vec3(get_pointf(geo_mesh.vertices, vertex)))) {
                m_region_vertex_inside[vertex] = 1;
                any_inside = true;
            }
        }
        if (!any_inside) {
            continue;
        }

        Mesh_component_entry* const entry = (operation == Region_select_operation::subtract)
            ? selection.find_entry(target.mesh, target.primitive_index, target.geometry)
            : &selection.find_or_create_entry(target.mesh, target.primitive_index, target.geometry);
        if (entry == nullptr) {
            continue; // nothing selected on this target to subtract from
        }

        if (mode == Mesh_component_mode::vertex) {
            for (GEO::index_t vertex = 0; vertex < vertex_count; ++vertex) {
                if (m_region_vertex_inside[vertex] == 0) {
                    continue;
                }
                if (operation == Region_select_operation::subtract) {
                    static_cast<void>(entry->vertices.erase(vertex));
                } else {
                    entry->add_vertex(vertex);
                }
            }
        } else {
            // An edge is inside when both of its endpoints are.
            for (GEO::index_t facet = 0, facet_count = geo_mesh.facets.nb(); facet < facet_count; ++facet) {
                const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
                for (GEO::index_t i = 0; i < corner_count; ++i) {
                    const GEO::index_t v0 = geo_mesh.facet_corners.vertex(geo_mesh.facets.corner(facet, i));
                    const GEO::index_t v1 = geo_mesh.facet_corners.vertex(geo_mesh.facets.corner(facet, (i + 1) % corner_count));
                    if ((m_region_vertex_inside[v0] == 0) || (m_region_vertex_inside[v1] == 0)) {
                        continue;
                    }
                    if (operation == Region_select_operation::subtract) {
                        static_cast<void>(entry->edges.erase(make_edge_key(v0, v1)));
                    } else {
                        entry->add_edge(v0, v1);
                    }
                }
            }
        }
    }
    // Drop the targets now: the scratch must not keep meshes alive across
    // frames (a closed scene or an undone insert must release them).
    m_region_targets.clear();
    selection.flush();
}

void Mesh_component_selection_tool::draw_gesture_overlay(const Viewport_scene_view* viewport_scene_view)
{
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    if (draw_list == nullptr) {
        return;
    }
    draw_gesture_window(viewport_scene_view);
    const ImU32 fill_color = IM_COL32(60, 130, 220, 40);
    const ImU32 line_color = IM_COL32(60, 130, 220, 220);

    // Box rubber-band, drawn only in the view the gesture started in.
    if (
        (m_gesture_mode == Component_gesture_mode::box) &&
        m_box_active &&
        (m_box_scene_view != nullptr) &&
        (m_box_scene_view->as_viewport_scene_view() == viewport_scene_view)
    ) {
        const ImVec2 p0{m_box_anchor_window.x,  m_box_anchor_window.y};
        const ImVec2 p1{m_box_current_window.x, m_box_current_window.y};
        draw_list->AddRectFilled(p0, p1, fill_color);
        draw_list->AddRect      (p0, p1, line_color, 0.0f, 1.5f, ImDrawFlags_None);
    }

    // Brush circle, shown in Paint mode. While painting, draw at the brush
    // centre in the stroke's view; while only hovering, draw at the cursor in
    // the hovered view.
    if (m_gesture_mode == Component_gesture_mode::paint) {
        bool   draw_brush = false;
        ImVec2 center{0.0f, 0.0f};
        if (m_paint_active) {
            if ((m_paint_scene_view != nullptr) && (m_paint_scene_view->as_viewport_scene_view() == viewport_scene_view)) {
                center     = ImVec2{m_brush_center_window.x, m_brush_center_window.y};
                draw_brush = true;
            }
        } else {
            Scene_view* const hover_scene_view = get_hover_scene_view();
            if ((hover_scene_view != nullptr) && (hover_scene_view->as_viewport_scene_view() == viewport_scene_view)) {
                center     = ImGui::GetMousePos();
                draw_brush = true;
            }
        }
        if (draw_brush) {
            draw_list->AddCircleFilled(center, m_brush_radius, fill_color);
            draw_list->AddCircle      (center, m_brush_radius, line_color, 0, 1.5f);
        }
    }
}
#pragma endregion Gesture selection (box / paint)

} // namespace editor
