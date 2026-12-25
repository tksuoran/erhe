#pragma once

#include "transform/rotate_rings.hpp"

#include "erhe_math/aabb.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <glm/glm.hpp>

#include <array>
#include <limits>
#include <optional>
#include <vector>

namespace erhe::scene {
    class Camera;
}

namespace editor {

class App_context;
class Render_context;
class Scene_view;

enum class Handle : unsigned int;

// Closest approach between a ray (unit direction) and a segment [a, b]; false when the closest ray point lies behind the ray
// origin.
[[nodiscard]] auto ray_segment_distance(
    const glm::vec3& ray_origin,
    const glm::vec3& ray_direction,
    const glm::vec3& a,
    const glm::vec3& b,
    float&           t_out,
    glm::vec3&       closest_on_segment_out,
    float&           distance_out
) -> bool;

// Analytic pick result for a gizmo handle.
class Handle_pick
{
public:
    Handle    handle  {};
    float     t       {0.0f};   // distance along the pick ray
    glm::vec3 position{0.0f};   // world-space point on the handle
    float     front_t {0.0f};   // where the drawn handle begins along the pick ray: before t for an arrow head or a cube
};

// Whether a handle should be pickable from the view (Handle_visualizations::get_grab_candidates):
// expected handles a probe must find; optional ones (the single-arrow mode's
// back-facing arrow, which a hover can bring up) are found only when a point picks them.
enum class Grab_candidate_expectation : unsigned char { expected = 0, optional };

// A world point on a handle's pickable geometry, to aim a press at once a pick confirms it.
class Handle_grab_candidate
{
public:
    Handle                     handle     {};
    glm::vec3                  position   {0.0f};
    Grab_candidate_expectation expectation{Grab_candidate_expectation::expected};
};

// The transform gizmo, drawn entirely with the debug primitive renderer
// (x-ray lines and filled triangles - no scene meshes) and hit tested
// analytically. render() runs per view from Transform_tool::tool_render;
// pick() runs from Transform_tool::update_hover with the control ray.
// Both share the same handle visibility rules, so a handle is pickable
// exactly when it is drawn.
class Handle_visualizations
{
public:
    explicit Handle_visualizations(App_context& app_context);

    // Bounding-box scale gizmo
    [[nodiscard]] auto is_box_valid () const -> bool             { return m_box_valid; }
    [[nodiscard]] auto get_box_frame() const -> const glm::mat4& { return m_box_frame; }
    [[nodiscard]] auto get_box_aabb () const -> const erhe::math::Aabb& { return m_box_aabb; }

    // World-space length corresponding to the gizmo's overall radius (the rotate ring),
    // using the view-dependent scale applied to the handles. Scale_tool uses this
    // to normalize the uniform-scale drag displacement.
    [[nodiscard]] auto get_gizmo_radius() const -> float;
    // World units per gizmo unit (distance + perspective scaled). The rotate
    // protractor uses this too, so its ring and the handles agree on radii.
    [[nodiscard]] auto get_view_scale  () const -> float;
    // World-space radius of the camera-aligned view-rotate ring.
    [[nodiscard]] auto get_view_ring_radius() const -> float;

    // The headset's gizmo of the normals turns them freely from any place on its sphere, which is opaque to the pointer.
    [[nodiscard]] auto has_normal_sphere       () const -> bool;
    // The handles are evaluated for a desktop viewport, not for the headset.
    [[nodiscard]] auto is_in_viewport() const -> bool { return m_is_in_viewport; }
    // The eye position every view-dependent gizmo decision uses (view ring
    // plane, octant signs, ring occlusion, face culling, depth order). Under a
    // perspective projection it is the camera position. Under an orthographic
    // projection all sight lines are parallel to the camera axis, so it is a
    // point far from the anchor along that axis: the direction from any part
    // of the gizmo to it is the view direction.
    [[nodiscard]] auto get_eye(const erhe::scene::Camera& camera) const -> glm::vec3;

    void viewport_toolbar ();
    void update_for_view  (Scene_view* scene_view);
    void update_transforms();

    void set_anchor(const erhe::scene::Trs_transform& world_from_anchor);

    // Draws all handles visible in the view being rendered. hover / active
    // brighten and thicken the corresponding handle.
    void render(const Render_context& context, Handle hover_handle, Handle active_handle);
    // World points whose screen-space bounding box holds the handles a full-size point gizmo at center would show in the view.
    static constexpr std::size_t c_point_gizmo_extent_capacity = 7;
    class Point_gizmo_extent
    {
    public:
        std::array<glm::vec3, c_point_gizmo_extent_capacity> points{};
        std::size_t                                          count{0};
    };
    [[nodiscard]] auto get_point_gizmo_extent(const Scene_view& scene_view, const glm::vec3& center, const glm::mat3& basis) const -> Point_gizmo_extent;
    // The node origin when the gizmo sits elsewhere: axes at the origin and a
    // cone beside the gizmo pointing at it. Drawn only, never picked.
    void render_origin_indicator(const Render_context& context, const erhe::scene::Trs_transform& world_from_origin);

    // Analytic hit test with the control ray; returns the nearest handle
    // within pick range, or nullopt. Only handles that render() would draw
    // are pickable (in visible-arcs mode, only the unoccluded ring arcs).
    // eye_position is the viewer position render() made its view-dependent
    // presentation choices from (the camera node - in XR the head, a single
    // mono decision shared by both eyes); intersection runs on the ray. On
    // desktop viewports the two coincide; in XR the ray is the controller
    // aim ray, and passing it as the eye would pick against a different
    // handle arrangement than the one rendered.
    [[nodiscard]] auto pick(
        const glm::vec3& eye_position,
        const glm::vec3& ray_origin,
        const glm::vec3& ray_direction,
        float            max_front_t = std::numeric_limits<float>::max(), // handles drawn wholly behind it are left out
        std::optional<float> content_t = {} // where the ray meets the content, which hides the rings of a frame rotation
    ) const -> std::optional<Handle_pick>;

    // World points on the shown handles' geometry, best first per handle: arrow
    // heads, cube centers, the middle of plane sectors, ring points nearest the
    // eye first. pick() decides; a point that does not pick its handle is not
    // aimed at (get_transform_handles verifies each and falls back to a grid).
    void get_grab_candidates(const glm::vec3& eye_position, std::vector<Handle_grab_candidate>& out) const;

    // Ray vs the rotation sphere (the sphere the rotate rings inscribe):
    // entry and exit points, or nullopt when the ray misses it or no rotate
    // handle is up. entry is clamped to the ray origin when the origin is
    // inside the sphere. The XR controller ray recolors from the entry
    // point and stops at the exit when no visible handle is hit first.
    class Rotate_sphere_intersection
    {
    public:
        glm::vec3 entry;
        glm::vec3 exit;
        // First crossing of any gizmo axis plane (the three basis planes
        // through the anchor - shared by the translate planes and the
        // rotate rings) BETWEEN entry and exit, or nullopt when the ray
        // leaves the sphere without crossing one. The XR controller ray
        // darkens from this point onward.
        std::optional<glm::vec3> first_plane_crossing;
    };
    [[nodiscard]] auto intersect_rotate_sphere(const glm::vec3& ray_origin, const glm::vec3& ray_direction) const -> std::optional<Rotate_sphere_intersection>;

private:
    void compute_selection_box();

    // Anchor orientation basis (world axes in Global reference mode).
    [[nodiscard]] auto get_basis() const -> glm::mat3;

    // Whether the gizmo is present at all (a selection or component anchor exists).
    [[nodiscard]] auto has_target() const -> bool;

    // Per-handle visibility: tool toggles (show_translate / rotate / scale),
    // the scale gizmo mode, positive-only translate mode, and the
    // hide-inactive-during-drag rule. Shared by render() and pick().
    [[nodiscard]] auto is_handle_shown(Handle handle) const -> bool;

    // The rotate rings as eye sees them, for render() and pick().
    [[nodiscard]] auto make_rings(const Rotate_ring_frames& ring_frames, const glm::vec3& center, const glm::vec3& eye) const -> Rotate_rings;

    // Camera-facing octant: per axis, whether the positive direction faces
    // the eye. Drives the plane-quad quadrant and the single-arrow direction
    // choice in both render() and pick(). While a drag is active the signs
    // are frozen at their drag-start values so a perspective change cannot
    // re-seat the handles mid-drag.
    [[nodiscard]] auto get_octant_signs(const glm::vec3& eye, const glm::vec3& center, const glm::mat3& basis) const -> std::array<bool, 3>;

    App_context&               m_context;
    Scene_view*                m_scene_view{nullptr};
    bool                       m_is_in_viewport{false};
    erhe::scene::Trs_transform m_world_from_anchor;
    float                      m_view_distance{1.0f};
    float                      m_view_scale   {1.0f}; // world units per gizmo unit, from update_transforms()
    // render() scratch, cleared at use so the capacity is kept.
    std::vector<erhe::renderer::Line> m_lines;
    glm::mat4                  m_box_frame{1.0f};
    erhe::math::Aabb           m_box_aabb{};
    bool                       m_box_valid{false};
    // Last no-drag octant signs (see get_octant_signs); mutable because
    // the const pick() path refreshes it too when no drag is active.
    mutable std::array<bool, 3> m_octant_signs{true, true, true};
};

}
