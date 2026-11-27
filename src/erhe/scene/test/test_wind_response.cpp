#include "erhe_math/aabb.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>
#include <glm/trigonometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace {

// The wind the editor's Wind_config ranges allow, for any spectrum.
auto limit() -> erhe::scene::Wind_bound
{
    return erhe::scene::get_wind_bound_limit();
}

// Mirror of erhe_wind_turn_change() in res/shaders/erhe_wind.glsl.
auto turn_change(const glm::vec4 r, const glm::vec3 v) -> glm::vec3
{
    const glm::vec3 axis{r};
    const glm::vec3 c = glm::cross(axis, v);
    return c + (r.w * glm::cross(axis, c));
}

// Mirror of erhe_wind_turn().
auto turn(const glm::vec4 r, const glm::vec3 v) -> glm::vec3
{
    return v + turn_change(r, v);
}

// Mirror of erhe_wind_beam_axis_displacement(): (deflection 1, axis, deflection 2).
auto beam_axis_displacement(const float beam_length, const float x, const glm::vec2 a, const float c4, glm::vec2& turn_factors) -> glm::vec3
{
    const float xt      = std::min(x, 1.0f);
    const float c2      = 1.0f - c4;
    const float x2      = xt * xt;
    const float u       = (c2 * x2) + (c4 * x2 * x2);
    const float u_slope = (2.0f * c2 * xt) + (4.0f * c4 * x2 * xt);
    const float u_curve = (2.0f * c2) + (12.0f * c4 * x2);
    const float a2      = glm::dot(a, a);
    const float s       = std::sqrt(1.0f + (a2 * u_slope * u_slope));
    const float s_s1    = s * (s + 1.0f);
    float lateral = u / s;
    float axial   = -((a2 * u * u_slope) / s_s1);
    const float s_slope       = (a2 * u_slope * u_curve) / s;
    const float lateral_slope = (u_slope * (1.0f + (a2 * ((u_slope * u_slope) - (u * u_curve))))) / (s * s * s);
    const float axial_slope   = 1.0f - ((a2 * ((((u_slope * u_slope) + (u * u_curve)) * s_s1) - (u * u_slope * s_slope * ((2.0f * s) + 1.0f)))) / (s_s1 * s_s1));
    const float n             = std::sqrt((a2 * lateral_slope * lateral_slope) + (axial_slope * axial_slope));
    const float extension     = std::max(x - 1.0f, 0.0f);
    lateral += extension * (lateral_slope / n);
    axial   += extension * ((axial_slope / n) - 1.0f);
    turn_factors = glm::vec2{lateral_slope / n, n / (n + axial_slope)};
    return beam_length * glm::vec3{a.x * lateral, axial, a.y * lateral};
}

// Mirror of erhe_wind_node_displacement(), for a node-space amplitude a, with its turn.
auto node_displacement(const glm::vec3 p, const glm::vec2 a, const erhe::scene::Wind_response& response, glm::vec4& turn_out) -> glm::vec3
{
    const float x = std::max(p.y, 0.0f) / response.level0_length;
    glm::vec2 turn_factors{0.0f};
    const glm::vec3 axis_displacement = beam_axis_displacement(response.level0_length, x, a, response.level0_c4_share, turn_factors);
    turn_out = glm::vec4{turn_factors.x * glm::vec3{a.y, 0.0f, -a.x}, turn_factors.y};
    return axis_displacement + turn_change(turn_out, glm::vec3{p.x, 0.0f, p.z});
}

auto node_displacement(const glm::vec3 p, const glm::vec2 a, const erhe::scene::Wind_response& response) -> glm::vec3
{
    glm::vec4 unused{0.0f};
    return node_displacement(p, a, response, unused);
}

// Mirror of erhe_wind_branch_basis().
void branch_basis(const glm::vec3 t, glm::vec3& e1, glm::vec3& e2)
{
    const glm::vec3 reference = (std::abs(t.y) < 0.99f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    e1 = glm::normalize(glm::cross(reference, t));
    e2 = glm::cross(t, e1);
}

// Mirror of erhe_wind_branch_displacement() past the spectrum, for a branch amplitude a, with its turn.
auto branch_displacement(const glm::vec3 p, const glm::vec3 root, const glm::vec3 tip, const float w1, const glm::vec2 a, const float c4, glm::vec4& turn_out) -> glm::vec3
{
    const float     beam_length = glm::length(tip - root);
    const glm::vec3 t           = (tip - root) / beam_length;
    glm::vec3 e1{0.0f};
    glm::vec3 e2{0.0f};
    branch_basis(t, e1, e2);
    glm::vec2 turn_factors{0.0f};
    const glm::vec3 d      = beam_axis_displacement(beam_length, w1, a, c4, turn_factors);
    turn_out               = glm::vec4{turn_factors.x * ((a.x * e2) - (a.y * e1)), turn_factors.y};
    const glm::vec3 offset = p - (root + (t * (beam_length * w1)));
    return (e1 * d.x) + (t * d.y) + (e2 * d.z) + turn_change(turn_out, offset);
}

auto branch_displacement(const glm::vec3 p, const glm::vec3 root, const glm::vec3 tip, const float w1, const glm::vec2 a, const float c4) -> glm::vec3
{
    glm::vec4 unused{0.0f};
    return branch_displacement(p, root, tip, w1, a, c4, unused);
}

// Mirror of erhe_wind_saturate().
auto saturate(const glm::vec2 a, const float max_share) -> glm::vec2
{
    return a / std::sqrt(1.0f + (glm::dot(a, a) / (max_share * max_share)));
}

// Mirror of erhe_wind_combine().
auto combine(const glm::vec2 lean_amplitude, const glm::vec2 sway_amplitude, const float max_share) -> glm::vec2
{
    return saturate(lean_amplitude, erhe::scene::c_wind_lean_share * max_share) + saturate(sway_amplitude, erhe::scene::c_wind_sway_share * max_share);
}

// Mirror of erhe_wind_lean(): the wind projected on two deflection axes, with the gust factor.
auto lean(const glm::vec2 projected_wind, const float speed, const float gust) -> glm::vec2
{
    return (erhe::scene::c_wind_lean_gain * speed * gust * gust) * projected_wind;
}

// Mirror of erhe_wind_world_amplitude() for a spectral sum value (per axis) and turbulence.
auto world_amplitude(const float flexibility, const glm::vec3 wind, const float turbulence, const float gust, const glm::vec2 spectral_sum) -> glm::vec2
{
    const float     speed = glm::length(wind);
    const glm::vec2 sway  = spectral_sum * (turbulence * erhe::scene::c_wind_sway_gain * speed * gust);
    return combine(flexibility * lean(glm::vec2{wind.x, wind.z}, speed, gust), flexibility * sway, erhe::scene::c_wind_max_tip_share);
}

// Mirror of the level 1 amplitude of erhe_wind_branch_displacement() for an identity node.
auto branch_amplitude(const float flexibility, const glm::vec3 root, const glm::vec3 tip, const glm::vec3 wind, const float turbulence, const float gust, const glm::vec2 spectral_sum) -> glm::vec2
{
    const glm::vec3 t         = glm::normalize(tip - root);
    const glm::vec3 reference = (std::abs(t.y) < 0.99f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    const glm::vec3 e1        = glm::normalize(glm::cross(reference, t));
    const glm::vec3 e2        = glm::cross(t, e1);
    const float     speed     = glm::length(wind);
    const glm::vec2 sway      = spectral_sum * (turbulence * erhe::scene::c_wind_sway_gain * speed * gust);
    return combine(flexibility * lean(glm::vec2{glm::dot(wind, e1), glm::dot(wind, e2)}, speed, gust), flexibility * sway, erhe::scene::c_wind_level1_max_tip_share);
}

// Mirror of erhe_wind_saturate() for one value.
auto saturate_angle(const float raw, const float max_angle) -> float
{
    return raw / std::sqrt(1.0f + ((raw * raw) / (max_angle * max_angle)));
}

// Mirror of erhe_wind_leaf_displacement() past the leaf signals, with its turn: a vertex at leaf coordinate x on the
// branch from root to tip at w1 (no branch when root == tip), leaf amplitude, strength and the three signals.
auto leaf_displacement(
    const glm::vec3 p,
    const glm::vec3 root,
    const glm::vec3 tip,
    const float     w1,
    const float     x,
    const float     amplitude,
    const float     strength,
    const glm::vec3 signals,
    glm::vec4&      turn_out
) -> glm::vec3
{
    turn_out = glm::vec4{0.0f};
    if (!(x > 0.0f) || !(amplitude > 0.0f)) {
        return glm::vec3{0.0f};
    }
    const glm::vec2 deflection = (amplitude * x) * saturate(strength * glm::vec2{signals.x, signals.y}, erhe::scene::c_wind_leaf_max_deflection);
    const float     length_1   = glm::length(tip - root);
    if (!(length_1 > 0.0f)) {
        return glm::vec3{deflection.x, 0.0f, deflection.y};
    }
    const glm::vec3 t = (tip - root) / length_1;
    glm::vec3 e1{0.0f};
    glm::vec3 e2{0.0f};
    branch_basis(t, e1, e2);
    const float     raw_angle = x * amplitude * erhe::scene::c_wind_leaf_torsion_gain * strength * signals.z;
    const float     angle     = saturate_angle(raw_angle, erhe::scene::c_wind_leaf_max_angle);
    const glm::vec3 q         = p - (root + (t * (length_1 * w1)));
    turn_out = glm::vec4{std::sin(angle) * t, 1.0f / (1.0f + std::cos(angle))};
    return (e1 * deflection.x) + (e2 * deflection.y) + turn_change(turn_out, q);
}

auto leaf_displacement(
    const glm::vec3 p,
    const glm::vec3 root,
    const glm::vec3 tip,
    const float     w1,
    const float     x,
    const float     amplitude,
    const float     strength,
    const glm::vec3 signals
) -> glm::vec3
{
    glm::vec4 unused{0.0f};
    return leaf_displacement(p, root, tip, w1, x, amplitude, strength, signals, unused);
}

// Every corner of box, displaced by amplitudes up to the tip share in 16 directions, stays inside the padded box.
void expect_padding_holds(const erhe::math::Aabb& box, const erhe::scene::Wind_response& response)
{
    const float     padding  = response.get_node_padding(box, limit(), 1.0f);
    const glm::vec3 lo       = box.min - glm::vec3{padding};
    const glm::vec3 hi       = box.max + glm::vec3{padding};
    const float     tip      = response.get_max_tip_share(limit());
    const float     slack    = 1.0e-5f * (1.0f + padding);
    const std::array<float, 4> magnitudes{0.25f, 0.5f, 0.75f, 1.0f};
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 p{
            ((corner & 1) != 0) ? box.max.x : box.min.x,
            ((corner & 2) != 0) ? box.max.y : box.min.y,
            ((corner & 4) != 0) ? box.max.z : box.min.z
        };
        for (int direction = 0; direction < 16; ++direction) {
            const float angle = (6.2831853f * static_cast<float>(direction)) / 16.0f;
            for (const float magnitude : magnitudes) {
                const glm::vec2 a     = (tip * magnitude) * glm::vec2{std::cos(angle), std::sin(angle)};
                const glm::vec3 moved = p + node_displacement(p, a, response);
                for (int axis = 0; axis < 3; ++axis) {
                    EXPECT_GE(moved[axis], lo[axis] - slack) << "corner " << corner << " direction " << direction;
                    EXPECT_LE(moved[axis], hi[axis] + slack) << "corner " << corner << " direction " << direction;
                }
            }
        }
    }
}

TEST(Wind_response, padded_box_holds_the_displaced_corners)
{
    const std::array<float, 3> flexibilities{0.15f, 0.5f, 1.0f};
    const std::array<float, 2> c4_shares{erhe::scene::c_wind_c4_share_taper_0_05, erhe::scene::c_wind_c4_share_taper_0_3};
    for (const float flexibility : flexibilities) {
        for (const float c4_share : c4_shares) {
            const erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = flexibility, .level0_c4_share = c4_share};
            // A box within the plant height, and one that reaches above it (the straight tip extension).
            expect_padding_holds(erhe::math::Aabb{.min = glm::vec3{-0.8f, 0.0f, -0.6f}, .max = glm::vec3{0.7f, 2.0f, 0.9f}}, response);
            expect_padding_holds(erhe::math::Aabb{.min = glm::vec3{-1.5f, -0.2f, -1.5f}, .max = glm::vec3{1.5f, 2.6f, 1.5f}}, response);
        }
    }
}

// The bounds padding: none without flexibility, growing with it, below the saturation limit.
TEST(Wind_response, node_padding_bounds_the_level_0_motion)
{
    const erhe::math::Aabb box{.min = glm::vec3{-0.5f, 0.0f, -0.5f}, .max = glm::vec3{0.5f, 2.0f, 0.5f}};
    erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = 0.0f};
    EXPECT_EQ(response.get_node_padding(box, limit(), 1.0f), 0.0f);
    response.level0_flexibility = 0.1f;
    const float stiff = response.get_node_padding(box, limit(), 1.0f);
    response.level0_flexibility = 1.0f;
    const float flexible = response.get_node_padding(box, limit(), 1.0f);
    EXPECT_GT(stiff, 0.0f);
    EXPECT_GT(flexible, stiff);
    EXPECT_LE(response.get_max_tip_share(limit()), erhe::scene::c_wind_max_tip_share);
    // At least the plant tip's own displacement at the largest amplitude.
    const glm::vec2 a{response.get_max_tip_share(limit()), 0.0f};
    EXPECT_GE(flexible, glm::length(node_displacement(glm::vec3{0.0f, 2.0f, 0.0f}, a, response)));
}

// Level 1 then level 0 (W1): branches with roots and tips inside the box, every w1 and amplitude up to the
// level 1 tip share, then level 0 up to its tip share, move every sampled point of the box inside the padded box.
TEST(Wind_response, node_padding_bounds_the_level_1_motion)
{
    const erhe::math::Aabb box{.min = glm::vec3{-1.2f, 0.0f, -1.0f}, .max = glm::vec3{1.1f, 3.0f, 1.3f}};
    const std::array<glm::vec3, 3> roots{glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.1f, 1.8f, -0.1f}, glm::vec3{0.0f, 2.2f, 0.0f}};
    const std::array<glm::vec3, 3> tips {glm::vec3{1.1f, 1.6f, 0.2f}, glm::vec3{-1.2f, 2.4f, 1.3f}, glm::vec3{0.0f, 3.0f, 0.05f}};
    for (const float level1_flexibility : {0.3f, 1.0f}) {
        erhe::scene::Wind_response response{
            .level0_length      = 3.0f,
            .level0_flexibility = 0.5f,
            .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_1,
            .level1_flexibility = level1_flexibility,
            .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_05
        };
        for (std::size_t i = 0; i < roots.size(); ++i) {
            response.level1_length = std::max(response.level1_length, glm::length(tips[i] - roots[i]));
        }
        // The corners and the axis points lie inside the box.
        response.level1_offset = glm::length(box.max - box.min);
        const float     padding = response.get_node_padding(box, limit(), 1.0f);
        const glm::vec3 lo      = box.min - glm::vec3{padding};
        const glm::vec3 hi      = box.max + glm::vec3{padding};
        const float     slack   = 1.0e-5f * (1.0f + padding);
        const float     tip0    = response.get_max_tip_share(limit());
        const float     tip1    = response.get_max_level1_tip_share(limit());
        EXPECT_GT(tip1, 0.0f);
        EXPECT_LE(tip1, erhe::scene::c_wind_level1_max_tip_share);
        erhe::scene::Wind_response level0_only = response;
        level0_only.level1_length = 0.0f;
        EXPECT_GT(padding, level0_only.get_node_padding(box, limit(), 1.0f));
        for (std::size_t branch = 0; branch < roots.size(); ++branch) {
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 p{
                    ((corner & 1) != 0) ? box.max.x : box.min.x,
                    ((corner & 2) != 0) ? box.max.y : box.min.y,
                    ((corner & 4) != 0) ? box.max.z : box.min.z
                };
                for (const float w1 : {0.0f, 0.3f, 0.7f, 1.0f}) {
                    for (int direction = 0; direction < 8; ++direction) {
                        const float     angle = (6.2831853f * static_cast<float>(direction)) / 8.0f;
                        const glm::vec2 a1    = tip1 * glm::vec2{std::cos(angle), std::sin(angle)};
                        const glm::vec3 p1    = p + branch_displacement(p, roots[branch], tips[branch], w1, a1, response.level1_c4_share);
                        for (int direction0 = 0; direction0 < 8; ++direction0) {
                            const float     angle0 = (6.2831853f * static_cast<float>(direction0)) / 8.0f;
                            const glm::vec2 a0     = tip0 * glm::vec2{std::cos(angle0), std::sin(angle0)};
                            const glm::vec3 moved  = p1 + node_displacement(p1, a0, response);
                            for (int axis = 0; axis < 3; ++axis) {
                                EXPECT_GE(moved[axis], lo[axis] - slack) << "branch " << branch << " corner " << corner;
                                EXPECT_LE(moved[axis], hi[axis] + slack) << "branch " << branch << " corner " << corner;
                            }
                        }
                    }
                }
            }
        }
    }
}

// w1 = 0 moves nothing at level 1, and a zero amplitude leaves the point where it is.
TEST(Wind_response, level_1_is_zero_at_the_root_and_for_zero_amplitude)
{
    const glm::vec3 root{0.1f, 1.0f, 0.0f};
    const glm::vec3 tip {1.0f, 1.5f, 0.3f};
    const glm::vec3 p   {0.2f, 1.1f, 0.15f};
    EXPECT_EQ(branch_displacement(p, root, tip, 0.0f, glm::vec2{0.3f, -0.2f}, erhe::scene::c_wind_c4_share_taper_0_1), glm::vec3{0.0f});
    const glm::vec3 still = p + branch_displacement(p, root, tip, 0.6f, glm::vec2{0.0f}, erhe::scene::c_wind_c4_share_taper_0_1);
    EXPECT_EQ(still, p);
    EXPECT_GT(glm::length(branch_displacement(p, root, tip, 0.6f, glm::vec2{0.3f, -0.2f}, erhe::scene::c_wind_c4_share_taper_0_1)), 0.0f);
}

// Pure lean (turbulence 0) of a branch-free plant: the tip moves downwind for opposite headings, more in a gust.
TEST(Wind_response, level_0_leans_downwind)
{
    const erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = 0.3f};
    const glm::vec3 tip{0.0f, 2.0f, 0.0f};
    for (const float heading_deg : {0.0f, 180.0f, 90.0f}) {
        const float     heading = glm::radians(heading_deg);
        const glm::vec3 w_hat{std::cos(heading), 0.0f, std::sin(heading)};
        float previous = 0.0f;
        for (const float gust : {0.5f, 1.0f, 2.0f}) {
            const glm::vec2 a    = world_amplitude(response.level0_flexibility, 6.0f * w_hat, 0.0f, gust, glm::vec2{0.0f});
            const float     drift = glm::dot(node_displacement(tip, a, response), w_hat);
            EXPECT_GT(drift, previous) << "heading " << heading_deg << " gust " << gust;
            previous = drift;
        }
    }
}

// Level 1 lean: a branch across the wind leans downwind, a branch along the wind gets no lean.
TEST(Wind_response, level_1_leans_across_the_wind_only)
{
    const glm::vec3 root{0.0f, 1.0f, 0.0f};
    const float     c4 = erhe::scene::c_wind_c4_share_taper_0_1;
    for (const float sign : {1.0f, -1.0f}) {
        const glm::vec3 wind{6.0f * sign, 0.0f, 0.0f};
        const glm::vec3 across_tip = root + glm::vec3{0.0f, 0.2f, 1.0f};
        const glm::vec2 across     = branch_amplitude(0.6f, root, across_tip, wind, 0.0f, 1.0f, glm::vec2{0.0f});
        EXPECT_GT(sign * branch_displacement(across_tip, root, across_tip, 1.0f, across, c4).x, 0.0f) << "sign " << sign;
        const glm::vec3 along_tip = root + glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec2 along     = branch_amplitude(0.6f, root, along_tip, wind, 0.0f, 1.0f, glm::vec2{0.0f});
        EXPECT_EQ(along, glm::vec2{0.0f}) << "sign " << sign;
    }
}

// The shader's amplitudes at the bound wind (speed, turbulence, the largest spectral sum, the largest gust factor
// and every heading) stay within the tip shares the padding assumes.
TEST(Wind_response, tip_shares_bound_the_lean_and_the_gust)
{
    const float axis_peak = std::sqrt(2.0f * static_cast<float>(erhe::scene::c_wind_spectrum_sample_count));
    const float gust      = 1.0f + erhe::scene::c_wind_bound_gust_strength;
    const glm::vec3 root{0.0f, 1.0f, 0.0f};
    for (const float flexibility : {0.15f, 1.0f, 3.0f}) {
        const erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = flexibility, .level1_flexibility = flexibility};
        for (int direction = 0; direction < 16; ++direction) {
            const float     heading = (6.2831853f * static_cast<float>(direction)) / 16.0f;
            const glm::vec3 wind    = erhe::scene::c_wind_bound_speed * glm::vec3{std::cos(heading), 0.0f, std::sin(heading)};
            for (const glm::vec2 sum : {glm::vec2{axis_peak, axis_peak}, glm::vec2{-axis_peak, axis_peak}, glm::vec2{0.0f}}) {
                const glm::vec2 a0 = world_amplitude(flexibility, wind, erhe::scene::c_wind_bound_turbulence, gust, sum);
                EXPECT_LE(glm::length(a0), response.get_max_tip_share(limit()) * (1.0f + 1.0e-5f));
                const glm::vec2 a1 = branch_amplitude(flexibility, root, root + glm::vec3{0.0f, 0.3f, 1.0f}, wind, erhe::scene::c_wind_bound_turbulence, gust, sum);
                EXPECT_LE(glm::length(a1), response.get_max_level1_tip_share(limit()) * (1.0f + 1.0e-5f));
            }
        }
    }
}

// At the bound wind speed the strong lean leaves the sway its range: the peak-to-peak tip motion of a grass
// blade (level 1 flexibility 0.8) is at least 60 % of the same sway's motion without lean (the bent beam turns part of it into axial motion).
TEST(Wind_response, strong_lean_keeps_the_sway)
{
    const glm::vec3 root{0.0f, 0.0f, 0.0f};
    const glm::vec3 tip {0.0f, 1.0f, 0.05f};
    const float     c4    = erhe::scene::c_wind_c4_share_taper_0_05;
    const float     speed = erhe::scene::c_wind_bound_speed;
    for (const glm::vec2 axis : {glm::vec2{1.0f, 0.0f}, glm::vec2{0.0f, 1.0f}}) {
        const glm::vec2 peak = 1.4f * axis; // a typical peak of the RMS 1 sum
        const auto tip_at = [&](const glm::vec3 wind, const glm::vec2 sum) -> glm::vec3 {
            return branch_displacement(tip, root, tip, 1.0f, branch_amplitude(0.8f, root, tip, wind, 1.0f, 1.0f, sum), c4);
        };
        const glm::vec3 wind{speed, 0.0f, 0.0f};
        const float with_lean = glm::length(tip_at(wind, peak) - tip_at(wind, -peak));
        // The same sway with zero lean.
        const glm::vec2 sway_only_plus  = combine(glm::vec2{0.0f}, 0.8f * (peak * (erhe::scene::c_wind_sway_gain * speed)), erhe::scene::c_wind_level1_max_tip_share);
        const glm::vec2 sway_only_minus = -sway_only_plus;
        const float without_lean = glm::length(
            branch_displacement(tip, root, tip, 1.0f, sway_only_plus, c4) - branch_displacement(tip, root, tip, 1.0f, sway_only_minus, c4)
        );
        EXPECT_GT(without_lean, 0.0f);
        EXPECT_GE(with_lean, 0.6f * without_lean) << "ratio " << (with_lean / without_lean) << " axis " << axis.x << ", " << axis.y;
    }
}

// The strength of the shader's leaf flutter at the bound wind and gust, and a signal at its peak (sqrt(2 K)).
constexpr float c_bound_strength = (1.0f + erhe::scene::c_wind_bound_gust_strength) * erhe::scene::c_wind_sway_gain * erhe::scene::c_wind_bound_speed * erhe::scene::c_wind_bound_turbulence;

// Leaf x = 0 (wood and every leaf's attachment) and a zero amplitude or strength give exactly zero flutter.
TEST(Wind_leaf_flutter, is_zero_at_leaf_x_zero_and_for_zero_amplitude)
{
    const glm::vec3 root{0.0f, 1.0f, 0.0f};
    const glm::vec3 tip {1.0f, 1.4f, 0.2f};
    const glm::vec3 p   {0.6f, 1.5f, 0.3f};
    const glm::vec3 signals{1.3f, -0.8f, 2.1f};
    EXPECT_EQ(leaf_displacement(p, root, tip, 0.5f, 0.0f, 0.3f, 1.0f, signals), glm::vec3{0.0f});
    EXPECT_EQ(leaf_displacement(p, root, tip, 0.5f, 0.7f, 0.0f, 1.0f, signals), glm::vec3{0.0f});
    EXPECT_EQ(p + leaf_displacement(p, root, tip, 0.5f, 0.7f, 0.3f, 0.0f, signals), p);
    EXPECT_GT(glm::length(leaf_displacement(p, root, tip, 0.5f, 0.7f, 0.3f, 1.0f, signals)), 0.0f);
}

// The deflection stays within amplitude * x * c_wind_leaf_max_deflection and the torsion angle within
// c_wind_leaf_max_angle, at every strength up to the bound and the largest signals.
TEST(Wind_leaf_flutter, deflection_and_torsion_stay_within_their_bounds)
{
    const glm::vec3 root{0.0f, 1.0f, 0.0f};
    const glm::vec3 tip {0.0f, 1.0f, 1.5f};
    const float     peak      = std::sqrt(2.0f * static_cast<float>(erhe::scene::c_wind_spectrum_sample_count));
    const float     amplitude = 0.4f;
    for (const float strength : {0.01f, 0.3f, 1.0f, c_bound_strength}) {
        for (const float x : {0.25f, 1.0f}) {
            for (const glm::vec3 signals : {glm::vec3{peak, peak, peak}, glm::vec3{-peak, peak, -peak}, glm::vec3{0.0f, -peak, peak}}) {
                // On the axis the torsion has no lever: the deflection alone.
                const glm::vec3 on_axis    = root + glm::vec3{0.0f, 0.0f, 0.75f};
                const glm::vec3 deflection = leaf_displacement(on_axis, root, tip, 0.5f, x, amplitude, strength, glm::vec3{signals.x, signals.y, 0.0f});
                EXPECT_LE(glm::length(deflection), (amplitude * x * erhe::scene::c_wind_leaf_max_deflection) * (1.0f + 1.0e-5f));
                EXPECT_NEAR(deflection.z, 0.0f, 1.0e-6f) << "perpendicular to the branch";
                // Off the axis, without deflection signals, the torsion turns the offset about the axis.
                const glm::vec3 q          {0.3f, 0.2f, 0.0f};
                const glm::vec3 p          = on_axis + q;
                const glm::vec3 turned     = q + leaf_displacement(p, root, tip, 0.5f, x, amplitude, strength, glm::vec3{0.0f, 0.0f, signals.z});
                EXPECT_NEAR(glm::length(turned), glm::length(q), 1.0e-5f) << "a rotation";
                const float angle = std::acos(std::clamp(glm::dot(turned, q) / glm::dot(q, q), -1.0f, 1.0f));
                EXPECT_LE(angle, erhe::scene::c_wind_leaf_max_angle + 1.0e-3f) << "strength " << strength;
            }
        }
    }
    // A strong wind reaches near the limits.
    const glm::vec3 strong = leaf_displacement(root + glm::vec3{0.0f, 0.0f, 0.75f}, root, tip, 0.5f, 1.0f, amplitude, c_bound_strength, glm::vec3{peak, peak, 0.0f});
    EXPECT_GE(glm::length(strong), 0.9f * amplitude * erhe::scene::c_wind_leaf_max_deflection);
}

// A leaf on level 0 (no branch) deflects along the node's x and z axes and gets no torsion.
TEST(Wind_leaf_flutter, leaf_without_branch_deflects_along_the_node_axes)
{
    const glm::vec3 p{1.5f, 2.0f, -0.7f};
    const glm::vec3 signals{0.8f, -1.1f, 1.7f};
    const glm::vec3 d = leaf_displacement(p, glm::vec3{0.0f}, glm::vec3{0.0f}, 0.0f, 0.6f, 0.2f, 0.5f, signals);
    EXPECT_EQ(d.y, 0.0f);
    const glm::vec2 expected = (0.2f * 0.6f) * saturate(0.5f * glm::vec2{signals.x, signals.y}, erhe::scene::c_wind_leaf_max_deflection);
    EXPECT_FLOAT_EQ(d.x, expected.x);
    EXPECT_FLOAT_EQ(d.z, expected.y);
    // No torsion: the torsion signal changes nothing.
    EXPECT_EQ(d, leaf_displacement(p, glm::vec3{0.0f}, glm::vec3{0.0f}, 0.0f, 0.6f, 0.2f, 0.5f, glm::vec3{signals.x, signals.y, -3.0f}));
}

// The step 7 check: with zero branch and plant flexibility (zero level 1 and level 0 amplitudes) the leaves move, the
// wood does not, and a leaf's attachment (leaf x 0) stays where the wood carrying it is.
TEST(Wind_leaf_flutter, leaves_move_without_branch_and_plant_bending)
{
    const erhe::scene::Wind_response response{.level0_length = 3.0f, .level0_flexibility = 0.0f, .level1_flexibility = 0.0f, .level1_length = 1.2f, .leaf_amplitude = 0.2f};
    const glm::vec3 root{0.0f, 1.5f, 0.0f};
    const glm::vec3 tip {1.0f, 2.0f, 0.4f};
    const glm::vec3 signals{1.2f, -0.6f, 0.9f};
    const float     strength = 0.5f;
    const auto moved = [&](const glm::vec3 p, const float w1, const float leaf_x) -> glm::vec3 {
        const glm::vec3 leaf   = p + leaf_displacement(p, root, tip, w1, leaf_x, response.leaf_amplitude, strength, signals);
        const glm::vec3 branch = leaf + branch_displacement(leaf, root, tip, w1, glm::vec2{0.0f}, response.level1_c4_share);
        return branch + node_displacement(branch, glm::vec2{0.0f}, response);
    };
    const glm::vec3 wood      {0.5f, 1.75f, 0.2f};
    const glm::vec3 attachment{1.0f, 2.0f, 0.4f};
    const glm::vec3 leaf_tip  {1.3f, 2.3f, 0.5f};
    EXPECT_EQ(moved(wood, 0.5f, 0.0f), wood);
    EXPECT_EQ(moved(attachment, 1.0f, 0.0f), attachment);
    EXPECT_GT(glm::length(moved(leaf_tip, 1.0f, 1.0f) - leaf_tip), 0.05f);
}

// The padding holds the leaf flutter at its bounds (deflection and torsion), then level 1 and level 0, for leaf
// vertices of branches inside the box and of level 0.
TEST(Wind_response, node_padding_bounds_the_leaf_flutter)
{
    const erhe::math::Aabb box{.min = glm::vec3{-1.2f, 0.0f, -1.0f}, .max = glm::vec3{1.1f, 3.0f, 1.3f}};
    const std::array<glm::vec3, 3> roots{glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.1f, 1.8f, -0.1f}, glm::vec3{0.0f}};
    const std::array<glm::vec3, 3> tips {glm::vec3{1.1f, 1.6f, 0.2f}, glm::vec3{-1.2f, 2.4f, 1.3f}, glm::vec3{0.0f}};
    const float peak = std::sqrt(2.0f * static_cast<float>(erhe::scene::c_wind_spectrum_sample_count));
    for (const float leaf_amplitude : {0.1f, 0.5f}) {
        erhe::scene::Wind_response response{
            .level0_length      = 3.0f,
            .level0_flexibility = 0.5f,
            .level1_flexibility = 0.6f,
            .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_05,
            .level1_length      = glm::length(tips[1] - roots[1]),
            .leaf_amplitude     = leaf_amplitude,
            .level1_offset      = glm::length(box.max - box.min),
            .leaf_offset        = glm::length(box.max - box.min)
        };
        const float     padding = response.get_node_padding(box, limit(), 1.0f);
        erhe::scene::Wind_response no_leaves = response;
        no_leaves.leaf_amplitude = 0.0f;
        EXPECT_GT(padding, no_leaves.get_node_padding(box, limit(), 1.0f));
        EXPECT_GT(response.get_max_leaf_angle(limit()), 0.0f);
        EXPECT_LE(response.get_max_leaf_angle(limit()), erhe::scene::c_wind_leaf_max_angle);
        EXPECT_LE(response.get_max_leaf_deflection(limit()), leaf_amplitude * erhe::scene::c_wind_leaf_max_deflection);
        const glm::vec3 lo    = box.min - glm::vec3{padding};
        const glm::vec3 hi    = box.max + glm::vec3{padding};
        const float     slack = 1.0e-5f * (1.0f + padding);
        const float     tip0  = response.get_max_tip_share(limit());
        const float     tip1  = response.get_max_level1_tip_share(limit());
        for (std::size_t branch = 0; branch < roots.size(); ++branch) {
            const bool has_branch = glm::length(tips[branch] - roots[branch]) > 0.0f;
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 p{
                    ((corner & 1) != 0) ? box.max.x : box.min.x,
                    ((corner & 2) != 0) ? box.max.y : box.min.y,
                    ((corner & 4) != 0) ? box.max.z : box.min.z
                };
                for (const glm::vec3 signals : {glm::vec3{peak, peak, peak}, glm::vec3{-peak, peak, -peak}}) {
                    const float     w1 = 1.0f;
                    const glm::vec3 p2 = p + leaf_displacement(p, roots[branch], tips[branch], w1, 1.0f, leaf_amplitude, c_bound_strength, signals);
                    for (int direction = 0; direction < 8; ++direction) {
                        const float     angle = (6.2831853f * static_cast<float>(direction)) / 8.0f;
                        const glm::vec2 unit{std::cos(angle), std::sin(angle)};
                        const glm::vec3 p1    = has_branch ? (p2 + branch_displacement(p2, roots[branch], tips[branch], w1, tip1 * unit, response.level1_c4_share)) : p2;
                        const glm::vec3 moved = p1 + node_displacement(p1, tip0 * unit, response);
                        for (int axis = 0; axis < 3; ++axis) {
                            EXPECT_GE(moved[axis], lo[axis] - slack) << "branch " << branch << " corner " << corner;
                            EXPECT_LE(moved[axis], hi[axis] + slack) << "branch " << branch << " corner " << corner;
                        }
                    }
                }
            }
        }
    }
}

// One vertex of a mirrored plant: its rest position, branch (root == tip for level 0 only), w1 and leaf x.
class Plant_vertex
{
public:
    glm::vec3 p;
    glm::vec3 root;
    glm::vec3 tip;
    float     w1;
    float     leaf_x;
};

// A tree in miniature: a trunk, two side limbs, a limb along +Y (the other branch basis) and leaves on each, one
// leaf on the trunk.
auto make_plant() -> std::vector<Plant_vertex>
{
    std::vector<Plant_vertex> vertices;
    for (const float y : {0.0f, 3.0f}) {
        for (const float x : {-0.15f, 0.15f}) {
            for (const float z : {-0.15f, 0.15f}) {
                vertices.push_back(Plant_vertex{.p = glm::vec3{x, y, z}, .root = glm::vec3{0.0f}, .tip = glm::vec3{0.0f}, .w1 = 0.0f, .leaf_x = 0.0f});
            }
        }
    }
    vertices.push_back(Plant_vertex{.p = glm::vec3{0.7f, 3.3f, 0.6f}, .root = glm::vec3{0.0f}, .tip = glm::vec3{0.0f}, .w1 = 0.0f, .leaf_x = 1.0f});
    const std::array<glm::vec3, 3> roots{glm::vec3{0.0f, 1.5f, 0.0f}, glm::vec3{0.0f, 2.2f, 0.0f}, glm::vec3{0.0f, 2.6f, 0.0f}};
    const std::array<glm::vec3, 3> tips {glm::vec3{1.4f, 2.3f, 0.3f}, glm::vec3{-1.0f, 3.0f, -0.8f}, glm::vec3{0.05f, 3.6f, 0.0f}};
    const std::array<glm::vec3, 3> leaf_offsets{glm::vec3{0.25f, 0.3f, 0.1f}, glm::vec3{-0.3f, 0.1f, 0.25f}, glm::vec3{0.0f, 0.35f, -0.3f}};
    for (std::size_t branch = 0; branch < roots.size(); ++branch) {
        const glm::vec3 axis = tips[branch] - roots[branch];
        for (const float w1 : {0.0f, 0.5f, 1.0f}) {
            for (const glm::vec3 offset : {glm::vec3{0.06f, 0.0f, 0.0f}, glm::vec3{-0.06f, 0.0f, 0.06f}}) {
                vertices.push_back(Plant_vertex{.p = roots[branch] + (w1 * axis) + offset, .root = roots[branch], .tip = tips[branch], .w1 = w1, .leaf_x = 0.0f});
            }
        }
        for (const glm::vec3 offset : leaf_offsets) {
            vertices.push_back(Plant_vertex{.p = tips[branch] + offset, .root = roots[branch], .tip = tips[branch], .w1 = 1.0f, .leaf_x = 1.0f});
            vertices.push_back(Plant_vertex{.p = tips[branch] + (0.5f * offset), .root = roots[branch], .tip = tips[branch], .w1 = 1.0f, .leaf_x = 0.5f});
        }
    }
    return vertices;
}

// A wind of the editor's Wind_config, with the spectrum peaks of the limit (any RMS 1 spectrum).
auto make_wind_bound(const float speed, const float turbulence, const float gust_strength) -> erhe::scene::Wind_bound
{
    erhe::scene::Wind_bound wind = limit();
    wind.speed       = speed;
    wind.turbulence  = turbulence;
    wind.gust_factor = 1.0f + gust_strength;
    return wind;
}

// The padding holds the mirrored shader displacement, level0(level1(leaf(p))), of every vertex of the plant over
// wind headings, gust factors and spectral sums (per axis up to the peak) at a breeze, a strong wind and the limits,
// and is within c_tightness of the largest displacement found (1.7, 2.9 and 3.2 times it), so a loosening fails here.
TEST(Wind_response, node_padding_bounds_the_mirrored_displacement)
{
    constexpr float c_tightness = 3.5f;
    const std::vector<Plant_vertex> vertices = make_plant();
    erhe::math::Aabb box{};
    for (const Plant_vertex& vertex : vertices) {
        box.include(vertex.p);
    }
    erhe::scene::Wind_response response{
        .level0_length      = box.max.y,
        .level0_flexibility = 0.15f,
        .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_2,
        .level1_flexibility = 0.4f,
        .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_1,
        .leaf_amplitude     = 0.4f
    };
    // As Level_kits computes them (erhe::primitive::compute_wind_branch_offsets()).
    for (const Plant_vertex& vertex : vertices) {
        const float beam_length = glm::length(vertex.tip - vertex.root);
        if (!(beam_length > 0.0f)) {
            continue;
        }
        const glm::vec3 t = (vertex.tip - vertex.root) / beam_length;
        const glm::vec3 q = vertex.p - (vertex.root + ((vertex.tip - vertex.root) * vertex.w1));
        response.level1_length = std::max(response.level1_length, beam_length);
        response.level1_offset = std::max(response.level1_offset, glm::length(q));
        if (vertex.leaf_x > 0.0f) {
            response.leaf_offset = std::max(response.leaf_offset, glm::length(q - (glm::dot(q, t) * t)));
        }
    }
    const float peak = limit().level0_peak;
    std::vector<glm::vec2> sums;
    for (int i = 0; i < 8; ++i) {
        const float angle = (6.2831853f * static_cast<float>(i)) / 8.0f;
        sums.push_back(peak * glm::vec2{std::cos(angle), std::sin(angle)});
    }
    for (const glm::vec2 corner : {glm::vec2{1.0f, 1.0f}, glm::vec2{-1.0f, 1.0f}, glm::vec2{1.0f, -1.0f}, glm::vec2{-1.0f, -1.0f}}) {
        sums.push_back(peak * corner);
    }
    const std::array<glm::vec3, 4> leaf_signals{
        glm::vec3{peak, peak, peak}, glm::vec3{-peak, peak, -peak}, glm::vec3{peak, -peak, peak}, glm::vec3{-peak, -peak, -peak}
    };
    class Wind_case
    {
    public:
        const char* name;
        float       speed;
        float       turbulence;
        float       gust_strength;
    };
    const std::array<Wind_case, 3> winds{
        Wind_case{"breeze",  2.0f,  1.0f, 0.5f},
        Wind_case{"strong", 15.0f,  1.0f, 0.5f},
        Wind_case{"limits", erhe::scene::c_wind_bound_speed, erhe::scene::c_wind_bound_turbulence, erhe::scene::c_wind_bound_gust_strength}
    };
    // The plant height, and a shorter level 0 length, so the bend's straight extension above the tip carries the crown.
    const float plant_height = response.level0_length;
    for (const float level0_length : {plant_height, 0.75f * plant_height}) {
    response.level0_length = level0_length;
    for (const Wind_case& wind_case : winds) {
        const erhe::scene::Wind_bound wind    = make_wind_bound(wind_case.speed, wind_case.turbulence, wind_case.gust_strength);
        const float                   padding = response.get_node_padding(box, wind, 1.0f);
        const glm::vec3               lo      = box.min - glm::vec3{padding};
        const glm::vec3               hi      = box.max + glm::vec3{padding};
        const float                   slack   = 1.0e-5f * (1.0f + padding);
        float largest = 0.0f;
        for (int heading_index = 0; heading_index < 8; ++heading_index) {
            const float     heading = (6.2831853f * static_cast<float>(heading_index)) / 8.0f;
            const glm::vec3 wind_velocity = wind_case.speed * glm::vec3{std::cos(heading), 0.0f, std::sin(heading)};
            for (const float gust : {1.0f, wind.gust_factor}) {
                const float strength = wind_case.turbulence * erhe::scene::c_wind_sway_gain * wind_case.speed * gust;
                for (const glm::vec2 sum0 : sums) {
                    const glm::vec2 a0 = world_amplitude(response.level0_flexibility, wind_velocity, wind_case.turbulence, gust, sum0);
                    for (const glm::vec2 sum1 : sums) {
                        for (const glm::vec3 signals : leaf_signals) {
                            for (const Plant_vertex& vertex : vertices) {
                                const bool      has_branch = glm::length(vertex.tip - vertex.root) > 0.0f;
                                const glm::vec3 p2 = vertex.p + leaf_displacement(vertex.p, vertex.root, vertex.tip, vertex.w1, vertex.leaf_x, response.leaf_amplitude, strength, signals);
                                glm::vec3 p1 = p2;
                                if (has_branch) {
                                    const glm::vec2 a1 = branch_amplitude(response.level1_flexibility, vertex.root, vertex.tip, wind_velocity, wind_case.turbulence, gust, sum1);
                                    p1 = p2 + branch_displacement(p2, vertex.root, vertex.tip, vertex.w1, a1, response.level1_c4_share);
                                }
                                const glm::vec3 moved = p1 + node_displacement(p1, a0, response);
                                largest = std::max(largest, glm::length(moved - vertex.p));
                                for (int axis = 0; axis < 3; ++axis) {
                                    ASSERT_GE(moved[axis], lo[axis] - slack) << wind_case.name << " length " << level0_length;
                                    ASSERT_LE(moved[axis], hi[axis] + slack) << wind_case.name << " length " << level0_length;
                                }
                            }
                        }
                    }
                }
            }
        }
        EXPECT_GT(largest, 0.0f) << wind_case.name;
        EXPECT_LE(padding, c_tightness * largest) << wind_case.name << " length " << level0_length << ": padding " << padding << " largest displacement " << largest;
    }
    }
    EXPECT_EQ(response.get_node_padding(box, erhe::scene::Wind_bound{}, 1.0f), 0.0f);
    EXPECT_EQ(response.get_node_padding(box, make_wind_bound(0.0f, erhe::scene::c_wind_bound_turbulence, 1.0f), 1.0f), 0.0f);
}

// A thin plant (xz extent 0.08 of the level 0 length, level 0 only): the displacement of points over its box at the
// bound amplitude, in 16 directions, stays within the padding; the across chord's lean toward the axis motion matters
// most here, where the axis term dominates.
TEST(Wind_response, node_padding_bounds_a_thin_plant)
{
    for (const float top : {1.0f, 1.3f}) {
        const erhe::scene::Wind_response response{
            .level0_length      = 2.0f,
            .level0_flexibility = 0.3f,
            .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_05
        };
        const float      half = 0.04f * response.level0_length;
        erhe::math::Aabb box{};
        box.include(glm::vec3{-half, 0.0f, -half});
        box.include(glm::vec3{half, top * response.level0_length, half});
        for (const erhe::scene::Wind_bound& wind : {make_wind_bound(15.0f, 1.0f, 0.5f), limit()}) {
            const float padding = response.get_node_padding(box, wind, 1.0f);
            const float tip     = response.get_max_tip_share(wind);
            ASSERT_GT(tip, 0.0f);
            float largest = 0.0f;
            for (int i = 0; i < 16; ++i) {
                const float     angle = (6.2831853f * static_cast<float>(i)) / 16.0f;
                const glm::vec2 a     = tip * glm::vec2{std::cos(angle), std::sin(angle)};
                for (int j = 0; j <= 40; ++j) {
                    const float y = (static_cast<float>(j) / 40.0f) * box.max.y;
                    for (int k = 0; k < 16; ++k) {
                        const float     phi = (6.2831853f * static_cast<float>(k)) / 16.0f;
                        const glm::vec3 p{half * std::cos(phi), y, half * std::sin(phi)};
                        largest = std::max(largest, glm::length(node_displacement(p, a, response)));
                    }
                }
            }
            EXPECT_LE(largest, padding * (1.0f + 1.0e-5f)) << "top " << top << ": largest " << largest << " padding " << padding;
            // Measured 0.91 of the padding at the level 0 length and 0.70 with the straight extension above it.
            EXPECT_GT(largest, 0.65f * padding) << "top " << top << ": largest " << largest << " padding " << padding;
        }
    }
}

// The node axis factor: 1 for a rotated, scaled node, above 1 for sheared axes, and the node-space coordinates of
// a world vector on the normalized sheared axes stay within it times the vector's length.
TEST(Wind_response, axis_factor_bounds_sheared_node_axes)
{
    EXPECT_NEAR(erhe::scene::get_wind_axis_factor(glm::mat4{1.0f}), 1.0f, 1.0e-6f);
    EXPECT_NEAR(erhe::scene::get_wind_axis_factor(glm::rotate(glm::mat4{1.0f}, 0.7f, glm::vec3{0.3f, 0.9f, 0.1f})), 1.0f, 1.0e-5f);
    // A non-uniformly scaled parent over a rotated child: the node axes in world space are not orthogonal.
    const glm::mat4 world_from_node = glm::scale(glm::mat4{1.0f}, glm::vec3{3.0f, 1.0f, 1.0f}) * glm::rotate(glm::mat4{1.0f}, 0.6f, glm::vec3{0.0f, 1.0f, 0.0f});
    const float factor = erhe::scene::get_wind_axis_factor(world_from_node);
    EXPECT_GT(factor, 1.01f);
    const glm::vec3 node_x = glm::normalize(glm::vec3{world_from_node[0]});
    const glm::vec3 node_y = glm::normalize(glm::vec3{world_from_node[1]});
    const glm::vec3 node_z = glm::normalize(glm::vec3{world_from_node[2]});
    for (int i = 0; i < 32; ++i) {
        const float     angle = (6.2831853f * static_cast<float>(i)) / 32.0f;
        const glm::vec3 w{std::cos(angle), 0.0f, std::sin(angle)};
        const glm::vec3 coordinates{glm::dot(w, node_x), glm::dot(w, node_y), glm::dot(w, node_z)};
        EXPECT_LE(glm::length(coordinates), factor * (1.0f + 1.0e-5f));
    }
}

} // anonymous namespace

// Static content for the PVS and lightmap bakes: neither a skin nor a wind response.
TEST(Static_shape, excludes_skinned_and_wind_meshes)
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("mesh");
    EXPECT_TRUE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(erhe::scene::Wind_response{.level0_length = 2.0f, .level0_flexibility = 0.5f});
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(std::nullopt);
    EXPECT_TRUE(erhe::scene::is_static_shape(*mesh));
    mesh->skin = std::make_shared<erhe::scene::Skin>();
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(erhe::scene::Wind_response{.level0_length = 2.0f, .level0_flexibility = 0.5f});
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
}

// Where a surface point's w1 comes from: its position along the branch axis, or one value for a carried part.
enum class Surface_w1 : unsigned int
{
    along_axis,
    fixed
};

// A rest surface point with its tangents (normal = tangent_1 x tangent_2) and its wind data as functions of the
// position, so finite differences of the mapped surface see w1 and the leaf coordinate vary as the mesh's vertices do.
class Surface_point
{
public:
    glm::vec3  p;
    glm::vec3  tangent_1;
    glm::vec3  tangent_2;
    glm::vec3  root;                 // root == tip: level 0 only
    glm::vec3  tip;
    Surface_w1 w1_source;
    float      w1;
    glm::vec3  leaf_origin{0.0f};
    glm::vec3  leaf_gradient{0.0f};  // leaf x = dot(p - leaf_origin, leaf_gradient); 0 on wood
};

// The amplitudes and leaf inputs of one frame for one vertex.
class Wind_sample
{
public:
    glm::vec2 a0;
    glm::vec2 a1;
    float     strength;
    glm::vec3 signals;
};

// The mirrored shader map level0(level1(leaf(p))) of the surface at p, and the three turns (leaf, level 1, level 0).
auto map_surface(const Surface_point& s, const glm::vec3 p, const Wind_sample& w, const erhe::scene::Wind_response& r, std::array<glm::vec4, 3>& turns) -> glm::vec3
{
    const glm::vec3 axis        = s.tip - s.root;
    const float     beam_length = glm::length(axis);
    const float     w1          = (s.w1_source == Surface_w1::along_axis) ? std::clamp(glm::dot(p - s.root, axis) / (beam_length * beam_length), 0.0f, 1.0f) : s.w1;
    const float     leaf_x      = std::clamp(glm::dot(p - s.leaf_origin, s.leaf_gradient), 0.0f, 1.0f);
    const glm::vec3 p2 = p + leaf_displacement(p, s.root, s.tip, w1, leaf_x, r.leaf_amplitude, w.strength, w.signals, turns[0]);
    glm::vec3 p1 = p2;
    turns[1] = glm::vec4{0.0f};
    if (beam_length > 0.0f) {
        p1 = p2 + branch_displacement(p2, s.root, s.tip, w1, w.a1, r.level1_c4_share, turns[1]);
    }
    return p1 + node_displacement(p1, w.a0, r, turns[2]);
}

// The frame turn of standard.vert: level 0 of level 1 of the leaf torsion.
auto turn_frame(const std::array<glm::vec4, 3>& turns, const glm::vec3 v) -> glm::vec3
{
    return turn(turns[2], turn(turns[1], turn(turns[0], v)));
}

// Two unit vectors perpendicular to unit n.
void perpendicular_pair(const glm::vec3 n, glm::vec3& t1, glm::vec3& t2)
{
    const glm::vec3 reference = (std::abs(n.y) < 0.9f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    t1 = glm::normalize(glm::cross(reference, n));
    t2 = glm::cross(n, t1);
}

enum class Surface_kind : unsigned int
{
    trunk,
    limb,
    clump,
    leaf
};

// Trunk and crown on level 0, limbs, clumps carried at the limb tips and leaf cards there, of the tree's sizes.
void make_surface(std::array<std::vector<Surface_point>, 4>& surface)
{
    const glm::vec3 none{0.0f};
    for (const float y : {0.5f, 1.5f, 3.0f, 3.8f}) {
        for (int i = 0; i < 4; ++i) {
            const float     phi    = (6.2831853f * (static_cast<float>(i) + 0.3f)) / 4.0f;
            const glm::vec3 radial{std::cos(phi), 0.0f, std::sin(phi)};
            surface[static_cast<std::size_t>(Surface_kind::trunk)].push_back(Surface_point{
                .p = glm::vec3{0.0f, y, 0.0f} + (0.15f * radial), .tangent_1 = glm::vec3{0.0f, 1.0f, 0.0f}, .tangent_2 = glm::cross(radial, glm::vec3{0.0f, 1.0f, 0.0f}),
                .root = none, .tip = none, .w1_source = Surface_w1::fixed, .w1 = 0.0f
            });
        }
    }
    const std::array<glm::vec3, 3> roots{glm::vec3{0.0f, 1.5f, 0.0f}, glm::vec3{0.0f, 2.2f, 0.0f}, glm::vec3{0.0f, 2.6f, 0.0f}};
    const std::array<glm::vec3, 3> tips {glm::vec3{1.4f, 2.3f, 0.3f}, glm::vec3{-1.0f, 3.0f, -0.8f}, glm::vec3{0.05f, 3.6f, 0.0f}};
    const std::array<glm::vec3, 6> directions{
        glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f},
        glm::normalize(glm::vec3{0.3f, -1.0f, 0.2f}), glm::normalize(glm::vec3{0.2f, 0.4f, 1.0f}), glm::normalize(glm::vec3{-0.5f, 0.3f, -1.0f})
    };
    for (std::size_t branch = 0; branch < roots.size(); ++branch) {
        const glm::vec3 t = glm::normalize(tips[branch] - roots[branch]);
        glm::vec3 e1{0.0f};
        glm::vec3 e2{0.0f};
        branch_basis(t, e1, e2);
        for (const float w1 : {0.3f, 0.6f, 0.9f}) {
            for (int i = 0; i < 4; ++i) {
                const float     phi    = (6.2831853f * (static_cast<float>(i) + 0.3f)) / 4.0f;
                const glm::vec3 radial = (std::cos(phi) * e1) + (std::sin(phi) * e2);
                surface[static_cast<std::size_t>(Surface_kind::limb)].push_back(Surface_point{
                    .p = roots[branch] + (w1 * (tips[branch] - roots[branch])) + (0.06f * radial), .tangent_1 = t, .tangent_2 = glm::cross(radial, t),
                    .root = roots[branch], .tip = tips[branch], .w1_source = Surface_w1::along_axis, .w1 = 0.0f
                });
            }
        }
        const glm::vec3 clump_centre = tips[branch] + (0.2f * t);
        for (const glm::vec3 direction : directions) {
            glm::vec3 t1{0.0f};
            glm::vec3 t2{0.0f};
            perpendicular_pair(direction, t1, t2);
            surface[static_cast<std::size_t>(Surface_kind::clump)].push_back(Surface_point{
                .p = clump_centre + (0.3f * direction), .tangent_1 = t1, .tangent_2 = t2,
                .root = roots[branch], .tip = tips[branch], .w1_source = Surface_w1::fixed, .w1 = 1.0f
            });
        }
        // A leaf card 0.3 m long from the tip, leaf x 0 at the tip and 1 at the card's far end.
        for (const glm::vec3 direction : {glm::normalize(e1 + t), glm::normalize(e2 - (0.5f * t)), glm::normalize((-1.0f * e1) + (0.3f * t))}) {
            const glm::vec3 side = glm::normalize(glm::cross(direction, (std::abs(glm::dot(direction, e2)) < 0.9f) ? e2 : e1));
            for (const float leaf_x : {0.3f, 0.6f, 0.9f}) {
                surface[static_cast<std::size_t>(Surface_kind::leaf)].push_back(Surface_point{
                    .p = tips[branch] + ((0.3f * leaf_x) * direction), .tangent_1 = direction, .tangent_2 = side,
                    .root = roots[branch], .tip = tips[branch], .w1_source = Surface_w1::fixed, .w1 = 1.0f,
                    .leaf_origin = tips[branch], .leaf_gradient = direction / 0.3f
                });
            }
        }
    }
    // The crown clump on level 0 only, above the level 0 length in the shorter-length run.
    for (const glm::vec3 direction : directions) {
        glm::vec3 t1{0.0f};
        glm::vec3 t2{0.0f};
        perpendicular_pair(direction, t1, t2);
        surface[static_cast<std::size_t>(Surface_kind::clump)].push_back(Surface_point{
            .p = glm::vec3{0.0f, 3.7f, 0.0f} + (0.6f * direction), .tangent_1 = t1, .tangent_2 = t2,
            .root = none, .tip = none, .w1_source = Surface_w1::fixed, .w1 = 0.0f
        });
    }
}

// The angle (degrees) between the turned rest normal and the true normal of the mapped surface (the cross product of
// two central differences), largest per surface kind over wind headings, gusts, spectral sums and leaf signals at a
// breeze, a strong wind and the limits, for the plant height and a shorter level 0 length; what remains on wood is the
// level 0 bend's curvature over offsets far from the trunk axis.
TEST(Wind_normals, turned_normal_follows_the_mapped_surface)
{
    // Measured largest angles with some room, per wind case: trunk, limb, clump, leaf (torsion alone).
    constexpr std::array<std::array<float, 4>, 3> c_bound_degrees{{
        {0.05f,  1.6f,  1.7f,  2.8f},  // breeze: 0.034, 1.33, 1.47, 2.43
        {0.05f, 13.0f, 20.5f, 15.5f},  // strong: 0.034, 11.4, 17.8, 13.2
        {0.05f, 14.5f, 24.0f, 19.5f}   // limits: 0.034, 12.7, 20.8, 16.9
    }};
    const std::array<const char*, 4> kind_names{"trunk", "limb", "clump", "leaf_torsion"};
    std::array<std::vector<Surface_point>, 4> surface;
    make_surface(surface);
    erhe::scene::Wind_response response{
        .level0_length      = 4.4f,
        .level0_flexibility = 0.15f,
        .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_2,
        .level1_flexibility = 0.4f,
        .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_1,
        .leaf_amplitude     = 0.4f
    };
    const float peak = limit().level0_peak;
    std::vector<glm::vec2> sums{glm::vec2{0.0f}};
    for (int i = 0; i < 4; ++i) {
        const float angle = (6.2831853f * (static_cast<float>(i) + 0.5f)) / 4.0f;
        sums.push_back(peak * glm::vec2{std::cos(angle), std::sin(angle)});
    }
    // Torsion alone: the turn leaves the deflection's gradient out, so with it the leaf normal has no bound.
    const std::array<glm::vec3, 3> leaf_signals{glm::vec3{0.0f}, glm::vec3{0.0f, 0.0f, peak}, glm::vec3{0.0f, 0.0f, -peak}};
    class Wind_case
    {
    public:
        const char* name;
        float       speed;
        float       turbulence;
        float       gust_strength;
    };
    const std::array<Wind_case, 3> winds{
        Wind_case{"breeze",  2.0f,  1.0f, 0.5f},
        Wind_case{"strong", 15.0f,  1.0f, 0.5f},
        Wind_case{"limits", erhe::scene::c_wind_bound_speed, erhe::scene::c_wind_bound_turbulence, erhe::scene::c_wind_bound_gust_strength}
    };
    constexpr float h = 1.0e-3f;
    for (std::size_t wind_index = 0; wind_index < winds.size(); ++wind_index) {
        const Wind_case& wind_case = winds[wind_index];
        std::array<float, 4> largest{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> largest_rest{0.0f, 0.0f, 0.0f, 0.0f};
        for (const float level0_length : {4.4f, 3.3f}) {
            response.level0_length = level0_length;
            for (int heading_index = 0; heading_index < 8; ++heading_index) {
                const float     heading       = (6.2831853f * static_cast<float>(heading_index)) / 8.0f;
                const glm::vec3 wind_velocity = wind_case.speed * glm::vec3{std::cos(heading), 0.0f, std::sin(heading)};
                for (const float gust : {1.0f, 1.0f + wind_case.gust_strength}) {
                    const float strength = wind_case.turbulence * erhe::scene::c_wind_sway_gain * wind_case.speed * gust;
                    for (const glm::vec2 sum0 : sums) {
                        for (const glm::vec2 sum1 : sums) {
                            for (const glm::vec3 signals : leaf_signals) {
                                for (std::size_t kind = 0; kind < surface.size(); ++kind) {
                                    for (const Surface_point& s : surface[kind]) {
                                        const glm::vec2 a1 = (glm::length(s.tip - s.root) > 0.0f)
                                            ? branch_amplitude(response.level1_flexibility, s.root, s.tip, wind_velocity, wind_case.turbulence, gust, sum1)
                                            : glm::vec2{0.0f};
                                        const Wind_sample sample{
                                            .a0       = world_amplitude(response.level0_flexibility, wind_velocity, wind_case.turbulence, gust, sum0),
                                            .a1       = a1,
                                            .strength = strength,
                                            .signals  = signals
                                        };
                                        std::array<glm::vec4, 3> turns{};
                                        std::array<glm::vec4, 3> unused{};
                                        map_surface(s, s.p, sample, response, turns);
                                        const glm::vec3 d1 = map_surface(s, s.p + (h * s.tangent_1), sample, response, unused) - map_surface(s, s.p - (h * s.tangent_1), sample, response, unused);
                                        const glm::vec3 d2 = map_surface(s, s.p + (h * s.tangent_2), sample, response, unused) - map_surface(s, s.p - (h * s.tangent_2), sample, response, unused);
                                        const glm::vec3 true_normal   = glm::normalize(glm::cross(d1, d2));
                                        const glm::vec3 rest_normal   = glm::normalize(glm::cross(s.tangent_1, s.tangent_2));
                                        const glm::vec3 turned_normal = turn_frame(turns, rest_normal);
                                        const float     angle         = glm::degrees(std::acos(std::clamp(glm::dot(true_normal, turned_normal), -1.0f, 1.0f)));
                                        const float     rest_angle    = glm::degrees(std::acos(std::clamp(glm::dot(true_normal, rest_normal), -1.0f, 1.0f)));
                                        largest[kind]      = std::max(largest[kind], angle);
                                        largest_rest[kind] = std::max(largest_rest[kind], rest_angle);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        for (std::size_t kind = 0; kind < largest.size(); ++kind) {
            RecordProperty(std::string{wind_case.name} + "_" + kind_names[kind] + "_degrees", std::to_string(largest[kind]));
            RecordProperty(std::string{wind_case.name} + "_" + kind_names[kind] + "_rest_degrees", std::to_string(largest_rest[kind]));
            EXPECT_LT(largest[kind], largest_rest[kind]) << wind_case.name << " " << kind_names[kind] << ": turned " << largest[kind] << ", rest " << largest_rest[kind];
            EXPECT_LE(largest[kind], c_bound_degrees[wind_index][kind]) << wind_case.name << " " << kind_names[kind] << ": " << largest[kind] << " degrees";
        }
    }
}

// The turned frame stays orthonormal and right-handed, and a zero wind returns it exactly.
TEST(Wind_normals, turned_frame_stays_orthonormal_and_zero_wind_keeps_it)
{
    std::array<std::vector<Surface_point>, 4> surface;
    make_surface(surface);
    const erhe::scene::Wind_response response{
        .level0_length      = 3.3f,
        .level0_flexibility = 0.15f,
        .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_2,
        .level1_flexibility = 0.4f,
        .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_1,
        .leaf_amplitude     = 0.4f
    };
    const float     peak  = limit().level0_peak;
    const glm::vec3 wind  = erhe::scene::c_wind_bound_speed * glm::normalize(glm::vec3{0.6f, 0.0f, -0.8f});
    const float     gust  = 1.0f + erhe::scene::c_wind_bound_gust_strength;
    const float     strength = erhe::scene::c_wind_bound_turbulence * erhe::scene::c_wind_sway_gain * erhe::scene::c_wind_bound_speed * gust;
    for (const std::vector<Surface_point>& points : surface) {
        for (const Surface_point& s : points) {
            const glm::vec3 n = glm::normalize(glm::cross(s.tangent_1, s.tangent_2));
            const glm::vec3 t = s.tangent_1;
            const glm::vec3 b = glm::cross(n, t);
            const bool has_branch = glm::length(s.tip - s.root) > 0.0f;
            const Wind_sample strong{
                .a0       = world_amplitude(response.level0_flexibility, wind, erhe::scene::c_wind_bound_turbulence, gust, glm::vec2{peak, -peak}),
                .a1       = has_branch ? branch_amplitude(response.level1_flexibility, s.root, s.tip, wind, erhe::scene::c_wind_bound_turbulence, gust, glm::vec2{-peak, peak}) : glm::vec2{0.0f},
                .strength = strength,
                .signals  = glm::vec3{peak, peak, peak}
            };
            std::array<glm::vec4, 3> turns{};
            map_surface(s, s.p, strong, response, turns);
            const glm::vec3 tn = turn_frame(turns, n);
            const glm::vec3 tt = turn_frame(turns, t);
            const glm::vec3 tb = turn_frame(turns, b);
            EXPECT_NEAR(glm::length(tn), 1.0f, 1.0e-5f);
            EXPECT_NEAR(glm::length(tt), 1.0f, 1.0e-5f);
            EXPECT_NEAR(glm::length(tb), 1.0f, 1.0e-5f);
            EXPECT_NEAR(glm::dot(tn, tt), 0.0f, 1.0e-5f);
            EXPECT_NEAR(glm::dot(tn, tb), 0.0f, 1.0e-5f);
            EXPECT_NEAR(glm::dot(tt, tb), 0.0f, 1.0e-5f);
            // The handedness the vertex shader's bitangent cross product assumes.
            EXPECT_NEAR(glm::dot(glm::cross(tn, tt), tb), 1.0f, 1.0e-5f);
            EXPECT_GT(glm::length(tn - n), 1.0e-3f);

            const Wind_sample still{.a0 = glm::vec2{0.0f}, .a1 = glm::vec2{0.0f}, .strength = 0.0f, .signals = glm::vec3{peak, peak, peak}};
            map_surface(s, s.p, still, response, turns);
            EXPECT_EQ(turn_frame(turns, n), n);
            EXPECT_EQ(turn_frame(turns, t), t);
            EXPECT_EQ(turn_frame(turns, b), b);
        }
    }
}
