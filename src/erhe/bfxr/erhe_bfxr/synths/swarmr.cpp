#include "erhe_bfxr/synths/swarmr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <cstddef>
#include <utility>

namespace erhe::bfxr {

// js/synths/Swarmr.js

Swarmr::Swarmr()
    : Preset_synth{"Swarmr"}
{
}

void Swarmr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    const double* const number = value.find_number();
    if ((name == "count") && (number != nullptr) && js::is_finite(*number)) {
        Preset_synth::set_param(name, js::round(*number), locks);
        return;
    }
    Preset_synth::set_param(name, value, locks);
}

// js/audio/Swarmr_DSP.js: independent moving emitters synchronize into a flock, or scatter into a cloud
auto Swarmr::render(Random&) const -> std::vector<float>
{
    const Params&      p          = get_params();
    const double       rate       = Sound_dsp::rate;
    const double       duration   = Sound_dsp::value(p, "duration", 1.8, 0.25, 5.0);
    const double       frames     = js::round(duration * rate);
    std::vector<float> out        = Sound_dsp::make_buffer(frames);
    const int          count      = static_cast<int>(js::round(Sound_dsp::value(p, "count", 14.0, 3.0, 32.0)));
    const int          kind       = static_cast<int>(js::round(Sound_dsp::value(p, "kind", 0.0, 0.0, 5.0)));
    const double       speed      = Sound_dsp::value(p, "speed", 0.5);
    const double       cohesion   = Sound_dsp::value(p, "cohesion", 0.3);
    const double       agitation  = Sound_dsp::value(p, "agitation", 0.25);
    const double       size       = Sound_dsp::value(p, "size", 0.45);
    const double       movement   = Sound_dsp::value(p, "movement", 0.5);
    const double       scatter    = Sound_dsp::value(p, "scatter", 0.2);
    Random             random     = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       base       = 90.0 * js::pow(2.0, (1.0 - size) * 3.8);
    const double       pulse_rate = 2.0 + (speed * 17.0);
    const double       gain       = 0.44 / js::sqrt(static_cast<double>(count));
    const double       tau        = js::pi * 2.0;
    for (int agent = 0; agent < count; ++agent) {
        const double start         = js::floor(random() * scatter * frames * 0.42);
        const double pulse_offset  = random() * (1.0 - cohesion);
        const double initial_phase = random() * tau;
        const double spread        = (random() - 0.5) * (0.08 + (0.8 * (1.0 - cohesion)));
        const double detune        = js::pow(2.0, spread);
        const double drift_phase   = random() * tau;
        const double drift_rate    = 0.4 + (random() * 2.0);
        const double center        = 0.4 + (random() * 0.2);
        const double voice_gain    = gain * (0.8 + (random() * 0.4));
        const double pulse_speed   = pulse_rate * (1.0 + ((random() - 0.5) * (1.0 - cohesion) * 0.3));
        double       phase          = initial_phase;
        double       filtered_noise = 0.0;
        double       wing_noise     = 0.0;
        for (std::size_t i = static_cast<std::size_t>(start); i < out.size(); ++i) {
            const double time     = static_cast<double>(i);
            const double t        = time / rate;
            const double age      = (time - start) / (frames - start);
            const double travel   = 1.0 + (movement * 0.55 * (1.0 - (2.0 * age)));
            const double jitter   = 1.0 + (agitation * 0.12 * js::sin((tau * drift_rate * t) + drift_phase));
            const double beat     = js::mod((t * pulse_speed) + pulse_offset, 1.0);
            const double wing     = js::sin(tau * beat);
            const double positive = js::max(0.0, wing);
            // Opposite strokes have different force; an individual wing never holds a pure note.
            const double stroke    = js::pow(positive, 3.0) + (0.32 * js::pow(js::max(0.0, -wing), 5.0));
            double       frequency = base * detune * travel * jitter;
            double       envelope  = 1.0;
            double       signal    = 0.0;
            if (kind == 1) {
                frequency *= 1.3 + (2.2 * (1.0 - beat));
                envelope = js::pow(positive, 6.0);
            } else if (kind == 2) {
                frequency *= 0.32;
            } else if (kind == 3) {
                frequency *= 2.3;
                // Each arrival contributes a tick even when the shared clock's
                // first pulse passed before this emitter entered a short sound.
                const double arrival_beat = ((time - start) * pulse_speed) / rate;
                envelope = js::max(
                    (beat < 0.2) ? js::pow(1.0 - (beat / 0.2), 5.0) : 0.0,
                    (arrival_beat < 0.2) ? js::pow(1.0 - (arrival_beat / 0.2), 5.0) : 0.0
                );
                const double paired = beat - 0.24 - (agitation * 0.035 * js::sin((tau * drift_rate * t) + drift_phase));
                if ((paired >= 0.0) && (paired < 0.16)) {
                    envelope += 0.62 * js::pow(1.0 - (paired / 0.16), 4.0);
                }
            } else if (kind == 4) {
                frequency *= 0.75;
            } else if (kind == 5) {
                frequency *= 0.28;
            }
            phase += (tau * frequency) / rate;
            // Keep accumulated phase small without a modulo in the oscillator loop.
            if (phase > tau) {
                phase -= tau;
            }
            const double noise = (random() * 2.0) - 1.0;
            filtered_noise += 0.08 * (noise - filtered_noise);
            wing_noise += (noise - wing_noise) * (0.16 + (0.32 * (1.0 - size)));
            const double turbulence = wing_noise - filtered_noise;
            const double airflow    = 1.0 + (agitation * 0.4 * js::sin((tau * (drift_rate * 1.73) * t) + initial_phase));
            switch (kind) {
                case 0: {
                    signal = (js::sin(phase) + (0.22 * js::sin(phase * 2.0)) + (0.12 * js::sin(phase * 3.0))) * (0.08 + (0.4 * stroke));
                    signal += ((turbulence * 3.4) + (filtered_noise * 0.6)) * (0.12 + (1.4 * stroke)) * airflow;
                    break;
                }
                case 1: {
                    signal = (js::sin(phase) + (0.2 * js::sin(phase * 2.0))) * envelope;
                    break;
                }
                case 2: {
                    // The motor turns below the blade-pass tone; narrow blade wakes carry broadband air.
                    const double blade = js::pow(0.5 + (0.5 * js::sin(phase * 3.0)), 5.0);
                    signal = ((0.62 * js::sin(phase)) + (0.28 * js::sin(phase * 3.0)) + (0.15 * js::sin(phase * 6.0))) * (0.75 + (0.25 * wing));
                    signal += ((turbulence * 2.1) + (noise * 0.12)) * (0.25 + blade) * airflow;
                    break;
                }
                case 3: {
                    signal = ((noise * 0.65) + (js::sin(phase) * 0.5)) * envelope;
                    break;
                }
                case 4: {
                    signal = (js::sin(phase) * (0.75 + (0.25 * wing))) + (0.12 * js::sin(phase * 2.0));
                    break;
                }
                default: {
                    signal = ((filtered_noise * 2.5) + (js::sin(phase) * 0.25) + (noise * 0.07)) * (0.7 + (0.3 * wing));
                    break;
                }
            }
            const double distance = (age - center) * 3.0;
            const double flyby    = 1.0 / (1.0 + (movement * distance * distance * 4.0));
            const double window   = (kind == 3)
                ? js::min(1.0, (time - start) / (rate * 0.002), (frames - 1.0 - time) / (rate * 0.005))
                : js::pow(js::max(0.0, js::sin(js::pi * age)), 0.7);
            out[i] = js::fround(static_cast<double>(out[i]) + (signal * window * flyby * voice_gain));
        }
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
