#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::scene {

auto Wind_response::get_max_tip_share() const -> float
{
    // K amplitudes with sum a_k^2 = 2 peak at sum a_k <= sqrt(2 K) per axis (Cauchy-Schwarz); two axes.
    const float axis_peak = std::sqrt(2.0f * static_cast<float>(c_wind_spectrum_sample_count));
    const float sway      = c_wind_sway_gain * c_wind_bound_speed * c_wind_bound_turbulence * axis_peak * std::sqrt(2.0f);
    const float lean = c_wind_lean_gain * c_wind_bound_speed * c_wind_bound_speed;
    const float raw  = std::max(level0_flexibility, 0.0f) * (sway + lean);
    // The shader's saturation, raw / sqrt(1 + (raw / max)^2), is increasing in raw.
    const float ratio = raw / c_wind_max_tip_share;
    return raw / std::sqrt(1.0f + (ratio * ratio));
}

auto Wind_response::get_node_padding(const erhe::math::Aabb& node_aabb) const -> float
{
    if (!node_aabb.is_valid_3d() || (level0_length <= 0.0f)) {
        return 0.0f;
    }
    const float c4 = level0_c4_share;
    const float c2 = 1.0f - c4;
    const float x  = std::max(node_aabb.max.y, 0.0f) / level0_length;
    float u       = 0.0f;
    float u_slope = 0.0f;
    if (x <= 1.0f) {
        u       = (c2 * x * x) + (c4 * x * x * x * x);
        u_slope = (2.0f * c2 * x) + (4.0f * c4 * x * x * x);
    } else {
        u_slope = (2.0f * c2) + (4.0f * c4);
        u       = 1.0f + (u_slope * (x - 1.0f));
    }
    const glm::vec3 extent   = glm::max(glm::abs(node_aabb.min), glm::abs(node_aabb.max));
    const float     radius   = std::sqrt((extent.x * extent.x) + (extent.z * extent.z));
    const float     tip      = get_max_tip_share();
    // The axis point moves at most u along and u across the axis; an offset turns by at most the tangent angle.
    return tip * ((2.0f * level0_length * u) + (radius * u_slope));
}

} // namespace erhe::scene
