// The wind spectrum sampling and the wrapped wind time (doc/erhe/scene_renderer.md "Wind spectrum").

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"

#include <gtest/gtest.h>

#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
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
    for (std::size_t level = 0; level < erhe::scene_renderer::c_wind_branch_level_count; ++level) {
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

// The gust waves of doc/erhe/scene_renderer.md "Gusts", with the wind velocity of the heading and speed.
[[nodiscard]] auto make_gusts(const float heading_deg, const float speed, const float strength, const float size) -> erhe::scene_renderer::Wind_parameters
{
    erhe::scene_renderer::Wind_parameters parameters{};
    const float heading = glm::radians(heading_deg);
    parameters.wind = glm::vec4{std::cos(heading) * speed, 0.0f, std::sin(heading) * speed, 1.0f};
    erhe::scene_renderer::set_wind_gusts(parameters, strength, size);
    return parameters;
}

// parameters with the phases of advection after dt_s seconds of its wind.
[[nodiscard]] auto advected(erhe::scene_renderer::Wind_parameters parameters, erhe::scene_renderer::Wind_advection& advection, const double dt_s) -> erhe::scene_renderer::Wind_parameters
{
    erhe::scene_renderer::advance_wind_advection(advection, parameters, dt_s);
    erhe::scene_renderer::set_wind_advection_phases(parameters, advection);
    return parameters;
}

TEST(Wind_gusts, field_is_within_one)
{
    for (const float heading_deg : {0.0f, 37.0f, 180.0f, 290.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_gusts(heading_deg, 12.0f, 1.0f, 8.0f);
        erhe::scene_renderer::Wind_advection advection{};
        float largest = 0.0f;
        for (const double dt_s : {0.0, 0.37, 5.1, 300.0}) {
            const erhe::scene_renderer::Wind_parameters moved = advected(parameters, advection, dt_s);
            for (int i = -40; i <= 40; ++i) {
                for (int j = -40; j <= 40; ++j) {
                    const glm::vec2 position{1.3f * static_cast<float>(i), 1.3f * static_cast<float>(j)};
                    const float     g = erhe::scene_renderer::get_wind_gust_factor(moved, position) - 1.0f;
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
    erhe::scene_renderer::Wind_advection advection{};
    const erhe::scene_renderer::Wind_parameters moved = advected(parameters, advection, 12.3);
    for (const double phase : advection.gust_phases) {
        EXPECT_EQ(phase, 0.0) << "zero waves do not advance";
    }
    for (const float x : {-3.0f, 0.0f, 17.5f}) {
        EXPECT_EQ(erhe::scene_renderer::get_wind_gust_factor(moved, glm::vec2{x, 2.0f * x}), 1.0f);
    }
}

// The wave vectors are fixed in the world: the speed and the heading do not change them.
TEST(Wind_gusts, wave_vectors_are_independent_of_the_wind)
{
    const erhe::scene_renderer::Wind_parameters a = make_gusts(0.0f, 5.0f, 1.0f, 12.0f);
    const erhe::scene_renderer::Wind_parameters b = make_gusts(77.0f, 23.0f, 1.0f, 12.0f);
    EXPECT_EQ(a.wind_gust_waves, b.wind_gust_waves);
}

// The field moves downwind at the speed: g(x, t) = g(x - v dt, t - dt), exact up to float precision.
TEST(Wind_gusts, field_moves_downwind)
{
    const float speed = 6.0f;
    const float dt    = 1.7f;
    for (const float heading_deg : {0.0f, 180.0f, 63.0f, 90.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_gusts(heading_deg, speed, 1.0f, 8.0f);
        erhe::scene_renderer::Wind_advection advection{};
        const erhe::scene_renderer::Wind_parameters p0 = advected(parameters, advection, 8.0);
        const erhe::scene_renderer::Wind_parameters p1 = advected(parameters, advection, static_cast<double>(dt));
        const float     heading = glm::radians(heading_deg);
        const glm::vec2 step    = (speed * dt) * glm::vec2{std::cos(heading), std::sin(heading)};
        float downwind = 0.0f;
        float upwind   = 0.0f;
        float still    = 0.0f;
        for (int i = -20; i <= 20; ++i) {
            for (int j = -20; j <= 20; ++j) {
                const glm::vec2 x{0.9f * static_cast<float>(i), 0.9f * static_cast<float>(j)};
                const float     g = erhe::scene_renderer::get_wind_gust_factor(p1, x);
                downwind = std::max(downwind, std::abs(g - erhe::scene_renderer::get_wind_gust_factor(p0, x - step)));
                upwind   = std::max(upwind,   std::abs(g - erhe::scene_renderer::get_wind_gust_factor(p0, x + step)));
                still    = std::max(still,    std::abs(g - erhe::scene_renderer::get_wind_gust_factor(p0, x)));
            }
        }
        EXPECT_LE(downwind, 1.0e-4f) << "heading " << heading_deg;
        EXPECT_GT(upwind, 0.5f) << "heading " << heading_deg;
        EXPECT_GT(still, 0.5f) << "heading " << heading_deg;
    }
}

// The leaf waves of doc/erhe/scene_renderer.md "Leaf flutter", with the wind velocity of the heading and speed.
[[nodiscard]] auto make_leaf_waves(const float heading_deg, const float speed, const float turbulence = 1.0f) -> erhe::scene_renderer::Wind_parameters
{
    erhe::scene_renderer::Wind_parameters parameters{};
    const float heading = glm::radians(heading_deg);
    parameters.wind = glm::vec4{std::cos(heading) * speed, 0.0f, std::sin(heading) * speed, turbulence};
    erhe::scene_renderer::set_wind_leaf_waves(parameters, glm::vec2{std::cos(heading), std::sin(heading)}, speed);
    return parameters;
}

// Each wave is a fixed world wave vector; its amplitude is the leaf spectrum weight at its frequency |k0 . v|,
// normalized to RMS 1.
TEST(Wind_leaf_waves, amplitudes_are_the_leaf_spectrum_at_each_frequency)
{
    for (const float speed : {0.5f, 5.0f, 12.0f, 30.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_leaf_waves(20.0f, speed);
        const glm::vec3 velocity{parameters.wind};
        float power  = 0.0f;
        float scale  = 0.0f;
        for (std::size_t k = 0; k < erhe::scene_renderer::c_wind_leaf_wave_count; ++k) {
            const glm::vec4&            wave = parameters.wind_leaf_waves[k];
            const std::array<float, 3>& k0   = erhe::scene_renderer::c_wind_leaf_wave_vectors[k];
            EXPECT_EQ(glm::vec3{wave}, (glm::vec3{k0[0], k0[1], k0[2]})) << "wave " << k;
            EXPECT_LE(glm::length(glm::vec3{wave}), (1.0f / erhe::scene_renderer::c_wind_leaf_min_wavelength) * (1.0f + 1.0e-3f)) << "wave " << k;
            const float a      = parameters.wind_leaf_amplitudes[static_cast<glm::length_t>(k)];
            const float weight = erhe::scene_renderer::get_leaf_wave_weight(std::abs(glm::dot(glm::vec3{wave}, velocity)), speed);
            if (k == 0) {
                scale = a / weight;
            }
            EXPECT_NEAR(a, scale * weight, 1.0e-5f) << "speed " << speed << " wave " << k;
            power += 0.5f * a * a;
        }
        EXPECT_NEAR(power, 1.0f, 1.0e-5f) << "speed " << speed;
    }
}

// For every heading at least two waves travel with at least 0.7 of their horizontal wave vector along the wind.
TEST(Wind_leaf_waves, two_waves_travel_for_every_heading)
{
    for (int tenth = 0; tenth < 3600; ++tenth) {
        const float     heading = glm::radians(0.1f * static_cast<float>(tenth));
        const glm::vec2 h{std::cos(heading), std::sin(heading)};
        int travelling = 0;
        for (const std::array<float, 3>& k0 : erhe::scene_renderer::c_wind_leaf_wave_vectors) {
            const glm::vec2 horizontal{k0[0], k0[2]};
            if (std::abs(glm::dot(horizontal, h)) >= 0.7f * glm::length(horizontal)) {
                ++travelling;
            }
        }
        EXPECT_GE(travelling, 2) << "heading " << (0.1f * static_cast<float>(tenth));
    }
}

TEST(Wind_leaf_waves, zero_speed_is_no_field)
{
    const erhe::scene_renderer::Wind_parameters parameters = make_leaf_waves(30.0f, 0.0f);
    const erhe::scene_renderer::Wind_parameters still{};
    EXPECT_EQ(parameters.wind_leaf_waves, still.wind_leaf_waves);
    EXPECT_EQ(parameters.wind_leaf_amplitudes, still.wind_leaf_amplitudes);
    const glm::vec3 signals = erhe::scene_renderer::get_wind_leaf_signals(parameters, glm::vec3{3.0f, 1.0f, -2.0f});
    EXPECT_EQ(signals, glm::vec3{0.0f});
}

// Frozen turbulence: s(x, t) = s(x - v dt, t - dt), exact up to float precision; the three signals are decorrelated.
TEST(Wind_leaf_waves, field_moves_downwind)
{
    const float speed = 12.0f;
    const float dt    = 0.5f;
    for (const float heading_deg : {0.0f, 180.0f, 63.0f}) {
        const erhe::scene_renderer::Wind_parameters parameters = make_leaf_waves(heading_deg, speed);
        erhe::scene_renderer::Wind_advection advection{};
        const erhe::scene_renderer::Wind_parameters p0 = advected(parameters, advection, 9.5);
        const erhe::scene_renderer::Wind_parameters p1 = advected(parameters, advection, static_cast<double>(dt));
        const float     heading = glm::radians(heading_deg);
        const glm::vec3 step    = (speed * dt) * glm::vec3{std::cos(heading), 0.0f, std::sin(heading)};
        float downwind = 0.0f;
        float upwind   = 0.0f;
        float still    = 0.0f;
        float across   = 0.0f;
        for (int i = -10; i <= 10; ++i) {
            for (int j = -10; j <= 10; ++j) {
                const glm::vec3 x{0.37f * static_cast<float>(i), 0.5f, 0.41f * static_cast<float>(j)};
                const glm::vec3 s = erhe::scene_renderer::get_wind_leaf_signals(p1, x);
                downwind = std::max(downwind, glm::length(s - erhe::scene_renderer::get_wind_leaf_signals(p0, x - step)));
                upwind   = std::max(upwind,   glm::length(s - erhe::scene_renderer::get_wind_leaf_signals(p0, x + step)));
                still    = std::max(still,    glm::length(s - erhe::scene_renderer::get_wind_leaf_signals(p0, x)));
                across   = std::max(across,   std::abs(s.x - s.z));
            }
        }
        EXPECT_LE(downwind, 1.0e-4f) << "heading " << heading_deg;
        EXPECT_GT(upwind, 0.5f) << "heading " << heading_deg;
        EXPECT_GT(still, 0.5f) << "heading " << heading_deg;
        EXPECT_GT(across, 0.5f) << "heading " << heading_deg;
    }
}

// An edit of the speed, heading or turbulence at one instant keeps every gust and leaf phase: the signal changes
// only through the amplitudes.
TEST(Wind_advection, config_change_keeps_every_phase)
{
    erhe::scene_renderer::Wind_advection advection{};
    erhe::scene_renderer::Wind_parameters before = make_leaf_waves(10.0f, 5.0f, 1.0f);
    erhe::scene_renderer::set_wind_gusts(before, 1.0f, 12.0f);
    before = advected(before, advection, 40.0);
    erhe::scene_renderer::Wind_parameters after = make_leaf_waves(11.0f, 5.1f, 2.0f);
    erhe::scene_renderer::set_wind_gusts(after, 1.0f, 12.0f);
    after = advected(after, advection, 0.0);
    for (std::size_t k = 0; k < erhe::scene_renderer::c_wind_gust_wave_count; ++k) {
        EXPECT_EQ(before.wind_gust_waves[k], after.wind_gust_waves[k]) << "gust wave " << k;
    }
    for (std::size_t k = 0; k < erhe::scene_renderer::c_wind_leaf_wave_count; ++k) {
        EXPECT_EQ(before.wind_leaf_waves[k], after.wind_leaf_waves[k]) << "leaf wave " << k;
    }
    const glm::vec2 far_xz{200.0f, 150.0f};
    EXPECT_EQ(erhe::scene_renderer::get_wind_gust_factor(before, far_xz), erhe::scene_renderer::get_wind_gust_factor(after, far_xz));
}

// Paused time leaves the phases unchanged.
TEST(Wind_advection, zero_step_keeps_the_phases)
{
    erhe::scene_renderer::Wind_advection advection{};
    erhe::scene_renderer::Wind_parameters parameters = make_leaf_waves(33.0f, 9.0f);
    erhe::scene_renderer::set_wind_gusts(parameters, 0.7f, 20.0f);
    erhe::scene_renderer::advance_wind_advection(advection, parameters, 3.25);
    const erhe::scene_renderer::Wind_advection held = advection;
    for (int frame = 0; frame < 100; ++frame) {
        erhe::scene_renderer::advance_wind_advection(advection, parameters, 0.0);
    }
    EXPECT_EQ(advection.gust_phases, held.gust_phases);
    EXPECT_EQ(advection.leaf_phases, held.leaf_phases);
}

// The wrap in double keeps precision: 10^6 frames of 1/60 s at 30 m/s equal the closed form within 1e-6 turns.
TEST(Wind_advection, long_run_keeps_precision)
{
    erhe::scene_renderer::Wind_advection advection{};
    erhe::scene_renderer::Wind_parameters parameters = make_leaf_waves(47.0f, 30.0f);
    erhe::scene_renderer::set_wind_gusts(parameters, 1.0f, 1.0f);
    const double dt_s   = 1.0 / 60.0;
    const int    frames = 1000000;
    for (int frame = 0; frame < frames; ++frame) {
        erhe::scene_renderer::advance_wind_advection(advection, parameters, dt_s);
    }
    const glm::dvec3 velocity{parameters.wind};
    const double     time_s = static_cast<double>(frames) * dt_s;
    const auto turn_distance = [](const double a, const double b) -> double {
        const double d = std::abs(a - b);
        return std::min(d, 1.0 - d);
    };
    for (std::size_t k = 0; k < erhe::scene_renderer::c_wind_gust_wave_count; ++k) {
        const glm::vec4& w = parameters.wind_gust_waves[k];
        const double     f = (static_cast<double>(w.x) * velocity.x) + (static_cast<double>(w.y) * velocity.z);
        const double     r = (f * time_s) - std::floor(f * time_s);
        EXPECT_LT(turn_distance(advection.gust_phases[k], r), 1.0e-6) << "gust wave " << k;
        EXPECT_GE(advection.gust_phases[k], 0.0);
        EXPECT_LT(advection.gust_phases[k], 1.0);
    }
    for (std::size_t k = 0; k < erhe::scene_renderer::c_wind_leaf_wave_count; ++k) {
        const double f = glm::dot(glm::dvec3{glm::vec3{parameters.wind_leaf_waves[k]}}, velocity);
        const double r = (f * time_s) - std::floor(f * time_s);
        EXPECT_LT(turn_distance(advection.leaf_phases[k], r), 1.0e-6) << "leaf wave " << k;
    }
}

} // anonymous namespace

// The render bounds' wind: none for zero parameters; the speed, turbulence and largest gust factor of the parameters,
// and per level a peak between the RMS value 1 and the Cauchy-Schwarz limit sqrt(2 K).
TEST(Wind_bound, follows_the_parameters)
{
    const erhe::scene::Wind_bound none = erhe::scene_renderer::get_wind_bound(erhe::scene_renderer::Wind_parameters{});
    EXPECT_EQ(none.speed, 0.0f);
    EXPECT_EQ(none.gust_factor, 1.0f);
    EXPECT_EQ(none.level0_peak, 0.0f);
    erhe::scene_renderer::Wind_parameters parameters{};
    const glm::vec2 heading{0.6f, 0.8f};
    parameters.wind = glm::vec4{heading.x * 15.0f, 0.0f, heading.y * 15.0f, 1.5f};
    erhe::scene_renderer::set_wind_spectra(parameters, 15.0f);
    erhe::scene_renderer::set_wind_gusts(parameters, 0.5f, 20.0f);
    erhe::scene_renderer::set_wind_leaf_waves(parameters, heading, 15.0f);
    const erhe::scene::Wind_bound bound = erhe::scene_renderer::get_wind_bound(parameters);
    EXPECT_NEAR(bound.speed, 15.0f, 1.0e-4f);
    EXPECT_EQ(bound.turbulence, 1.5f);
    EXPECT_NEAR(bound.gust_factor, 1.5f, 1.0e-6f);
    const float limit = std::sqrt(2.0f * static_cast<float>(erhe::scene::c_wind_spectrum_sample_count));
    for (const float peak : {bound.level0_peak, bound.level1_peak, bound.leaf_peak}) {
        EXPECT_GE(peak, 1.0f);
        EXPECT_LE(peak, limit * (1.0f + 1.0e-5f));
    }
}
