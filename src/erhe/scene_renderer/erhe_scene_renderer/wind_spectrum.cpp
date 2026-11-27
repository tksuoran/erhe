#include "erhe_scene_renderer/wind_spectrum.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"

#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::scene_renderer {

namespace {

static_assert(c_wind_sample_count == 4, "the camera block packs one level's samples into one vec4");
static_assert(c_wind_leaf_wave_count == c_wind_sample_count, "one leaf wave per leaf spectrum sample");
static_assert(c_wind_leaf_wave_count == c_wind_leaf_cross_cycles.size());
static_assert(c_wind_leaf_wave_count == c_wind_leaf_vertical_cycles.size());
static_assert(c_wind_gust_wave_count == c_wind_gust_shares.size());
static_assert(c_wind_gust_wave_count == c_wind_gust_angles_deg.size());
static_assert(c_wind_gust_wave_count == c_wind_gust_wavelength_ratios.size());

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
    const std::array<Wind_spectrum_samples, c_wind_branch_level_count> levels{
        sample_branch_spectrum(get_branch_resonance_hz(c_wind_level0_reference_length), c_wind_level0_damping_ratio, mean_wind_speed),
        sample_branch_spectrum(get_branch_resonance_hz(c_wind_level1_reference_length), c_wind_level1_damping_ratio, mean_wind_speed)
    };
    for (std::size_t level = 0; level < c_wind_branch_level_count; ++level) {
        parameters.wind_frequency_ratios[level] = to_vec4(levels[level].frequency_ratios);
        parameters.wind_amplitudes[level]       = to_vec4(levels[level].amplitudes);
    }
}

void set_wind_gusts(Wind_parameters& parameters, const glm::vec2 heading_xz, const float mean_wind_speed, const float gust_strength, const float gust_size_m)
{
    parameters.wind_gust_waves = {};
    if (!(gust_strength > 0.0f) || !(gust_size_m > 0.0f)) {
        return;
    }
    const float period = static_cast<float>(c_wind_time_period);
    for (std::size_t wave = 0; wave < c_wind_gust_wave_count; ++wave) {
        const float     angle      = glm::radians(c_wind_gust_angles_deg[wave]);
        const float     c          = std::cos(angle);
        const float     s          = std::sin(angle);
        const glm::vec2 direction  {(c * heading_xz.x) - (s * heading_xz.y), (s * heading_xz.x) + (c * heading_xz.y)};
        const glm::vec2 wave_vector = direction / (gust_size_m * c_wind_gust_wavelength_ratios[wave]);
        // A pattern moving at the wind velocity v has the frequency k . v (Hz), rounded to whole cycles per period.
        const float     frequency   = glm::dot(wave_vector, heading_xz * mean_wind_speed);
        parameters.wind_gust_waves[wave] = glm::vec4{wave_vector, std::round(frequency * period), gust_strength * c_wind_gust_shares[wave]};
    }
}

auto get_wind_gust_factor(const Wind_parameters& parameters, const glm::vec2 position_xz, const glm::vec4& wind_time) -> float
{
    float gust = 0.0f;
    for (const glm::vec4& wave : parameters.wind_gust_waves) {
        const float space = glm::dot(position_xz, glm::vec2{wave.x, wave.y});
        const float time  = wave.z * wind_time.x;
        const float turns = (space - std::floor(space)) - (time - std::floor(time));
        gust += wave.w * std::sin(6.2831853f * turns);
    }
    return 1.0f + gust;
}

void set_wind_leaf_waves(Wind_parameters& parameters, const glm::vec2 heading_xz, const float mean_wind_speed)
{
    parameters.wind_leaf_waves      = {};
    parameters.wind_leaf_amplitudes = glm::vec4{0.0f};
    if (!(mean_wind_speed > 0.0f)) {
        return;
    }
    const Wind_spectrum_samples samples   = sample_leaf_spectrum(mean_wind_speed);
    const float                 period    = static_cast<float>(c_wind_time_period);
    const float                 max_cycles = 1.0f / c_wind_leaf_min_wavelength;
    const glm::vec3             along     {heading_xz.x, 0.0f, heading_xz.y};
    const glm::vec3             across    {-heading_xz.y, 0.0f, heading_xz.x};
    for (std::size_t wave = 0; wave < c_wind_leaf_wave_count; ++wave) {
        const float frequency = samples.frequency_ratios[wave]; // Hz for the leaf level
        // Frozen turbulence: k . v = f along the wind, with fixed cross-wind and vertical components.
        glm::vec3   k         = ((frequency / mean_wind_speed) * along) + (c_wind_leaf_cross_cycles[wave] * across) + glm::vec3{0.0f, c_wind_leaf_vertical_cycles[wave], 0.0f};
        const float cycles    = glm::length(k);
        if (cycles > max_cycles) {
            k *= max_cycles / cycles; // the wavelength floor keeps the frequency
        }
        parameters.wind_leaf_waves[wave]      = glm::vec4{k, std::round(frequency * period)};
        parameters.wind_leaf_amplitudes[static_cast<glm::length_t>(wave)] = samples.amplitudes[wave];
    }
}

auto get_wind_leaf_signals(const Wind_parameters& parameters, const glm::vec3& world_position, const glm::vec4& wind_time) -> glm::vec3
{
    glm::vec3 signals{0.0f};
    for (std::size_t wave = 0; wave < c_wind_leaf_wave_count; ++wave) {
        const glm::vec4& k     = parameters.wind_leaf_waves[wave];
        const float      space = glm::dot(world_position, glm::vec3{k});
        const float      time  = k.w * wind_time.x;
        const float      turns = (space - std::floor(space)) - (time - std::floor(time));
        const float      a     = parameters.wind_leaf_amplitudes[static_cast<glm::length_t>(wave)];
        for (std::size_t signal = 0; signal < 3; ++signal) {
            signals[static_cast<glm::length_t>(signal)] += a * std::sin(6.2831853f * (turns + c_wind_leaf_signal_phases[signal][wave]));
        }
    }
    return signals;
}

auto get_wind_bound(const Wind_parameters& parameters) -> erhe::scene::Wind_bound
{
    // A sum of sinusoids is at most the sum of its amplitudes' magnitudes.
    const auto peak_of = [](const glm::vec4& amplitudes) -> float {
        return std::abs(amplitudes.x) + std::abs(amplitudes.y) + std::abs(amplitudes.z) + std::abs(amplitudes.w);
    };
    float gust = 0.0f;
    for (const glm::vec4& wave : parameters.wind_gust_waves) {
        gust += std::abs(wave.w);
    }
    return erhe::scene::Wind_bound{
        .speed       = glm::length(glm::vec3{parameters.wind}),
        .turbulence  = std::abs(parameters.wind.w),
        .gust_factor = 1.0f + gust,
        .level0_peak = peak_of(parameters.wind_amplitudes[0]),
        .level1_peak = peak_of(parameters.wind_amplitudes[1]),
        .leaf_peak   = peak_of(parameters.wind_leaf_amplitudes)
    };
}

auto make_wind_time(const double time_s) -> glm::vec4
{
    const double wrapped = time_s - (std::floor(time_s / c_wind_time_period) * c_wind_time_period);
    return glm::vec4{static_cast<float>(wrapped / c_wind_time_period), static_cast<float>(c_wind_time_period), 0.0f, 0.0f};
}

} // namespace erhe::scene_renderer
