#pragma once

#include <glm/glm.hpp>

#include <optional>

namespace erhe::terrain {

class Terrain_data;

// Which side of the surface a ray hit: front faces point up (+Y).
enum class Ray_face : unsigned int
{
    front = 0,
    back
};

[[nodiscard]] auto c_str(Ray_face face) -> const char*;

class Ray_hit
{
public:
    float     distance{0.0f};                // metres along the ray
    glm::vec3 position{0.0f};
    glm::vec3 normal  {0.0f, 1.0f, 0.0f};    // geometric normal of the triangle hit, on its front side
    Ray_face  face    {Ray_face::front};
};

// The nearest hit within max_distance metres (infinity: no limit) on the triangles the chunk mesh's level 0 draws, in
// local positions; empty without a hit, for a zero or non-finite direction, a non-finite origin or a NaN or negative
// max_distance.
[[nodiscard]] auto intersect_ray(const Terrain_data& terrain, glm::vec3 origin, glm::vec3 direction, float max_distance) -> std::optional<Ray_hit>;

}
