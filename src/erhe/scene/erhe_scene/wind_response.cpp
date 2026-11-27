#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::scene {

namespace {

// The raw (unsaturated) turbulent sway over both axes at the bound wind and gust, per unit flexibility.
[[nodiscard]] auto get_raw_sway_bound() -> float
{
    // K amplitudes with sum a_k^2 = 2 peak at sum a_k <= sqrt(2 K) per axis (Cauchy-Schwarz); two axes.
    const float axis_peak = std::sqrt(2.0f * static_cast<float>(c_wind_spectrum_sample_count));
    const float gust      = 1.0f + c_wind_bound_gust_strength;
    return gust * c_wind_sway_gain * c_wind_bound_speed * c_wind_bound_turbulence * axis_peak * std::sqrt(2.0f);
}

// The raw lean at the bound wind and gust, per unit flexibility; the projected wind is at most the speed.
[[nodiscard]] auto get_raw_lean_bound() -> float
{
    const float gust = 1.0f + c_wind_bound_gust_strength;
    return gust * gust * c_wind_lean_gain * c_wind_bound_speed * c_wind_bound_speed;
}

// The raw leaf flutter strength times the largest signal (one axis) at the bound wind and gust.
[[nodiscard]] auto get_raw_leaf_bound() -> float
{
    const float axis_peak = std::sqrt(2.0f * static_cast<float>(c_wind_spectrum_sample_count));
    const float gust      = 1.0f + c_wind_bound_gust_strength;
    return gust * c_wind_sway_gain * c_wind_bound_speed * c_wind_bound_turbulence * axis_peak;
}

// The shader's saturation, raw / sqrt(1 + (raw / max)^2), is increasing in raw.
[[nodiscard]] auto saturate(const float raw, const float max_share) -> float
{
    const float ratio = raw / max_share;
    return raw / std::sqrt(1.0f + (ratio * ratio));
}

// The lean and the sway saturated separately and added, below max_share.
[[nodiscard]] auto saturate_sum(const float flexibility, const float max_share) -> float
{
    const float f = std::max(flexibility, 0.0f);
    return saturate(f * get_raw_lean_bound(), c_wind_lean_share * max_share) + saturate(f * get_raw_sway_bound(), c_wind_sway_share * max_share);
}

// u and u' of the unit beam at x (beyond the tip the straight extension).
void beam(const float x, const float c4, float& u, float& u_slope)
{
    const float c2 = 1.0f - c4;
    if (x <= 1.0f) {
        u       = (c2 * x * x) + (c4 * x * x * x * x);
        u_slope = (2.0f * c2 * x) + (4.0f * c4 * x * x * x);
    } else {
        u_slope = (2.0f * c2) + (4.0f * c4);
        u       = 1.0f + (u_slope * (x - 1.0f));
    }
}

} // anonymous namespace

auto Wind_response::get_max_tip_share() const -> float
{
    return saturate_sum(level0_flexibility, c_wind_max_tip_share);
}

auto Wind_response::get_max_level1_tip_share() const -> float
{
    // The vertex flexibility factor is at most 1.
    return saturate_sum(level1_flexibility, c_wind_level1_max_tip_share);
}

auto Wind_response::get_max_leaf_deflection() const -> float
{
    // The two signals saturate together, as a 2D vector.
    const float amplitude = std::max(leaf_amplitude, 0.0f);
    return amplitude * saturate(std::sqrt(2.0f) * get_raw_leaf_bound(), c_wind_leaf_max_deflection);
}

auto Wind_response::get_max_leaf_angle() const -> float
{
    const float amplitude = std::max(leaf_amplitude, 0.0f);
    return saturate(amplitude * c_wind_leaf_torsion_gain * get_raw_leaf_bound(), c_wind_leaf_max_angle);
}

auto Wind_response::get_node_padding(const erhe::math::Aabb& node_aabb) const -> float
{
    if (!node_aabb.is_valid_3d() || (level0_length <= 0.0f)) {
        return 0.0f;
    }
    const float diagonal = glm::length(node_aabb.max - node_aabb.min);
    // The leaf flutter first: the deflection, plus the torsion's chord 2 r sin(angle / 2) of an offset r from a
    // branch axis point, at most the box diagonal (the vertex and the axis point lie inside the box).
    float leaf_padding = 0.0f;
    if (leaf_amplitude > 0.0f) {
        const float torsion = (level1_length > 0.0f) ? (2.0f * diagonal * std::sin(0.5f * get_max_leaf_angle())) : 0.0f;
        leaf_padding = get_max_leaf_deflection() + torsion;
    }
    // Level 1 then (W1): the axis point of a branch moves at most 2 L u, an offset from it (at most the box
    // diagonal plus the leaf padding) turns by at most the tangent angle; u <= 1 for w1 <= 1.
    float level1_padding = 0.0f;
    if (level1_length > 0.0f) {
        float u1       = 0.0f;
        float u1_slope = 0.0f;
        beam(1.0f, level1_c4_share, u1, u1_slope);
        level1_padding = get_max_level1_tip_share() * ((2.0f * level1_length * u1) + ((diagonal + leaf_padding) * u1_slope));
    }
    // Level 0 then moves every point of the box grown by the leaf and level 1 paddings.
    const float     inner     = leaf_padding + level1_padding;
    const glm::vec3 grown_min = node_aabb.min - glm::vec3{inner};
    const glm::vec3 grown_max = node_aabb.max + glm::vec3{inner};
    float u       = 0.0f;
    float u_slope = 0.0f;
    beam(std::max(grown_max.y, 0.0f) / level0_length, level0_c4_share, u, u_slope);
    const glm::vec3 extent   = glm::max(glm::abs(grown_min), glm::abs(grown_max));
    const float     radius   = std::sqrt((extent.x * extent.x) + (extent.z * extent.z));
    const float     tip      = get_max_tip_share();
    // The axis point moves at most u along and u across the axis; an offset turns by at most the tangent angle.
    return inner + (tip * ((2.0f * level0_length * u) + (radius * u_slope)));
}

} // namespace erhe::scene
