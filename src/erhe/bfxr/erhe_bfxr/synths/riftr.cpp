#include "erhe_bfxr/synths/riftr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/parameter_value.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Delay_line
{
public:
    std::vector<float> buffer;
    double             delay {0.0};
    double             depth {0.0};
    std::size_t        index {0};
    double             real  {0.0};
    double             imag  {0.0};
    double             c     {0.0};
    double             s     {0.0};
    double             filter{0.0};
    double             read  {0.0};
};

class Allpass
{
public:
    std::vector<float> buffer;
    std::size_t        index{0};
};

// Unlike Sound_dsp::value(), the fallback is clamped too
[[nodiscard]] auto value(const Params& p, const std::string_view name, const double fallback, const double low = 0.0, const double high = 1.0) -> double
{
    const double number = p.get_number(name);
    return Sound_dsp::clamp(js::is_finite(number) ? number : fallback, low, high);
}

} // anonymous namespace

// js/synths/Riftr.js

Riftr::Riftr()
    : Preset_synth{"Riftr"}
{
}

// js/audio/Riftr_DSP.js: a four-line feedback delay network, then serial allpasses
auto Riftr::render(Random&) const -> std::vector<float>
{
    const Params&      p          = get_params();
    const double       rate       = Sound_dsp::rate;
    Random             random     = Sound_dsp::rng(value(p, "seed", 0.5));
    const double       duration   = value(p, "duration", 1.8, 0.15, 6.0);
    const double       count      = js::round(duration * rate);
    std::vector<float> output     = Sound_dsp::make_buffer(count);
    const int          excitation = static_cast<int>(js::round(value(p, "excitation", 0.0, 0.0, 4.0)));
    const double       volume     = value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(output), 0.0);
    }
    const double pitch      = value(p, "pitch", 0.45);
    const double bend       = value(p, "bend", -0.2, -1.0, 1.0);
    const double space      = value(p, "space", 0.5);
    const double feedback   = value(p, "feedback", 0.65) * 0.955;
    const double dispersion = value(p, "dispersion", 0.55);
    const double motion     = value(p, "motion", 0.3);
    const double field      = value(p, "field", 0.7);
    const double reverse    = value(p, "reverse", 0.0);
    const double tau        = 2.0 * js::pi;
    const double base_pitch = 55.0 * js::pow(2.0, pitch * 5.8);
    const double pitch_step = js::pow(2.0, (bend * 3.0) / count);
    const double base_delay = (0.003 + ((space * space) * 0.095)) * rate;

    const std::array<double, 4> ratios{0.719, 1.0, 1.337, 1.731};
    std::array<Delay_line, 4>   lines{};
    for (std::size_t index = 0; index < lines.size(); ++index) {
        Delay_line&  line  = lines[index];
        const double delay = js::max(7.0, base_delay * ratios[index]);
        const double depth = (motion * delay) * 0.09;
        const double step  = ((tau * (0.17 + (motion * 2.3))) * (1.0 + (static_cast<double>(index) * 0.13))) / rate;
        const double phase = random() * tau;
        line.buffer = Sound_dsp::make_buffer(js::ceil((delay + depth) + 3.0));
        line.delay  = delay;
        line.depth  = depth;
        line.real   = js::cos(phase);
        line.imag   = js::sin(phase);
        line.c      = js::cos(step);
        line.s      = js::sin(step);
    }
    const std::array<double, 4> allpass_seconds{0.0023, 0.0051, 0.0113, 0.0197};
    std::array<Allpass, 4>      allpasses{};
    for (std::size_t index = 0; index < allpasses.size(); ++index) {
        allpasses[index].buffer = Sound_dsp::make_buffer(
            js::max(1.0, js::round(((allpass_seconds[index] * rate) * (0.3 + space)) * (0.1 + dispersion)))
        );
    }
    const double ap_gain         = 0.15 + (dispersion * 0.59);
    const double damping         = 0.48 + ((1.0 - dispersion) * 0.4);
    const double pulse_radius    = js::exp(-1.0 / (rate * (0.015 + (space * 0.025))));
    const double tear_radius     = js::exp(-1.0 / (rate * (0.025 + (duration * 0.16))));
    double       phase           = 0.0;
    double       increment       = (tau * base_pitch) / rate;
    double       pulse           = 1.0;
    double       tear            = 1.0;
    double       noise_low       = 0.0;
    const double phase_offset    = random() * tau;
    double       packet          = 0.0;
    double       packet_envelope = 0.0;
    const double packet_step     = (8.0 + (motion * 28.0)) / rate;
    const double packet_radius   = js::exp(-1.0 / (rate * 0.013));
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double progress = static_cast<double>(i) / (count - 1.0);
        phase     += increment;
        increment *= pitch_step;
        const double noise = (random() * 2.0) - 1.0;
        noise_low += (noise - noise_low) * 0.12;
        const double carrier = js::sin(phase + (0.55 * js::sin((phase * 1.417) + phase_offset)));
        double       input   = 0.0;
        switch (excitation) {
            case 1: {
                const double arc = js::max(0.0, js::sin(js::pi * js::min(1.0, progress / 0.72)));
                input = ((((carrier * 0.65) + (js::sin(phase * 0.498) * 0.28)) + (noise_low * 0.12)) * arc) * arc;
                break;
            }
            case 2: {
                input =
                    (((carrier * 0.48) + (js::sin(phase * 0.501) * 0.32)) * js::sin(js::pi * progress)) *
                    (0.65 + (0.35 * js::sin((tau * progress) * (2.0 + (motion * 7.0)))));
                break;
            }
            case 3: {
                input = (((noise_low * 0.95) + (carrier * 0.36)) + (js::sin(phase * 0.25) * 0.21)) * tear;
                break;
            }
            case 4: {
                packet += packet_step;
                if ((packet >= 1.0) || (i == 0)) {
                    packet          = js::mod(packet, 1.0);
                    packet_envelope = 0.45 + (random() * 0.5);
                }
                input = ((js::sin(phase + (js::floor(progress * 13.0) * 1.7)) + (noise * 0.12)) * packet_envelope) * (1.0 - progress);
                packet_envelope *= packet_radius;
                break;
            }
            default: {
                input = (((carrier * 0.9) + (js::sin(phase * 2.071) * 0.18)) + (noise_low * 0.04)) * pulse;
                break;
            }
        }
        pulse *= pulse_radius;
        tear  *= tear_radius;
        double sum = 0.0;
        for (Delay_line& line : lines) {
            const double new_real = (line.real * line.c) - (line.imag * line.s);
            line.imag = (line.real * line.s) + (line.imag * line.c);
            line.real = new_real;
            const double size     = static_cast<double>(line.buffer.size());
            double       position = (static_cast<double>(line.index) - line.delay) - (line.depth * line.imag);
            if (position < 0.0) {
                position += size;
            }
            const double before   = js::floor(position);
            const double fraction = position - before;
            const double after    = ((before + 1.0) == size) ? 0.0 : (before + 1.0);
            const double sample   = (js::read(line.buffer, before) * (1.0 - fraction)) + (js::read(line.buffer, after) * fraction);
            line.filter += (sample - line.filter) * damping;
            line.read = line.filter;
            sum += line.read;
        }
        // I - 2vv^T with v=(1,1,1,1)/2 conserves energy at the junction
        for (Delay_line& line : lines) {
            line.buffer[line.index] = js::fround((input * 0.5) + (feedback * (line.read - (sum * 0.5))));
            if (++line.index == line.buffer.size()) {
                line.index = 0;
            }
        }
        double wet = sum * 0.65;
        if (dispersion > 0.0) {
            for (Allpass& stage : allpasses) {
                const double delayed   = stage.buffer[stage.index];
                const double scattered = delayed - (ap_gain * wet);
                stage.buffer[stage.index] = js::fround(wet + (ap_gain * scattered));
                if (++stage.index == stage.buffer.size()) {
                    stage.index = 0;
                }
                wet = scattered;
            }
        }
        output[i] = js::fround(((1.0 - field) * input) + (field * wet));
    }
    if (reverse > 0.0) {
        for (std::size_t i = 0; i < (output.size() / 2); ++i) {
            const std::size_t opposite = output.size() - 1 - i;
            const double      a        = output[i];
            const double      b        = output[opposite];
            output[i]        = js::fround((a * (1.0 - reverse)) + (b * reverse));
            output[opposite] = js::fround((b * (1.0 - reverse)) + (a * reverse));
        }
    }
    std::vector<float> rendered = Sound_dsp::finish(std::move(output), volume);
    double             peak     = 0.0;
    for (const float sample : rendered) {
        peak = js::max(peak, js::abs(sample));
    }
    // One bounded gain restores presence; applied after finish so its tanh cannot flatten the waveform
    if (peak > (volume * 0.00001)) {
        const double gain = js::min(4.0, js::max(1.0, (volume * 0.9) / peak));
        if (gain > 1.0) {
            for (float& sample : rendered) {
                sample = js::fround(static_cast<double>(sample) * gain);
            }
        }
    }
    return rendered;
}

} // namespace erhe::bfxr
