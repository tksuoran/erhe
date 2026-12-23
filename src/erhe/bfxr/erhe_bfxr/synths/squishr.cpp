#include "erhe_bfxr/synths/squishr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Bubble_event
{
public:
    double start;
    double length;
    double frequency;
    double strength;
    double phase;
};

} // anonymous namespace

// js/synths/Squishr.js

Squishr::Squishr()
    : Preset_synth{"Squishr"}
{
}

// js/audio/Squishr_DSP.js: chirped bubble resonances and pressure-driven filtered noise
auto Squishr::render(Random&) const -> std::vector<float>
{
    const Params& p     = get_params();
    const auto    value = [&p](const std::string_view name, const double fallback, const double low = 0.0, const double high = 1.0) -> double {
        const double number = p.get_number(name);
        return Sound_dsp::clamp(js::is_finite(number) ? number : fallback, low, high);
    };
    const double       rate        = Sound_dsp::rate;
    Random             random      = Sound_dsp::rng(value("seed", 0.5));
    const int          texture     = static_cast<int>(js::round(value("texture", 0.0, 0.0, 5.0)));
    const double       viscosity   = value("viscosity", 0.6);
    const double       stretch     = value("stretch", 0.4);
    const double       pressure    = value("pressure", 0.6);
    const double       wetness     = value("wetness", 0.75);
    const double       bubble_size = value("bubbleSize", 0.55);
    const double       duration    = value("duration", 0.65, 0.1, 3.0);
    const double       release     = 0.06 + (viscosity * 0.16) + (stretch * 0.13);
    const double       length      = js::ceil((duration + release) * rate);
    std::vector<float> buffer      = Sound_dsp::make_buffer(length);
    const double       base        = 1650.0 * js::pow(2.0, -bubble_size * 3.8);
    const double       amplitude   = 0.45 + (pressure * 0.7);
    const double       onset       = 0.008;

    std::vector<Bubble_event> events;
    const auto add_bubble = [&](const double start, const double strength, const double pitch, const double life) {
        const double seconds   = (0.026 + (viscosity * 0.065) + (stretch * 0.13)) * life;
        const double frequency = base * pitch * (0.84 + (random() * 0.32));
        const double phase     = random() * 0.2;
        events.push_back(
            Bubble_event{
                .start     = js::round(start * rate),
                .length    = js::round(seconds * rate),
                .frequency = frequency,
                .strength  = strength,
                .phase     = phase
            }
        );
    };

    if (texture == 1) {
        const double count = js::max(1.0, js::round(duration * (2.0 + (pressure * 7.0))));
        for (int i = 0; static_cast<double>(i) < count; ++i) {
            const double strength = 0.7 + (random() * 0.3);
            const double pitch    = 0.8 + (random() * 0.4);
            add_bubble(onset + ((static_cast<double>(i) * duration * 0.85) / count), strength, pitch, 1.1);
        }
    } else if (texture == 2) {
        // Suction builds slowly, then breaks into one rounded release pop
        add_bubble(duration * 0.76, 1.2, 0.75, 1.5);
        add_bubble(duration * 0.87, 0.55, 1.3, 0.7);
    } else if (texture == 3) {
        for (int i = 0; i < 7; ++i) {
            const double start    = onset + (random() * duration * 0.34);
            const double strength = 0.4 + (random() * 0.45);
            const double pitch    = 0.6 + (random() * 1.1);
            const double life     = 0.6 + (random() * 0.6);
            add_bubble(start, strength, pitch, life);
        }
    } else if (texture == 4) {
        const double count = js::max(1.0, js::round(duration * (3.0 + (pressure * 3.0))));
        for (int i = 0; static_cast<double>(i) < count; ++i) {
            const double time = onset + ((static_cast<double>(i) * duration * 0.82) / count);
            add_bubble(time, 1.0, 0.62, 1.4);
            add_bubble(time + 0.035, 0.45, 1.35, 0.7);
        }
    } else {
        const double count = js::max(2.0, js::round(duration * (5.0 + (pressure * 10.0))));
        for (int i = 0; static_cast<double>(i) < count; ++i) {
            const double strength = 0.3 + (random() * 0.5);
            const double pitch    = (texture == 5) ? 0.7 : (0.5 + (random() * 0.8));
            const double life     = (texture == 5) ? 2.0 : (0.65 + (random() * 0.65));
            add_bubble(onset + ((static_cast<double>(i) * duration * 0.88) / count), strength, pitch, life);
        }
    }

    double       low_noise    = 0.0;
    double       smooth_noise = 0.0;
    double       body_phase   = 0.0;
    double       previous     = 0.0;
    const double cutoff       = 180.0 + ((1.0 - viscosity) * 3800.0) + (pressure * 500.0);
    const double filter       = 1.0 - js::exp((-js::pi * 2.0 * cutoff) / rate);
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        const double time     = static_cast<double>(i) / rate;
        const double progress = js::min(1.0, time / duration);
        const double tail     = (time <= duration) ? 1.0 : js::exp(-(time - duration) / (release * 0.2));
        const double noise    = (random() * 2.0) - 1.0;
        low_noise    += (noise - low_noise) * filter;
        smooth_noise += (low_noise - smooth_noise) * filter;
        double envelope;
        if (texture == 2) {
            envelope = js::pow(js::sin(js::pi * js::min(1.0, progress / 0.85)), 2.0);
        } else if (texture == 3) {
            envelope = js::exp(-progress * (5.0 - (viscosity * 2.0)));
        } else if (texture == 4) {
            envelope = (0.4 + (0.6 * js::pow(js::sin(progress * js::pi * (3.0 + (pressure * 3.0))), 2.0))) * (1.0 - (progress * 0.6));
        } else {
            envelope = js::pow(js::sin(js::pi * progress), 0.55);
        }
        const double attack         = js::min(1.0, time / 0.009);
        const double body_frequency = base * ((texture == 5) ? 0.27 : 0.16)
            * (1.0 + (js::sin(time * (12.0 + (pressure * 20.0))) * stretch * 0.3))
            * ((texture == 2) ? (1.6 - progress) : (1.0 - (progress * stretch * 0.45)));
        body_phase += (js::pi * 2.0 * body_frequency) / rate;
        const double body = js::sin(body_phase + (js::sin(body_phase * 0.5) * stretch))
            * ((texture == 5) ? 0.4 : 0.13) * (0.25 + (viscosity * 0.75));
        const double rasp        = (smooth_noise * (0.6 + (wetness * 0.45))) + ((low_noise - previous) * (1.0 - viscosity) * 0.25);
        const double noise_level = (texture == 1) ? 0.015 : (texture == 5) ? 0.14 : (texture == 3) ? 1.1 : 0.7;
        const double body_level  = (texture == 1) ? 0.03 : 1.0;
        buffer[i] = js::fround(((rasp * noise_level) + (body * body_level)) * envelope * tail * amplitude * attack);
        previous = low_noise;
    }

    for (const Bubble_event& event : events) {
        double phase = event.phase;
        for (int j = 0; (static_cast<double>(j) < event.length) && ((event.start + static_cast<double>(j)) < length); ++j) {
            const double progress = static_cast<double>(j) / event.length;
            double       glide;
            if ((texture == 2) || (texture == 4)) {
                glide = 1.65 - (progress * (1.1 + (stretch * 0.3)));
            } else if (texture == 5) {
                glide = 1.0 + (js::sin(progress * js::pi * (3.0 + (stretch * 5.0))) * stretch * 0.6);
            } else {
                glide = 0.65 + (progress * (0.8 + (pressure * 1.5))) + (js::sin(progress * js::pi) * stretch * 0.5);
            }
            phase += (js::pi * 2.0 * event.frequency * glide) / rate;
            const double envelope = js::min(1.0, static_cast<double>(j) / (rate * 0.0015)) * js::exp(-progress * (5.0 - (viscosity * 2.0)))
                * js::min(1.0, (1.0 - progress) * 15.0);
            const double rounded  = js::sin(phase) + (js::sin(phase * 2.0) * (1.0 - viscosity) * 0.13);
            float&       sample   = buffer[static_cast<std::size_t>(event.start) + static_cast<std::size_t>(j)];
            sample = js::fround(static_cast<double>(sample) + (rounded * envelope * event.strength * amplitude * (0.25 + (wetness * 0.7))));
        }
    }
    return Sound_dsp::finish(std::move(buffer), value("masterVolume", 0.5));
}

} // namespace erhe::bfxr
