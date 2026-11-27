#include "erhe_scene_renderer/wind_spectrum.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"

#include <algorithm>
#include <cmath>

namespace erhe::scene_renderer {

namespace {

static_assert(c_wind_sample_count == 4, "the camera block packs one level's samples into one vec4");

// Each sample's position inside its band, as a fraction of the band's logarithmic width: irrational-looking,
// so the frequency ratios are incommensurate (thesis 4.5.3).
constexpr std::array<float, c_wind_sample_count> c_band_positions{0.5858f, 0.4495f, 0.4142f, 0.5352f};

// Logarithmic bands tiling [low, high]; amplitude_at(f) is the amplitude spectrum, normalized to RMS 1.
template <typename Amplitude_function>
auto sample_bands(const float low, const float high, const float reference, Amplitude_function amplitude_at) -> Wind_spectrum_samples
{
    Wind_spectrum_samples samples{};
    const float band_ratio = std::pow(high / low, 1.0f / static_cast<float>(c_wind_sample_count));
    float       band_low   = low;
    float       power      = 0.0f;
    for (std::size_t k = 0; k < c_wind_sample_count; ++k) {
        const float band_high = band_low * band_ratio;
        const float frequency = band_low * std::pow(band_ratio, c_band_positions[k]);
        const float amplitude = amplitude_at(frequency) * std::sqrt(band_high - band_low);
        samples.frequency_ratios[k] = frequency / reference;
        samples.amplitudes[k]       = amplitude;
        power += 0.5f * amplitude * amplitude;
        band_low = band_high;
    }
    if (power > 0.0f) {
        const float scale = 1.0f / std::sqrt(power);
        for (float& amplitude : samples.amplitudes) {
            amplitude *= scale;
        }
    }
    return samples;
}

[[nodiscard]] auto to_vec4(const std::array<float, c_wind_sample_count>& values) -> glm::vec4
{
    return glm::vec4{values[0], values[1], values[2], values[3]};
}

} // anonymous namespace

auto get_branch_resonance_hz(const float length_m) -> float
{
    return 2.55f * std::pow(length_m, -0.59f);
}

auto get_wind_power(const float frequency_hz, const float mean_wind_speed) -> float
{
    const float speed = std::max(mean_wind_speed, c_wind_spectrum_min_speed);
    return speed / std::pow(1.0f + (frequency_hz / speed), 5.0f / 3.0f);
}

auto sample_branch_spectrum(const float resonance_hz, const float damping_ratio, const float mean_wind_speed) -> Wind_spectrum_samples
{
    // gamma = 2 zeta fh: the response 1 / sqrt((fh^2 - f^2)^2 + (gamma f)^2) is critically damped at zeta = 1.
    const float gamma = 2.0f * damping_ratio * resonance_hz;
    const float fh2   = resonance_hz * resonance_hz;
    // fh sits inside the third band: band edges at 2 fh r^-j, r = 2^(2/3), so the range is [0.315 fh, 2 fh].
    const float high  = 2.0f * resonance_hz;
    const float low   = high / std::pow(2.0f, (2.0f / 3.0f) * static_cast<float>(c_wind_sample_count));
    return sample_bands(low, high, resonance_hz, [&](const float f) -> float {
        const float detuning = fh2 - (f * f);
        const float damping  = gamma * f;
        return std::sqrt(get_wind_power(f, mean_wind_speed)) / std::sqrt((detuning * detuning) + (damping * damping));
    });
}

auto sample_leaf_spectrum(const float mean_wind_speed) -> Wind_spectrum_samples
{
    return sample_bands(c_wind_leaf_min_frequency, c_wind_leaf_max_frequency, 1.0f, [&](const float f) -> float {
        return std::sqrt(get_wind_power(f, mean_wind_speed));
    });
}

void set_wind_spectra(Wind_parameters& parameters, const float mean_wind_speed)
{
    const std::array<Wind_spectrum_samples, c_wind_level_count> levels{
        sample_branch_spectrum(get_branch_resonance_hz(c_wind_level0_reference_length), c_wind_level0_damping_ratio, mean_wind_speed),
        sample_branch_spectrum(get_branch_resonance_hz(c_wind_level1_reference_length), c_wind_level1_damping_ratio, mean_wind_speed),
        sample_leaf_spectrum(mean_wind_speed)
    };
    for (std::size_t level = 0; level < c_wind_level_count; ++level) {
        parameters.wind_frequency_ratios[level] = to_vec4(levels[level].frequency_ratios);
        parameters.wind_amplitudes[level]       = to_vec4(levels[level].amplitudes);
    }
}

auto make_wind_time(const double time_s) -> glm::vec4
{
    const double wrapped = time_s - (std::floor(time_s / c_wind_time_period) * c_wind_time_period);
    return glm::vec4{static_cast<float>(wrapped / c_wind_time_period), static_cast<float>(c_wind_time_period), 0.0f, 0.0f};
}

} // namespace erhe::scene_renderer
