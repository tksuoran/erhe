#include "transform/protractor.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "input_state.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace editor {

using namespace glm;

auto get_twist(const quat& rotation, const vec3& unit_axis) -> float
{
    float twist = 2.0f * std::atan2(dot(vec3{rotation.x, rotation.y, rotation.z}, unit_axis), rotation.w);
    if (twist >  pi<float>()) { twist -= two_pi<float>(); }
    if (twist < -pi<float>()) { twist += two_pi<float>(); }
    return twist;
}

auto snap_rotation(const App_context& context, const float angle, const float initial_twist) -> float
{
    // Snap when the toggle is enabled or while Control is held. The live key state
    // is read each update, so toggling Control mid-drag takes effect immediately.
    const Transform_tool_settings& settings = context.transform_tool->shared.settings;
    if (!settings.rotate_snap_enable && !context.input_state->control) {
        return angle;
    }
    // Absolute snapping lands the resulting absolute angle around the axis
    // (initial twist + delta) on snap multiples; relative snapping snaps the
    // drag delta itself, preserving any initial off-grid angle.
    const float snap = radians(settings.rotate_snap);
    const float bias = context.editor_settings->transform_tool.rotate_snap_absolute ? initial_twist : 0.0f;
    return std::floor((bias + angle + snap * 0.5f) / snap) * snap - bias;
}

void Protractor_renderer::render(const Render_context& context, const Protractor& protractor)
{
    const erhe::scene::Node* const camera_node = context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    const vec3  p              = protractor.center;
    const vec3  axis           = protractor.axis;
    const vec3  side1          = protractor.side;
    const vec3  side2          = normalize(cross(axis, side1));
    const float initial        = protractor.initial_twist;
    const float a0             = protractor.start_angle;
    const float snapped_angle  = protractor.turn;
    const float a1             = a0 + snapped_angle;
    const float r1             = protractor.radius;
    const float r_sector_inner = protractor.sector_inner;
    const float r_axis_inner   = protractor.axis_inner;
    const vec4  axis_color     = protractor.axis_color;
    const vec4  yellow         = protractor.sector_color;

    // Sector membership in the protractor frame: the swept sector runs from
    // the initial spoke (a0) by the snapped drag angle.
    const auto wrap_pi = [](float a) -> float {
        while (a >  glm::pi<float>()) { a -= glm::two_pi<float>(); }
        while (a < -glm::pi<float>()) { a += glm::two_pi<float>(); }
        return a;
    };
    const auto in_sector = [&wrap_pi, a0, snapped_angle](const float theta) -> bool {
        const float d = wrap_pi(theta - a0);
        return (snapped_angle >= 0.0f)
            ? (d >= 0.0f) && (d <= snapped_angle)
            : (d >= snapped_angle) && (d <= 0.0f);
    };

    // Axis-colored protractor lines are thinner than the yellow swept-sector
    // lines so the sector reads as the emphasized element.
    constexpr float axis_line_width   = -1.0f;  // negative = constant screen-space pixels
    constexpr float sector_line_width = -1.41f;

    // Background disc behind the protractor: black at a configurable alpha,
    // to lift the ring / step markers off busy content. Depth-tested,
    // visible pass only, NO x-ray - it must never cover geometry in front of
    // the rotation plane (usually the subject being rotated). Stencil
    // reference 1 keeps it under every transform-tool bucket (all >= 2), so
    // the protractor lines always draw over it regardless of order.
    const float background_alpha = context.app_context.editor_settings->transform_tool.rotate_background_alpha;
    if (background_alpha > 0.0f) {
        erhe::renderer::Primitive_renderer background_renderer = context.get_gizmo_backdrop(
            erhe::renderer::Debug_renderer_config{
                .primitive_type    = erhe::graphics::Primitive_type::triangle,
                .stencil_reference = 1,
                .draw_visible      = true,
                .draw_hidden       = false,
                .xray              = false
            }
        );
        constexpr int background_segment_count = 96;
        // Slightly past the ring so the ring line itself sits on the disc.
        const float background_radius = 1.05f * r1;
        std::vector<vec3>& disc_positions = m_render_positions;
        disc_positions.clear();
        disc_positions.push_back(p);
        std::vector<uint32_t>& disc_indices = m_render_indices;
        disc_indices.clear();
        for (int i = 0; i < background_segment_count; ++i) {
            const float theta = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(background_segment_count);
            disc_positions.push_back(p + background_radius * (std::cos(theta) * side1 + std::sin(theta) * side2));
            disc_indices.insert(
                disc_indices.end(),
                {0u, static_cast<uint32_t>(1 + i), static_cast<uint32_t>(1 + ((i + 1) % background_segment_count))}
            );
        }
        background_renderer.add_triangles(glm::mat4{1.0f}, vec4{0.0f, 0.0f, 0.0f, background_alpha}, disc_positions, disc_indices);
    }

    // X-ray bucket, like all transform-handle line rendering: the occluded
    // pass blends at full strength so the protractor stays readable inside
    // content meshes.
    erhe::renderer::Primitive_renderer line_renderer = context.get_gizmo(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = protractor.line_stencil_reference,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );

    {
        // Step markers on a fixed grid of the protractor frame: small ticks
        // every 5 deg, medium every 10 deg, major every 45 deg (inner radii
        // as fractions of the ring radius so the marks scale with the
        // configurable ring size). The small / medium ticks are thinner than
        // the spokes and the ring so they stay background reference marks;
        // the majors keep the full spoke / sector widths. Only the ticks
        // inside the swept sector are drawn, in yellow: outside it the
        // dragged gizmo ring itself (Handle_visualizations) is the reference.
        constexpr float sector_tick_line_width = -1.0f;
        std::vector<erhe::renderer::Line>& inside_major_ticks = m_render_lines_a;
        std::vector<erhe::renderer::Line>& inside_minor_ticks = m_render_lines_b;
        inside_major_ticks.clear();
        inside_minor_ticks.clear();
        constexpr int tick_count = 72;  // one tick per 5 deg
        for (int i = 0; i < tick_count; ++i) {
            const float theta  = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(tick_count);
            const bool  major  = (i % 9 == 0);  // every 45 deg
            const bool  medium = (i % 2 == 0);  // every 10 deg
            const float r0     = major ? r1 * (5.0f / 6.0f) : medium ? r1 * 0.89f : r1 * 0.94f;
            const vec3  p0     = p + r0 * std::cos(theta) * side1 + r0 * std::sin(theta) * side2;
            const vec3  p1     = p + r1 * std::cos(theta) * side1 + r1 * std::sin(theta) * side2;
            if (!in_sector(theta)) {
                continue;
            }
            (major ? inside_major_ticks : inside_minor_ticks).push_back({p0, p1});
        }
        line_renderer.set_line_color(yellow);
        line_renderer.set_thickness(sector_tick_line_width);
        line_renderer.add_lines(inside_minor_ticks);
        line_renderer.set_thickness(sector_line_width);
        line_renderer.add_lines(inside_major_ticks);

        // Initial-angle indicator: full spoke from the center in yellow -
        // the sector boundary / delta color, like the current-angle
        // indicator drawn after the ring.
        const vec3 initial_dir = std::cos(a0) * side1 + std::sin(a0) * side2;
        line_renderer.set_thickness(axis_line_width);
        line_renderer.set_line_color(yellow);
        line_renderer.add_lines({{ p + r_sector_inner * initial_dir, p + r1 * initial_dir }});
    }

    // Circle (ring): only the part inside the swept sector - the sector's
    // outer edge - in yellow; the rest of the circle is the dragged gizmo
    // ring itself (Handle_visualizations). Segments are classified by
    // midpoint angle; the exact sector boundaries are marked by the
    // indicator spokes.
    {
        constexpr int segment_count = 200;
        std::vector<erhe::renderer::Line>& inside_segments = m_render_lines_a;
        inside_segments.clear();
        for (int i = 0; i < segment_count; ++i) {
            const float theta0 = glm::two_pi<float>() * static_cast<float>(i    ) / static_cast<float>(segment_count);
            const float theta1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segment_count);
            const vec3  p0     = p + r1 * std::cos(theta0) * side1 + r1 * std::sin(theta0) * side2;
            const vec3  p1     = p + r1 * std::cos(theta1) * side1 + r1 * std::sin(theta1) * side2;
            const float mid = 0.5f * (theta0 + theta1);
            if (in_sector(mid)) {
                inside_segments.push_back({p0, p1});
            }
        }
        line_renderer.set_thickness(sector_line_width);
        line_renderer.set_line_color(yellow);
        line_renderer.add_lines(inside_segments);
    }

    const auto snapped = p + r1 * std::cos(a1) * side1 + r1 * std::sin(a1) * side2;

    // Start and end markers: quarter arcs (the visible octant) on the
    // protractor sphere through the rotation axis, orthogonal to the rotation
    // plane, from the start / current position to the end of the rotation
    // axis on the camera's side, in the axis color. Opacity falls linearly
    // from full at the start / current position to zero at the configured
    // fade arc distance.
    {
        const float start_fade = glm::radians(context.app_context.editor_settings->transform_tool.rotate_start_marker_fade);
        const float end_fade   = glm::radians(context.app_context.editor_settings->transform_tool.rotate_end_marker_fade);
        const vec3  eye        = vec3{camera_node->position_in_world()};
        const vec3  toward     = (glm::dot(axis, eye - p) >= 0.0f) ? axis : -axis;
        const auto add_marker = [&](const float angle, const float fade) {
            if (!(fade > 0.0f)) {
                return;
            }
            constexpr int   marker_segment_count = 32;
            const float     quarter_turn         = glm::half_pi<float>();
            const vec3 direction = std::cos(angle) * side1 + std::sin(angle) * side2;
            const auto alpha_at = [fade](const float phi) -> float {
                return std::clamp(1.0f - (phi / fade), 0.0f, 1.0f);
            };
            vec3  previous       = p + r1 * direction;
            float previous_alpha = 1.0f;
            for (int i = 1; i <= marker_segment_count; ++i) {
                const float phi   = quarter_turn * static_cast<float>(i) / static_cast<float>(marker_segment_count);
                const vec3  point = p + r1 * (std::cos(phi) * direction + std::sin(phi) * toward);
                const float alpha = alpha_at(phi);
                if ((previous_alpha <= 0.0f) && (alpha <= 0.0f)) {
                    break;
                }
                line_renderer.add_line(
                    vec4{vec3{axis_color}, previous_alpha * axis_color.a}, sector_line_width, previous,
                    vec4{vec3{axis_color}, alpha * axis_color.a},          sector_line_width, point
                );
                previous       = point;
                previous_alpha = alpha;
            }
        };
        add_marker(a0, start_fade);
        add_marker(a1, end_fade);
    }

    // Swept-rotation sector fill from the initial (reference) direction to
    // the current snapped angle, between the dragged ring and the arc. Low alpha so
    // the delta text placed inside stays readable; the sector's outer edge is
    // the yellow arc above.
    if ((std::abs(snapped_angle) > 1e-4f) && (r_sector_inner < r1)) {
        constexpr float sector_step  = glm::two_pi<float>() / 200.0f;
        const int       sector_count = std::max(1, static_cast<int>(std::ceil(std::abs(snapped_angle) / sector_step)));
        std::vector<vec3>&     sector_positions = m_render_positions;
        std::vector<uint32_t>& sector_indices   = m_render_indices;
        sector_positions.clear();
        sector_indices.clear();
        // Annular sector: inner edge on the dragged ring, outer edge on the
        // protractor arc. Vertex 2 i is inner, 2 i + 1 outer.
        for (int i = 0; i <= sector_count; ++i) {
            const float theta     = a0 + snapped_angle * static_cast<float>(i) / static_cast<float>(sector_count);
            const vec3  direction = std::cos(theta) * side1 + std::sin(theta) * side2;
            sector_positions.push_back(p + r_sector_inner * direction);
            sector_positions.push_back(p + r1 * direction);
        }
        for (int i = 0; i < sector_count; ++i) {
            const uint32_t inner0 = static_cast<uint32_t>(2 * i);
            sector_indices.insert(sector_indices.end(), {inner0, inner0 + 1u, inner0 + 3u});
            sector_indices.insert(sector_indices.end(), {inner0, inner0 + 3u, inner0 + 2u});
        }
        erhe::renderer::Primitive_renderer triangle_renderer = context.get_gizmo(
            {erhe::graphics::Primitive_type::triangle, protractor.fill_stencil_reference, true, false}
        );
        triangle_renderer.add_triangles(mat4{1.0f}, vec4{vec3{yellow}, 0.14f}, sector_positions, sector_indices);
    }

    // Current-angle indicator spoke in yellow (sector boundary / delta
    // color) from the dragged ring out, and the rotation axis in the
    // rotation-axis color - two segments from the innermost ring outward,
    // alpha fading to zero at the ring, so the axis reads at its ends
    // without crossing the gizmo interior.
    line_renderer.set_thickness(axis_line_width);
    const vec3 current_dir = std::cos(a1) * side1 + std::sin(a1) * side2;
    line_renderer.add_lines(yellow, { { p + r_sector_inner * current_dir, snapped } } );
    if (r_axis_inner < r1) {
        const vec4 axis_clear{vec3{axis_color}, 0.0f};
        line_renderer.add_line(axis_color, axis_line_width, p - r1 * axis,           axis_clear, axis_line_width, p - r_axis_inner * axis);
        line_renderer.add_line(axis_clear, axis_line_width, p + r_axis_inner * axis, axis_color, axis_line_width, p + r1 * axis);
    }

    // Angle readout at the ring: the anchor's twist about the rotation axis
    // at drag start (swing-twist decomposition), printed just outside the
    // ring at the initial (reference) direction; the current value - initial
    // plus the snapped drag angle, so it stays continuous past +/-180 deg -
    // printed the same way at the current direction.
    erhe::renderer::Text_renderer* text_renderer = context.app_context.text_renderer;
    // viewport_scene_view null = headset render context: text readouts are
    // window-space, so no text in XR (for now).
    if ((text_renderer == nullptr) || !text_renderer->config.enabled || (context.camera == nullptr) || (context.viewport_scene_view == nullptr)) {
        return;
    }
    const float current = initial + snapped_angle;

    const auto projection_transforms = context.camera->projection_transforms(
        context.viewport,
        context.scene_view.get_reverse_depth(),
        context.scene_view.get_depth_range(),
        context.scene_view.get_conventions()
    );
    const mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();

    constexpr uint32_t white_abgr  = 0xffffffffu;
    const uint32_t     yellow_abgr =
        0xff000000u |
        (static_cast<uint32_t>(std::lround(255.0f * std::clamp(yellow.g, 0.0f, 1.0f))) << 8u) |
        static_cast<uint32_t>(std::lround(255.0f * std::clamp(yellow.r, 0.0f, 1.0f)));
    const float bisector_angle = a0 + 0.5f * snapped_angle;
    const auto get_place = [&](const float radius, const float angle) -> vec3 {
        return p + radius * (std::cos(angle) * side1 + std::sin(angle) * side2);
    };
    const auto get_clip = [&](const vec3& position_in_world) -> vec4 { return clip_from_world * vec4{position_in_world, 1.0f}; };
    const vec4  current_clip = get_clip(get_place(1.15f * r1, a1));
    const bool  is_in_view   = (current_clip.w > 0.0f) && (std::abs(current_clip.x) <= current_clip.w) && (std::abs(current_clip.y) <= current_clip.w);
    const float label_radius = (!is_in_view && (protractor.inner_readout_radius > 0.0f)) ? protractor.inner_readout_radius : (1.15f * r1);
    const auto is_in_front = [&](const float angle) -> bool { return get_clip(get_place(label_radius, angle)).w > 0.0f; };

    const auto project = [&](const vec3 position_in_world) -> vec3 {
        return context.viewport.project_to_screen_space(
            clip_from_world, position_in_world, 0.0f, 1.0f, context.scene_view.get_conventions()
        );
    };
    const vec3 initial_anchor = project(get_place(label_radius, a0));
    const vec3 current_anchor = project(get_place(label_radius, a1));
    const vec3 delta_anchor   = project(get_place(label_radius, bisector_angle));

    const std::string initial_text = fmt::format("{:.1f}\xc2\xb0", glm::degrees(initial));
    const std::string current_text = fmt::format("{:.1f}\xc2\xb0", glm::degrees(current));
    const std::string delta_text   = fmt::format("{:.1f}\xc2\xb0", glm::degrees(snapped_angle));

    // The initial and current labels stack away from each other vertically:
    // the on-screen upper one hangs its bottom edge on its anchor and the
    // lower one its top edge, so the two can touch but never overlap however
    // close the two ring directions get. Measure bounds are in font space
    // (pen origin at the baseline, y up); with a top-left framebuffer origin
    // the text renderer flips glyph y, so a font-space point y lands at
    // print_y - y on screen (print_y + y on bottom-left).
    const bool top_left = context.scene_view.get_framebuffer_origin() == erhe::math::Framebuffer_origin::top_left;
    struct Placed_label {
        glm::vec2 print_position;
        glm::vec2 rect_min;
        glm::vec2 rect_max;
    };
    // vertical_align: -1 = text above the anchor, +1 = below, 0 = ink box
    // centered on the anchor (not baseline-on-anchor: a baseline placement
    // hangs most of the text above the anchor, so it crowds whatever is
    // above it while leaving unused room below).
    const auto place = [&](const vec3& anchor, const erhe::ui::Rectangle& bounds, const int vertical_align) -> Placed_label {
        const float x_print  = anchor.x - 0.5f * bounds.size().x;
        const float y_center = 0.5f * (bounds.min().y + bounds.max().y);
        if (top_left) {
            float y_print = anchor.y + y_center;
            if (vertical_align < 0) { y_print = anchor.y + bounds.min().y; }
            if (vertical_align > 0) { y_print = anchor.y + bounds.max().y; }
            return Placed_label{
                {x_print, y_print},
                {x_print + bounds.min().x, y_print - bounds.max().y},
                {x_print + bounds.max().x, y_print - bounds.min().y}
            };
        }
        float y_print = anchor.y - y_center;
        if (vertical_align < 0) { y_print = anchor.y - bounds.min().y; }
        if (vertical_align > 0) { y_print = anchor.y - bounds.max().y; }
        return Placed_label{
            {x_print, y_print},
            {x_print + bounds.min().x, y_print + bounds.min().y},
            {x_print + bounds.max().x, y_print + bounds.max().y}
        };
    };

    const bool initial_is_upper = top_left
        ? (initial_anchor.y <= current_anchor.y)
        : (initial_anchor.y >= current_anchor.y);
    const Placed_label placed_initial = place(initial_anchor, text_renderer->measure(initial_text), initial_is_upper ? -1 : +1);
    const Placed_label placed_current = place(current_anchor, text_renderer->measure(current_text), initial_is_upper ? +1 : -1);
    const Placed_label placed_delta   = place(delta_anchor,   text_renderer->measure(delta_text),   0);

    // The delta label is skipped when it cannot be shown without running
    // into the initial or current label. The test is a rect intersection, so
    // horizontal separation counts as fitting just like vertical separation.
    const auto overlaps = [](const Placed_label& a, const Placed_label& b) -> bool {
        constexpr float padding = 2.0f;
        return
            (a.rect_min.x - padding < b.rect_max.x) && (a.rect_max.x + padding > b.rect_min.x) &&
            (a.rect_min.y - padding < b.rect_max.y) && (a.rect_max.y + padding > b.rect_min.y);
    };
    const bool delta_fits = !overlaps(placed_delta, placed_initial) && !overlaps(placed_delta, placed_current);

    if (is_in_front(a0)) {
        text_renderer->print(vec3{placed_initial.print_position, -initial_anchor.z}, white_abgr, initial_text);
    }
    if (is_in_front(a1)) {
        text_renderer->print(vec3{placed_current.print_position, -current_anchor.z}, white_abgr, current_text);
    }
    if (delta_fits && is_in_front(bisector_angle)) {
        text_renderer->print(vec3{placed_delta.print_position, -delta_anchor.z}, yellow_abgr, delta_text);
    }
}

} // namespace editor
