#include "erhe_bfxr/synths/birdr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Syllable
{
public:
    double start;
    double active;
    double shift;
    double curvature;
    double phase;
};

} // anonymous namespace

// js/synths/Birdr.js

Birdr::Birdr()
    : Preset_synth{"Birdr"}
{
}

void Birdr::randomize_params(Random& math_random)
{
    create_random_template(math_random);
}

void Birdr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "syllables") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("syllables", js::round(get_number("syllables")));
    }
}

// js/audio/Birdr_DSP.js: two syringeal oscillators, beak resonances and a syllable-level breath schedule
auto Birdr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = 2.0 * js::pi;
    const double       duration = Sound_dsp::value(p, "duration", 0.8, 0.15, 5.0);
    std::vector<float> output   = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(output.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(output), 0.0);
    }

    Random            random     = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const int         voice      = static_cast<int>(js::round(Sound_dsp::value(p, "voice", 0.0, 0.0, 4.0)));
    const std::size_t count      = static_cast<std::size_t>(js::round(Sound_dsp::value(p, "syllables", 3.0, 1.0, 16.0)));
    const double      gap        = Sound_dsp::value(p, "gap", 0.3, 0.0, 0.85);
    const double      pitch      = 180.0 * js::pow(2.0, Sound_dsp::value(p, "pitch", 0.58) * 4.8);
    const double      sweep      = Sound_dsp::value(p, "sweep", -0.3, -1.0, 1.0);
    const double      arch       = Sound_dsp::value(p, "arch", 0.45, -1.0, 1.0);
    const double      trill      = Sound_dsp::value(p, "trill", 0.15);
    const double      trill_rate = 5.0 + (Sound_dsp::value(p, "trill_rate", 0.4) * 65.0);
    const double      duet       = Sound_dsp::value(p, "duet", 0.1);
    const double      rasp       = Sound_dsp::value(p, "rasp", 0.04);
    const double      breath     = Sound_dsp::value(p, "breath", 0.03);
    const double      rhythm     = Sound_dsp::value(p, "rhythm", 0.12);
    const double      variation  = Sound_dsp::value(p, "variation", 0.25);

    // Repeat a contour with alternating answers and seeded drift, rather than choosing unrelated notes
    std::vector<double> weights;
    double              total = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        const double weight = 1.0 + (rhythm * (random() - 0.5) * 1.1);
        weights.push_back(weight);
        total += weight;
    }
    std::vector<Syllable> syllables;
    double                offset = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        const double syllable_length = (weights[index] / total) * length;
        const double answer          = ((index % 2) != 0) ? -0.6 : 0.15;
        const double shift           = variation * (answer + ((random() - 0.5) * 0.2));
        const double curvature       = 1.0 + (variation * (random() - 0.5) * 0.5);
        const double syllable_phase  = random() * tau;
        syllables.push_back(
            Syllable{
                .start     = offset,
                .active    = js::max(1.0, syllable_length * (1.0 - gap)),
                .shift     = shift,
                .curvature = curvature,
                .phase     = syllable_phase
            }
        );
        offset += syllable_length;
    }

    double                      phase     = random() * tau;
    double                      second    = random() * tau;
    double                      noise_low = 0.0;
    std::size_t                 call      = 0;
    const std::array<double, 2> radii{js::exp((-js::pi * 260.0) / rate), js::exp((-js::pi * 480.0) / rate)};
    std::array<double, 2>       y1{0.0, 0.0};
    std::array<double, 2>       y2{0.0, 0.0};
    const std::array<double, 2> centers = (voice == 3) ? std::array<double, 2>{850.0, 1850.0} : std::array<double, 2>{1550.0, 3200.0};
    std::array<double, 2>       coeff{};
    for (std::size_t band = 0; band < 2; ++band) {
        coeff[band] = 2.0 * radii[band] * js::cos((tau * centers[band]) / rate);
    }

    for (std::size_t i = 0; i < output.size(); ++i) {
        const double position = static_cast<double>(i);
        while (((call + 1) < count) && (position >= syllables[call + 1].start)) {
            ++call;
        }
        const Syllable& syllable = syllables[call];
        const double    local    = position - syllable.start;
        const double    u        = js::min(1.0, local / syllable.active);
        const double    attack   = js::max(35.0, syllable.active * ((voice == 4) ? 0.18 : 0.065));
        const double    release  = js::max(70.0, syllable.active * ((voice == 3) ? 0.4 : 0.2));
        double          envelope = js::max(0.0, js::min(1.0, local / attack, (syllable.active - local) / release));
        envelope *= (voice == 4) ? js::pow(js::sin(js::pi * u), 0.6) : (0.88 + (0.12 * js::sin(js::pi * u)));
        const double tremor    = js::sin(((tau * trill_rate * local) / rate) + syllable.phase);
        const double contour   = (sweep * (u - 0.5) * 1.8) + (arch * js::sin(js::pi * u) * syllable.curvature) + syllable.shift;
        const double irregular = rasp * ((0.035 * js::sin(phase * 0.47)) + (0.022 * js::sin(second * 0.31)));
        const double frequency = js::min(10500.0, pitch * js::pow(2.0, contour + (trill * 0.2 * tremor) + irregular));
        phase  += (tau * frequency) / rate;
        second += (tau * js::min(11500.0, frequency * (1.12 + (0.15 * js::sin(js::pi * u)) + (duet * 0.35)))) / rate;
        const double noise = (random() * 2.0) - 1.0;
        noise_low += (noise - noise_low) * 0.13;
        const double modulation = (voice == 1) ? (duet * 1.15 * js::sin(second)) : 0.0;
        double       source     = js::sin(phase + modulation);
        if (voice == 2) {
            source = (0.7 * js::sin(phase + (0.8 * js::sin(phase)))) + (0.23 * js::sin(phase * 2.0)) + (0.12 * js::sin(phase * 3.0));
        }
        if (voice == 3) {
            source = (0.55 * js::sin(phase + (1.3 * js::sin(phase)))) + (0.3 * js::sin(phase * 0.5)) + (rasp * noise_low);
        }
        if (voice == 4) {
            source = (0.88 * js::sin(phase)) + (0.1 * js::sin(phase * 2.0));
        }
        source += (duet * 0.28 * js::sin(second)) + (rasp * 0.2 * js::sin(phase * 0.5) * (0.65 + (0.35 * js::sin(phase * 0.19))));
        double resonant = 0.0;
        for (std::size_t band = 0; band < 2; ++band) {
            const double sample = ((1.0 - radii[band]) * source) + (coeff[band] * y1[band]) - (js::pow(radii[band], 2.0) * y2[band]);
            y2[band] = y1[band];
            y1[band] = sample;
            resonant += sample;
        }
        if ((voice == 2) || (voice == 3)) {
            source = (source * 0.62) + (resonant * 0.85);
        }
        source = (source * (1.0 - (breath * 0.45))) + (breath * (noise - noise_low) * 0.25);
        const double pulse = 1.0 - (trill * 0.35) + (trill * 0.35 * tremor);
        output[i] = js::fround(source * envelope * pulse * 0.65);
    }
    return Sound_dsp::finish(std::move(output), volume);
}

} // namespace erhe::bfxr
