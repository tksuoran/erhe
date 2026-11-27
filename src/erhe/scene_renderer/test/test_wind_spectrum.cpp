// The wind spectrum sampling and the wrapped wind time (doc/erhe/scene_renderer.md "Wind spectrum").

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>

namespace {

using erhe::scene_renderer::Wind_spectrum_samples;
using erhe::scene_renderer::c_wind_sample_count;

[[nodiscard]] auto mean_square(const Wind_spectrum_samples& samples) -> float
{
    float sum = 0.0f;
    for (const float amplitude : samples.amplitudes) {
        sum += 0.5f * amplitude * amplitude;
    }
    return sum;
}

[[nodiscard]] auto level0_spectrum(const float damping_ratio, const float speed) -> Wind_spectrum_samples
{
    const float resonance = erhe::scene_renderer::get_branch_resonance_hz(erhe::scene_renderer::c_wind_level0_reference_length);
    return erhe::scene_renderer::sample_branch_spectrum(resonance, damping_ratio, speed);
}

TEST(Wind_spectrum, low_damping_peaks_in_the_band_of_the_resonance)
{
    for (const float speed : {0.5f, 2.0f, 15.0f}) {
        const Wind_spectrum_samples samples = level0_spectrum(0.05f, speed);
        std::size_t peak = 0;
        for (std::size_t k = 1; k < c_wind_sample_count; ++k) {
            if (samples.amplitudes[k] > samples.amplitudes[peak]) {
                peak = k;
            }
        }
        // The resonance (ratio 1) lies between the neighbours of the peak sample.
        ASSERT_GT(peak, 0u);
        ASSERT_LT(peak, c_wind_sample_count - 1);
        EXPECT_LT(samples.frequency_ratios[peak - 1], 1.0f) << "speed " << speed;
        EXPECT_GT(samples.frequency_ratios[peak + 1], 1.0f) << "speed " << speed;
        EXPECT_NEAR(samples.frequency_ratios[peak], 1.0f, 0.1f) << "speed " << speed;
    }
}

TEST(Wind_spectrum, high_damping_falls_with_frequency)
{
    for (const float speed : {0.5f, 2.0f, 15.0f, 30.0f}) {
        const Wind_spectrum_samples samples = level0_spectrum(2.0f, speed);
        for (std::size_t k = 1; k < c_wind_sample_count; ++k) {
            EXPECT_LT(samples.amplitudes[k], samples.amplitudes[k - 1]) << "speed " << speed << " sample " << k;
        }
    }
}

TEST(Wind_spectrum, root_mean_square_is_one_and_ratios_in_range)
{
    for (const float speed : {0.0f, 2.0f, 15.0f, 30.0f}) {
        for (const float damping_ratio : {0.05f, erhe::scene_renderer::c_wind_level1_damping_ratio, erhe::scene_renderer::c_wind_level0_damping_ratio, 2.0f}) {
            const Wind_spectrum_samples samples = level0_spectrum(damping_ratio, speed);
            EXPECT_NEAR(mean_square(samples), 1.0f, 1.0e-5f);
            for (std::size_t k = 0; k < c_wind_sample_count; ++k) {
                EXPECT_GT(samples.frequency_ratios[k], 0.0f);
                EXPECT_LE(samples.frequency_ratios[k], 2.0f);
                EXPECT_GT(samples.amplitudes[k], 0.0f);
                if (k > 0) {
                    EXPECT_GT(samples.frequency_ratios[k], samples.frequency_ratios[k - 1]);
                }
            }
        }
        const Wind_spectrum_samples leaf = erhe::scene_renderer::sample_leaf_spectrum(speed);
        EXPECT_NEAR(mean_square(leaf), 1.0f, 1.0e-5f);
        EXPECT_GE(leaf.frequency_ratios.front(), erhe::scene_renderer::c_wind_leaf_min_frequency);
        EXPECT_LE(leaf.frequency_ratios.back(),  erhe::scene_renderer::c_wind_leaf_max_frequency);
    }
}

TEST(Wind_spectrum, higher_speed_shifts_weight_to_higher_frequencies)
{
    const auto high_over_low = [](const Wind_spectrum_samples& samples) -> float {
        return samples.amplitudes.back() / samples.amplitudes.front();
    };
    for (const float damping_ratio : {0.05f, erhe::scene_renderer::c_wind_level0_damping_ratio, 2.0f}) {
        EXPECT_GT(high_over_low(level0_spectrum(damping_ratio, 15.0f)), high_over_low(level0_spectrum(damping_ratio, 2.0f)));
    }
    EXPECT_GT(high_over_low(erhe::scene_renderer::sample_leaf_spectrum(15.0f)), high_over_low(erhe::scene_renderer::sample_leaf_spectrum(2.0f)));
}

TEST(Wind_spectrum, set_wind_spectra_fills_every_level)
{
    erhe::scene_renderer::Wind_parameters parameters{};
    erhe::scene_renderer::set_wind_spectra(parameters, 2.0f);
    for (std::size_t level = 0; level < erhe::scene_renderer::c_wind_level_count; ++level) {
        const glm::vec4 amplitudes = parameters.wind_amplitudes[level];
        EXPECT_NEAR(0.5f * glm::dot(amplitudes, amplitudes), 1.0f, 1.0e-5f) << "level " << level;
        EXPECT_GT(parameters.wind_frequency_ratios[level].x, 0.0f) << "level " << level;
    }
}

// Mirror of the sinusoid sum of erhe_wind_world_amplitude() in res/shaders/erhe_wind.glsl, x axis, phase 0.
[[nodiscard]] auto shader_sum(const Wind_spectrum_samples& samples, const float resonance, const glm::vec4& wind_time) -> float
{
    float sum = 0.0f;
    for (std::size_t k = 0; k < c_wind_sample_count; ++k) {
        const float frequency = samples.frequency_ratios[k] * resonance;
        const float cycles    = std::round(frequency * wind_time.y) * wind_time.x;
        sum += samples.amplitudes[k] * std::sin(6.2831853f * (cycles - std::floor(cycles)));
    }
    return sum;
}

// The same rounded-frequency sum at the unwrapped time, in double precision.
[[nodiscard]] auto reference_sum(const Wind_spectrum_samples& samples, const float resonance, const double time_s) -> double
{
    const double period = erhe::scene_renderer::c_wind_time_period;
    double sum = 0.0;
    for (std::size_t k = 0; k < c_wind_sample_count; ++k) {
        const float  frequency = samples.frequency_ratios[k] * resonance;
        const double cycles    = static_cast<double>(std::round(frequency * static_cast<float>(period))) * (time_s / period);
        sum += static_cast<double>(samples.amplitudes[k]) * std::sin(6.283185307179586 * (cycles - std::floor(cycles)));
    }
    return sum;
}

TEST(Wind_spectrum, wind_time_wraps_continuously)
{
    const double period = erhe::scene_renderer::c_wind_time_period;
    EXPECT_FLOAT_EQ(erhe::scene_renderer::make_wind_time((3.0 * period) + (0.5 * period)).x, 0.5f);
    EXPECT_FLOAT_EQ(erhe::scene_renderer::make_wind_time(0.25).y, static_cast<float>(period));

    // Default wind parameters (all zero) give zero cycles, not NaN.
    const Wind_spectrum_samples samples = level0_spectrum(erhe::scene_renderer::c_wind_level0_damping_ratio, 8.0f);
    const float resonance = erhe::scene_renderer::c_wind_level0_max_resonance_hz;
    EXPECT_EQ(shader_sum(samples, resonance, glm::vec4{0.0f}), 0.0f);

    // Just before and just after a wrap the wrapped sum matches the unwrapped one.
    for (const double wrap : {period, 7.0 * period, 1000.0 * period}) {
        for (const double offset : {-1.0e-3, -1.0e-4, 0.0, 1.0e-4, 1.0e-3}) {
            const double time_s = wrap + offset;
            const float  wrapped = shader_sum(samples, resonance, erhe::scene_renderer::make_wind_time(time_s));
            EXPECT_NEAR(static_cast<double>(wrapped), reference_sum(samples, resonance, time_s), 0.02) << "time " << time_s;
        }
    }
}

} // anonymous namespace
