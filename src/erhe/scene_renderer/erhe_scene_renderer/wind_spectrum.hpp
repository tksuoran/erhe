#pragma once

#include "erhe_primitive/wind_vertex_encoding.hpp"
#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

namespace erhe::scene_renderer {

class Wind_parameters;

// The wind spectrum sampling of doc/erhe/scene_renderer.md "Wind spectrum" (Habel 2009, 4.5).
inline constexpr std::size_t c_wind_sample_count = static_cast<std::size_t>(erhe::scene::c_wind_spectrum_sample_count);

// The levels' representative branches: resonance from the reference length (thesis 4.20) and damping ratio.
inline constexpr float  c_wind_level0_reference_length = 4.0f;  // m, a trunk
inline constexpr float  c_wind_level0_damping_ratio    = 0.9f;  // close to critical
inline constexpr float  c_wind_level1_reference_length = 1.0f;  // m, a limb
inline constexpr float  c_wind_level1_damping_ratio    = 0.4f;  // underdamped
inline constexpr float  c_wind_leaf_min_frequency      = 0.5f;  // Hz
inline constexpr float  c_wind_leaf_max_frequency      = 8.0f;  // Hz
// Below this mean wind speed (m/s) the spectrum keeps the shape it has at this speed.
inline constexpr float  c_wind_spectrum_min_speed      = 0.1f;
// The highest level 0 resonance (Hz): the ceiling of both levels.
inline constexpr float  c_wind_level0_max_resonance_hz = erhe::primitive::c_wind_max_branch_resonance;
// The period the wind time wraps at (s); the shader rounds frequencies to whole cycles per period.
inline constexpr double c_wind_time_period             = 1024.0;

// K sinusoids of one level: frequency over the level's resonance (in Hz for the leaf level) and amplitude.
class Wind_spectrum_samples
{
public:
    std::array<float, c_wind_sample_count> frequency_ratios{};
    std::array<float, c_wind_sample_count> amplitudes{};
};

// The resonance frequency (Hz) of a leafy branch of length_m metres: 2.55 L^-0.59 (thesis 4.20).
[[nodiscard]] auto get_branch_resonance_hz(float length_m) -> float;

// The wind power spectrum vm / (1 + f / vm)^(5/3) (thesis 4.15) at frequency_hz for mean speed vm.
[[nodiscard]] auto get_wind_power(float frequency_hz, float mean_wind_speed) -> float;

// A branch level: the wind spectrum through a damped oscillator (resonance_hz, damping_ratio) over (0, 2 fh].
[[nodiscard]] auto sample_branch_spectrum(float resonance_hz, float damping_ratio, float mean_wind_speed) -> Wind_spectrum_samples;

// The leaf level: the wind spectrum alone over [c_wind_leaf_min_frequency, c_wind_leaf_max_frequency].
[[nodiscard]] auto sample_leaf_spectrum(float mean_wind_speed) -> Wind_spectrum_samples;

// Writes the two branch levels' samples at mean_wind_speed into the spectrum fields of parameters.
void set_wind_spectra(Wind_parameters& parameters, float mean_wind_speed);

// The gust field of doc/erhe/scene_renderer.md "Gusts" (Habel 2009, 2.3.2): fixed plane waves carried by the wind.
// Wavelength of each wave over the gust size, incommensurate ratios.
inline constexpr std::array<float, 3> c_wind_gust_wavelength_ratios{1.0f, 0.7549f, 1.3247f};
// World direction (degrees from +X toward +Z) of each wave vector, spread over the plane.
inline constexpr std::array<float, 3> c_wind_gust_angles_deg       {0.0f, 60.0f, 120.0f};
// The gust size range (m), the hard range of the editor's Wind_config::gust_size.
inline constexpr float c_wind_gust_min_size = 1.0f;
inline constexpr float c_wind_gust_max_size = 200.0f;
// Share of each wave in the gust strength; the shares sum to 1, so |g| <= 1.
inline constexpr std::array<float, 3> c_wind_gust_shares           {1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f};

// Writes the gust wave vectors and amplitudes for the strength (0 - 1) and the gust size (m) into
// parameters.wind_gust_waves, leaving their phases (z) zero; independent of the wind speed and heading.
void set_wind_gusts(Wind_parameters& parameters, float gust_strength, float gust_size_m);

// Mirror of erhe_wind_gust_factor() in res/shaders/erhe_wind.glsl: 1 + the gust field at world xz.
[[nodiscard]] auto get_wind_gust_factor(const Wind_parameters& parameters, glm::vec2 position_xz) -> float;

// The leaf turbulence field of doc/erhe/scene_renderer.md "Leaf flutter" (Habel 2009, 4.7.2): fixed plane waves
// carried by the wind (frozen turbulence); a wave's frequency is k0 . v.
// The shortest wavelength (m), so the vertices of one leaf move nearly together (thesis: 4 times the largest leaf).
inline constexpr float c_wind_leaf_min_wavelength = 1.0f;
// Each wave's fixed world wave vector (cycles per metre): wavelengths 1, 1.6, 2.5 and 4 m, headings 10, 55, 100, 145 deg.
inline constexpr std::array<std::array<float, 3>, 4> c_wind_leaf_wave_vectors{{
    { 0.9228f,  0.3500f,  0.1627f},
    { 0.3201f, -0.2813f,  0.4572f},
    {-0.0663f,  0.1200f,  0.3758f},
    {-0.1877f, -0.1000f,  0.1314f}
}};
// The fixed phase (turns) per signal (two deflections, the torsion) and per wave: decorrelated signals.
inline constexpr std::array<std::array<float, 4>, 3> c_wind_leaf_signal_phases{{
    {0.00f, 0.17f, 0.53f, 0.71f},
    {0.25f, 0.61f, 0.83f, 0.37f},
    {0.47f, 0.09f, 0.29f, 0.91f}
}};

// The leaf amplitude weight of a wave at frequency_hz (before normalization): sqrt(Pw(f) f), rolled off above
// c_wind_leaf_max_frequency; zero at f = 0.
[[nodiscard]] auto get_leaf_wave_weight(float frequency_hz, float mean_wind_speed) -> float;

// Writes the leaf wave vectors into parameters.wind_leaf_waves (phases w zero) and the amplitudes, from the leaf
// spectrum at each wave's frequency |k0 . v| for the unit xz heading and the mean speed (m/s), normalized to
// RMS 1, into wind_leaf_amplitudes; zero for a speed of 0.
void set_wind_leaf_waves(Wind_parameters& parameters, glm::vec2 heading_xz, float mean_wind_speed);

// Mirror of erhe_wind_leaf_signals() in res/shaders/erhe_wind.glsl: the three leaf signals at a world position.
[[nodiscard]] auto get_wind_leaf_signals(const Wind_parameters& parameters, const glm::vec3& world_position) -> glm::vec3;

// The accumulated advection of the gust and leaf patterns: per wave k0 . D, D the time integral of the wind
// velocity, in turns wrapped to [0, 1), kept in double so a long run keeps full precision.
class Wind_advection
{
public:
    std::array<double, 3> gust_phases{};
    std::array<double, 4> leaf_phases{};
};

// Advances every phase by k0 . v * dt_s, v the wind velocity of parameters; dt_s = 0 leaves them unchanged.
void advance_wind_advection(Wind_advection& advection, const Wind_parameters& parameters, double dt_s);

// Writes the phases of advection into the gust waves' z and the leaf waves' w of parameters.
void set_wind_advection_phases(Wind_parameters& parameters, const Wind_advection& advection);

// What the wind of parameters can reach, the input of the render bounds (erhe::scene::Wind_response::get_node_padding()):
// its speed and turbulence, the largest gust factor and each level's spectral peak.
[[nodiscard]] auto get_wind_bound(const Wind_parameters& parameters) -> erhe::scene::Wind_bound;

// The camera block's wind_time: x = the fraction of c_wind_time_period at time_s (in double), y = the period.
[[nodiscard]] auto make_wind_time(double time_s) -> glm::vec4;

} // namespace erhe::scene_renderer
