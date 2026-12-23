#include "erhe_bfxr/synths/transfxr.hpp"

#include "erhe_bfxr/bfxr_waveforms.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/preset_family.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace erhe::bfxr {

namespace {

[[nodiscard]] auto get_families() -> const std::vector<Preset_family>&
{
    static const std::vector<Preset_family> families = load_preset_families(get_definitions().get_synth("Transfxr").json->at("preset_families"));
    return families;
}

// name.replace(/ /g, '')
[[nodiscard]] auto remove_spaces(std::string text) -> std::string
{
    std::erase(text, ' ');
    return text;
}

// js/audio/Transfxr_DSP.js

[[nodiscard]] auto get_frequency(const double value) -> double
{
    return 40.0 * js::pow(2.0, value * 7.0);
}

[[nodiscard]] auto get_cutoff(const double value) -> double
{
    return 100.0 * js::pow(160.0, value);
}

// Transfxr_DSP.curves; a name that is no curve is Linear
[[nodiscard]] auto evaluate_curve(const std::string_view curve, double t) -> double
{
    if (curve == "Ease In") {
        return t * t;
    }
    if (curve == "Ease Out") {
        return 1.0 - ((1.0 - t) * (1.0 - t));
    }
    if (curve == "Smooth") {
        return t * t * (3.0 - (2.0 * t));
    }
    if (curve == "Triangle") {
        return 1.0 - js::abs((2.0 * t) - 1.0);
    }
    if (curve == "Pulse") {
        return (1.0 - js::cos(2.0 * js::pi * t)) / 2.0;
    }
    if (curve == "Bounce") {
        // Ease-out bounce, bounded and ending exactly at the second state
        if (t < (1.0 / 2.75)) {
            return 7.5625 * t * t;
        }
        if (t < (2.0 / 2.75)) {
            t -= 1.5 / 2.75;
            return (7.5625 * t * t) + 0.75;
        }
        if (t < (2.5 / 2.75)) {
            t -= 2.25 / 2.75;
            return (7.5625 * t * t) + 0.9375;
        }
        t -= 2.625 / 2.75;
        return (7.5625 * t * t) + 0.984375;
    }
    if (curve == "Steps") {
        return js::min(1.0, js::floor(t * 5.0) / 4.0);
    }
    return t;
}

[[nodiscard]] auto evaluate_transition(const Transition& value, const double t) -> double
{
    return value.start + ((value.end - value.start) * evaluate_curve(value.curve, t));
}

// The Bfxr wave type of a waveType or waveTo value
[[nodiscard]] auto make_waveform(const double wave) -> Bfxr_waveform
{
    constexpr std::array<int, 12> types{2, 4, 1, 0, 8, 6, 7, 3, 11, 9, 5, 10};
    const double type = js::read(types, wave);
    return Bfxr_waveform{js::is_nan(type) ? 2 : static_cast<int>(type)};
}

} // anonymous namespace

// js/synths/Transfxr.js

Transfxr::Transfxr()
    : Synth{"Transfxr"}
{
    for (const nlohmann::ordered_json& example : get_definition().json->at("examples")) {
        const std::string id = example.at("id").get<std::string>();
        add_generator("generate_" + id, [this, id](Random& math_random) { generate_example(id, math_random); });
    }
    for (const Preset_family& family : get_families()) {
        const std::string id = family.id;
        add_generator("generate_family_" + id, [this, id](Random& math_random) { generate_family(id, math_random); });
    }
    add_generator("generate_morph", [this](Random& math_random) { generate_morph(math_random); });
}

void Transfxr::apply_params(const Params& params, const Locks locks)
{
    Params                  input  = params;
    const Transition* const noise  = params.find_transition("noise");
    const Parameter_value*  target = params.find("waveTo");
    if (
        (noise != nullptr) &&
        ((target == nullptr) || (target->as_number() == -1.0)) &&
        ((noise->start > 0.0) || (noise->end > 0.0))
    ) {
        // Saved sounds from before waveform morphing used a separate white-noise blend
        input.set("waveTo", 7.0);
        input.set("morph", *noise);
    }
    const bool is_whole_sound = std::ranges::all_of(
        std::array<std::string_view, 6>{"waveType", "duration", "pitch", "tone", "vibrato", "level"},
        [&input](const std::string_view key) { return input.contains(key); }
    );
    if (is_whole_sound) {
        const Params defaults = default_params();
        for (const std::string_view key : {"waveTo", "morph"}) {
            if (!input.contains(key)) {
                set_param(key, *defaults.find(key), locks);
            }
        }
    }
    // File input is data, not a guarantee of finite, in-range controls
    for (const Parameter_definition& info : get_definition().parameters) {
        if (const Parameter_value* const value = input.find(info.name); value != nullptr) {
            set_param(info.name, *value, locks);
        }
    }
}

auto Transfxr::accepts_unknown_params() const -> bool
{
    return false;
}

void Transfxr::generate_example(const std::string_view id, Random& math_random)
{
    for (const nlohmann::ordered_json& example : get_definition().json->at("examples")) {
        if (example.at("id").get<std::string>() != id) {
            continue;
        }
        reset_params(Locks::respect);
        const double shift = (math_random() - 0.5) * 0.045;
        for (const auto& [key, value] : example.at("params").items()) {
            if (value.is_array()) {
                const double offset = (key == "pitch") ? shift : 0.0;
                set_param(
                    key,
                    Transition{
                        .start = value.at(0).get<double>() + offset,
                        .end   = value.at(1).get<double>() + offset,
                        .curve = (value.size() > 2) ? value.at(2).get<std::string>() : std::string{"Linear"}
                    },
                    Locks::respect
                );
            } else {
                set_param(key, value.get<double>(), Locks::respect);
            }
        }
        return;
    }
}

void Transfxr::generate_family(const std::string_view id, Random& math_random)
{
    const std::vector<Preset_family>& families = get_families();
    const auto                        family   = std::ranges::find(families, id, &Preset_family::id);
    ERHE_VERIFY(family != families.end());
    reset_params(Locks::respect);
    apply_params(family->sample(math_random), Locks::respect);
}

void Transfxr::generate_morph(Random& math_random)
{
    create_random_template(math_random);
    const double wave_offset = js::floor(math_random() * 11.0);
    set_param("waveTo", js::mod(get_number("waveType") + 1.0 + wave_offset, 12.0), Locks::respect);
    constexpr std::array<const char*, 4> c_curves{"Smooth", "Ease In", "Ease Out", "Pulse"};
    const std::size_t curve = static_cast<std::size_t>(js::floor(math_random() * 4.0));
    set_param("morph", Transition{.start = 0.0, .end = 1.0, .curve = c_curves[curve]}, Locks::respect);
    set_param("tone", Transition{.start = 0.8, .end = 0.75 + (math_random() * 0.25), .curve = "Smooth"}, Locks::respect);
    set_param("duration", 0.5 + (math_random() * 1.2), Locks::respect);
}

auto Transfxr::create_random_template(Random& math_random) -> std::string
{
    const std::vector<Preset_family>& families = get_families();
    const Preset_family& family = families[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(families.size())))];
    generate_family(family.id, math_random);
    return remove_spaces(family.name);
}

void Transfxr::randomize_params(Random& math_random)
{
    Synth::randomize_params(math_random);
    set_param("duration", 0.15 + (math_random() * 1.65), Locks::respect);
    const double attack = math_random();
    set_param("attack", attack * get_number("duration") * 0.25, Locks::respect);
    const double release = math_random();
    set_param("release", release * get_number("duration") * 0.6, Locks::respect);
    const double start = 0.4 + (math_random() * 0.6);
    const double end   = 0.15 + (math_random() * 0.75);
    set_param("level", Transition{.start = start, .end = end, .curve = "Linear"}, Locks::respect);
}

auto Transfxr::format_transition_value(const std::string_view name, const double value) const -> std::string
{
    if (name == "pitch") {
        return js::number_to_string(js::round(get_frequency(value))) + " Hz";
    }
    if (name == "tone") {
        const double hz = get_cutoff(value);
        return (hz < 1000.0) ? (js::number_to_string(js::round(hz)) + " Hz") : (js::to_fixed(hz / 1000.0, 1) + " kHz");
    }
    return js::number_to_string(js::round(value * 100.0)) + "%";
}

auto Transfxr::evaluate_transition_curve(const std::string_view curve, const double t) const -> double
{
    return evaluate_curve(curve, t);
}

auto Transfxr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::morph;
}

// Transfxr_DSP.render(): a continuous voice whose controls move along curves between two states
auto Transfxr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       duration = p.get_number("duration");
    const double       count    = js::max(2.0, js::round(duration * rate));
    const double       delay    = js::round(js::min(0.24, js::max(0.075, duration * 0.23)) * rate);
    const double       feedback = p.get_number("echo") * 0.65;
    const double       repeats  = (feedback > 0.0) ? js::ceil(js::log(0.0001) / js::log(feedback)) : 0.0;
    const double       tail     = repeats * delay;
    std::vector<float> output   = Sound_dsp::make_buffer(count + tail);

    constexpr std::size_t control_count = 4;
    constexpr std::array<std::string_view, control_count> controls{"pitch", "tone", "vibrato", "level"};
    std::array<Transition, control_count> envelopes;
    std::array<double,     control_count> values{};
    for (std::size_t j = 0; j < control_count; ++j) {
        const Transition* const transition = p.find_transition(controls[j]);
        envelopes[j] = (transition != nullptr) ? *transition : Transition{};
        values   [j] = envelopes[j].start;
    }
    const double  attack    = js::max(0.003, p.get_number("attack")) * rate;
    const double  release   = js::max(0.006, p.get_number("release")) * rate;
    const double  damping   = 1.0 / (0.707 + (p.get_number("resonance") * 5.0));
    Bfxr_waveform waveform  = make_waveform(p.get_number("waveType"));
    const double  wave_to   = p.get_number("waveTo");
    std::optional<Bfxr_waveform> destination;
    if (js::is_finite(wave_to) && (js::floor(wave_to) == wave_to) && (wave_to >= 0.0)) {
        destination.emplace(make_waveform(wave_to));
    }
    const Transition* const given_morph = p.find_transition("morph");
    const Transition        morph       = (given_morph != nullptr) ? *given_morph : Transition{.start = 0.0, .end = 1.0, .curve = "Smooth"};
    double blend = (given_morph != nullptr) ? given_morph->start : 0.0;
    double phase = 0.0;
    double ic1   = 0.0;
    double ic2   = 0.0;
    for (std::size_t i = 0; static_cast<double>(i) < count; ++i) {
        const double position = static_cast<double>(i);
        const double t        = position / (count - 1.0);
        if (destination.has_value()) {
            blend += (evaluate_transition(morph, t) - blend) * 0.012;
        }
        // Two millisecond smoothing avoids clicks with stepped transitions
        for (std::size_t j = 0; j < control_count; ++j) {
            values[j] += (evaluate_transition(envelopes[j], t) - values[j]) * 0.012;
        }
        const auto [pitch, tone, vibrato, level] = values;
        const double frequency = get_frequency(pitch) * js::pow(2.0, js::sin((position / rate) * js::pi * 16.0) * vibrato * 0.16);
        const double step      = frequency / (rate * 2.0);
        const double g         = js::tan((js::pi * get_cutoff(tone)) / (rate * 2.0));
        const double a1        = 1.0 / (1.0 + (g * (g + damping)));
        double       sample    = 0.0;
        // Oversampled oscillator and topology-preserving state-variable filter
        for (int sub = 0; sub < 2; ++sub) {
            const double source = waveform(phase, step);
            const double osc    = destination.has_value() ? ((source * (1.0 - blend)) + (destination.value()(phase, step) * blend)) : source;
            phase = js::mod(phase + step, 1.0);
            const double v1 = a1 * (ic1 + (g * (osc - ic2)));
            const double v2 = ic2 + (g * v1);
            ic1 = (2.0 * v1) - ic1;
            ic2 = (2.0 * v2) - ic2;
            sample += v2 * 0.5;
        }
        const double fade = js::min(1.0, position / attack) * js::min(1.0, (count - 1.0 - position) / release);
        output[i] = js::fround(js::tanh(sample * 1.4) * level * fade);
    }
    // Echo remains outside the voice envelope, so the last note can ring out
    for (std::size_t i = 0; i < output.size(); ++i) {
        if (static_cast<double>(i) >= delay) {
            const std::size_t source = i - static_cast<std::size_t>(delay);
            output[i] = js::fround(static_cast<double>(output[i]) + (static_cast<double>(output[source]) * feedback));
        }
    }
    const double length        = static_cast<double>(output.size());
    const double master_volume = p.get_number("masterVolume");
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double fade = (tail != 0.0) ? js::min(1.0, (length - 1.0 - static_cast<double>(i)) / 256.0) : 1.0;
        output[i] = js::fround(js::tanh(static_cast<double>(output[i])) * master_volume * 0.95 * fade);
    }
    return output;
}

} // namespace erhe::bfxr
