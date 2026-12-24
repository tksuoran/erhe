#include "transform/rotate_rings.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "scene/scene_view.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_scene/camera.hpp"
#include "erhe_scene/projection.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>

namespace editor {

namespace {

constexpr float c_frame_gizmo_radius {0.36f}; // of the transform gizmo's rings: those of the points of a face stay apart
constexpr float c_frame_gizmo_spacing{0.1f};  // between the gizmos of one point
constexpr float c_same_center        {0.05f}; // of the transform gizmo's ring radius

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

auto Frame_gizmo_view::get_radius(const glm::vec3& position, const std::size_t index, const std::size_t count) const -> float
{
    const float unit    = get_unit(position);
    const float spacing = c_frame_gizmo_spacing * ring_radius;
    if (room.has_value() && (glm::distance(room->center, position) < (c_same_center * ring_radius * unit))) {
        const float step = std::max((room->outer - room->inner) / static_cast<float>(count + 1), spacing);
        return unit * (room->inner + (static_cast<float>(index + 1) * step));
    }
    // Of many the largest is twice the smallest.
    const float base = c_frame_gizmo_radius * ring_radius;
    const float step = (count > 1) ? std::min(spacing, base / static_cast<float>(count - 1)) : 0.0f;
    return unit * (base + (static_cast<float>(index) * step));
}

auto make_frame_gizmo_view(const App_context& context, const Scene_view& scene_view) -> std::optional<Frame_gizmo_view>
{
    const std::shared_ptr<erhe::scene::Camera> camera = scene_view.get_camera();
    if (!camera || (scene_view.as_viewport_scene_view() == nullptr)) {
        return std::nullopt;
    }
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
        .room            = context.transform_tool->get_component_gizmo_room(),
        .arcs            = config.rotate_visible_arcs_only ? Ring_arcs::visible : Ring_arcs::all
    };
}

} // namespace editor
