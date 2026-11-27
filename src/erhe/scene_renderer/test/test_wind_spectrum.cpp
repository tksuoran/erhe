// The wind spectrum sampling and the wrapped wind time (doc/erhe/scene_renderer.md "Wind spectrum").

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"

#include <gtest/gtest.h>

#include <glm/trigonometric.hpp>

#include <algorithm>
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

// The gust waves of doc/erhe/scene_renderer.md "Gusts".
[[nodiscard]] auto make_gusts(const float heading_deg, const float speed, const float strength, const float size) -> erhe::scene_renderer::Wind_parameters
{
    erhe::scene_renderer::Wind_parameters parameters{};
    const float heading = glm::radians(heading_deg);
    erhe::scene_renderer::set_wind_gusts(parameters, glm::vec2{std::cos(heading), std::sin(heading)}, speed, strength, size);
    return parameters;
}

// The gust field at the unwrapped time, in double precision.
[[nodiscard]] auto reference_gust(const erhe::scene_renderer::Wind_parameters& parameters, const glm::vec2 position, const double time_s) -> double
{
    const double period = erhe::scene_renderer::c_wind_time_period;
    double gust = 0.0;
    for (const glm::vec4& wave : parameters.wind_gust_waves) {
        const double turns = (static_cast<double>(position.x) * wave.x) + (static_cast<double>(position.y) * wave.y) - (static_cast<double>(wave.z) * (time_s / period));
        gust += static_cast<double>(wave.w) * std::sin(6.283185307179586 * turns);
    }
    return gust;
}

TEST(Wind_gusts, field_is_within_one)
{
    for (const float heading_deg : {0.0f, 37.0f, 180.0f, 290.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_gusts(heading_deg, 12.0f, 1.0f, 8.0f);
        float largest = 0.0f;
        for (int i = -40; i <= 40; ++i) {
            for (int j = -40; j <= 40; ++j) {
                for (const double time_s : {0.0, 0.37, 5.1, 300.0}) {
                    const glm::vec2 position{1.3f * static_cast<float>(i), 1.3f * static_cast<float>(j)};
                    const float     g = erhe::scene_renderer::get_wind_gust_factor(parameters, position, erhe::scene_renderer::make_wind_time(time_s)) - 1.0f;
                    largest = std::max(largest, std::abs(g));
                }
            }
        }
        EXPECT_LE(largest, 1.0f + 1.0e-5f) << "heading " << heading_deg;
        EXPECT_GT(largest, 0.5f) << "heading " << heading_deg;
    }
}

TEST(Wind_gusts, zero_strength_is_factor_one)
{
    const erhe::scene_renderer::Wind_parameters parameters = make_gusts(30.0f, 12.0f, 0.0f, 8.0f);
    const erhe::scene_renderer::Wind_parameters still{};
    EXPECT_EQ(parameters.wind_gust_waves, still.wind_gust_waves);
    for (const float x : {-3.0f, 0.0f, 17.5f}) {
        EXPECT_EQ(erhe::scene_renderer::get_wind_gust_factor(parameters, glm::vec2{x, 2.0f * x}, erhe::scene_renderer::make_wind_time(12.3)), 1.0f);
    }
}

TEST(Wind_gusts, field_is_continuous_across_the_wrap)
{
    const double period = erhe::scene_renderer::c_wind_time_period;
    const erhe::scene_renderer::Wind_parameters parameters = make_gusts(20.0f, 30.0f, 1.0f, 1.0f);
    for (const glm::vec4& wave : parameters.wind_gust_waves) {
        EXPECT_EQ(wave.z, std::round(wave.z)) << "whole cycles per period";
    }
    for (const double wrap : {period, 7.0 * period, 1000.0 * period}) {
        for (const double offset : {-1.0e-3, -1.0e-4, 0.0, 1.0e-4, 1.0e-3}) {
            const double    time_s   = wrap + offset;
            const glm::vec2 position{3.7f, -11.2f};
            const float     wrapped  = erhe::scene_renderer::get_wind_gust_factor(parameters, position, erhe::scene_renderer::make_wind_time(time_s)) - 1.0f;
            EXPECT_NEAR(static_cast<double>(wrapped), reference_gust(parameters, position, time_s), 0.02) << "time " << time_s;
        }
    }
}

// The field moves downwind at the speed: g(x, t) = g(x - v dt, t - dt) up to the rounding of each frequency to
// whole cycles per period (at most 0.5 / 1024 Hz, so 2 pi * 0.5 * dt / 1024 per unit amplitude: 0.006 for dt 2 s).
TEST(Wind_gusts, field_moves_downwind)
{
    const float speed = 6.0f;
    const float dt    = 2.0f;
    for (const float heading_deg : {0.0f, 180.0f, 63.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_gusts(heading_deg, speed, 1.0f, 8.0f);
        const float     heading = glm::radians(heading_deg);
        const glm::vec2 step    = (speed * dt) * glm::vec2{std::cos(heading), std::sin(heading)};
        const glm::vec4 t1      = erhe::scene_renderer::make_wind_time(10.0);
        const glm::vec4 t0      = erhe::scene_renderer::make_wind_time(10.0 - static_cast<double>(dt));
        float downwind = 0.0f;
        float upwind   = 0.0f;
        float still    = 0.0f;
        for (int i = -20; i <= 20; ++i) {
            for (int j = -20; j <= 20; ++j) {
                const glm::vec2 x{0.9f * static_cast<float>(i), 0.9f * static_cast<float>(j)};
                const float     g = erhe::scene_renderer::get_wind_gust_factor(parameters, x, t1);
                downwind = std::max(downwind, std::abs(g - erhe::scene_renderer::get_wind_gust_factor(parameters, x - step, t0)));
                upwind   = std::max(upwind,   std::abs(g - erhe::scene_renderer::get_wind_gust_factor(parameters, x + step, t0)));
                still    = std::max(still,    std::abs(g - erhe::scene_renderer::get_wind_gust_factor(parameters, x, t0)));
            }
        }
        EXPECT_LE(downwind, 0.01f) << "heading " << heading_deg;
        EXPECT_GT(upwind, 0.5f) << "heading " << heading_deg;
        EXPECT_GT(still, 0.5f) << "heading " << heading_deg;
    }
}

} // anonymous namespace
