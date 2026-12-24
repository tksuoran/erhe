#include "transform/rotate_rings.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"

#include "erhe_scene/camera.hpp"
#include "erhe_scene/projection.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr float c_frame_gizmo_radius {0.36f}; // at rest, of the transform gizmo's rings: those of the points of a face stay apart
constexpr float c_frame_gizmo_spacing{0.1f};  // between the gizmos of one point
constexpr float c_large_disc_radius  {0.1f};  // of the transform gizmo's rings
constexpr float c_side_inset         {0.9f};  // of the way to a side of the view: less room beside a sphere is none
constexpr int   c_large_segments     {48};    // of a ring as large as the transform gizmo's; a wide line of many short ones is uneven
constexpr int   c_most_segments      {192};

} // anonymous namespace

auto make_ring_frames(const glm::mat3& axes) -> std::array<glm::mat3, 3>
{
    std::array<glm::mat3, 3> frames;
    for (int k = 0; k < 3; ++k) {
        frames[k] = glm::mat3{axes[k], axes[(k + 1) % 3], axes[(k + 2) % 3]};
    }
    return frames;
}

auto Rotate_rings::get_sample_angle(const int sample, const int sample_count) -> float
{
    return glm::two_pi<float>() * static_cast<float>(sample) / static_cast<float>(sample_count);
}

auto Rotate_rings::get_point(const int ring, const float angle) const -> glm::vec3
{
    return center + (radii[ring] * ((std::cos(angle) * frames[ring][1]) + (std::sin(angle) * frames[ring][2])));
}

// The shown rings are treated as a ball of discs (mutually perpendicular except for the Euler gimbal); a hidden ring's disc
// covers nothing.
auto Rotate_rings::is_occluded(const glm::vec3& point, const int ring) const -> bool
{
    const glm::vec3 eye_to_point = point - eye;
    const float sight_length = glm::length(eye_to_point);
    for (int other = 0; other < 3; ++other) {
        if ((other == ring) || !shown[other]) {
            continue;
        }
        const glm::vec3 n     = frames[other][0];
        const float denom = glm::dot(eye_to_point, n);
        if (std::abs(denom) < 1.0e-6f * sight_length) {
            continue; // sight line grazes the disc plane
        }
        // t == 1 is the ring point itself; the rings cross the other discs'
        // planes exactly on the disc boundary, so exclude the endpoint.
        const float t = glm::dot(center - eye, n) / denom;
        if ((t <= 0.0f) || (t >= 1.0f - 1.0e-3f)) {
            continue;
        }
        const glm::vec3 q = eye + t * eye_to_point;
        if (glm::length(q - center) <= radii[other]) {
            return true;
        }
    }
    return false;
}

void Rotate_rings::append_ring(const int ring, const int sample_count, std::vector<erhe::renderer::Line>& out) const
{
    glm::vec3 previous        {0.0f};
    bool      previous_visible{false};
    for (int i = 0; i <= sample_count; ++i) {
        const glm::vec3 point   = get_point(ring, get_sample_angle(i, sample_count));
        const bool      visible = (arcs == Ring_arcs::all) || !is_occluded(point, ring);
        if ((i > 0) && visible && previous_visible) {
            out.push_back({previous, point});
        }
        previous         = point;
        previous_visible = visible;
    }
}

// Appends the parts of segment [a, b] not hidden behind the discs of the
// SHOWN rings (is_occluded()) to `out`. Analytic: along the
// segment, occlusion by a disc can only change where the segment crosses the
// disc plane (a linear equation in the segment parameter s) or where the
// eye's projection of the segment onto the disc plane crosses the disc
// boundary. With P(s) = a + s (b - a), d(s) = dot(P(s) - eye, n) and
// h = dot(center - eye, n), the projection is Q(s) = eye + (h / d(s)) (P(s) - eye),
// and |Q(s) - center| = r becomes the quadratic
// |d(s) (eye - center) + h (P(s) - eye)|^2 = r^2 d(s)^2. Between consecutive
// breakpoints the occlusion state is constant, so one exact point test per
// sub-segment classifies it.
void Rotate_rings::append_unoccluded_segment(const glm::vec3& a, const glm::vec3& b, std::vector<erhe::renderer::Line>& out) const
{
    std::array<float, 11> breakpoints{};
    std::size_t           count = 0;
    breakpoints[count++] = 0.0f;
    breakpoints[count++] = 1.0f;
    const auto add_breakpoint = [&](const float s) {
        if (std::isfinite(s) && (s > 0.0f) && (s < 1.0f)) {
            breakpoints[count++] = s;
        }
    };
    const glm::vec3 ab = b - a;
    for (int other = 0; other < 3; ++other) {
        if (!shown[other]) {
            continue;
        }
        const glm::vec3 n  = frames[other][0];
        const float h  = glm::dot(center - eye, n);
        const float d0 = glm::dot(a - eye, n);
        const float d1 = glm::dot(ab, n);
        if (d1 != 0.0f) {
            add_breakpoint((h - d0) / d1);
        }
        const glm::vec3 v0 = (d0 * (eye - center)) + (h * (a - eye));
        const glm::vec3 v1 = (d1 * (eye - center)) + (h * ab);
        const float r2 = radii[other] * radii[other];
        const float qa = glm::dot(v1, v1) - (r2 * d1 * d1);
        const float qb = 2.0f * (glm::dot(v0, v1) - (r2 * d0 * d1));
        const float qc = glm::dot(v0, v0) - (r2 * d0 * d0);
        if (qa != 0.0f) {
            const float discriminant = (qb * qb) - (4.0f * qa * qc);
            if (discriminant >= 0.0f) {
                const float root = std::sqrt(discriminant);
                add_breakpoint((-qb - root) / (2.0f * qa));
                add_breakpoint((-qb + root) / (2.0f * qa));
            }
        } else if (qb != 0.0f) {
            add_breakpoint(-qc / qb);
        }
    }
    std::sort(breakpoints.begin(), breakpoints.begin() + count);
    for (std::size_t i = 0; (i + 1) < count; ++i) {
        const float s0 = breakpoints[i];
        const float s1 = breakpoints[i + 1];
        if ((s1 - s0) <= 1.0e-6f) {
            continue;
        }
        const glm::vec3 mid = a + (0.5f * (s0 + s1)) * ab;
        if (!is_occluded(mid, -1)) {
            out.push_back({a + s0 * ab, a + s1 * ab});
        }
    }
}

auto Frame_gizmo_view::get_unit(const glm::vec3& position) const -> float
{
    return unit_offset + (unit_slope * glm::distance(camera_position, position));
}

auto Frame_gizmo_view::get_eye(const glm::vec3& position) const -> glm::vec3
{
    // As Handle_visualizations::get_eye().
    return is_orthographic ? (position + (1000.0f * ring_radius * get_unit(position) * camera_back)) : camera_position;
}

auto Frame_gizmo_view::get_rest_radius(const glm::vec3& position, const std::size_t index, const std::size_t count) const -> float
{
    // Of many the largest is twice the smallest.
    const float base = c_frame_gizmo_radius * ring_radius;
    const float step = (count > 1) ? std::min(c_frame_gizmo_spacing * ring_radius, base / static_cast<float>(count - 1)) : 0.0f;
    return get_unit(position) * (base + (static_cast<float>(index) * step));
}

auto Frame_gizmo_view::get_large_disc_radius(const glm::vec3& position) const -> float
{
    return c_large_disc_radius * ring_radius * get_unit(position);
}

auto Frame_gizmo_view::get_large_segment_count(const glm::vec3& center, const float radius) const -> int
{
    // A segment leaves the circle by the same part of a pixel at every size, where the ring is nearest to the eye.
    const float nearest = std::max(0.0f, glm::distance(camera_position, center) - radius);
    const float usual   = ring_radius * (unit_offset + (unit_slope * nearest));
    const float count   = static_cast<float>(c_large_segments) * std::sqrt(radius / std::max(usual, 1.0e-6f * radius));
    return static_cast<int>(std::clamp(count, static_cast<float>(c_large_segments), static_cast<float>(c_most_segments)));
}

auto Frame_gizmo_view::is_seen_in_sphere(const glm::vec3& position, const glm::vec3& center, const float radius) const -> bool
{
    const glm::vec3 eye       = get_eye(position);
    const glm::vec3 forward   = glm::normalize(position - eye);
    const glm::vec3 to_center = center - eye;
    const float     t         = glm::dot(to_center, forward);
    return (glm::length(to_center) <= radius) || ((t > 0.0f) && (glm::length(to_center - (t * forward)) <= radius));
}

auto Frame_gizmo_view::is_view_filled(const glm::vec3& center, const float radius) const -> bool
{
    return std::all_of(side_points.begin(), side_points.end(), [&](const glm::vec3& point) { return is_seen_in_sphere(point, center, radius); });
}

auto make_frame_gizmo_view(const App_context& context, const Scene_view& scene_view) -> std::optional<Frame_gizmo_view>
{
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    const Viewport_scene_view* const           view   = scene_view.as_viewport_scene_view();
    if (!camera || (view == nullptr)) {
        return std::nullopt;
    }
    const glm::mat4 world_from_clip = camera->projection_transforms(
        view->get_projection_viewport(), view->get_reverse_depth(), view->get_depth_range(), view->get_conventions()
    ).clip_from_world.get_inverse_matrix();
    const auto get_side_point = [&world_from_clip](const float x, const float y) -> glm::vec3 {
        const glm::vec4 point = world_from_clip * glm::vec4{c_side_inset * x, c_side_inset * y, 0.5f, 1.0f};
        return glm::vec3{point} / point.w;
    };
    const Transform_tool_config& config = context.editor_settings->transform_tool;
    const float                  scale  = config.gizmo_scale / 100.0f;
    const float                  offset = scale * scene_view.get_projection_scale(0.0f);
    return Frame_gizmo_view{
        .camera_position = glm::vec3{camera->position_in_world()},
        .camera_back     = glm::normalize(glm::vec3{camera->world_from_node()[2]}),
        .is_orthographic = camera->projection()->is_orthographic(),
        .unit_offset     = offset,
        .unit_slope      = (scale * scene_view.get_projection_scale(1.0f)) - offset,
        .ring_radius     = config.rotate_ring_radius,
        .arcs            = config.rotate_visible_arcs_only ? Ring_arcs::visible : Ring_arcs::all,
        .side_points     = {get_side_point(-1.0f, 0.0f), get_side_point(1.0f, 0.0f), get_side_point(0.0f, -1.0f), get_side_point(0.0f, 1.0f)}
    };
}

} // namespace editor
