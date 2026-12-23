#include "erhe_bfxr/synths/breathr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

constexpr std::array<std::string_view, 11> c_complete_save_keys{
    "duration", "cycles", "effort", "inhale", "hold", "throat", "rasp", "flutter", "space", "seed", "masterVolume"
};

[[nodiscard]] auto is_single_breath(const Recipe& recipe) -> bool
{
    return std::ranges::any_of(
        recipe.values,
        [](const Recipe_value& entry) { return (entry.name == "mode") && !entry.is_array && (entry.numbers.front() == 0.0); }
    );
}

} // anonymous namespace

// js/synths/Breathr.js

Breathr::Breathr()
    : Preset_synth{"Breathr"}
{
}

auto Breathr::param_is_hidden(const std::string_view name) const -> bool
{
    return (get_number("mode") == 0.0)
        ? ((name == "cycles") || (name == "inhale") || (name == "hold"))
        : (name == "direction");
}

auto Breathr::create_random_template(Random& math_random) -> std::string
{
    std::vector<const Recipe*> singles;
    for (const Recipe& recipe : get_definition().recipes) {
        if (is_single_breath(recipe)) {
            singles.push_back(&recipe);
        }
    }
    const Recipe& recipe = *singles[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(singles.size())))];
    generate_recipe(recipe.id, math_random);
    return get_file_name(recipe);
}

void Breathr::apply_params(const Params& params, const Locks locks)
{
    const bool complete = std::ranges::all_of(c_complete_save_keys, [&params](const std::string_view key) { return params.contains(key); });
    Preset_synth::apply_params(params, locks);
    // Complete old saves predate the selector; partial edits retain the current choice
    if (complete) {
        if (!params.contains("source")) {
            set_param("source", param_default("source"), locks);
        }
        if (!params.contains("mode")) {
            set_param("mode", 1.0, locks);
        }
        if (!params.contains("direction")) {
            set_param("direction", param_default("direction"), locks);
        }
    }
}

void Breathr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "cycles") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("cycles", js::round(get_number("cycles")));
    }
}

// js/audio/Breathr_DSP.js: turbulent air changes colour with direction; obstructed airways flutter into a snore
auto Breathr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = js::pi * 2.0;
    const double       duration = Sound_dsp::value(p, "duration", 2.7, 0.15, 5.0);
    std::vector<float> out      = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(out.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(out), 0.0);
    }

    // Missing mode retains the original cycle for saved/raw parameter objects
    const bool   single  = js::round(Sound_dsp::value(p, "mode", 1.0, 0.0, 1.0)) == 0.0;
    const double inward  = (1.0 - Sound_dsp::value(p, "direction", 1.0, -1.0, 1.0)) / 2.0;
    Random       random  = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double cycles  = single ? 1.0 : js::round(Sound_dsp::value(p, "cycles", 1.0, 1.0, 10.0));
    const double source  = js::round(Sound_dsp::value(p, "source", 0.0, 0.0, 2.0));
    const double effort  = Sound_dsp::value(p, "effort", 0.55);
    const double inhale  = Sound_dsp::value(p, "inhale", 0.42, 0.1, 0.9);
    const double hold    = Sound_dsp::value(p, "hold", 0.04, 0.0, 0.7);
    const double throat  = Sound_dsp::value(p, "throat", 0.5);
    const double rasp    = Sound_dsp::value(p, "rasp", 0.1);
    const double flutter = Sound_dsp::value(p, "flutter", 0.15);
    const double space   = Sound_dsp::value(p, "space", 0.1);

    const double      slot      = length / cycles;
    const double      in_end    = (1.0 - hold) * inhale * 0.9;
    const double      out_start = in_end + (hold * 0.9) + 0.025;
    const double      out_end   = 0.965;
    const std::size_t delay     = static_cast<std::size_t>(js::round(rate * (0.022 + (space * 0.075))));
    const double      gain      = 1.5 + (effort * 1.5);

    std::vector<double> variations;
    for (int i = 0; static_cast<double>(i) < cycles; ++i) {
        variations.push_back(0.88 + (random() * 0.24));
    }
    const double radius    = js::exp((-js::pi * 550.0) / rate);
    const double r2        = radius * radius;
    const double band_gain = (1.0 - radius) * 1.6;

    double       low         = 0.0;
    double       highpass    = 0.0;
    double       y1          = 0.0;
    double       y2          = 0.0;
    double       previous    = 0.0;
    double       previous2   = 0.0;
    double       wander      = 0.0;
    double       phase       = random() * tau;
    double       coefficient = 0.0;
    double       cutoff      = 0.0;
    double       held_noise  = 0.0;
    const double held_period = js::round(5.0 + (throat * 22.0));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double index      = static_cast<double>(i);
        const double position   = js::mod(index, slot) / slot;
        const double cycle      = js::min(cycles - 1.0, js::floor(index / slot));
        const bool   inhaling   = position < in_end;
        const bool   exhaling   = (position > out_start) && (position < out_end);
        const double blend      = single ? inward : inhaling ? 1.0 : 0.0;
        const double local      = single
            ? (index / js::max(1.0, length - 1.0))
            : inhaling ? (position / in_end) : exhaling ? ((position - out_start) / (out_end - out_start)) : 0.0;
        const double arch       = js::pow(js::max(0.0, js::sin(js::pi * local)), single ? (0.7 + (0.1 * blend)) : inhaling ? 0.8 : 0.7);
        const double shape      = single
            ? (((1.0 - (0.36 * local)) * (1.0 - blend)) + ((0.8 + (0.2 * local)) * blend))
            : inhaling ? (0.8 + (0.2 * local)) : (1.0 - (0.36 * local));
        const double airflow    = arch * shape * variations[static_cast<std::size_t>(cycle)];
        const double noise      = (random() * 2.0) - 1.0;
        wander += (noise - wander) * 0.0025;
        if ((source == 1.0) && (js::mod(index, held_period) == 0.0)) {
            held_noise = (noise > 0.0) ? 0.8 : -0.8;
        }
        const double excitation = (source == 1.0) ? held_noise : noise;
        if ((i % 32) == 0) {
            // Inhale jets are brighter; the mouth and chest soften the released air
            const double air_hz = single
                ? (((750.0 + (effort * 1600.0)) * (1.0 - blend)) + ((2400.0 + (effort * 2700.0)) * blend))
                : inhaling ? (2400.0 + (effort * 2700.0)) : (750.0 + (effort * 1600.0));
            const double hz     = air_hz * (1.0 - (throat * 0.38)) * (0.75 + (airflow * 0.25));
            cutoff      = 1.0 - js::exp((-tau * hz) / rate);
            coefficient = 2.0 * radius * js::cos((tau * (single ? (510.0 + (490.0 * blend)) : inhaling ? 1000.0 : 510.0) * (1.35 - (throat * 0.6))) / rate);
        }
        low      += (excitation - low) * cutoff;
        highpass += (low - highpass) * (1.0 - js::exp((-tau * (single ? (110.0 + (120.0 * blend)) : inhaling ? 230.0 : 110.0)) / rate));
        const double turbulent = low - highpass;
        const double resonant  = (band_gain * (turbulent - previous2)) + (coefficient * y1) - (r2 * y2);
        y2        = y1;
        y1        = resonant;
        previous2 = previous;
        previous  = turbulent;
        phase += (tau * (24.0 + ((1.0 - throat) * 44.0)) * (1.0 + (flutter * 0.3 * js::sin((tau * 2.3 * index) / rate)) + (wander * 0.9))) / rate;
        const double obstruction = (source == 2.0) ? (0.72 + (rasp * 0.27)) : (rasp * 0.22);
        const double flap        = js::pow(js::max(0.0, js::sin(phase)), 3.0);
        const double airway      = 1.0 - obstruction + (obstruction * flap);
        const double tremor      = js::max(0.2, 1.0 + (wander * flutter * 6.0) + (flutter * 0.07 * js::sin((tau * 7.3 * index) / rate)));
        double       envelope    = airflow * tremor;
        if (source == 1.0) {
            envelope = js::round(envelope * 12.0) / 12.0;
        }
        // Snore pressure pulses are driven by turbulent flow, not a sustained vocal note
        const double tissue = (source == 2.0) ? ((flap - 0.212) * rasp * 0.3 * arch) : 0.0;
        out[i] = js::fround((((turbulent * 0.85) + (resonant * 0.8)) * airway + tissue) * envelope * gain);
        if (i >= delay) {
            out[i] = js::fround(static_cast<double>(out[i]) + (static_cast<double>(out[i - delay]) * space * 0.38));
        }
    }
    return Sound_dsp::finish(std::move(out), volume);
}

} // namespace erhe::bfxr
