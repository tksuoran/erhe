#pragma once

#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <vector>

namespace editor {

constexpr float c_sphere_cross_half_angle{0.12f}; // on a sphere of the size of the transform gizmo's rings

enum class Sphere_side : unsigned int
{
    front = 0, // toward the camera
    back
};

class Aim_ray
{
public:
    [[nodiscard]] auto operator==(const Aim_ray&) const -> bool = default;

    glm::dvec3 origin         {0.0};
    glm::dvec3 direction      {0.0}; // unit
    bool       is_orthographic{false};
};

// The unit direction from the center to where the ray meets the sphere on that side, or to the nearest point of the
// silhouette (doc/editor/transform.md "Tip drag").
[[nodiscard]] auto aim_at_sphere(const Aim_ray& ray, const glm::dvec3& center, double radius, Sphere_side side) -> glm::dvec3;

// The turn of a sphere that is dragged by a place on its near side, start: the shortest that takes it to the ray. Off the sphere it
// goes on from the silhouette, away from the eye, by a radian for each radius (doc/editor/transform.md "Frame gizmos").
[[nodiscard]] auto turn_sphere(const Aim_ray& ray, const glm::dvec3& center, double radius, const glm::dvec3& start) -> glm::dquat;

// How far along a ray it enters a sphere; none for a miss and from inside.
[[nodiscard]] auto get_sphere_entry(const glm::vec3& ray_origin, const glm::vec3& ray_direction, const glm::vec3& center, float radius) -> std::optional<float>;

// A plus on a sphere, along its longitude and latitude there. side is square to the pole, for a place at a pole.
void append_sphere_cross(
    const glm::vec3&                   center,
    float                              radius,
    const glm::vec3&                   direction, // unit, from the center to the place
    const glm::vec3&                   pole,
    const glm::vec3&                   side,
    float                              half_angle, // that an arm covers, radians
    std::vector<erhe::renderer::Line>& out_lines
);

} // namespace editor
