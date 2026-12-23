#include "erhe_bfxr/synths/zappr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Discharge
{
public:
    double time;
    double life;
    double frequency;
    double gain;
};

} // anonymous namespace

// js/synths/Zappr.js

Zappr::Zappr()
    : Preset_synth{"Zappr"}
{
}

void Zappr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "arcs") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("arcs", js::round(get_number("arcs")));
    }
}

// js/audio/Zappr_DSP.js: seeded leader arcs split into shorter branches over an unstable mains field
auto Zappr::render(Random&) const -> std::vector<float>
{
    const Params&          p              = get_params();
    const double           rate           = Sound_dsp::rate;
    const double           duration       = Sound_dsp::value(p, "duration", 1.2, 0.12, 5.0);
    const double           frames         = js::round(duration * rate);
    std::vector<float>     out            = Sound_dsp::make_buffer(frames);
    const double           arcs           = js::round(Sound_dsp::value(p, "arcs", 7.0, 1.0, 24.0));
    const double           voltage        = Sound_dsp::value(p, "voltage", 0.55);
    const double           branching      = Sound_dsp::value(p, "branching", 0.4);
    const double           crackle        = Sound_dsp::value(p, "crackle", 0.45);
    const double           hum            = Sound_dsp::value(p, "hum", 0.2);
    const double           spark          = Sound_dsp::value(p, "spark", 0.65);
    const double           spread         = Sound_dsp::value(p, "spread", 0.7);
    const double           decay          = Sound_dsp::value(p, "decay", 0.4);
    Random                 random         = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double           tau            = 2.0 * js::pi;
    const double           hum_frequency  = 42.0 + (voltage * 65.0);
    std::vector<Discharge> events;
    const int              arc_count      = static_cast<int>(arcs);
    for (int arc = 0; arc < arc_count; ++arc) {
        const double position  = (arc == 0)
            ? 0.004
            : ((((static_cast<double>(arc) + (random() * 0.65)) / arcs) * duration) * (0.03 + (spread * 0.86)));
        const double life      = 0.008 + (decay * 0.1);
        const double frequency = 400.0 + ((voltage * 4800.0) * (0.6 + (random() * 0.8)));
        const double gain      = 0.55 + (random() * 0.4);
        events.push_back(Discharge{.time = position, .life = life, .frequency = frequency, .gain = gain});
        const int branches = static_cast<int>(js::round(branching * (2.0 + (random() * 5.0))));
        for (int branch = 0; branch < branches; ++branch) {
            const double branch_time      = position + (life * (0.3 + (random() * 2.0)));
            const double branch_life      = life * (0.18 + (random() * 0.55));
            const double branch_frequency = frequency * (0.5 + (random() * 1.2));
            const double branch_gain      = branching * (0.15 + (random() * 0.25));
            events.push_back(Discharge{.time = branch_time, .life = branch_life, .frequency = branch_frequency, .gain = branch_gain});
        }
    }
    double       phase        = 0.0;
    double       crackle_env  = 0.0;
    double       noise_low    = 0.0;
    const double crackle_fall = js::exp(-1.0 / (rate * (0.001 + (decay * 0.014))));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t     = static_cast<double>(i) / rate;
        const double noise = (random() * 2.0) - 1.0;
        noise_low += 0.075 * (noise - noise_low);
        phase += (tau * hum_frequency) / rate;
        if (phase > tau) {
            phase -= tau;
        }
        if (random() < ((crackle * (12.0 + (voltage * 130.0))) / rate)) {
            crackle_env = 0.15 + (random() * 0.55);
        }
        crackle_env *= crackle_fall;
        const double field = (hum * ((js::sin(phase) + (0.28 * js::sin(phase * 3.0))) + (0.15 * js::sin(phase * 7.0)))) * 0.27;
        out[i] = js::fround(
            ((field + ((crackle_env * (noise - noise_low)) * crackle)) * js::min(1.0, t / 0.006)) *
            js::pow(js::max(0.0, 1.0 - (t / duration)), 0.2 + (decay * 0.6))
        );
    }
    for (const Discharge& event : events) {
        const double start       = js::round(event.time * rate);
        const double length      = js::min(frames - start, js::ceil((event.life * rate) * 6.0));
        double       event_phase = random() * tau;
        double       low         = 0.0;
        for (int sample_index = 0; static_cast<double>(sample_index) < length; ++sample_index) {
            const double j     = static_cast<double>(sample_index);
            const double age   = j / rate;
            const double noise = (random() * 2.0) - 1.0;
            event_phase += ((tau * event.frequency) * (0.3 + (0.7 * js::exp(-age / event.life)))) / rate;
            if (event_phase > tau) {
                event_phase -= tau;
            }
            low += 0.2 * (noise - low);
            const double discharge =
                ((0.4 + (spark * 0.5)) * (noise - low)) +
                (js::sin(event_phase + ((js::sin(event_phase * 0.47) * voltage) * 2.0)) * (1.0 - (spark * 0.65)));
            const double restrike = 0.65 + (0.35 * js::max(0.0, js::sin((tau * age) * (75.0 + (voltage * 290.0)))));
            const std::size_t at = static_cast<std::size_t>(start + j);
            out[at] = js::fround(
                static_cast<double>(out[at]) +
                ((((discharge * event.gain) * js::exp(-age / event.life)) * restrike) * js::min(1.0, j / 12.0))
            );
        }
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
