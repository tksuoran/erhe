#pragma once

#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace editor {

class App_context;
class Scene_view;

// World-space frames of the three rotate rings, see
// Transform_tool::get_rotate_ring_frames().
class Rotate_ring_frames
{
public:
    // Column 0 = ring axis, columns 1 and 2 = ring plane sides.
    std::array<glm::mat3, 3> frames{glm::mat3{1.0f}, glm::mat3{1.0f}, glm::mat3{1.0f}};
    // Euler gimbal ring colors (Rotation_inspector Euler angle colors); only
    // meaningful when euler_gimbal is set, otherwise the rings use the
    // configured axis colors.
    std::array<glm::vec4, 3> colors{glm::vec4{1.0f}, glm::vec4{1.0f}, glm::vec4{1.0f}};
    // How much smaller than the rotate ring radius each ring is, in
    // view-scaled gizmo units: 0 except for the Euler gimbal, whose first
    // ring is innermost with Transform_tool_config::gimbal_ring_gap between
    // neighboring rings (the third ring keeps the rotate ring radius).
    std::array<float, 3>     radius_insets{0.0f, 0.0f, 0.0f};
    // Euler gimbal only: Rotation_inspector::gimbal_lock_warning() of the
    // current angles (0 = far from gimbal lock, 1 = at it).
    float                    gimbal_lock_warning{0.0f};
    bool                     euler_gimbal{false};
};

// Ring k turns about axes[k]; its plane has the other two axes.
[[nodiscard]] auto make_ring_frames(const glm::mat3& axes) -> std::array<glm::mat3, 3>;

enum class Ring_arcs : unsigned int
{
    all     = 0,
    visible = 1 // not the parts behind the disc of another shown ring (rotate_visible_arcs_only)
};

inline constexpr int c_ring_sample_count = 128;

// Three rotate rings about one center as an eye sees them: the lines to draw and the points to pick (Handle_visualizations,
// Mesh_frame_overlay).
class Rotate_rings
{
public:
    glm::vec3                eye   {0.0f};
    glm::vec3                center{0.0f};
    std::array<glm::mat3, 3> frames{glm::mat3{1.0f}, glm::mat3{1.0f}, glm::mat3{1.0f}}; // as Rotate_ring_frames::frames
    std::array<float, 3>     radii {0.0f, 0.0f, 0.0f};
    std::array<bool, 3>      shown {true, true, true};
    Ring_arcs                arcs  {Ring_arcs::all};

    [[nodiscard]] auto get_point(int ring, float angle) const -> glm::vec3;
    // By the disc of a shown ring other than `ring`; -1: of any.
    [[nodiscard]] auto is_occluded(const glm::vec3& point, int ring) const -> bool;

    // These append.
    void append_ring              (int ring, int sample_count, std::vector<erhe::renderer::Line>& out) const;
    void append_unoccluded_segment(const glm::vec3& a, const glm::vec3& b, std::vector<erhe::renderer::Line>& out) const;

    // f(distance along the ray, point, distance from the ray) for the point of each segment of a shown ring nearest to the unit
    // ray, where that is within get_radius(point).
    template <typename R, typename F>
    void for_each_hit(const int ring, const glm::vec3& ray_origin, const glm::vec3& ray_direction, R&& get_radius, F&& f) const
    {
        if (!shown[ring]) {
            return;
        }
        // Seen along the ray.
        const auto get_across = [&](const int sample) -> glm::vec3 {
            const glm::vec3 offset = get_point(ring, get_sample_angle(sample, c_ring_sample_count)) - ray_origin;
            return offset - (glm::dot(offset, ray_direction) * ray_direction);
        };
        glm::vec3 next = get_across(0);
        for (int i = 0; i < c_ring_sample_count; ++i) {
            const glm::vec3 start          = next;
            next = get_across(i + 1);
            const glm::vec3 along          = next - start;
            const float     length_squared = glm::dot(along, along);
            const float     part           = (length_squared > 0.0f) ? std::clamp(-glm::dot(start, along) / length_squared, 0.0f, 1.0f) : 0.0f;
            const glm::vec3 point          = get_point(ring, get_sample_angle(i, c_ring_sample_count) + (part * get_sample_angle(1, c_ring_sample_count)));
            const float     t              = glm::dot(point - ray_origin, ray_direction);
            if (t <= 0.0f) {
                continue;
            }
            const float distance = glm::length(point - (ray_origin + (t * ray_direction)));
            if ((distance > get_radius(point)) || ((arcs == Ring_arcs::visible) && is_occluded(point, ring))) {
                continue;
            }
            f(t, point, distance);
        }
    }

    [[nodiscard]] static auto get_sample_angle(int sample, int sample_count) -> float;
};

// How large the frame gizmos (doc/editor/transform.md "Frame gizmos") are in a view, and where its eye is.
class Frame_gizmo_view
{
public:
    [[nodiscard]] auto operator==(const Frame_gizmo_view&) const -> bool = default;

    // World length of a gizmo unit at a place; the size on the screen is the same everywhere.
    [[nodiscard]] auto get_unit(const glm::vec3& position) const -> float;
    [[nodiscard]] auto get_eye (const glm::vec3& position) const -> glm::vec3;

    // At rest the gizmos of one point are around each other: index counts them from the inside.
    [[nodiscard]] auto get_rest_radius (const glm::vec3& position, std::size_t index, std::size_t count) const -> float;
    // Of the disc on a large gizmo, at its place: the same on the screen however long the normal is.
    [[nodiscard]] auto get_large_disc_radius  (const glm::vec3& position) const -> float;
    [[nodiscard]] auto get_large_segment_count(const glm::vec3& center, float radius) const -> int; // to draw a ring with

    [[nodiscard]] auto is_seen_in_sphere(const glm::vec3& position, const glm::vec3& center, float radius) const -> bool;
    // The pointer finds no way out of the sphere: it covers the middle of all four sides of the view.
    [[nodiscard]] auto is_view_filled   (const glm::vec3& center, float radius) const -> bool;

    glm::vec3 camera_position{0.0f};
    glm::vec3 camera_back    {0.0f, 0.0f, 1.0f};
    bool      is_orthographic{false};
    float     unit_offset    {0.0f}; // of the length of a gizmo unit, a linear function of the distance to the camera
    float     unit_slope     {0.0f};
    float     ring_radius    {0.0f}; // of the transform gizmo, in units
    Ring_arcs arcs           {Ring_arcs::all};
    std::array<glm::vec3, 4> side_points{}; // what the eye sees just inside the middle of each side
};

[[nodiscard]] auto make_frame_gizmo_view(const App_context& context, const Scene_view& scene_view) -> std::optional<Frame_gizmo_view>;

} // namespace editor
