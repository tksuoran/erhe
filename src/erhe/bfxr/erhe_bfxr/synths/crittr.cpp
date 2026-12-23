#include "erhe_bfxr/synths/crittr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

// js/synths/Crittr.js

Crittr::Crittr()
    : Preset_synth{"Crittr"}
{
}

void Crittr::randomize_params(Random& math_random)
{
    create_random_template(math_random);
    // Randomize is a one-shot explorer; longer recipe buttons and manual edits remain available.
    if (get_number("duration") > 1.5) {
        set_param("duration", 0.55 + (math_random() * 0.85), Locks::respect);
    }
}

void Crittr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "calls") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("calls", js::round(get_number("calls")));
    }
}

// js/audio/Crittr_DSP.js: nonverbal calls, pulsed breath drives three moving throat resonances
auto Crittr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = js::pi * 2.0;
    const double       duration = Sound_dsp::value(p, "duration", 1.2, 0.15, 5.0);
    std::vector<float> output   = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(output.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(output), 0.0);
    }

    Random       random  = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const int    voice   = static_cast<int>(js::round(Sound_dsp::value(p, "voice", 0.0, 0.0, 7.0)));
    const double pitch   = 45.0 * js::pow(2.0, 5.0 * Sound_dsp::value(p, "pitch", 0.45));
    const double size    = Sound_dsp::value(p, "size", 0.45);
    const double morph   = Sound_dsp::value(p, "morph", 0.45);
    const double breath  = Sound_dsp::value(p, "breath", 0.15);
    const double growl   = Sound_dsp::value(p, "growl", 0.2);
    const double flutter = Sound_dsp::value(p, "flutter", 0.2);
    const double contour = Sound_dsp::value(p, "contour", 0.25, -1.0, 1.0);
    const int    calls   = static_cast<int>(js::round(Sound_dsp::value(p, "calls", 2.0, 1.0, 12.0)));
    const double slot    = length / static_cast<double>(calls);
    const double active  = slot * (1.0 - Sound_dsp::value(p, "gap", 0.2, 0.0, 0.85));
    const double attack  = js::max(40.0, active * ((voice == 6) ? 0.025 : ((voice == 7) ? 0.13 : 0.09)));
    const double release = js::max(80.0, active * 0.28);
    const double scale   = js::pow(2.0, (0.5 - size) * 2.8);

    static constexpr std::array<std::array<double, 3>, 8> anatomies{{
        {550.0, 1260.0, 2550.0}, {820.0, 2100.0, 3900.0}, {360.0, 950.0, 1840.0},
        {1100.0, 2800.0, 4700.0}, {430.0, 1500.0, 3200.0}, {670.0, 1740.0, 3550.0}, {430.0, 1150.0, 2450.0}, {700.0, 1900.0, 3100.0}
    }};
    const std::array<double, 3> radii{js::exp((-js::pi * 100.0) / rate), js::exp((-js::pi * 160.0) / rate), js::exp((-js::pi * 230.0) / rate)};
    std::array<double, 3>       frequencies{};
    std::array<double, 3>       coefficients{};
    std::array<double, 3>       y1{};
    std::array<double, 3>       y2{};
    std::array<double, 3>       radii_squared{};
    std::array<double, 3>       gains{};
    for (std::size_t k = 0; k < 3; ++k) {
        frequencies  [k] = js::min(10000.0, anatomies[static_cast<std::size_t>(voice)][k] * scale);
        radii_squared[k] = radii[k] * radii[k];
        gains        [k] = (1.0 - radii[k]) * 0.95;
    }
    std::vector<double> call_motion;
    for (int call = 0; call < calls; ++call) {
        call_motion.push_back((random() * 2.0) - 1.0);
    }
    const double flutter_rate = 7.0 + (flutter * 38.0);
    const double flutter_step = (tau * flutter_rate) / rate;
    static constexpr std::array<double, 8> duties{0.24, 0.12, 0.3, 0.07, 0.38, 0.1, 0.2, 0.28};
    const double duty          = duties[static_cast<std::size_t>(voice)];
    double       phase         = random() * tau;
    double       flutter_phase = random() * tau;
    double       previous      = 0.0;
    double       previous2     = 0.0;
    double       noise_low     = 0.0;
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double time     = static_cast<double>(i);
        const double call     = js::min(static_cast<double>(calls - 1), js::floor(time / slot));
        const double local    = time - (call * slot);
        const double position = js::min(1.0, local / active);
        const double envelope = js::max(0.0, js::min(1.0, local / attack, (active - local) / release));
        const double tremor   = js::sin(flutter_phase);
        flutter_phase += flutter_step;
        double bend = contour * (((position - 0.5) * 1.9) + (js::read(call_motion, call) * 0.3));
        if (voice == 6) {
            bend += (0.5 * js::exp(-position * 13.0)) - (position * 0.3);
        }
        if (voice == 7) {
            bend += (0.5 * js::sin(js::pi * js::min(1.0, position * 1.35))) - (0.3 * position);
        }
        phase += (tau * pitch * js::exp(bend * 0.69314718056) * (1.0 + (flutter * 0.045 * tremor))) / rate;
        const double cycle = (phase / tau) - js::floor(phase / tau);
        const double pulse = (cycle < duty) ? (0.5 - (0.5 * js::cos((tau * cycle) / duty))) : 0.0;
        const double noise = (random() * 2.0) - 1.0;
        noise_low += (noise - noise_low) * 0.06;
        double excitation = (pulse - (duty * 0.5)) * 3.4;
        if (voice == 1) {
            excitation += 0.22 * js::sin((phase * 2.0) + (0.8 * js::sin(phase)));
        }
        if (voice == 2) {
            excitation *= 0.7 + (0.3 * js::sin(phase * 0.5));
        }
        if (voice == 3) {
            excitation *= 0.6 + (0.4 * js::sin(phase * 1.47));
        }
        if (voice == 4) {
            excitation = (0.48 * js::sin(phase)) + (excitation * 0.3);
        }
        if (voice == 5) {
            excitation += 0.2 * js::sin(phase * 2.71);
        }
        if (voice == 6) {
            excitation = (excitation * (0.85 + (0.15 * js::sin(phase * 0.5)))) + (noise * 0.65 * js::exp(-position * 20.0));
        }
        if (voice == 7) {
            excitation += (0.18 * js::sin(phase * 2.0)) + (0.09 * js::sin(phase * 3.0));
        }
        excitation = (excitation * (1.0 - (breath * 0.8))) + (noise * breath * 0.9);
        // Change resonances at control rate; oscillator pitch stays independent.
        if ((i & 31) == 0) {
            const double opening = morph * (js::sin(js::pi * position) + (0.3 * js::read(call_motion, call)));
            coefficients[0] = 2.0 * radii[0] * js::cos((tau * js::min(11000.0, frequencies[0] * (1.0 + (opening * 0.65)))) / rate);
            coefficients[1] = 2.0 * radii[1] * js::cos((tau * js::min(11000.0, frequencies[1] * (1.0 - (opening * 0.23)))) / rate);
            coefficients[2] = 2.0 * radii[2] * js::cos((tau * js::min(11000.0, frequencies[2] * (1.0 + (opening * 0.17)))) / rate);
            if ((voice == 6) || (voice == 7)) {
                // Bark opens rapidly; meow moves from a nasal /m/ through /a/ into /u/.
                const double mouth = (voice == 6) ? js::exp(-position * 5.0) : js::pow(js::sin(js::pi * position), 1.4);
                coefficients[0] = 2.0 * radii[0] * js::cos((tau * js::min(11000.0, frequencies[0] * (0.58 + (morph * mouth * 0.95)))) / rate);
                coefficients[1] = 2.0 * radii[1] * js::cos((tau * js::min(11000.0, frequencies[1] * (1.0 - (morph * position * 0.58)))) / rate);
            }
        }
        double resonant = 0.0;
        for (std::size_t band = 0; band < 3; ++band) {
            const double sample = (gains[band] * (excitation - previous2)) + (coefficients[band] * y1[band]) - (radii_squared[band] * y2[band]);
            y2[band] = y1[band];
            y1[band] = sample;
            resonant += sample * ((band == 0) ? 1.15 : ((band == 1) ? 0.85 : 0.5));
        }
        previous2 = previous;
        previous  = excitation;
        const double subharmonic  = growl * ((0.28 * js::sin(phase * 0.5)) + (0.1 * js::sin(phase / 3.0))) * (0.85 + (noise_low * 0.7));
        const double throat       = (resonant * 1.65) + (0.12 * (1.0 - breath) * js::sin(phase)) + subharmonic;
        const double trill        = 1.0 - (flutter * 0.42) + (flutter * 0.42 * tremor);
        const double articulation = (voice == 6) ? js::exp(-position * 4.5) : ((voice == 7) ? (0.75 + (0.25 * js::sin(js::pi * position))) : 1.0);
        output[i] = js::fround(throat * envelope * trill * articulation);
    }
    return Sound_dsp::finish(std::move(output), volume);
}

} // namespace erhe::bfxr
