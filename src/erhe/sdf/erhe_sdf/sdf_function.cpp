#include "erhe_sdf/sdf_function.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace erhe::sdf {

Sdf_function::~Sdf_function() noexcept = default;

auto Sdf_function::get_dimension() const -> int
{
    return 3;
}

auto Sdf_function::get_clamp_distance() const -> float
{
    return sdf_infinity;
}

auto clamp_distance_min(const Sdf_function& a, const Sdf_function& b) -> float
{
    return std::min(a.get_clamp_distance(), b.get_clamp_distance());
}

auto clamp_distance_shrunk(const float clamp_distance, const float shift) -> float
{
    return std::isinf(clamp_distance) ? clamp_distance : (clamp_distance - std::abs(shift));
}

auto Sdf_function::evaluate_point(const glm::vec3 position, Sdf_scratch& scratch) const -> glm::vec2
{
    const std::array<glm::vec3, 1> positions{position};
    std::array<float, 1>           distances{0.0f};
    std::array<float, 1>           ids      {0.0f};
    evaluate(positions, distances, ids, scratch);
    return glm::vec2{distances[0], ids[0]};
}

auto is_unbounded(const erhe::math::Aabb& bounds) -> bool
{
    return !bounds.is_valid_3d();
}

auto bounds_union(const erhe::math::Aabb& a, const erhe::math::Aabb& b) -> erhe::math::Aabb
{
    if (is_unbounded(a) || is_unbounded(b)) {
        return erhe::math::Aabb{};
    }
    return erhe::math::Aabb{
        .min = glm::min(a.min, b.min),
        .max = glm::max(a.max, b.max)
    };
}

auto bounds_intersection(const erhe::math::Aabb& a, const erhe::math::Aabb& b) -> erhe::math::Aabb
{
    if (is_unbounded(a)) {
        return b;
    }
    if (is_unbounded(b)) {
        return a;
    }
    const glm::vec3 min_corner = glm::max(a.min, b.min);
    // An empty intersection becomes a zero-size box, since an invalid box means unbounded.
    const glm::vec3 max_corner = glm::max(min_corner, glm::min(a.max, b.max));
    return erhe::math::Aabb{.min = min_corner, .max = max_corner};
}

auto bounds_grown(const erhe::math::Aabb& bounds, const float amount) -> erhe::math::Aabb
{
    if (is_unbounded(bounds)) {
        return bounds;
    }
    return erhe::math::Aabb{
        .min = bounds.min - glm::vec3{amount},
        .max = bounds.max + glm::vec3{amount}
    };
}

auto bounds_transformed(const erhe::math::Aabb& bounds, const glm::mat4& transform) -> erhe::math::Aabb
{
    if (is_unbounded(bounds)) {
        return bounds;
    }
    return bounds.transformed_by(transform);
}

} // namespace erhe::sdf
