#include "level/kit_handle_view.hpp"

#include "config/generated/debug_visualizations_settings.hpp"
#include "level/kit_handle_readout.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "transform/handle_visualizations.hpp"

#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace editor {

namespace {

constexpr float c_idle_segment_strength{0.6f};   // an idle line's segment against its bar
constexpr float c_direction_line_length{1.8f};   // each way through a hovered face handle's grip, in its half sizes
constexpr float c_point_mark_size      {0.5f};   // of a point handle, against the other kinds: its arms need the room
constexpr float c_arm_length           {8.0f};   // of a point handle, in its half sizes, as is where they begin
constexpr float c_arm_begin            {2.0f};
constexpr float c_text_ascent          {0.75f};  // of the readout's text, in its font size, as are the next two
constexpr float c_text_descent         {0.25f};
constexpr float c_readout_margin       {0.35f};  // from the lines of the handle; with the ascent less than the step of a line
constexpr int   c_turn_segment_limit   {64};
constexpr float c_eye_pull             {0.003f}; // of the distance
constexpr float c_orthographic_pixels  {1000.0f}; // an orthographic view sizes a handle as a perspective one does at this many pixels

// So many that a segment is at most half a pixel off the arc.
[[nodiscard]] auto get_arc_segment_count(const Kit_view_handle& handle) -> int
{
    constexpr float max_pixels_off = 0.5f;
    const float radius        = (handle.world_per_pixel > 0.0f) ? (std::max(glm::length(handle.arc_u), glm::length(handle.arc_v)) / handle.world_per_pixel) : 0.0f;
    const float turn_segments = std::clamp(glm::pi<float>() * std::sqrt(radius / (2.0f * max_pixels_off)), 12.0f, static_cast<float>(c_turn_segment_limit));
    const float turns         = std::min(std::abs(handle.angle) / glm::two_pi<float>(), 1.0f);
    return std::clamp(static_cast<int>(std::ceil(turns * turn_segments)), 1, c_turn_segment_limit);
}

enum class Handle_pass : unsigned int {
    visible = 0,
    hidden
};

// Over the connector indicators and the gizmo rings (2), under the gizmo arrows (4); the fill is under every line. The
// x-ray hidden pass draws at full strength, so the alpha carries the hidden strength.
[[nodiscard]] auto get_renderer(
    const Render_context&                context,
    const erhe::graphics::Primitive_type type,
    const unsigned int                   stencil_reference,
    const Handle_pass                    pass
) -> erhe::renderer::Primitive_renderer
{
    const bool hidden = (pass == Handle_pass::hidden);
    return context.get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = type,
            .stencil_reference = stencil_reference,
            .draw_visible      = !hidden,
            .draw_hidden       = hidden,
            .xray              = hidden
        }
    );
}

[[nodiscard]] auto faded(const glm::vec4& color, const float strength) -> glm::vec4
{
    return glm::vec4{glm::vec3{color}, strength * color.a};
}

} // anonymous namespace

Kit_handle_eye::Kit_handle_eye(const erhe::scene::Camera& camera)
    : position    {camera.position_in_world()}
    , back        {glm::normalize(glm::vec3{camera.world_from_node()[2]})}
    , orthographic{(camera.projection() != nullptr) && camera.projection()->is_orthographic()}
{
}

auto Kit_handle_eye::get_to_eye(const glm::vec3& from) const -> glm::vec3
{
    return orthographic ? back : glm::normalize(position - from);
}

auto make_kit_view_handle(
    const Scene_view&                 scene_view,
    const Kit_handle_eye&             eye,
    const Debug_visualizations_style& style,
    const Kit_world_handle&           handle,
    const Kit_handle_drag_state       drag_state
) -> std::optional<Kit_view_handle>
{
    const float scale    = glm::length(handle.direction);
    const float scale_u  = glm::length(handle.axis_u);
    const float scale_v  = glm::length(handle.axis_v);
    const float distance = glm::distance(eye.position, handle.grip);
    if (!(scale > 0.0f) || !(scale_u > 0.0f) || !(scale_v > 0.0f) || !(distance > 0.0f)) {
        return std::nullopt;
    }
    const float     world_per_pixel = scene_view.get_projection_scale(distance) / 500.0f; // it is 500 x world units per pixel
    const float     size_distance   = eye.orthographic ? (c_orthographic_pixels * world_per_pixel) : distance;
    const glm::vec3 to_eye          = eye.get_to_eye(handle.grip);
    Kit_view_handle result{
        .kind            = handle.kind,
        .grip            = handle.grip,
        .direction       = handle.direction / scale,
        .world_per_pixel = world_per_pixel,
        .pull            = (c_eye_pull * size_distance) * to_eye
    };
    // Along the line of sight a drag has no usable motion; a drag that runs keeps its handle.
    const glm::vec3 across = glm::cross(result.direction, to_eye);
    const float     sine   = glm::length(across);
    if ((sine < c_kit_handle_min_direction_sine) && ((result.kind == Kit_view_handle_kind::face) || (result.kind == Kit_view_handle_kind::line)) && (drag_state != Kit_handle_drag_state::dragged)) {
        return std::nullopt;
    }
    const float idle_share = (style.parameter_handle_hover_size > 0.0f)
        ? std::clamp(style.parameter_handle_idle_size / style.parameter_handle_hover_size, 0.0f, 1.0f)
        : 0.0f;
    result.half_sizes = glm::vec2{style.parameter_handle_hover_size * size_distance};
    if (result.kind == Kit_view_handle_kind::face) {
        result.side_u    = handle.axis_u / scale_u;
        result.side_v    = handle.axis_v / scale_v;
        result.face      = handle.side_center;
        result.face_u    = handle.side_half_extents.x * handle.axis_u;
        result.face_v    = handle.side_half_extents.y * handle.axis_v;
        // The grip may stand off the side's center: the rectangle stays on the side.
        const glm::vec2 room  = glm::max(handle.side_half_extents - glm::abs(handle.grip_on_side), glm::vec2{0.0f}) * glm::vec2{scale_u, scale_v};
        const float     limit = c_kit_handle_face_size_limit * std::min(glm::length(result.face_u), glm::length(result.face_v));
        result.half_sizes = glm::min(glm::min(result.half_sizes, glm::vec2{limit}), room);
    } else if (result.kind == Kit_view_handle_kind::arc) {
        result.center = handle.center;
        result.arc_u  = handle.axis_u;
        result.arc_v  = handle.axis_v;
        result.angle  = handle.angle;
        result.side_u = glm::normalize(handle.grip - handle.center);
        result.side_v = result.direction;
    } else if (result.kind == Kit_view_handle_kind::point) {
        result.half_sizes *= c_point_mark_size;
        const glm::vec3 up = (std::abs(to_eye.y) < 0.99f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
        result.side_u = glm::normalize(glm::cross(up, to_eye));
        result.side_v = glm::cross(to_eye, result.side_u);
        for (std::size_t i = 0; i < handle.arms.size(); ++i) {
            const float length = glm::length(handle.arms[i].direction);
            if (!(length > 0.0f)) {
                continue;
            }
            const glm::vec3 unit = handle.arms[i].direction / length;
            if ((glm::length(glm::cross(unit, to_eye)) >= c_kit_handle_min_direction_sine) || (drag_state == Kit_handle_drag_state::dragged)) {
                result.arms[i] = Kit_handle_arm{.direction = (c_arm_length * result.half_sizes.x) * unit, .color = handle.arms[i].color};
            }
        }
    } else {
        result.start  = handle.start;
        result.side_u = (sine > 1.0e-4f) ? (across / sine) : (handle.axis_u / scale_u);
    }
    result.idle_half_sizes = idle_share * result.half_sizes;
    return result;
}

auto pick_kit_handle(
    const Kit_view_handle& handle,
    const glm::vec3&       ray_origin,
    const glm::vec3&       ray_direction,
    const float            nearest_t
) -> std::optional<Kit_handle_hit>
{
    float      best_t{nearest_t};
    const auto pick_segment = [&](const glm::vec3& a, const glm::vec3& b, const float reach) {
        float     t       {0.0f};
        float     distance{0.0f};
        glm::vec3 closest {0.0f};
        if (ray_segment_distance(ray_origin, ray_direction, a, b, t, closest, distance) && (distance <= reach) && (t < best_t)) {
            best_t = t;
        }
    };
    const glm::vec3 u = handle.half_sizes.x * handle.side_u;
    if (handle.kind == Kit_view_handle_kind::point) {
        const float margin = glm::length(handle.pull);
        const float reach  = c_kit_handle_line_pick_pixels * handle.world_per_pixel;
        pick_segment(handle.grip - (0.5f * u), handle.grip + (0.5f * u), std::max(reach, handle.half_sizes.y));
        if (best_t < nearest_t) { // the mark wins over the arms that begin at it
            return Kit_handle_hit{.t = best_t, .margin = margin};
        }
        int part{c_kit_handle_whole};
        for (std::size_t i = 0; i < handle.arms.size(); ++i) {
            const float before = best_t;
            if (glm::length(handle.arms[i].direction) > 0.0f) {
                pick_segment(handle.grip, handle.grip + handle.arms[i].direction, reach);
            }
            if (best_t < before) {
                part = static_cast<int>(i);
            }
        }
        return (part == c_kit_handle_whole) ? std::optional<Kit_handle_hit>{} : Kit_handle_hit{.t = best_t, .margin = margin, .part = part};
    }
    if (handle.kind != Kit_view_handle_kind::face) {
        const float reach = c_kit_handle_line_pick_pixels * handle.world_per_pixel;
        pick_segment(handle.grip - u, handle.grip + u, reach);
        if (handle.kind == Kit_view_handle_kind::arc) {
            const glm::vec3 v = handle.half_sizes.y * handle.side_v;
            pick_segment(handle.grip - v, handle.grip + v, reach);
        }
    } else {
        const glm::vec3 v           = handle.half_sizes.y * handle.side_v;
        const glm::vec3 normal      = glm::cross(handle.side_u, handle.side_v);
        const float     normal_dot  = glm::dot(normal, normal);
        const float     denominator = glm::dot(normal, ray_direction);
        if ((normal_dot > 0.0f) && (std::abs(denominator) > 1.0e-5f)) {
            const float     t      = glm::dot(handle.grip - ray_origin, normal) / denominator;
            const glm::vec3 offset = ray_origin + (t * ray_direction) - handle.grip;
            // The coordinates along the sides, which a sheared piece does not keep perpendicular.
            const float     a      = glm::dot(glm::cross(offset, handle.side_v), normal) / normal_dot;
            const float     b      = glm::dot(glm::cross(handle.side_u, offset), normal) / normal_dot;
            if ((t > 0.0f) && (t < best_t) && (std::abs(a) <= handle.half_sizes.x) && (std::abs(b) <= handle.half_sizes.y)) {
                best_t = t;
            }
        }
        // Seen edge on or from afar the rectangle is thinner than the least pick width: its rim's reach makes up for it.
        const float longer      = std::max(glm::length(glm::cross(u, ray_direction)), glm::length(glm::cross(v, ray_direction)));
        const float half_width  = (longer > 0.0f) ? (std::abs(glm::dot(glm::cross(u, v), ray_direction)) / longer) : 0.0f;
        const float reach       = (0.5f * c_kit_handle_face_pick_pixels * handle.world_per_pixel) - half_width;
        if (reach > 0.0f) {
            const std::array<glm::vec3, 4> corners{handle.grip - u - v, handle.grip + u - v, handle.grip + u + v, handle.grip - u + v};
            for (std::size_t i = 0; i < 4; ++i) {
                pick_segment(corners[i], corners[(i + 1) % 4], reach);
            }
        }
    }
    if (!(best_t < nearest_t)) {
        return std::nullopt;
    }
    return Kit_handle_hit{.t = best_t, .margin = glm::length(handle.pull)};
}

auto is_kit_handle_covered(
    const Hover_entry&             content,
    const erhe::scene::Mesh* const own_mesh,
    const glm::vec3&               ray_origin,
    const glm::vec3&               ray_direction,
    const Kit_handle_hit&          hit
) -> bool
{
    if (!content.valid || !content.position.has_value()) {
        return false;
    }
    if ((own_mesh != nullptr) && (content.scene_mesh_weak.lock().get() == own_mesh)) {
        return false;
    }
    // A handle lies on a surface, and so on one that touches or shares it: only a hit more than the margin nearer is in front.
    const float content_t = glm::dot(content.position.value() - ray_origin, ray_direction) / glm::dot(ray_direction, ray_direction);
    return content_t < (hit.t - hit.margin);
}

Kit_handle_painter::Kit_handle_painter(const Render_context& context, const Debug_visualizations_style& style)
    : m_style          {style}
    , m_hidden_strength{std::clamp(style.point_hidden_strength, 0.0f, 1.0f)}
    , m_visible_lines  {get_renderer(context, erhe::graphics::Primitive_type::line,     3, Handle_pass::visible)}
    , m_hidden_lines   {get_renderer(context, erhe::graphics::Primitive_type::line,     3, Handle_pass::hidden)}
    , m_visible_fill   {get_renderer(context, erhe::graphics::Primitive_type::triangle, 1, Handle_pass::visible)}
    , m_hidden_fill    {get_renderer(context, erhe::graphics::Primitive_type::triangle, 1, Handle_pass::hidden)}
{
}

void Kit_handle_painter::add_line(const glm::vec4& color, const float width, const glm::vec3& a, const glm::vec3& b)
{
    m_visible_lines.add_line(color, width, a + m_pull, color, width, b + m_pull);
    if (m_hidden_strength > 0.0f) {
        const glm::vec4 hidden_color = faded(color, m_hidden_strength);
        m_hidden_lines.add_line(hidden_color, width, a + m_pull, hidden_color, width, b + m_pull);
    }
}

void Kit_handle_painter::add_arms(const Kit_view_handle& handle, const float strength, const float width, const int skipped_part)
{
    for (std::size_t i = 0; i < handle.arms.size(); ++i) {
        const Kit_handle_arm& arm = handle.arms[i];
        if ((glm::length(arm.direction) > 0.0f) && (static_cast<int>(i) != skipped_part)) {
            add_line(faded(arm.color, strength), width, handle.grip + ((c_arm_begin / c_arm_length) * arm.direction), handle.grip + arm.direction);
        }
    }
}

void Kit_handle_painter::add_arc(const glm::vec4& color, const float width, const Kit_view_handle& handle)
{
    const float     span  = std::clamp(handle.angle, -glm::two_pi<float>(), glm::two_pi<float>());
    const int       count = get_arc_segment_count(handle);
    glm::vec3       a     = handle.center + handle.arc_u;
    for (int i = 1; i <= count; ++i) {
        const float     angle = span * static_cast<float>(i) / static_cast<float>(count);
        const glm::vec3 b     = handle.center + (std::cos(angle) * handle.arc_u) + (std::sin(angle) * handle.arc_v);
        add_line(color, width, a, b);
        a = b;
    }
}

void Kit_handle_painter::add_rectangle(const glm::vec4& color, const float width, const glm::vec3& center, const glm::vec3& u, const glm::vec3& v)
{
    add_line(color, width, center - u - v, center + u - v);
    add_line(color, width, center + u - v, center + u + v);
    add_line(color, width, center + u + v, center - u + v);
    add_line(color, width, center - u + v, center - u - v);
}

void Kit_handle_painter::draw_idle(const Kit_view_handle& handle)
{
    m_pull = handle.pull;
    const glm::vec4& color = m_style.parameter_handle_idle_color;
    const float      width = m_style.parameter_handle_idle_width;
    const glm::vec3  u     = handle.idle_half_sizes.x * handle.side_u;
    if (handle.kind == Kit_view_handle_kind::face) {
        add_rectangle(color, width, handle.grip, u, handle.idle_half_sizes.y * handle.side_v);
        return;
    }
    if (handle.kind == Kit_view_handle_kind::arc) {
        const glm::vec3 v     = handle.idle_half_sizes.y * handle.side_v;
        const glm::vec4 faint = faded(color, c_idle_segment_strength);
        add_arc (faint, width, handle);
        add_line(faint, width, handle.center, handle.center + handle.arc_u);
        add_line(faint, width, handle.center, handle.grip);
        add_line(color, width, handle.grip - u, handle.grip + u);
        add_line(color, width, handle.grip - v, handle.grip + v);
        return;
    }
    if (handle.kind == Kit_view_handle_kind::point) {
        add_rectangle(color, width, handle.grip, u, handle.idle_half_sizes.y * handle.side_v);
        add_arms(handle, c_idle_segment_strength, width, c_kit_handle_whole);
        return;
    }
    add_line(faded(color, c_idle_segment_strength), width, handle.start, handle.grip);
    add_line(color, width, handle.grip - u, handle.grip + u);
}

void Kit_handle_painter::draw_highlighted(const Kit_view_handle& handle)
{
    m_pull = handle.pull;
    const glm::vec4& color = m_style.parameter_handle_hover_color;
    const float      width = m_style.parameter_handle_hover_width;
    const glm::vec3  u     = handle.half_sizes.x * handle.side_u;
    if (handle.kind == Kit_view_handle_kind::line) {
        add_line(color, width, handle.start, handle.grip);
        add_line(color, width, handle.grip - u, handle.grip + u);
        return;
    }
    const glm::vec3 v = handle.half_sizes.y * handle.side_v;
    if (handle.kind == Kit_view_handle_kind::point) {
        const bool is_whole = (handle.highlighted_part == c_kit_handle_whole);
        add_rectangle(color, is_whole ? width : m_style.parameter_handle_idle_width, handle.grip, u, v);
        add_arms(handle, 1.0f, is_whole ? width : m_style.parameter_handle_idle_width, handle.highlighted_part);
        if (!is_whole) {
            const glm::vec3& direction = handle.arms[static_cast<std::size_t>(handle.highlighted_part)].direction;
            add_line(color, width, handle.grip + ((c_arm_begin / c_arm_length) * direction), handle.grip + direction);
        }
        return;
    }
    if (handle.kind == Kit_view_handle_kind::arc) {
        add_arc (color, width, handle);
        add_line(color, m_style.parameter_handle_idle_width, handle.center, handle.center + handle.arc_u);
        add_line(color, m_style.parameter_handle_idle_width, handle.center, handle.grip);
        add_line(color, width, handle.grip - u, handle.grip + u);
        add_line(color, width, handle.grip - v, handle.grip + v);
        return;
    }
    const glm::vec3 d = (c_direction_line_length * std::max(handle.half_sizes.x, handle.half_sizes.y)) * handle.direction;
    add_rectangle(color, m_style.parameter_handle_idle_width, handle.face, handle.face_u, handle.face_v);
    add_rectangle(color, width, handle.grip, u, v);
    add_line(color, width, handle.grip - d, handle.grip + d);
    const float fill_strength = std::clamp(m_style.parameter_handle_fill_strength, 0.0f, 1.0f);
    if (fill_strength > 0.0f) {
        const std::array<glm::vec3, 4> corners{m_pull + handle.grip - u - v, m_pull + handle.grip + u - v, m_pull + handle.grip + u + v, m_pull + handle.grip - u + v};
        const glm::vec4 fill_color   = faded(color, fill_strength);
        const glm::vec4 hidden_color = faded(fill_color, m_hidden_strength);
        m_visible_fill.add_triangle(glm::mat4{1.0f}, fill_color,   corners[0], corners[1], corners[2]);
        m_visible_fill.add_triangle(glm::mat4{1.0f}, fill_color,   corners[0], corners[2], corners[3]);
        m_hidden_fill .add_triangle(glm::mat4{1.0f}, hidden_color, corners[0], corners[1], corners[2]);
        m_hidden_fill .add_triangle(glm::mat4{1.0f}, hidden_color, corners[0], corners[2], corners[3]);
    }
}

namespace {

// The lines of the handle on the screen: its mark, and what goes out from it.
void add_handle_lines(const Viewport_scene_view& viewport_scene_view, const Kit_view_handle& handle, Kit_readout_obstacles& out_obstacles)
{
    const auto add_line = [&viewport_scene_view, &out_obstacles](const glm::vec3& a, const glm::vec3& b) {
        const std::optional<glm::vec3> window_a = viewport_scene_view.project_to_viewport(a);
        const std::optional<glm::vec3> window_b = viewport_scene_view.project_to_viewport(b);
        // Behind the eye the depth is outside its range.
        const auto is_in_front = [](const std::optional<glm::vec3>& p) { return p.has_value() && (p.value().z >= 0.0f) && (p.value().z <= 1.0f); };
        if (is_in_front(window_a) && is_in_front(window_b)) {
            out_obstacles.add_line(glm::vec2{window_a.value()}, glm::vec2{window_b.value()});
        }
    };
    const glm::vec3 u = handle.half_sizes.x * handle.side_u;
    const glm::vec3 v = handle.half_sizes.y * handle.side_v;
    switch (handle.kind) {
        case Kit_view_handle_kind::line: {
            add_line(handle.start, handle.grip);
            add_line(handle.grip - u, handle.grip + u);
            break;
        }
        case Kit_view_handle_kind::arc: {
            const float span  = std::clamp(handle.angle, -glm::two_pi<float>(), glm::two_pi<float>());
            const int   count = get_arc_segment_count(handle);
            glm::vec3   a     = handle.center + handle.arc_u;
            for (int i = 1; i <= count; ++i) {
                const float     angle = span * static_cast<float>(i) / static_cast<float>(count);
                const glm::vec3 b     = handle.center + (std::cos(angle) * handle.arc_u) + (std::sin(angle) * handle.arc_v);
                add_line(a, b);
                a = b;
            }
            add_line(handle.center, handle.center + handle.arc_u);
            add_line(handle.center, handle.grip);
            add_line(handle.grip - u, handle.grip + u);
            add_line(handle.grip - v, handle.grip + v);
            break;
        }
        case Kit_view_handle_kind::point:
        case Kit_view_handle_kind::face: {
            // The diagonals too: a box inside the mark is on no side of it.
            add_line(handle.grip - u - v, handle.grip + u - v);
            add_line(handle.grip + u - v, handle.grip + u + v);
            add_line(handle.grip + u + v, handle.grip - u + v);
            add_line(handle.grip - u + v, handle.grip - u - v);
            add_line(handle.grip - u - v, handle.grip + u + v);
            add_line(handle.grip + u - v, handle.grip - u + v);
            for (const Kit_handle_arm& arm : handle.arms) {
                if (glm::length(arm.direction) > 0.0f) {
                    add_line(handle.grip, handle.grip + arm.direction);
                }
            }
            break;
        }
    }
}

} // anonymous namespace

void draw_kit_handle_readout(
    const Render_context&           context,
    erhe::renderer::Text_renderer&  text_renderer,
    const Kit_view_handle&          handle,
    const std::optional<glm::vec3>& pointer_position,
    const std::string&              value,
    const std::string&              change
)
{
    const Viewport_scene_view* const viewport_scene_view = context.viewport_scene_view; // null in XR, which shows no text
    if (!text_renderer.config.enabled || (viewport_scene_view == nullptr)) {
        return;
    }
    const float     font_size = text_renderer.font_size();
    const float     line_step = 1.15f * font_size;                // Hover_tool::tool_render()'s, as is the inset
    const glm::vec2 inset     {3.5f * font_size, 0.0f};
    const std::optional<glm::vec3> anchor = viewport_scene_view->project_to_viewport(pointer_position.value_or(handle.grip));
    if (!anchor.has_value()) {
        return;
    }
    // Text is drawn up from its base line; its lines go toward larger y, whichever way that is on the screen.
    const bool            is_y_down    = context.scene_view.get_conventions().framebuffer_origin == erhe::math::Framebuffer_origin::top_left;
    // Below the line where Hover_tool names what is under the pointer.
    glm::vec2             position     = glm::vec2{anchor.value()} + inset + glm::vec2{0.0f, line_step};
    const float           value_width  = static_cast<float>(text_renderer.measure(value).size().x);
    const float           change_width = change.empty() ? 0.0f : static_cast<float>(text_renderer.measure(change).size().x);
    const float           width        = std::max(value_width, change_width);
    Kit_readout_obstacles obstacles;
    add_handle_lines(*viewport_scene_view, handle, obstacles);
    const Hover_entry* const entry = context.scene_view.get_nearest_hover(
        context.scene_view.get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::grid_bit | Hover_entry::rendertarget_bit)
    );
    const std::optional<glm::vec3> pointer = ((entry != nullptr) && entry->position.has_value())
        ? viewport_scene_view->project_to_viewport(entry->position.value())
        : std::nullopt;
    if (pointer.has_value()) {
        const glm::vec2 name       = glm::vec2{pointer.value()} + inset;
        const float     name_width = static_cast<float>(text_renderer.measure(entry->get_name()).size().x);
        const bool      beside     = (position.x > (name.x + name_width)) || ((position.x + width) < name.x);
        const bool      above      = (position.y + (2.0f * line_step)) <= name.y;
        if (!pointer_position.has_value() && !beside && !above && (position.y < (name.y + line_step))) {
            position.y = name.y + line_step;
        }
        const float     name_top   = is_y_down ? -c_text_ascent : c_text_ascent;
        obstacles.add_line(name, name + glm::vec2{name_width, 0.0f});
        obstacles.add_line(name + glm::vec2{0.0f, name_top * font_size}, name + glm::vec2{name_width, name_top * font_size});
    }
    const float                 above_base = c_readout_margin + (is_y_down ? c_text_ascent : c_text_descent);
    const float                 below_base = c_readout_margin + (is_y_down ? c_text_descent : c_text_ascent);
    const float                 last_line  = change.empty() ? 0.0f : line_step;
    const erhe::math::Viewport& viewport   = viewport_scene_view->get_projection_viewport();
    const glm::vec2             origin     {static_cast<float>(viewport.x), static_cast<float>(viewport.y)};
    position += get_clear_shift(
        Kit_readout_place{
            .box        = {
                .lo = position - (font_size * glm::vec2{c_readout_margin, above_base}),
                .hi = position + glm::vec2{width, last_line} + (font_size * glm::vec2{c_readout_margin, below_base})
            },
            .left_shift = (2.0f * (anchor.value().x - position.x)) - width,
            .step       = 0.25f * line_step,
            .bounds     = {.lo = origin, .hi = origin + glm::vec2{static_cast<float>(viewport.width), static_cast<float>(viewport.height)}}
        },
        obstacles.get_lines()
    );
    text_renderer.print(glm::vec3{position, -0.5f}, 0xffffffffu, value); // abgr
    if (!change.empty()) {
        text_renderer.print(glm::vec3{position.x, position.y + line_step, -0.5f}, 0xff00ffffu, change);
    }
}

} // namespace editor
