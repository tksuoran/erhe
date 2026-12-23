#include "erhe_bfxr/synths/clonkr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/audio/Clonkr_DSP.js

class Material
{
public:
    double                pitch;
    double                ring;
    double                brightness;
    std::array<double, 8> ratios;
};

constexpr std::array<Material, 5> c_materials{{
    {.pitch = 0.7,  .ring = 0.34, .brightness = 0.55, .ratios = {1.0, 2.17, 3.04, 4.61, 5.43, 6.8,  8.7,  10.3}},
    {.pitch = 1.55, .ring = 1.25, .brightness = 0.95, .ratios = {1.0, 2.32, 4.25, 6.63, 9.38, 12.4, 15.8, 18.1}},
    {.pitch = 0.92, .ring = 1.6,  .brightness = 1.0,  .ratios = {1.0, 1.48, 2.06, 2.63, 3.52, 4.89, 6.28, 8.13}},
    {.pitch = 1.12, .ring = 0.58, .brightness = 0.74, .ratios = {1.0, 1.87, 3.22, 4.74, 6.18, 7.91, 10.2, 12.6}},
    {.pitch = 0.42, .ring = 0.16, .brightness = 0.2,  .ratios = {1.0, 1.99, 3.02, 4.08, 5.19, 6.31, 7.46, 8.64}}
}};

class Mode
{
public:
    double cos;
    double sin;
    double real;
    double imaginary;
    double weight;
};

// Clamps the fallback too, unlike Sound_dsp::value()
[[nodiscard]] auto value(const Params& params, const std::string_view name, const double fallback, const double low = 0.0, const double high = 1.0) -> double
{
    const double number = params.get_number(name);
    return Sound_dsp::clamp(js::is_finite(number) ? number : fallback, low, high);
}

} // anonymous namespace

// js/synths/Clonkr.js

Clonkr::Clonkr()
    : Preset_synth{"Clonkr"}
{
}

// Damped modal resonators: the material gives the modes, the contact gesture the excitation
auto Clonkr::render(Random&) const -> std::vector<float>
{
    const Params&      p           = get_params();
    const double       rate        = Sound_dsp::rate;
    Random             random      = Sound_dsp::rng(value(p, "seed", 0.5));
    const Material&    material    = c_materials[static_cast<std::size_t>(js::round(value(p, "material", 0.0, 0.0, 4.0)))];
    const int          action      = static_cast<int>(js::round(value(p, "action", 0.0, 0.0, 2.0)));
    const double       size        = value(p, "size", 0.5);
    const double       hollow      = value(p, "hollowness", 0.35);
    const double       hardness    = value(p, "hardness", 0.65);
    const double       damping     = value(p, "damping", 0.35);
    const double       duration    = value(p, "duration", 0.7, 0.1, 2.0);
    const double       decay       = 0.009 + ((0.022 + (duration * 0.44 * material.ring)) * (1.0 - (0.92 * damping)));
    const double       contact_end = (action == 0) ? 0.025 : duration;
    const double       samples     = js::ceil((contact_end + js::min(3.5, decay * 7.0)) * rate);
    std::vector<float> buffer      = Sound_dsp::make_buffer(samples);
    std::vector<float> excitation  = Sound_dsp::make_buffer(samples);
    const int          length      = static_cast<int>(buffer.size());
    const int          onset       = static_cast<int>(js::round(0.006 * rate));

    const auto impact = [&](const double time, const double strength) {
        const int start = static_cast<int>(js::round(time * rate));
        if (start >= length) {
            return;
        }
        // A soft striker spreads its force; a hard one approaches an impulse and excites the highest modes
        const int width = static_cast<int>(js::max(1.0, js::round((1.0 - hardness) * 0.0025 * rate)));
        for (int j = 0; (j < width) && ((start + j) < length); ++j) {
            const double force = (width == 1)
                ? 1.0
                : ((js::sin((js::pi * (static_cast<double>(j) + 0.5)) / static_cast<double>(width)) * js::pi) / (2.0 * static_cast<double>(width)));
            const std::size_t i = static_cast<std::size_t>(start + j);
            excitation[i] = js::fround(static_cast<double>(excitation[i]) + (force * strength));
        }
        const int noise_length = static_cast<int>(js::round((0.002 + ((1.0 - hardness) * 0.009)) * rate));
        for (int j = 0; (j < noise_length) && ((start + j) < length); ++j) {
            const double      noise = (random() * 2.0) - 1.0;
            const std::size_t i     = static_cast<std::size_t>(start + j);
            buffer[i] = js::fround(
                static_cast<double>(buffer[i]) +
                (noise * js::exp(static_cast<double>(-j) / (static_cast<double>(noise_length) * 0.2)) * strength * (0.07 + (hardness * 0.2)))
            );
        }
    };

    impact(static_cast<double>(onset) / rate, 1.0);
    if (action == 1) {
        double    friction = 0.0;
        const int end      = static_cast<int>(js::round(contact_end * rate));
        for (int i = onset; i < end; ++i) {
            const double progress = static_cast<double>(i - onset) / js::max(1.0, (contact_end * rate) - static_cast<double>(onset));
            friction += (((random() * 2.0) - 1.0) - friction) * (0.08 + (0.7 * hardness));
            double grain = 0.0;
            if (random() < (0.002 + (hardness * 0.012))) {
                grain = ((random() * 2.0) - 1.0) * 0.2;
            }
            const std::size_t index = static_cast<std::size_t>(i);
            excitation[index] = js::fround(
                static_cast<double>(excitation[index]) + (((friction * 0.022) + grain) * js::pow(js::sin(js::pi * progress), 0.4))
            );
            buffer[index] = js::fround(
                static_cast<double>(buffer[index]) + (friction * (0.08 + (0.12 * hardness)) * js::sin(js::pi * progress))
            );
        }
    } else if (action == 2) {
        const double count = js::round(4.0 + (duration * 7.0) + (hardness * 7.0));
        for (int hit = 1; static_cast<double>(hit) < count; ++hit) {
            const double progress = static_cast<double>(hit) / count;
            const double time     = 0.012 + ((contact_end - 0.025) * (progress + (((random() - 0.5) * 0.5) / count)));
            const double strength = (0.35 + (random() * 0.65)) * (1.0 - (progress * 0.6));
            impact(time, strength);
        }
    }

    const double        base = 1400.0 * js::pow(2.0, -size * 4.4) * material.pitch;
    std::array<Mode, 8> modes{};
    for (std::size_t index = 0; index < modes.size(); ++index) {
        const double position  = static_cast<double>(index);
        const double detune    = 1.0 + ((random() - 0.5) * 0.018);
        const double frequency = js::min(rate * 0.43, base * material.ratios[index] * detune);
        const double angle     = (js::pi * 2.0 * frequency) / rate;
        const double tau       = decay / (1.0 + (position * (0.08 + (damping * 0.13))));
        const double radius    = js::exp(-1.0 / (tau * rate));
        const double weight    =
            js::exp(-position * (0.28 + ((1.0 - hardness) * 0.62) + ((1.0 - material.brightness) * 0.4))) *
            ((index == 0) ? (1.0 + (hollow * 1.2)) : (1.0 - (hollow * 0.35)));
        modes[index] = Mode{
            .cos       = js::cos(angle) * radius,
            .sin       = js::sin(angle) * radius,
            .real      = 0.0,
            .imaginary = 0.0,
            .weight    = weight
        };
    }
    double weight_sum = 0.0;
    for (const Mode& mode : modes) {
        weight_sum += mode.weight;
    }
    const double scale = 1.4 / weight_sum;
    for (int i = onset; i < length; ++i) {
        const std::size_t index  = static_cast<std::size_t>(i);
        double            sample = 0.0;
        for (Mode& mode : modes) {
            const double real = (mode.real * mode.cos) - (mode.imaginary * mode.sin) + static_cast<double>(excitation[index]);
            mode.imaginary = (mode.real * mode.sin) + (mode.imaginary * mode.cos);
            mode.real      = real;
            sample += real * mode.weight;
        }
        buffer[index] = js::fround(static_cast<double>(buffer[index]) + (sample * scale));
    }
    return Sound_dsp::finish(std::move(buffer), value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
