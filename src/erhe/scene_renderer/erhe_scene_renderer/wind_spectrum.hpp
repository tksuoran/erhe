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

// The gust field of doc/erhe/scene_renderer.md "Gusts" (Habel 2009, 2.3.2): plane waves around the heading.
// Wavelength of each wave over the gust size, incommensurate ratios.
inline constexpr std::array<float, 3> c_wind_gust_wavelength_ratios{1.0f, 0.7549f, 1.3247f};
// Angle (degrees) of each wave's travel direction from the wind heading.
inline constexpr std::array<float, 3> c_wind_gust_angles_deg       {0.0f, 25.0f, -25.0f};
// The gust size range (m), the hard range of the editor's Wind_config::gust_size.
inline constexpr float c_wind_gust_min_size = 1.0f;
inline constexpr float c_wind_gust_max_size = 200.0f;
// Share of each wave in the gust strength; the shares sum to 1, so |g| <= 1.
inline constexpr std::array<float, 3> c_wind_gust_shares           {0.5f, 0.25f, 0.25f};

// Writes the gust waves for the unit xz heading, the mean speed (m/s), the strength (0 - 1) and the gust size (m)
// into parameters.wind_gust_waves; each wave travels downwind at the speed, at whole cycles per c_wind_time_period.
void set_wind_gusts(Wind_parameters& parameters, glm::vec2 heading_xz, float mean_wind_speed, float gust_strength, float gust_size_m);

// Mirror of erhe_wind_gust_factor() in res/shaders/erhe_wind.glsl: 1 + the gust field at world xz and wind_time.
[[nodiscard]] auto get_wind_gust_factor(const Wind_parameters& parameters, glm::vec2 position_xz, const glm::vec4& wind_time) -> float;

// The leaf turbulence field of doc/erhe/scene_renderer.md "Leaf flutter" (Habel 2009, 4.7.2): plane waves at the
// leaf spectrum's frequencies, frozen turbulence carried downwind.
// The shortest wavelength (m), so the vertices of one leaf move nearly together (thesis: 4 times the largest leaf).
inline constexpr float c_wind_leaf_min_wavelength = 1.0f;
// Each wave's fixed cross-wind and vertical wave vector components (cycles per metre).
inline constexpr std::array<float, 4> c_wind_leaf_cross_cycles   { 0.31f, -0.23f,  0.37f, -0.17f};
inline constexpr std::array<float, 4> c_wind_leaf_vertical_cycles{ 0.19f,  0.29f, -0.27f, -0.41f};
// The fixed phase (turns) per signal (two deflections, the torsion) and per wave: decorrelated signals.
inline constexpr std::array<std::array<float, 4>, 3> c_wind_leaf_signal_phases{{
    {0.00f, 0.17f, 0.53f, 0.71f},
    {0.25f, 0.61f, 0.83f, 0.37f},
    {0.47f, 0.09f, 0.29f, 0.91f}
}};

// Writes the leaf waves for the unit xz heading and the mean speed (m/s) into parameters.wind_leaf_waves and
// wind_leaf_amplitudes; zero for a speed of 0.
void set_wind_leaf_waves(Wind_parameters& parameters, glm::vec2 heading_xz, float mean_wind_speed);

// Mirror of erhe_wind_leaf_signals() in res/shaders/erhe_wind.glsl: the three leaf signals at a world position.
[[nodiscard]] auto get_wind_leaf_signals(const Wind_parameters& parameters, const glm::vec3& world_position, const glm::vec4& wind_time) -> glm::vec3;

// What the wind of parameters can reach, the input of the render bounds (erhe::scene::Wind_response::get_node_padding()):
// its speed and turbulence, the largest gust factor and each level's spectral peak.
[[nodiscard]] auto get_wind_bound(const Wind_parameters& parameters) -> erhe::scene::Wind_bound;

// The camera block's wind_time: x = the fraction of c_wind_time_period at time_s (in double), y = the period.
[[nodiscard]] auto make_wind_time(double time_s) -> glm::vec4;

} // namespace erhe::scene_renderer
