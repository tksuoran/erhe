#include "erhe_bfxr/synths/machinr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <cstddef>
#include <utility>

namespace erhe::bfxr {

// js/synths/Machinr.js

Machinr::Machinr()
    : Preset_synth{"Machinr"}
{
}

// js/audio/Machinr_DSP.js: rotating parts, friction and resonant contacts
auto Machinr::render(Random&) const -> std::vector<float>
{
    const Params&      p          = get_params();
    const double       rate       = Sound_dsp::rate;
    const double       mechanism  = p.get_number("mechanism");
    const double       speed      = p.get_number("speed");
    const double       load       = p.get_number("load");
    const double       roughness  = p.get_number("roughness");
    const double       looseness  = p.get_number("looseness");
    const double       size       = p.get_number("size");
    const double       count      = js::max(2.0, js::round(p.get_number("duration") * rate));
    std::vector<float> output     = Sound_dsp::make_buffer(count);
    Random             random     = Sound_dsp::rng(p.get_number("seed"));
    const double       tau        = 2.0 * js::pi;
    const double       scale      = js::pow(2.0, (0.5 - size) * 2.6);
    const double       base       = (35.0 + (230.0 * speed * speed)) * scale * (1.0 - (0.32 * load));
    const double       tooth_rate = (5.0 + (speed * 48.0)) * (1.0 - (load * 0.28));
    const double       attack     = js::max(0.003, p.get_number("startTime")) * rate;
    const double       release    = js::max(0.006, p.get_number("stopTime")) * rate;
    // Contact resonances share a material size, but alternate on an escapement
    const double ring_frequency = js::min(8500.0, (650.0 + (1100.0 * (1.0 - size))) * scale);
    const double decay          = js::exp(-1.0 / (rate * (0.007 + (0.035 * looseness))));
    const double ring_a         = 2.0 * decay * js::cos((tau * ring_frequency) / rate);
    const double ring_b         = 2.0 * decay * js::cos((tau * ring_frequency * 0.63) / rate);

    double       a1             = 0.0;
    double       a2             = 0.0;
    double       b1             = 0.0;
    double       b2             = 0.0;
    double       phase          = 0.0;
    double       teeth          = 0.0;
    double       slow_noise     = 0.0;
    double       friction       = 0.0;
    double       previous_tooth = -1.0;
    int          turn           = 0;
    double       contact        = 0.0;
    double       event_strength = 1.0;
    const double rotor_offset   = random() * tau;
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double index    = static_cast<double>(i);
        const double t        = index / rate;
        const double progress = index / (count - 1.0);
        const double engage   = js::min(1.0, index / attack);
        const double stop     = js::min(1.0, (count - 1.0 - index) / release);
        const double envelope = engage * stop;
        const double noise    = (random() * 2.0) - 1.0;
        slow_noise += (noise - slow_noise) * 0.0015;
        friction   += (noise - friction) * (0.09 + (0.5 * roughness));
        double spin = (0.18 + (0.82 * engage)) * (0.2 + (0.8 * stop));
        if (mechanism == 6.0) {
            spin *= 1.0 - (0.7 * progress);
        }
        const double wobble = 1.0 + (roughness * ((0.085 * js::sin((tau * 7.3 * t) + rotor_offset)) + (slow_noise * 1.2)));
        phase += (tau * base * spin * wobble) / rate;
        double contact_rate = tooth_rate;
        if (mechanism == 3.0) {
            contact_rate = 1.3 + (speed * 8.0);
        }
        if (mechanism == 4.0) {
            contact_rate = 7.0 + (speed * 30.0);
        }
        if (mechanism == 7.0) {
            contact_rate = 4.0 + (speed * 17.0);
        }
        teeth += (contact_rate * spin * wobble) / rate;
        const double tooth = js::floor(teeth);
        double       kick  = 0.0;
        if (tooth != previous_tooth) {
            previous_tooth = tooth;
            ++turn;
            event_strength = 0.45 + (random() * 0.55);
            kick = (0.15 + (looseness * 0.7)) * event_strength;
            if (mechanism == 3.0) {
                kick = 0.75;
            }
            if (mechanism == 4.0) {
                kick *= (random() > (roughness * 0.22)) ? 1.0 : 0.1;
            }
            contact = event_strength;
        }
        contact *= js::exp(-1.0 / (rate * (0.007 + (0.025 * load))));
        // Shutters use two explicit latch contacts; the door strikes at closure
        if (mechanism == 2.0) {
            kick = ((index == js::floor(rate * 0.008)) || (index == js::floor(count * (0.19 + (0.12 * load))))) ? 1.9 : 0.0;
        }
        if ((mechanism == 7.0) && (index == js::floor(count * 0.88))) {
            kick += 3.2;
        }
        const double resonant_a = (kick * 0.14) + (ring_a * a1) - (decay * decay * a2);
        const double resonant_b = (kick * 0.11) + (ring_b * b1) - (decay * decay * b2);
        a2 = a1;
        a1 = resonant_a;
        b2 = b1;
        b1 = resonant_b;
        const double rattle = ((turn % 2) != 0) ? resonant_a : resonant_b;
        const double rotor  = js::sin(phase) + (0.35 * js::sin(2.0 * phase)) + (0.12 * js::sin(5.0 * phase));
        double       sample;
        if (mechanism == 1.0) { // Teeth rubbing and slipping under load
            sample = (0.11 * rotor) + (0.55 * rattle) + (friction * (0.05 + (0.18 * roughness)))
                + (0.11 * load * js::sin((phase * 3.1) + (3.0 * js::sin(phase * 0.017))) * (0.5 + (0.5 * js::sin(tau * 1.7 * t))));
        } else if (mechanism == 2.0) {
            sample = (1.05 * (resonant_a + resonant_b)) + (0.08 * rotor * js::exp(-progress * 9.0))
                + (friction * 0.13 * js::exp(-progress * 12.0));
        } else if (mechanism == 3.0) {
            sample = (rattle * 1.35) + (0.014 * rotor) + (friction * contact * 0.18);
        } else if (mechanism == 4.0) {
            sample = (0.28 * rotor * (0.3 + contact)) + (0.4 * contact * friction)
                + (0.21 * js::sin(phase * 0.5) * (0.4 + load)) + (0.18 * rattle);
        } else if (mechanism == 5.0) {
            const double position = 0.55 + (0.45 * js::sin(tau * (1.1 + (speed * 3.0)) * t));
            sample = (((0.25 * js::sin(phase * (3.1 + load))) + (0.09 * js::sin(phase * 6.2))) * position)
                + (0.05 * rattle) + (friction * (0.015 + (0.035 * roughness)));
        } else if (mechanism == 6.0) {
            sample = (0.13 * js::sin((phase * 1.9) + (2.0 * js::sin(teeth * 0.38)))) + (0.53 * rattle)
                + (0.08 * rotor) + (friction * (0.015 + (0.09 * roughness)));
        } else if (mechanism == 7.0) {
            const double creak = js::sin((phase * 0.62) + (4.0 * js::sin(phase * 0.023)));
            sample = (0.27 * creak * (0.55 + (0.45 * js::sin(teeth * 1.4)))) + (0.45 * rattle)
                + (0.14 * js::sin(phase * 0.31)) + (friction * roughness * 0.1);
        } else {
            sample = (0.24 * rotor) + (0.09 * js::sin(phase * 8.0) * (0.25 + load))
                + (rattle * (0.1 + (looseness * 0.3))) + (friction * (0.015 + (roughness * 0.15)));
        }
        output[i] = js::fround(sample * envelope);
    }
    return Sound_dsp::finish(std::move(output), p.get_number("masterVolume"));
}

} // namespace erhe::bfxr
