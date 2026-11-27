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
// The largest wind the bounds account for: the top of the Wind_config UI ranges.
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

// How a mesh sways in the wind (doc/erhe/scene_renderer.md "Wind response"). Level 0 bends
// the whole mesh about its node +Y axis, level 1 each branch of the wind vertex stream about
// its own axis, and the leaf flutter deflects and twists each leaf vertex by its leaf coordinate.
class Wind_response
{
public:
    [[nodiscard]] auto operator==(const Wind_response& other) const -> bool = default;

    // The largest tip deflection share the level 0 motion reaches at c_wind_bound_speed,
    // c_wind_bound_turbulence and c_wind_bound_gust_strength.
    [[nodiscard]] auto get_max_tip_share() const -> float;
    // The same for the level 1 motion of a branch, as a share of the branch length.
    [[nodiscard]] auto get_max_level1_tip_share() const -> float;

    // The largest leaf deflection (node space) and torsion angle (radians) the flutter reaches at the bound wind.
    [[nodiscard]] auto get_max_leaf_deflection() const -> float;
    [[nodiscard]] auto get_max_leaf_angle() const -> float;

    // The largest distance a vertex inside node_aabb moves (node space): the bound that
    // pads the mesh's render bounds (Mesh::get_render_aabb_world()).
    [[nodiscard]] auto get_node_padding(const erhe::math::Aabb& node_aabb) const -> float;

    float level0_length     {1.0f}; // node-space plant height
    float level0_flexibility{0.0f}; // factor on the tip deflection share
    float level0_c4_share   {c_wind_c4_share_taper_0_1};
    float level1_flexibility{0.0f};
    float level1_c4_share   {c_wind_c4_share_taper_0_1};
    float level1_length     {0.0f}; // node-space length of the longest branch; 0 for a mesh without branch data
    float leaf_amplitude    {0.0f}; // node-space leaf deflection (m) at leaf x = 1 and full saturation
};

} // namespace erhe::scene
