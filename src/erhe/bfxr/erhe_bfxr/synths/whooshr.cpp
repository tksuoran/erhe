#include "erhe_bfxr/synths/whooshr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <cstddef>
#include <utility>

namespace erhe::bfxr {

// js/synths/Whooshr.js

Whooshr::Whooshr()
    : Preset_synth{"Whooshr"}
{
}

// js/audio/Whooshr_DSP.js: turbulent bands and a tonal edge sweep past the listener
auto Whooshr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       duration = Sound_dsp::value(p, "duration", 0.6, 0.1, 5.0);
    const double       length   = js::round(rate * duration);
    std::vector<float> out      = Sound_dsp::make_buffer(length);
    Random             random   = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       size     = Sound_dsp::value(p, "size", 0.4);
    const double       air      = Sound_dsp::value(p, "air", 0.8);
    const double       whistle  = Sound_dsp::value(p, "whistle", 0.25);
    const double       movement = Sound_dsp::value(p, "movement", 0.7);
    const double       focus    = Sound_dsp::value(p, "focus", 0.6);
    const double       flutter  = Sound_dsp::value(p, "flutter", 0.1);
    const double       tau      = 2.0 * js::pi;
    const double       base     = 190.0 * js::pow(2.0, (1.0 - size) * 3.1);
    const double       offset   = random() * tau;
    const double       beat     = 8.0 + (random() * 10.0);
    double             low      = 0.0;
    double             broad    = 0.0;
    double             phase    = offset;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double sample_index = static_cast<double>(i);
        const double u            = sample_index / (length - 1.0);
        const double t            = sample_index / rate;
        const double position     = (u - 0.5) * 2.0;
        const double approach     = 1.0 - ((movement * 0.7) * position);
        const double envelope     = js::pow(js::sin(js::pi * u), 0.6 + (focus * 5.0)) / (1.0 + (((focus * position) * position) * 7.0));
        const double gust         =
            (1.0 - (flutter * 0.65)) +
            (((flutter * 0.65) * js::sin(((tau * beat) * t) + offset)) * js::sin(((tau * beat) * t) + offset));
        const double cutoff       = js::min(12000.0, (350.0 + (5500.0 * (1.0 - size))) * approach);
        const double noise        = (random() * 2.0) - 1.0;
        low   += (1.0 - js::exp((-tau * cutoff) / rate)) * (noise - low);
        broad += (1.0 - js::exp(((-tau * cutoff) * 0.14) / rate)) * (noise - broad);
        phase += (((tau * base) * approach) * (1.0 + ((flutter * 0.025) * js::sin((tau * beat) * t)))) / rate;
        if (phase > tau) {
            phase -= tau;
        }
        out[i] = js::fround(
            (((((low - broad) * air) * 2.7) + (((js::sin(phase) + (0.12 * js::sin(phase * 2.0))) * whistle) * 0.45)) * envelope) * gust
        );
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
