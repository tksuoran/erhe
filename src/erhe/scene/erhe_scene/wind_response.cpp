#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace erhe::scene {

namespace {

// The raw (unsaturated) turbulent sway magnitude over both axes per unit flexibility, for a level's peak.
[[nodiscard]] auto get_raw_sway(const Wind_bound& wind, const float peak) -> float
{
    // One axis's sum is at most peak, so the two-axis vector at most sqrt(2) peak.
    return wind.gust_factor * c_wind_sway_gain * wind.speed * wind.turbulence * peak * std::sqrt(2.0f);
}

// The raw lean per unit flexibility; the wind projected on the deflection axes is at most the speed.
[[nodiscard]] auto get_raw_lean(const Wind_bound& wind) -> float
{
    return wind.gust_factor * wind.gust_factor * c_wind_lean_gain * wind.speed * wind.speed;
}

// The leaf flutter strength times the largest value of one leaf signal.
[[nodiscard]] auto get_raw_leaf(const Wind_bound& wind) -> float
{
    return wind.gust_factor * c_wind_sway_gain * wind.speed * wind.turbulence * wind.leaf_peak;
}

// The shader's saturation, raw / sqrt(1 + (raw / max)^2), is increasing in raw.
[[nodiscard]] auto saturate(const float raw, const float max_share) -> float
{
    const float ratio = raw / max_share;
    return raw / std::sqrt(1.0f + (ratio * ratio));
}

// The lean and the sway saturated separately and added, below max_share.
[[nodiscard]] auto saturate_sum(const Wind_bound& wind, const float flexibility, const float peak, const float max_share) -> float
{
    const float f = std::max(flexibility, 0.0f);
    return saturate(f * get_raw_lean(wind), c_wind_lean_share * max_share) + saturate(f * get_raw_sway(wind, peak), c_wind_sway_share * max_share);
}

// u and u' of the unit beam at x in [0, 1].
void beam(const float x, const float c4, float& u, float& u_slope)
{
    const float c2 = 1.0f - c4;
    u       = (c2 * x * x) + (c4 * x * x * x * x);
    u_slope = (2.0f * c2 * x) + (4.0f * c4 * x * x * x);
}

// The chord 2 r sin(angle / 2) an offset r sweeps when it turns by angle.
[[nodiscard]] auto turn_chord(const float r, const float angle) -> float
{
    return 2.0f * std::max(r, 0.0f) * std::sin(0.5f * angle);
}

// The largest displacement of one level's bend at beam coordinate x <= x_max, for an offset bound along the axis (or
// of unknown direction) and across it (doc/erhe/scene_renderer.md "Wind response").
[[nodiscard]] auto beam_padding(const float tip, const float beam_length, const float x_max, const float c4, const float along, const float across) -> float
{
    if (!(tip > 0.0f)) {
        return 0.0f;
    }
    // Above the tip the axis continues straight from it: the tip's axis point with a longer offset along the axis.
    const float x          = std::clamp(x_max, 0.0f, 1.0f);
    const float along_tip  = along + (beam_length * std::max(x_max - 1.0f, 0.0f));
    float u       = 0.0f;
    float u_slope = 0.0f;
    beam(x, c4, u, u_slope);
    const float m = tip * u_slope;
    const float s = std::sqrt(1.0f + (m * m));
    const float d = beam_length * u * tip * std::sqrt(2.0f / (s * (s + 1.0f)));
    const float c = turn_chord(1.0f, std::atan(m));
    // The along and across chords are orthogonal; the across chord leans toward the axis motion by at most half of
    // atan(m) (the corrected turn is below it), so it adds that cross term.
    const float along_part = d + (c * along_tip);
    const float across_c   = c * across;
    return std::sqrt((along_part * along_part) + (across_c * across_c) + (2.0f * d * across_c * std::sin(0.5f * std::atan(m))));
}

} // anonymous namespace

auto get_wind_bound_limit() -> Wind_bound
{
    const float peak = std::sqrt(2.0f * static_cast<float>(c_wind_spectrum_sample_count));
    return Wind_bound{
        .speed       = c_wind_bound_speed,
        .turbulence  = c_wind_bound_turbulence,
        .gust_factor = 1.0f + c_wind_bound_gust_strength,
        .level0_peak = peak,
        .level1_peak = peak,
        .leaf_peak   = peak
    };
}

auto get_wind_axis_factor(const glm::mat4& world_from_node) -> float
{
    std::array<glm::vec3, 3> axes{};
    for (int i = 0; i < 3; ++i) {
        const glm::vec3 axis{world_from_node[i]};
        const float     length = glm::length(axis);
        axes[static_cast<std::size_t>(i)] = (length > 0.0f) ? (axis / length) : glm::vec3{0.0f};
    }
    float row_max = 0.0f;
    for (std::size_t i = 0; i < 3; ++i) {
        float row = 0.0f;
        for (std::size_t j = 0; j < 3; ++j) {
            row += (i != j) ? std::abs(glm::dot(axes[i], axes[j])) : 0.0f;
        }
        row_max = std::max(row_max, row);
    }
    return std::sqrt(1.0f + row_max);
}

auto Wind_response::get_max_tip_share(const Wind_bound& wind) const -> float
{
    return saturate_sum(wind, level0_flexibility, wind.level0_peak, c_wind_max_tip_share);
}

auto Wind_response::get_max_level1_tip_share(const Wind_bound& wind) const -> float
{
    // The vertex flexibility factor is at most 1.
    return saturate_sum(wind, level1_flexibility, wind.level1_peak, c_wind_level1_max_tip_share);
}

auto Wind_response::get_max_leaf_deflection(const Wind_bound& wind) const -> float
{
    // The two signals saturate together, as a 2D vector.
    const float amplitude = std::max(leaf_amplitude, 0.0f);
    return amplitude * saturate(std::sqrt(2.0f) * get_raw_leaf(wind), c_wind_leaf_max_deflection);
}

auto Wind_response::get_max_leaf_angle(const Wind_bound& wind) const -> float
{
    const float amplitude = std::max(leaf_amplitude, 0.0f);
    return saturate(amplitude * c_wind_leaf_torsion_gain * get_raw_leaf(wind), c_wind_leaf_max_angle);
}

auto Wind_response::get_node_padding(const erhe::math::Aabb& node_aabb, const Wind_bound& wind, const float axis_factor) const -> float
{
    if (!node_aabb.is_valid_3d() || (level0_length <= 0.0f)) {
        return 0.0f;
    }
    // The leaf flutter first: the deflection, plus the torsion's chord of a leaf vertex's offset from its branch axis.
    float leaf_padding = 0.0f;
    if (leaf_amplitude > 0.0f) {
        const float torsion = (level1_length > 0.0f) ? turn_chord(leaf_offset, get_max_leaf_angle(wind)) : 0.0f;
        leaf_padding = get_max_leaf_deflection(wind) + torsion;
    }
    // A sheared node stretches the node-space wind and amplitude by up to axis_factor; the saturation is concave, so
    // scaling its result bounds it. Level 1 then (W1), at w1 <= 1: an offset from the axis point, of any direction, grows by the leaf padding.
    const float level1_padding = (level1_length > 0.0f)
        ? beam_padding(axis_factor * get_max_level1_tip_share(wind), level1_length, 1.0f, level1_c4_share, level1_offset + leaf_padding, 0.0f)
        : 0.0f;
    // Level 0 then moves every point of the box grown by the inner paddings: its offset is horizontal from +Y below the
    // plant height and gains a vertical part above it.
    const float     inner = leaf_padding + level1_padding;
    const glm::vec2 extent_xz{
        std::max(std::abs(node_aabb.min.x), std::abs(node_aabb.max.x)),
        std::max(std::abs(node_aabb.min.z), std::abs(node_aabb.max.z))
    };
    const float radius = glm::length(extent_xz) + inner;
    const float x      = (node_aabb.max.y + inner) / level0_length;
    return inner + beam_padding(axis_factor * get_max_tip_share(wind), level0_length, x, level0_c4_share, 0.0f, radius);
}

} // namespace erhe::scene
