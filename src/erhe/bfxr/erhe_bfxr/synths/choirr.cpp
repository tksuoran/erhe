#include "erhe_bfxr/synths/choirr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Chord
{
public:
    std::array<double, 4> notes;
    int                   count;
};

} // anonymous namespace

// js/synths/Choirr.js

Choirr::Choirr()
    : Preset_synth{"Choirr"}
{
}

void Choirr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "voices") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("voices", js::round(get_number("voices")));
    }
}

// js/audio/Choirr_DSP.js: independent band-limited vocal sources excite three vowel formants per singer
auto Choirr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = js::pi * 2.0;
    const double       duration = Sound_dsp::value(p, "duration", 2.5, 0.15, 5.0);
    std::vector<float> out      = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(out.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(out), 0.0);
    }

    Random       random  = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const int    voices  = static_cast<int>(js::round(Sound_dsp::value(p, "voices", 6.0, 1.0, 12.0)));
    const double pitch   = 55.0 * js::pow(2.0, Sound_dsp::value(p, "pitch", 0.5) * 4.0);
    const double vowel   = Sound_dsp::value(p, "vowel", 0.35);
    const double detune  = Sound_dsp::value(p, "detune", 0.4);
    const double swell   = Sound_dsp::value(p, "swell", 0.5);
    const double breath  = Sound_dsp::value(p, "breath", 0.1);
    const double motion  = Sound_dsp::value(p, "motion", 0.4);
    const int    harmony = static_cast<int>(js::round(Sound_dsp::value(p, "harmony", 1.0, 0.0, 4.0)));

    static constexpr std::array<Chord, 5> chords{{
        {.notes = {0.0},                   .count = 1},
        {.notes = {0.0, 4.0, 7.0, 12.0},  .count = 4},
        {.notes = {0.0, 3.0, 7.0, 12.0},  .count = 4},
        {.notes = {0.0, 7.0, 12.0, 19.0}, .count = 4},
        {.notes = {0.0, 1.0, 6.0, 10.0},  .count = 4}
    }};
    static constexpr std::array<std::array<double, 3>, 3> vowels{{
        {350.0, 800.0, 2300.0}, {750.0, 1150.0, 2600.0}, {300.0, 2200.0, 3100.0}
    }};
    const std::size_t           v_index = (vowel < 0.5) ? 0 : 1;
    const double                blend   = (vowel < 0.5) ? (vowel * 2.0) : ((vowel - 0.5) * 2.0);
    const double                gain    = 1.9 / js::sqrt(static_cast<double>(voices));
    const std::array<double, 3> radii{js::exp((-js::pi * 85.0) / rate), js::exp((-js::pi * 120.0) / rate), js::exp((-js::pi * 190.0) / rate)};
    const Chord&                chord = chords[static_cast<std::size_t>(harmony)];
    for (int voice = 0; voice < voices; ++voice) {
        const double          note          = chord.notes[static_cast<std::size_t>(voice % chord.count)];
        const double          frequency     = pitch * js::pow(2.0, (note / 12.0) + ((random() - 0.5) * detune * 0.08));
        const double          formant_scale = 0.92 + (random() * 0.16);
        std::array<double, 3> coeff{};
        std::array<double, 3> y1{};
        std::array<double, 3> y2{};
        std::array<double, 3> squares{};
        std::array<double, 3> gains{};
        for (std::size_t k = 0; k < 3; ++k) {
            const double formant = (vowels[v_index][k] * (1.0 - blend)) + (vowels[v_index + 1][k] * blend);
            coeff  [k] = 2.0 * radii[k] * js::cos((tau * formant * formant_scale) / rate);
            squares[k] = radii[k] * radii[k];
            gains  [k] = 1.0 - radii[k];
        }
        const double initial      = random() * tau;
        const double vibrato_rate = 4.2 + (random() * 1.8);
        const double onset        = js::round(random() * motion * js::min(length * 0.1, 3000.0));
        double       phase        = random();
        double       previous     = 0.0;
        double       previous2    = 0.0;
        for (std::size_t i = static_cast<std::size_t>(onset); i < out.size(); ++i) {
            const double position = static_cast<double>(i);
            const double age      = (position - onset) / (length - onset);
            const double t        = position / rate;
            const double step     = (frequency * (1.0 + (motion * 0.009 * js::sin((tau * vibrato_rate * t) + initial)))) / rate;
            phase += step;
            if (phase >= 1.0) {
                phase -= 1.0;
            }
            double source = (2.0 * phase) - 1.0;
            // PolyBLEP softens the discontinuity before the throat filters.
            if (phase < step) {
                const double x = phase / step;
                source -= x + x - (x * x) - 1.0;
            } else if (phase > (1.0 - step)) {
                const double x = (phase - 1.0) / step;
                source -= (x * x) + x + x + 1.0;
            }
            source = (source * (1.0 - (breath * 0.7))) + (((random() * 2.0) - 1.0) * breath * 0.35);
            double resonant = 0.0;
            for (std::size_t band = 0; band < 3; ++band) {
                const double sample = (gains[band] * (source - previous2)) + (coeff[band] * y1[band]) - (squares[band] * y2[band]);
                y2[band] = y1[band];
                y1[band] = sample;
                resonant += sample * ((band == 0) ? 1.2 : ((band == 1) ? 0.8 : 0.5));
            }
            previous2 = previous;
            previous  = source;
            const double envelope = js::pow(js::max(0.0, js::sin(js::pi * age)), 0.25 + (swell * 2.7));
            out[i] = js::fround(
                static_cast<double>(out[i]) +
                ((resonant + (js::sin(tau * phase) * 0.065)) * envelope * gain * (0.9 + (motion * 0.1 * js::sin((tau * 0.7 * t) + initial))))
            );
        }
    }
    return Sound_dsp::finish(std::move(out), volume);
}

} // namespace erhe::bfxr
