#include "erhe_bfxr/synths/jinglr.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/audio/Jinglr_DSP.js: a small score is saved with every jingle, playback never invents new notes

constexpr std::size_t c_max_phrase_length = 4096;
constexpr std::size_t c_max_notes         = 12;

class Note
{
public:
    std::optional<double> degree; // no value is a rest
    double                beats;
};

class Note_event
{
public:
    std::optional<double> midi;
    double                frequency;
    double                start;
    double                duration;
};

class Score
{
public:
    std::vector<Note_event> events;
    double                  duration;
};

class Voice
{
public:
    double instrument;
    double seed;
    double attack;
    double release;
    double damping;
    double slope;
    double color;
    double hollow;
    double filter;
    double body;
    double modulation;
    double mod_ratio;
    double spread;
    double pick;
};

class Partial
{
public:
    double step;
    double gain;
    double falloff;
    double offset;
};

[[nodiscard]] auto to_number(const nlohmann::ordered_json& note, const char* const key, const double fallback, const double low, const double high) -> double
{
    const auto i = note.find(key); // end() for a note that is no object
    if ((i == note.end()) || !i->is_number()) {
        return fallback;
    }
    const double value = i->get<double>();
    return js::is_finite(value) ? Sound_dsp::clamp(value, low, high) : fallback;
}

// Jinglr_DSP.phrase(); nullptr stands for a value that is no string
[[nodiscard]] auto read_phrase(const std::string* const value) -> std::vector<Note>
{
    std::string                           error;
    std::optional<nlohmann::ordered_json> parsed;
    if ((value != nullptr) && (js::slice(*value, c_max_phrase_length).size() == value->size())) {
        parsed = js::parse(*value, error);
    }
    if (!parsed.has_value() || !parsed->is_array() || parsed->empty()) {
        // Jinglr_DSP.defaultPhrase is the default of the parameter
        const Synth_definition& definition = get_definitions().get_synth("Jinglr");
        parsed = js::parse(*definition.find_parameter("phrase")->default_value.find_text(), error);
    }
    const nlohmann::ordered_json& notes = parsed.value();
    std::vector<Note>             result;
    for (std::size_t index = 0; index < std::min(notes.size(), c_max_notes); ++index) {
        const nlohmann::ordered_json& note   = notes[index];
        const auto                    degree = note.find("degree");
        Note                          out{.degree = {}, .beats = js::round(to_number(note, "beats", 0.5, 0.25, 2.0) * 4.0) / 4.0};
        if ((degree == note.end()) || !degree->is_null()) {
            out.degree = js::round(to_number(note, "degree", 0.0, -7.0, 14.0));
        }
        result.push_back(out);
    }
    return result;
}

[[nodiscard]] auto write_phrase(const std::vector<Note>& notes) -> std::string
{
    nlohmann::ordered_json json = nlohmann::ordered_json::array();
    for (const Note& note : notes) {
        nlohmann::ordered_json entry = nlohmann::ordered_json::object();
        entry["degree"] = note.degree.has_value() ? nlohmann::ordered_json(note.degree.value()) : nlohmann::ordered_json(nullptr);
        entry["beats"]  = note.beats;
        json.push_back(std::move(entry));
    }
    return js::stringify(json);
}

[[nodiscard]] auto to_midi(const std::optional<double> degree, const Params& params) -> std::optional<double>
{
    static const std::array<std::vector<double>, 4> scales{{
        {0.0, 2.0, 4.0, 5.0, 7.0, 9.0, 11.0},
        {0.0, 2.0, 3.0, 5.0, 7.0, 8.0, 10.0},
        {0.0, 2.0, 4.0, 7.0, 9.0},
        {0.0, 2.0, 3.0, 5.0, 7.0, 9.0, 10.0}
    }};
    if (!degree.has_value()) {
        return {};
    }
    const std::vector<double>& scale  = scales[static_cast<std::size_t>(js::round(Sound_dsp::value(params, "scale", 0.0, 0.0, 3.0)))];
    const double               octave = js::round(Sound_dsp::value(params, "octave", 4.0, 3.0, 6.0));
    const double               key    = js::round(Sound_dsp::value(params, "key", 0.0, 0.0, 11.0));
    const double               size   = static_cast<double>(scale.size());
    const double               index  = js::mod(js::mod(degree.value(), size) + size, size);
    return ((octave + 1.0) * 12.0) + key + (js::floor(degree.value() / size) * 12.0) + js::read(scale, index);
}

[[nodiscard]] auto make_schedule(const Params& params) -> Score
{
    const double            beat   = 60.0 / Sound_dsp::value(params, "tempo", 140.0, 60.0, 220.0);
    const double            swing  = Sound_dsp::value(params, "swing", 0.0, 0.0, 0.6);
    double                  cursor = 0.0;
    const Parameter_value*  value  = params.find("phrase");
    const std::vector<Note> phrase = read_phrase((value != nullptr) ? value->find_text() : nullptr);
    std::vector<Note_event> events;
    for (std::size_t index = 0; index < phrase.size(); ++index) {
        const Note& note = phrase[index];
        // Swing redistributes each pair's time, even when its beat values differ
        const std::size_t pair     = (index / 2) * 2;
        const double      shift    = ((pair + 1) < phrase.size()) ? (js::min(phrase[pair].beats, phrase[pair + 1].beats) * swing) : 0.0;
        const double      duration = (note.beats + (((index % 2) != 0) ? -shift : shift)) * beat;
        const std::optional<double> midi = to_midi(note.degree, params);
        events.push_back(
            Note_event{
                .midi      = midi,
                .frequency = midi.has_value() ? (440.0 * js::pow(2.0, (midi.value() - 69.0) / 12.0)) : 0.0,
                .start     = cursor,
                .duration  = duration
            }
        );
        cursor += duration;
    }
    return Score{.events = std::move(events), .duration = cursor};
}

// Each code describes a whole instrument, not a pitch offset or a new melody
[[nodiscard]] auto make_voice(const Params& params) -> Voice
{
    const double instrument = js::round(Sound_dsp::value(params, "instrument", 0.0, 0.0, 7.0));
    const double seed       = js::round(Sound_dsp::value(params, "instrumentSeed", 42731.0, 0.0, 99999.0));
    Random       random     = Sound_dsp::rng(((instrument * 100000.0) + seed + 1.0) / 800001.0);
    static constexpr std::array<std::array<double, 2>, 8> attack_ranges{{
        {0.001, 0.012}, {0.001, 0.006}, {0.001, 0.009}, {0.006, 0.04},
        {0.001, 0.012}, {0.012, 0.06},  {0.001, 0.015}, {0.025, 0.12}
    }};
    const std::array<double, 2>& attack = attack_ranges[static_cast<std::size_t>(instrument)];
    Voice voice{};
    voice.instrument = instrument;
    voice.seed       = seed;
    voice.attack     = attack[0] + (random() * (attack[1] - attack[0]));
    voice.release    = 0.6 + (random() * 0.85);
    voice.damping    = 0.45 + (random() * 1.9);
    voice.slope      = 0.65 + (random() * 1.5);
    voice.color      = 0.2 + (random() * 0.75);
    voice.hollow     = random();
    voice.filter     = 1.5 + (random() * 9.0);
    voice.body       = 0.65 + (random() * 0.35);
    voice.modulation = 0.3 + (random() * 3.5);
    voice.mod_ratio  = 1.0 + js::floor(random() * 4.0);
    voice.spread     = 0.001 + (random() * 0.005);
    voice.pick       = 0.08 + (random() * 0.4);
    return voice;
}

void add_partials(std::vector<Partial>& partials, const Voice& voice, const double frequency, const double brightness, const double decay)
{
    const double rate = Sound_dsp::rate;
    const auto add_partial = [&partials, &voice, frequency, rate](const double ratio, const double gain, const double falloff, const double offset = 0.0) {
        if ((frequency * ratio) < (rate * 0.45)) {
            partials.push_back(
                Partial{
                    .step    = (js::pi * 2.0 * frequency * ratio) / rate,
                    .gain    = gain,
                    .falloff = js::exp((-falloff * voice.damping) / rate),
                    .offset  = offset
                }
            );
        }
    };
    if (voice.instrument == 0.0) {
        // A plucked harmonic string; bright overtones die away first
        for (int harmonic = 1; harmonic <= 10; ++harmonic) {
            const double h    = static_cast<double>(harmonic);
            const double pick = (harmonic == 1) ? 1.0 : (0.25 + (0.75 * js::abs(js::sin(js::pi * h * voice.pick))));
            add_partial(
                h,
                (pick * js::pow(0.12 + (brightness * 0.85), h - 1.0)) / js::pow(h, voice.slope),
                (1.5 + ((1.0 - decay) * 7.0)) * js::sqrt(h)
            );
        }
    } else if (voice.instrument == 1.0) {
        const std::array<double, 4> ratios{1.0, 2.0 + (voice.color * 1.1), 3.8 + (voice.hollow * 2.3), 7.5 + (voice.color * 2.5)};
        for (std::size_t index = 0; index < ratios.size(); ++index) {
            const double h = static_cast<double>(index);
            add_partial(
                ratios[index],
                (index == 0) ? 0.8 : ((0.1 + (brightness * 0.85)) / js::pow(h + 1.0, voice.slope)),
                (0.7 + ((1.0 - decay) * 5.0)) * (1.0 + (h * 0.6))
            );
        }
    } else if (voice.instrument == 2.0) {
        // A pulse of varying duty, represented by band-limited harmonics
        const double duty = 0.12 + (voice.hollow * 0.38);
        for (int harmonic = 1; harmonic <= 16; ++harmonic) {
            const double h = static_cast<double>(harmonic);
            add_partial(
                h,
                (((0.8 * js::sin(js::pi * h * duty)) / js::sin(js::pi * duty)) * js::pow(0.3 + (brightness * 0.7), h - 1.0)) / js::pow(h, voice.slope),
                0.45 + ((1.0 - decay) * 2.0)
            );
        }
    } else if (voice.instrument == 3.0) {
        add_partial(1.0, 0.8, 0.35 + ((1.0 - decay) * 1.5));
        for (int harmonic = 2; harmonic <= 5; ++harmonic) {
            const double h = static_cast<double>(harmonic);
            add_partial(
                h,
                (brightness * voice.color * 0.5) / js::pow(h - 1.0, voice.slope),
                (0.35 + ((1.0 - decay) * 1.5)) * (1.0 + (h * 0.15))
            );
        }
    } else if (voice.instrument == 4.0) {
        // Hammered keys mix a warm body with short, ringing tine overtones
        for (int harmonic = 1; harmonic <= 8; ++harmonic) {
            const double h = static_cast<double>(harmonic);
            add_partial(
                h,
                ((harmonic == 1) ? 0.85 : ((0.2 + (brightness * 0.7)) * (((harmonic % 2) != 0) ? 0.55 : 1.0))) / js::pow(h, voice.slope),
                (0.8 + ((1.0 - decay) * 4.0)) * (1.0 + (h * 0.3))
            );
        }
        add_partial(4.0 + (voice.color * 0.04), brightness * voice.hollow * 0.35, 12.0 + ((1.0 - decay) * 12.0));
    } else if (voice.instrument == 5.0) {
        // Reed character moves between hollow odd partials and a nasal full spectrum
        for (int harmonic = 1; harmonic <= 12; ++harmonic) {
            const double h         = static_cast<double>(harmonic);
            const double resonance = 1.0 + (voice.color * js::exp(-js::pow((h - (2.0 + (voice.hollow * 4.0))) / 2.0, 2.0)) * 2.0);
            const double even      = ((harmonic % 2) != 0) ? 1.0 : (0.1 + (voice.hollow * 0.85));
            add_partial(
                h,
                (0.65 * resonance * even * js::pow(0.35 + (brightness * 0.65), h - 1.0)) / js::pow(h, voice.slope),
                0.2 + ((1.0 - decay) * 0.8)
            );
        }
    } else if (voice.instrument == 6.0) {
        // An unmodulated center holds the note underneath the changing FM spectrum
        add_partial(1.0, 0.28, 0.5 + ((1.0 - decay) * 3.0));
    } else {
        // Paired detuned partials make a bowed ensemble without moving its center pitch
        for (int harmonic = 1; harmonic <= 10; ++harmonic) {
            const double h    = static_cast<double>(harmonic);
            const double gain = (0.32 * js::pow(0.5 + (brightness * 0.48), h - 1.0)) / js::pow(h, voice.slope);
            add_partial(h * (1.0 - voice.spread), gain, 0.15 + ((1.0 - decay) * 0.6));
            add_partial(h * (1.0 + voice.spread), gain, 0.15 + ((1.0 - decay) * 0.6), voice.color * 2.0);
        }
    }
}

[[nodiscard]] auto melody_seed(const double value) -> double
{
    return js::round((js::is_finite(value) ? Sound_dsp::clamp(value, 0.0, 1.0) : (50000.0 / 99999.0)) * 99999.0) / 99999.0;
}

} // anonymous namespace

// js/synths/Jinglr.js

Jinglr::Jinglr()
    : Preset_synth{"Jinglr"}
{
}

void Jinglr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    if ((locks == Locks::respect) && locked_param(name)) {
        return;
    }
    Parameter_value stored = value;
    if (name == "phrase") {
        stored = write_phrase(read_phrase(value.find_text()));
    }
    if (name == "seed") {
        stored = melody_seed(value.as_number());
    }
    if ((name == "noteCount") || (name == "octave") || (name == "instrumentSeed")) {
        const double number = value.as_number();
        if (js::is_finite(number)) {
            stored = js::round(number);
        }
    }
    Preset_synth::set_param(name, stored, locks);
    if (!m_batching && ((name == "noteCount") || (name == "contour") || (name == "rhythm") || (name == "seed"))) {
        generate_phrase();
    }
}

void Jinglr::apply_params(const Params& params, const Locks locks)
{
    const bool previous = m_batching;
    m_batching = true;
    // Full snapshots from before instrument codes always start at the same voice
    if (params.contains("phrase") && params.contains("seed") && params.contains("instrument") && !params.contains("instrumentSeed")) {
        set_param("instrumentSeed", 42731.0, locks);
    }
    Preset_synth::apply_params(params, locks);
    m_batching = previous;
}

void Jinglr::generate_recipe(const std::string_view id, Random& math_random)
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    if (std::ranges::find(recipes, id, &Recipe::id) == recipes.end()) {
        return;
    }
    reseed_sound([this, id, &math_random]() { Preset_synth::generate_recipe(id, math_random); });
}

void Jinglr::reseed_sound(const std::function<void()>& generate)
{
    const Locked_params locks    = get_locked_params();
    const bool          batching = m_batching;
    const double        melody   = get_number("seed");
    const double        voice    = get_number("instrumentSeed");
    const std::string   phrase{get_params().get_text("phrase")};
    // Presets replace the whole cue, including seeds held by the retired lock buttons
    Locked_params unlocked = locks;
    unlocked.set("phrase",         false);
    unlocked.set("seed",           false);
    unlocked.set("instrument",     false);
    unlocked.set("instrumentSeed", false);
    set_locked_params(std::move(unlocked));
    m_batching = true;

    generate();
    if (get_number("seed") == melody) {
        set_param("seed", js::mod(js::round(melody * 99999.0) + 1.0, 100000.0) / 99999.0, Locks::ignore);
    }
    if (get_number("instrumentSeed") == voice) {
        set_param("instrumentSeed", js::mod(voice + 1.0, 100000.0), Locks::ignore);
    }
    generate_phrase();
    // Short two-note cues have few shapes; avoid immediately repeating one
    for (int attempt = 0; (get_params().get_text("phrase") == phrase) && (attempt < 32); ++attempt) {
        set_param("seed", js::mod(js::round(get_number("seed") * 99999.0) + 1.0, 100000.0) / 99999.0, Locks::ignore);
        generate_phrase();
    }

    set_locked_params(locks);
    m_batching = batching;
}

void Jinglr::after_recipe(const Recipe&, Random& math_random)
{
    generate_phrase();
    generate_instrument(get_number("instrument"), math_random);
}

void Jinglr::generate_instrument(const double type, Random& math_random)
{
    set_param("instrument", type, Locks::respect);
    // A repeat press always makes a different character, including under a fixed RNG
    const double step = 1.0 + js::floor(math_random() * 99999.0);
    set_param("instrumentSeed", js::mod(get_number("instrumentSeed") + step, 100000.0), Locks::respect);
}

void Jinglr::generate_fresh_phrase(Random& math_random)
{
    if (locked_param("phrase")) {
        return;
    }
    const double code = js::round(get_number("seed") * 99999.0);
    const double step = 1.0 + js::floor(math_random() * 99999.0);
    Preset_synth::set_param("seed", js::mod(code + step, 100000.0) / 99999.0, Locks::respect);
    generate_phrase();
}

// generate_phrase() without a fresh seed, which draws no number of Math.random
void Jinglr::generate_phrase()
{
    if (locked_param("phrase")) {
        return;
    }
    if (std::optional<std::string> phrase = compose_phrase(); phrase.has_value()) {
        set_param("phrase", std::move(phrase.value()), Locks::respect);
    }
}

auto Jinglr::compose_phrase() const -> std::optional<std::string>
{
    Random       random = Sound_dsp::rng(melody_seed(get_number("seed")));
    const double count  = js::round(get_number("noteCount"));
    const double span   = 4.0 + js::floor(random() * 5.0);
    const double offset = js::floor(random() * 3.0) - 1.0;
    static const std::array<std::vector<double>, 4> rhythms{{
        {0.5}, {0.75, 0.25}, {0.25, 0.5, 0.25, 0.75}, {1.0, 0.5, 1.0, 1.5}
    }};
    const double      contour     = get_number("contour");
    const double      rhythm      = get_number("rhythm");
    double            wander      = offset;
    std::vector<Note> notes;
    const int         note_count = js::is_finite(count) ? static_cast<int>(js::clamp(count, 0.0, 4096.0)) : 0;
    for (int note_index = 0; note_index < note_count; ++note_index) {
        const double index    = static_cast<double>(note_index);
        const double position = index / js::max(1.0, count - 1.0);
        const bool   is_end   = (index == 0.0) || (index == (count - 1.0));
        const double jitter   = is_end ? 0.0 : (js::floor(random() * 3.0) - 1.0);
        double       degree   = 0.0;
        if (contour == 1.0) {
            degree = offset + js::round(span * (1.0 - position)) + jitter;
        } else if (contour == 2.0) {
            degree = offset + js::round(span * js::sin(position * js::pi)) + jitter;
        } else if (contour == 3.0) {
            wander += js::floor(random() * 5.0) - 2.0;
            degree = wander;
        } else if (contour == 4.0) {
            degree = offset + (((note_index % 2) != 0) ? (3.0 + js::floor(random() * 3.0)) : 0.0);
        } else {
            degree = offset + js::round(span * position) + jitter;
        }
        if (!js::is_element(rhythms.size(), rhythm)) {
            return {};
        }
        const std::vector<double>& pattern = rhythms[static_cast<std::size_t>(rhythm)];
        double                     beats   = pattern[static_cast<std::size_t>(note_index) % pattern.size()];
        if (index == (count - 1.0)) {
            beats = (rhythm == 3.0) ? 2.0 : 1.0;
        }
        const bool rest = (rhythm == 2.0) && (index > 0.0) && (index < (count - 1.0)) && (random() < 0.18);
        notes.push_back(Note{.degree = rest ? std::optional<double>{} : std::optional<double>{degree}, .beats = beats});
    }
    const std::string text = write_phrase(notes);
    return write_phrase(read_phrase(&text));
}

void Jinglr::randomize_params(Random& math_random)
{
    reseed_sound([this, &math_random]() { Preset_synth::randomize_params(math_random); });
}

void Jinglr::mutate_params(Random& math_random)
{
    // A mutation gets a new visible code, so the resulting melody can be reconstructed
    m_batching = true;
    Preset_synth::mutate_params(math_random);
    const double step      = 1.0 + js::floor(math_random() * 4999.0);
    const double code      = js::round(get_number("seed") * 99999.0);
    const double direction = (math_random() < 0.5) ? -1.0 : 1.0;
    set_param("seed", js::mod(code + (direction * step) + 100000.0, 100000.0) / 99999.0, Locks::respect);
    m_batching = false;
    generate_phrase();
}

// Jinglr_DSP.render()
auto Jinglr::render(Random&) const -> std::vector<float>
{
    const Params&      p          = get_params();
    const Score        score      = make_schedule(p);
    const double       rate       = Sound_dsp::rate;
    const double       brightness = Sound_dsp::value(p, "brightness", 0.55, 0.0, 1.0);
    const double       decay      = Sound_dsp::value(p, "decay", 0.45, 0.0, 1.0);
    const double       echo       = Sound_dsp::value(p, "echo", 0.12, 0.0, 0.8);
    const Voice        voice      = make_voice(p);
    const double       instrument = voice.instrument;
    const double       tail       = (0.035 + (decay * 0.26)) * voice.release;
    const double       delay      = (60.0 / Sound_dsp::value(p, "tempo", 140.0, 60.0, 220.0)) * 0.75;
    const double       echo_tail  = (echo > 0.0) ? (delay * 3.0) : 0.0;
    std::vector<float> pcm        = Sound_dsp::make_buffer(js::ceil((score.duration + tail + echo_tail) * rate));
    const double       pcm_length = static_cast<double>(pcm.size());
    // Timbre, attacks and breath have their own RNG; melody seed only chooses notes
    Random random = Sound_dsp::rng(js::mod((voice.seed * 7.0) + (instrument * 100003.0) + 1.0, 1000003.0) / 1000003.0);
    std::vector<Partial> partials;
    for (const Note_event& note : score.events) {
        if (!note.midi.has_value()) {
            continue;
        }
        const double start    = js::round(note.start * rate);
        const double gate     = note.duration * (0.52 + (0.38 * decay)) * voice.body;
        const double length   = js::ceil((gate + tail) * rate);
        const double strength = 0.84 + (random() * 0.16);
        const double phase    = random() * js::pi * 2.0;
        partials.clear();
        add_partials(partials, voice, note.frequency, brightness, decay);
        const double start_phase    = (instrument == 2.0) ? 0.0 : phase;
        const double attack_length  = js::min(voice.attack, gate * 0.65) * rate;
        double       breath         = 0.005 * brightness * (0.3 + voice.hollow);
        const double breath_falloff = js::exp((-(0.5 + ((1.0 - decay) * 2.0)) * voice.damping) / rate);
        const double cutoff         = js::min(rate * 0.44, note.frequency * (voice.filter + (brightness * 9.0)));
        const double filter         = 1.0 - js::exp((-js::pi * 2.0 * cutoff) / rate);
        double       filtered       = 0.0;
        const double fundamental    = (js::pi * 2.0 * note.frequency) / rate;
        // Reserve room for FM sidebands at high registers
        const double fm_index        = js::min(voice.modulation * (0.15 + brightness), js::max(0.0, (((rate * 0.4) / note.frequency) - 1.0) / voice.mod_ratio));
        double       fm_amount       = fm_index;
        double       fm_gain         = 0.62;
        const double fm_falloff      = js::exp((-(2.0 + ((1.0 - decay) * 8.0)) * voice.damping) / rate);
        const double fm_gain_falloff = js::exp((-(0.6 + ((1.0 - decay) * 3.0)) * voice.damping) / rate);
        for (double i = 0.0; (i < length) && ((start + i) < pcm_length); i += 1.0) {
            const double time    = i / rate;
            const double attack  = (i < attack_length) ? (i / attack_length) : 1.0;
            const double release = (time > gate) ? (1.0 - ((time - gate) / tail)) : 1.0;
            double       sample  = 0.0;
            for (Partial& partial : partials) {
                sample += js::sin((partial.step * i) + start_phase + partial.offset) * partial.gain;
                partial.gain *= partial.falloff;
            }
            if ((instrument == 3.0) || (instrument == 5.0)) {
                sample += ((random() * 2.0) - 1.0) * breath;
                breath *= breath_falloff;
            }
            if (instrument == 6.0) {
                sample += js::sin((fundamental * i) + start_phase + (((fm_index * 0.18) + fm_amount) * js::sin(fundamental * i * voice.mod_ratio))) * fm_gain;
                fm_amount *= fm_falloff;
                fm_gain   *= fm_gain_falloff;
            }
            filtered += (sample - filtered) * filter;
            float& out = pcm[static_cast<std::size_t>(start + i)];
            out = js::fround(static_cast<double>(out) + (filtered * attack * release * strength));
        }
    }
    if (echo > 0.0) {
        const std::vector<float> dry = pcm;
        for (int repeat = 1; repeat <= 3; ++repeat) {
            const std::size_t offset = static_cast<std::size_t>(js::round(delay * static_cast<double>(repeat) * rate));
            const double      gain   = js::pow(echo * 0.58, static_cast<double>(repeat));
            for (std::size_t i = 0; (i + offset) < pcm.size(); ++i) {
                pcm[i + offset] = js::fround(static_cast<double>(pcm[i + offset]) + (static_cast<double>(dry[i]) * gain));
            }
        }
    }
    return Sound_dsp::finish(std::move(pcm), Sound_dsp::value(p, "masterVolume", 0.5, 0.0, 1.0));
}

auto Jinglr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::phrase;
}

auto Jinglr::get_phrase_synth() -> IPhrase_synth*
{
    return this;
}

} // namespace erhe::bfxr
