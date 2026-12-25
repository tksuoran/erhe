#include "transform/sphere_aim.hpp"

#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

// The two sides meet in the silhouette, where a ray that misses the sphere ends: a drag keeps its side, and so has no jump.
auto aim_at_sphere(const Aim_ray& ray, const glm::dvec3& center, const double radius, const Sphere_side side) -> glm::dvec3
{
    const glm::dvec3 to_center = center - ray.origin;
    const double     along     = glm::dot(to_center, ray.direction);
    const glm::dvec3 nearest   = (along * ray.direction) - to_center; // of the ray to the center, from the center
    const double     distance  = glm::length(nearest);
    if (distance < radius) {
        const double half    = std::sqrt((radius * radius) - (distance * distance));
        const bool   is_back = (side == Sphere_side::back) || (along < half); // the front one is behind the ray's origin
        return (nearest + ((is_back ? half : -half) * ray.direction)) / radius;
    }
    const double center_distance = glm::length(to_center);
    if (ray.is_orthographic || !(center_distance > radius)) {
        return nearest / distance;
    }
    const glm::dvec3 axis    = to_center / center_distance;
    const glm::dvec3 outward = glm::normalize(ray.direction - (glm::dot(ray.direction, axis) * axis));
    const double     sine    = radius / center_distance;
    return (std::sqrt(1.0 - (sine * sine)) * outward) - (sine * axis);
}

// How far off the sphere a ray passes, in radii along the arc that the ray's direction makes at the center's distance.
[[nodiscard]] auto get_miss(const Aim_ray& ray, const glm::dvec3& center, const double radius) -> double
{
    const glm::dvec3 to_center = center - ray.origin;
    const double     along     = glm::dot(to_center, ray.direction);
    const double     across    = glm::length(to_center - (along * ray.direction));
    if (ray.is_orthographic) {
        return std::max(0.0, (across - radius) / radius);
    }
    const double distance = glm::length(to_center);
    if (!(distance > radius)) {
        return 0.0; // the eye is inside
    }
    return std::max(0.0, (distance / radius) * (std::atan2(across, along) - std::asin(radius / distance)));
}

auto turn_sphere(const Aim_ray& ray, const glm::dvec3& center, const double radius, const glm::dvec3& start) -> glm::dquat
{
    const glm::dvec3 aimed = aim_at_sphere(ray, center, radius, Sphere_side::front);
    const glm::dquat swing = glm::rotation(start, aimed);
    const double     miss  = get_miss(ray, center, radius);
    if (!(miss > 0.0)) {
        return swing;
    }
    const glm::dvec3 away = ray.is_orthographic ? ray.direction : (center - ray.origin);
    const glm::dquat turn = glm::angleAxis(miss, glm::normalize(glm::cross(aimed, away))) * swing;
    return (turn.w < 0.0) ? -turn : turn; // at most half a turn, as an angle about an axis
}

auto get_sphere_entry(const glm::vec3& ray_origin, const glm::vec3& ray_direction, const glm::vec3& center, const float radius) -> std::optional<float>
{
    const glm::vec3 to_center = center - ray_origin;
    const float     along     = glm::dot(to_center, ray_direction);
    const glm::vec3 across    = to_center - (along * ray_direction);
    const float     squared   = (radius * radius) - glm::dot(across, across);
    if ((squared < 0.0f) || (along <= 0.0f) || (glm::dot(to_center, to_center) <= (radius * radius))) {
        return std::nullopt;
    }
    return along - std::sqrt(squared);
}

void append_sphere_cross(
    const glm::vec3&                   center,
    const float                        radius,
    const glm::vec3&                   direction,
    const glm::vec3&                   pole,
    const glm::vec3&                   side,
    const float                        half_angle,
    std::vector<erhe::renderer::Line>& out_lines
)
{
    constexpr int segment_count{4};
    const glm::vec3 around = glm::cross(pole, direction);
    const glm::vec3 east   = glm::normalize((glm::dot(around, around) > 1.0e-6f) ? around : (side - (glm::dot(side, direction) * direction)));
    const glm::vec3 north  = glm::cross(direction, east);
    for (const glm::vec3& along : {east, north}) {
        const auto get_point = [&](const int i) -> glm::vec3 {
            const float angle = half_angle * (((2.0f * static_cast<float>(i)) / static_cast<float>(segment_count)) - 1.0f);
            return center + (radius * ((std::cos(angle) * direction) + (std::sin(angle) * along)));
        };
        for (int i = 0; i < segment_count; ++i) {
            out_lines.push_back({get_point(i), get_point(i + 1)});
        }
    }
}

} // namespace editor
