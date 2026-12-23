#include "erhe_bfxr/synths/pluckr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Matter
{
public:
    double life;
    double average;
    double filter;
    double bright;
    double excite;
    double dispersion;
    int    stages;
};

class Pluck_string
{
public:
    std::vector<float>   buffer;
    std::size_t          index{0};
    double               previous     {0.0};
    double               low          {0.0};
    double               allpass      {0.0};
    double               allpass_input{0.0};
    std::array<float, 2> wave_inputs  {};
    std::array<float, 2> wave_outputs {};
    double               fraction     {0.0};
    double               feedback     {0.0};
    double               start        {0.0};
};

} // anonymous namespace

// js/synths/Pluckr.js

Pluckr::Pluckr()
    : Preset_synth{"Pluckr"}
{
}

void Pluckr::apply_params(const Params& params, const Locks locks)
{
    constexpr std::array<std::string_view, 11> complete_keys{
        "duration", "pitch", "strings", "damping", "brightness", "pluck", "coupling", "strum", "inharmonic", "seed", "masterVolume"
    };
    const bool complete = std::ranges::all_of(complete_keys, [&params](const std::string_view key) { return params.contains(key); });
    if (complete) {
        const Params defaults = default_params();
        for (const std::string_view key : {"material", "tremolo", "tremoloRate", "vibrato"}) {
            if (!params.contains(key)) {
                set_param(key, *defaults.find(key), locks);
            }
        }
    }

    // Retired Gravity snapshots become glass strings with explicit modulation.
    if (params.get_number("material") != 5.0) {
        Preset_synth::apply_params(params, locks);
        return;
    }
    Params migrated = params;
    migrated.set("material", 4);
    // ?? replaces a missing value and null
    const auto set_if_nullish = [&migrated](const std::string_view name, const double fallback) {
        const Parameter_value* const value = migrated.find(name);
        const Other_value* const     other = (value != nullptr) ? value->find_other() : nullptr;
        if ((value == nullptr) || ((other != nullptr) && (other->json == "null"))) {
            migrated.set(name, fallback);
        }
    };
    set_if_nullish("tremolo", 0.35);
    set_if_nullish("tremoloRate", 1.7);
    Preset_synth::apply_params(migrated, locks);
}

void Pluckr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "strings") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("strings", js::round(get_number("strings")));
    }
}

// js/audio/Pluckr_DSP.js: material-dependent waveguide strings share a damped bridge and shaped pluck
auto Pluckr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       duration = Sound_dsp::value(p, "duration", 1.8, 0.15, 5.0);
    std::vector<float> out      = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(out.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(out), 0.0);
    }

    Random       random     = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const int    count      = static_cast<int>(js::round(Sound_dsp::value(p, "strings", 3.0, 1.0, 8.0)));
    const int    material   = static_cast<int>(js::round(Sound_dsp::value(p, "material", 0.0, 0.0, 5.0)));
    const double pitch      = 55.0 * js::pow(2.0, Sound_dsp::value(p, "pitch", 0.5) * 4.0);
    const double damping    = Sound_dsp::value(p, "damping", 0.25);
    const double brightness = Sound_dsp::value(p, "brightness", 0.6);
    const double coupling   = Sound_dsp::value(p, "coupling", 0.15);
    const double strum      = Sound_dsp::value(p, "strum", 0.2);
    const double pluck      = Sound_dsp::value(p, "pluck", 0.3);
    const double inharmonic = Sound_dsp::value(p, "inharmonic", 0.05);
    const double tremolo    = Sound_dsp::value(p, "tremolo", 0.0);
    const double vibrato    = Sound_dsp::value(p, "vibrato", 0.0);
    const double speed      = Sound_dsp::value(p, "tremoloRate", 4.0, 0.2, 12.0);

    // Flexible fibres lose high frequencies; rigid filaments disperse travelling waves.
    static constexpr std::array<Matter, 6> matters{{
        {.life = 1.0,   .average = 0.5,  .filter = 0.18, .bright = 0.8,  .excite = 1.0,  .dispersion = 0.0,   .stages = 0},
        {.life = 1.45,  .average = 0.14, .filter = 0.65, .bright = 0.35, .excite = 1.5,  .dispersion = 0.2,   .stages = 1},
        {.life = 0.62,  .average = 0.55, .filter = 0.12, .bright = 0.5,  .excite = 0.6,  .dispersion = 0.6,   .stages = 1},
        {.life = 0.075, .average = 0.65, .filter = 0.1,  .bright = 0.28, .excite = 0.35, .dispersion = 0.4,   .stages = 1},
        {.life = 1.3,   .average = 0.06, .filter = 0.85, .bright = 0.15, .excite = 1.8,  .dispersion = -0.72, .stages = 2},
        {.life = 0.95,  .average = 0.25, .filter = 0.4,  .bright = 0.5,  .excite = 1.1,  .dispersion = -0.45, .stages = 2}
    }};
    const Matter&                   matter = matters[static_cast<std::size_t>(material)];
    static constexpr std::array<double, 8> notes{0.0, 7.0, 12.0, 16.0, 19.0, 24.0, 28.0, 31.0};
    std::vector<Pluck_string>       strings;
    const double                    gain = 0.65 / js::sqrt(static_cast<double>(count));
    for (int s = 0; s < count; ++s) {
        const double frequency        = pitch * js::pow(2.0, (notes[static_cast<std::size_t>(s)] / 12.0) + ((random() - 0.5) * inharmonic * 0.07));
        const double period           = rate / frequency;
        const double omega            = (2.0 * js::pi) / period;
        const double a                = matter.dispersion;
        const double dispersion_delay =
            (static_cast<double>(matter.stages * 2) * js::atan2((1.0 - a) * js::sin(omega / 2.0), (1.0 + a) * js::cos(omega / 2.0))) / omega;
        const double desired  = js::max(2.0, period - matter.average - dispersion_delay);
        const double delay    = js::max(2.0, js::floor(desired));
        Pluck_string string{};
        string.buffer = Sound_dsp::make_buffer(delay);
        double       low      = 0.0;
        double       mean     = 0.0;
        const double location = 0.05 + (pluck * 0.9);
        for (std::size_t i = 0; i < string.buffer.size(); ++i) {
            low += ((random() * 2.0) - 1.0 - low) * js::min(1.0, (0.05 + (brightness * 0.9)) * matter.excite);
            const double x        = static_cast<double>(i) / delay;
            const double triangle = (x < location) ? (x / location) : ((1.0 - x) / (1.0 - location));
            string.buffer[i] = js::fround((low * 0.75) + ((triangle - 0.5) * (1.0 - brightness) * 0.75));
            mean += static_cast<double>(string.buffer[i]);
        }
        mean /= delay;
        for (float& sample : string.buffer) {
            sample = js::fround(static_cast<double>(sample) - mean);
        }
        // Clamp the physical loop before deriving its fractional-delay coefficient.
        string.fraction = (1.0 - (desired - delay)) / (1.0 + (desired - delay));
        string.feedback = js::exp(-3.0 / (frequency * (0.07 + (js::pow(1.0 - damping, 2.0) * 4.0)) * matter.life));
        string.start    = js::round(static_cast<double>(s) * strum * js::min(rate * 0.11, (length / js::max(1.0, static_cast<double>(count))) * 0.65));
        strings.push_back(std::move(string));
    }

    double bridge = 0.0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double position    = static_cast<double>(i);
        double       sum         = 0.0;
        double       bridge_next = 0.0;
        const double dispersion  = matter.dispersion + ((material == 5) ? (0.22 * js::sin((2.0 * js::pi * 1.7 * position) / rate)) : 0.0);
        for (Pluck_string& string : strings) {
            if (position < string.start) {
                continue;
            }
            const double current  = string.buffer[string.index];
            const double averaged = (current * (1.0 - matter.average)) + (string.previous * matter.average);
            string.previous = current;
            string.low += (averaged - string.low) * (matter.filter + (brightness * matter.bright));
            const double input     = string.low;
            double       dispersed = (string.fraction * input) + string.allpass_input - (string.fraction * string.allpass);
            string.allpass_input = input;
            string.allpass       = dispersed;
            for (int stage = 0; stage < matter.stages; ++stage) {
                const std::size_t k    = static_cast<std::size_t>(stage);
                const double      next = (dispersion * dispersed) + static_cast<double>(string.wave_inputs[k]) - (dispersion * static_cast<double>(string.wave_outputs[k]));
                string.wave_inputs [k] = js::fround(dispersed);
                string.wave_outputs[k] = js::fround(next);
                dispersed = next;
            }
            string.buffer[string.index] = js::fround(string.feedback * ((dispersed * (1.0 - (coupling * 0.025))) + (bridge * coupling * 0.025)));
            ++string.index;
            if (string.index == string.buffer.size()) {
                string.index = 0;
            }
            sum         += current;
            bridge_next += current;
        }
        bridge = bridge_next / static_cast<double>(count);
        // Preserve the exact legacy render when pitch motion is disabled.
        const double level = (vibrato > 0.0) ? 1.0 : (1.0 - (tremolo * (0.5 - (0.5 * js::cos((2.0 * js::pi * speed * position) / rate)))));
        out[i] = js::fround(sum * gain * level);
    }

    // A smooth varying delay bends pitch without changing the string's decay or material.
    // Keep tremolo after this stage so its depth always means volume alone.
    if (vibrato > 0.0) {
        const std::vector<float> dry   = out;
        const double             depth = ((js::pow(2.0, (vibrato * 0.75) / 12.0) - 1.0) * rate) / (2.0 * js::pi * speed);
        for (std::size_t i = 0; i < out.size(); ++i) {
            const double time     = static_cast<double>(i);
            const double motion   = 0.5 - (0.5 * js::cos((2.0 * js::pi * speed * time) / rate));
            const double position = js::max(0.0, time - (depth * 2.0 * motion));
            const double index    = js::floor(position);
            const double fraction = position - index;
            const double first    = js::read(dry, index);
            const double second   = js::read(dry, js::min(index + 1.0, static_cast<double>(dry.size()) - 1.0));
            out[i] = js::fround(((first * (1.0 - fraction)) + (second * fraction)) * (1.0 - (tremolo * motion)));
        }
    }
    return Sound_dsp::finish(std::move(out), volume);
}

} // namespace erhe::bfxr
