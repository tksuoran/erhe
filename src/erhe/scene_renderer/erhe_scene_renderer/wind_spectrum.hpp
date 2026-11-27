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

// Writes the three levels' samples at mean_wind_speed into the spectrum fields of parameters.
void set_wind_spectra(Wind_parameters& parameters, float mean_wind_speed);

// The camera block's wind_time: x = the fraction of c_wind_time_period at time_s (in double), y = the period.
[[nodiscard]] auto make_wind_time(double time_s) -> glm::vec4;

} // namespace erhe::scene_renderer
