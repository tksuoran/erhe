#pragma once

#include "erhe_math/aabb.hpp"

namespace erhe::scene {

// The level 0 motion of res/shaders/erhe_wind.glsl (doc/erhe/scene_renderer.md "Wind response"),
// passed to the shaders as ERHE_WIND_* defines: the tip deflection, as a share of the level 0 length.
inline constexpr float c_wind_max_tip_share     = 0.6f;   // the smooth saturation limit
inline constexpr float c_wind_level1_max_tip_share = 0.4f; // the level 1 limit, as a share of the branch length
// The lean and the sway saturate separately, to these shares of a level's limit; the shares sum to 1.
inline constexpr float c_wind_lean_share        = 0.6f;
inline constexpr float c_wind_sway_share        = 1.0f - c_wind_lean_share;
inline constexpr float c_wind_sway_gain         = 0.015f; // RMS turbulent sway per m/s of wind speed and per unit turbulence
inline constexpr float c_wind_lean_gain         = 0.01f;  // steady lean per (m/s)^2 of wind speed, both levels
// Sinusoids per level and axis; their amplitudes have a root mean square sum of 1.
inline constexpr int   c_wind_spectrum_sample_count = 4;
// The top of the Wind_config ranges: the largest wind the editor applies.
inline constexpr float c_wind_bound_speed       = 30.0f;
inline constexpr float c_wind_bound_turbulence  = 4.0f;
// The largest gust strength: the gust factor on the wind strength is at most 1 + this.
inline constexpr float c_wind_bound_gust_strength = 1.0f;

// Leaf flutter (doc/erhe/scene_renderer.md "Leaf flutter").
inline constexpr float c_wind_leaf_max_deflection = 1.0f;       // the deflection limit, a factor on leaf amplitude times x
inline constexpr float c_wind_leaf_max_angle      = 0.5235988f; // the torsion limit, radians (30 degrees)
inline constexpr float c_wind_leaf_torsion_gain   = 0.5f;       // torsion radians per metre of leaf amplitude per unit strength

// The c4 share c4 / (c2 + c4) of the tapered beam deflection u(x) = c2 x^2 + c4 x^4
// (Habel 2009, table 4.1), by the taper ratio of the branch.
inline constexpr float c_wind_c4_share_taper_0_05 = 0.772647f;
inline constexpr float c_wind_c4_share_taper_0_1  = 0.545333f;
inline constexpr float c_wind_c4_share_taper_0_2  = 0.256802f;
inline constexpr float c_wind_c4_share_taper_0_3  = 0.063116f;

// What the configured wind can reach, the input of the Wind_response bounds (doc/erhe/scene_renderer.md
// "Wind response"); the default is no wind. erhe::scene_renderer::get_wind_bound() derives it from Wind_parameters.
class Wind_bound
{
public:
    [[nodiscard]] auto operator==(const Wind_bound& other) const -> bool = default;

    float speed      {0.0f}; // mean wind speed (m/s)
    float turbulence {0.0f}; // factor on the turbulent sway
    float gust_factor{1.0f}; // the largest gust factor 1 + g
    float level0_peak{0.0f}; // the largest |value| of one axis's level 0 spectral sum: the sum of its amplitudes
    float level1_peak{0.0f}; // the same for level 1
    float leaf_peak  {0.0f}; // the same for one leaf signal
};

// The bound at c_wind_bound_speed, c_wind_bound_turbulence and c_wind_bound_gust_strength, for any spectrum of
// c_wind_spectrum_sample_count amplitudes with RMS 1 (a peak of sqrt(2 K) by Cauchy-Schwarz).
[[nodiscard]] auto get_wind_bound_limit() -> Wind_bound;

// How a mesh sways in the wind (doc/erhe/scene_renderer.md "Wind response"). Level 0 bends
// the whole mesh about its node +Y axis, level 1 each branch of the wind vertex stream about
// its own axis, and the leaf flutter deflects and twists each leaf vertex by its leaf coordinate.
// sqrt(1 + the largest row sum of |cosines| between the normalized node axes) of world_from_node: the most a vector's
// coordinates on those axes can exceed its length (Gershgorin), 1 for orthogonal axes.
[[nodiscard]] auto get_wind_axis_factor(const glm::mat4& world_from_node) -> float;

class Wind_response
{
public:
    [[nodiscard]] auto operator==(const Wind_response& other) const -> bool = default;

    // The largest tip deflection share the level 0 motion reaches under the wind bound.
    [[nodiscard]] auto get_max_tip_share(const Wind_bound& wind) const -> float;
    // The same for the level 1 motion of a branch, as a share of the branch length.
    [[nodiscard]] auto get_max_level1_tip_share(const Wind_bound& wind) const -> float;

    // The largest leaf deflection (node space) and torsion angle (radians) the flutter reaches under the wind bound.
    [[nodiscard]] auto get_max_leaf_deflection(const Wind_bound& wind) const -> float;
    [[nodiscard]] auto get_max_leaf_angle(const Wind_bound& wind) const -> float;

    // The largest distance a vertex inside node_aabb moves (node space) under the wind bound: the padding of
    // the mesh's render bounds (Mesh::get_render_aabb_world()). axis_factor bounds how far the node's sheared
    // axes stretch the wind and the amplitude (get_wind_axis_factor()), 1 for orthogonal axes.
    [[nodiscard]] auto get_node_padding(const erhe::math::Aabb& node_aabb, const Wind_bound& wind, float axis_factor) const -> float;

    float level0_length     {1.0f}; // node-space plant height
    float level0_flexibility{0.0f}; // factor on the tip deflection share
    float level0_c4_share   {c_wind_c4_share_taper_0_1};
    float level1_flexibility{0.0f};
    float level1_c4_share   {c_wind_c4_share_taper_0_1};
    float level1_length     {0.0f}; // node-space length of the longest branch; 0 for a mesh without branch data
    float leaf_amplitude    {0.0f}; // node-space leaf deflection (m) at leaf x = 1 and full saturation
    float level1_offset     {0.0f}; // largest distance of a branch vertex from its axis point (node space)
    float leaf_offset       {0.0f}; // largest distance of a leaf vertex (leaf x above 0) from its branch axis line
};

} // namespace erhe::scene
