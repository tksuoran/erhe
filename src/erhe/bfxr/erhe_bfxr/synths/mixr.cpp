#include "erhe_bfxr/synths/mixr.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"
#include "erhe_bfxr/synth_registry.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

constexpr std::size_t c_max_sources     = 2;
constexpr std::size_t c_max_name_length = 60;

// Mixr.sources(). Mixr is not one of them, so a mix never holds a mix.
constexpr std::array c_source_names = std::to_array<std::string_view>({
    "Bfxr",
#if defined(ERHE_BFXR_FOOTSTEPPR)
    "Footsteppr",
#endif
    "Transfxr",
    "Clonkr",
    "Machinr",
    "Jinglr",
    "Squishr",
    "Crittr",
    "Birdr",
    "Signlr",
    "Fractr",
    "Riftr",
    "Swarmr",
    "Rustlr",
    "Boomr",
    "Zappr",
    "Whooshr",
    "Bouncr",
    "Breathr",
    "Choirr",
    "Pluckr",
    "Glitchr"
});

// Mixr.source()
[[nodiscard]] auto make_source_synth(const std::string_view name) -> std::unique_ptr<Synth>
{
    return (std::ranges::find(c_source_names, name) != c_source_names.end()) ? make_synth(name) : nullptr;
}

[[nodiscard]] auto templates_for(const Synth& synth) -> std::vector<const Template_definition*>
{
    std::vector<const Template_definition*> result;
    for (const Template_definition& entry : synth.get_definition().templates) {
        const bool is_kind = entry.generator.starts_with("generate_") || ((synth.get_name() == "Footsteppr") && (entry.generator == "randomize_params"));
        if (is_kind && synth.has_generator(entry.generator)) {
            result.push_back(&entry);
        }
    }
    return result;
}

[[nodiscard]] auto find_template(
    const std::vector<const Template_definition*>& templates,
    const std::optional<std::string>&              generator
) -> const Template_definition*
{
    const auto i = std::ranges::find_if(
        templates,
        [&generator](const Template_definition* const entry) { return generator == entry->generator; }
    );
    return (i != templates.end()) ? *i : nullptr;
}

[[nodiscard]] auto find_text(const nlohmann::ordered_json& json, const char* const key) -> std::optional<std::string>
{
    const auto i = json.find(key); // end() when json is no object
    return ((i != json.end()) && i->is_string()) ? std::optional<std::string>{i->get<std::string>()} : std::nullopt;
}

// A field of the wrong type reads as a missing one. No value for a slot that is empty.
[[nodiscard]] auto read_source(const nlohmann::ordered_json& json) -> std::optional<Mix_source>
{
    if (!js::is_truthy(json)) {
        return {};
    }
    Mix_source source;
    source.synth              = find_text(json, "synth").value_or("");
    source.name               = find_text(json, "name").value_or(source.synth);
    source.generator          = find_text(json, "generator");
    source.selected_generator = find_text(json, "selectedGenerator");
    if (const auto params = json.find("params"); params != json.end()) {
        source.params = params_from_json(*params);
    }
    if (const auto seed = json.find("renderSeed"); (seed != json.end()) && seed->is_number()) {
        const double number = seed->get<double>();
        if (js::is_finite(number)) {
            source.render_seed = number;
        }
    }
    return source;
}

// The first two; none for text that is no array
[[nodiscard]] auto read_sources(const std::string_view text) -> std::vector<std::optional<Mix_source>>
{
    std::string                                 error;
    const std::optional<nlohmann::ordered_json> json = js::parse(text, error);
    std::vector<std::optional<Mix_source>>      sources;
    if (json.has_value() && json->is_array()) {
        for (std::size_t i = 0; i < std::min(json->size(), c_max_sources); ++i) {
            sources.push_back(read_source(json.value()[i]));
        }
    }
    return sources;
}

// The value of "sources": text, or the array itself, which a file can hold
[[nodiscard]] auto read_sources(const Parameter_value& value, const std::size_t max_length) -> std::vector<std::optional<Mix_source>>
{
    if (const std::string* const text = value.find_text(); text != nullptr) {
        return read_sources(js::slice(*text, max_length));
    }
    const Other_value* const other = value.find_other();
    return (other != nullptr) ? read_sources(other->json) : std::vector<std::optional<Mix_source>>{};
}

// An entry of the "sources" text: null, or a known synth with valid parameters
[[nodiscard]] auto write_source(const std::optional<Mix_source>& source) -> nlohmann::ordered_json
{
    const std::unique_ptr<Synth> synth = source.has_value() ? make_source_synth(source->synth) : nullptr;
    if (!synth) {
        return nullptr;
    }
    synth->sanitize_params(source->params);
    nlohmann::ordered_json entry = nlohmann::ordered_json::object();
    entry["synth"]  = synth->get_name();
    entry["name"]   = js::slice(source->name, c_max_name_length);
    entry["params"] = params_to_json(synth->get_params());
    const std::vector<const Template_definition*> templates = templates_for(*synth);
    if ((source->generator == "*") && !templates.empty()) {
        entry["generator"] = "*";
        if (find_template(templates, source->selected_generator) != nullptr) {
            entry["selectedGenerator"] = source->selected_generator.value();
        }
    } else if (find_template(templates, source->generator) != nullptr) {
        entry["generator"] = source->generator.value();
    }
    if (source->render_seed.has_value()) {
        entry["renderSeed"] = Sound_dsp::clamp(source->render_seed.value(), 0.0, 1.0);
    }
    return entry;
}

// Mixr.generated_source()
[[nodiscard]] auto generate_source(
    const std::string_view            name,
    const std::string_view            generator,
    const std::optional<std::string>& previous_generator,
    Random&                           math_random
) -> std::optional<Mix_source>
{
    const std::unique_ptr<Synth>            synth = make_source_synth(name);
    std::vector<const Template_definition*> templates;
    if (synth) {
        templates = templates_for(*synth);
    }
    const Template_definition* picked = nullptr;
    if (generator == "*") {
        if (templates.size() > 1) {
            std::erase_if(templates, [&previous_generator](const Template_definition* const entry) { return previous_generator == entry->generator; });
        }
        // Also draws when there is nothing to pick from
        const double index = js::floor(math_random() * static_cast<double>(templates.size()));
        if (!templates.empty()) {
            picked = templates[static_cast<std::size_t>(index)];
        }
    } else {
        picked = find_template(templates, std::string{generator});
    }
    if (picked == nullptr) {
        return {};
    }
    synth->call_generator(picked->generator, math_random);
    Mix_source source;
    source.synth       = synth->get_name();
    source.name        = picked->name;
    source.generator   = std::string{generator};
    source.params      = synth->get_params();
    source.render_seed = math_random();
    if (generator == "*") {
        source.selected_generator = picked->generator;
    }
    return source;
}

[[nodiscard]] auto is_slot(const int slot) -> bool
{
    return (slot == 0) || (slot == 1);
}

void put_source(std::vector<std::optional<Mix_source>>& sources, const int slot, std::optional<Mix_source> source)
{
    const std::size_t index = static_cast<std::size_t>(slot);
    if (sources.size() <= index) {
        sources.resize(index + 1);
    }
    sources[index] = std::move(source);
}

// Mixr.render_source(). The seed takes the place of Math.random while the source renders.
[[nodiscard]] auto render_source(const Mix_source& source, const double seed) -> std::vector<float>
{
    const std::unique_ptr<Synth> synth = make_source_synth(source.synth);
    if (!synth) {
        return Sound_dsp::make_buffer(1.0);
    }
    synth->sanitize_params(source.params);
    Random random = Sound_dsp::rng(seed);
    return synth->render(random);
}

} // anonymous namespace

// js/synths/Mixr.js

Mixr::Mixr()
    : Preset_synth{"Mixr"}
{
}

void Mixr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    if (name != "sources") {
        Preset_synth::set_param(name, value, locks);
        return;
    }
    if ((locks == Locks::respect) && locked_param(name)) {
        return;
    }
    set_sources(read_sources(value, get_param_info(name)->max_length));
}

auto Mixr::find_left_out_source(const Params& params) const -> std::string
{
    const Parameter_value* const value = params.find("sources");
    if (value == nullptr) {
        return {};
    }
    for (const std::optional<Mix_source>& source : read_sources(*value, get_param_info("sources")->max_length)) {
        if (source.has_value() && is_left_out(source->synth)) {
            return source->synth;
        }
    }
    return {};
}

void Mixr::set_sources(const std::vector<std::optional<Mix_source>>& sources)
{
    nlohmann::ordered_json clean = nlohmann::ordered_json::array();
    for (const std::optional<Mix_source>& source : sources) {
        clean.push_back(write_source(source));
    }
    write_param("sources", js::stringify(clean));
}

auto Mixr::get_sources() const -> std::vector<std::optional<Mix_source>>
{
    return read_sources(get_params().get_text("sources"));
}

// The synths of Mixr.generators(), which is all the editor takes from it
auto Mixr::get_synth_names() const -> const std::vector<std::string>&
{
    static const std::vector<std::string> names = [] {
        std::vector<std::string> result;
        for (const std::string_view name : c_source_names) {
            if (!templates_for(*make_synth(name)).empty()) {
                result.emplace_back(name);
            }
        }
        return result;
    }();
    return names;
}

auto Mixr::set_source(const int slot, const Synth* const synth, const std::string_view name) -> bool
{
    if (!is_slot(slot) || ((synth != nullptr) && (synth->get_name() == "Mixr"))) {
        return false;
    }
    std::optional<Mix_source> source;
    if (synth != nullptr) {
        source.emplace();
        source->synth  = synth->get_name();
        source->name   = name.empty() ? synth->get_name() : std::string{name};
        source->params = synth->get_params();
    }
    std::vector<std::optional<Mix_source>> sources = get_sources();
    put_source(sources, slot, std::move(source));
    set_sources(sources);
    return true;
}

auto Mixr::set_generator(const int slot, const std::string_view synth_name, const std::string_view generator, Random& math_random) -> bool
{
    if (!is_slot(slot)) {
        return false;
    }
    std::vector<std::optional<Mix_source>> sources = get_sources();
    const std::size_t                      index   = static_cast<std::size_t>(slot);
    std::optional<std::string>             previous;
    if ((index < sources.size()) && sources[index].has_value() && (sources[index]->synth == synth_name)) {
        const Mix_source& current = sources[index].value();
        previous = current.selected_generator.has_value() ? current.selected_generator : current.generator;
    }
    std::optional<Mix_source> next = generate_source(synth_name, generator, previous, math_random);
    if (!next.has_value()) {
        return false;
    }
    put_source(sources, slot, std::move(next));
    set_sources(sources);
    return true;
}

auto Mixr::regenerate_source(const int slot, Random& math_random) -> bool
{
    if (!is_slot(slot) || locked_param("sources")) {
        return false;
    }
    const std::vector<std::optional<Mix_source>> sources = get_sources();
    const std::size_t                            index   = static_cast<std::size_t>(slot);
    if ((index >= sources.size()) || !sources[index].has_value() || !sources[index]->generator.has_value()) {
        return false;
    }
    const Mix_source& current = sources[index].value();
    return set_generator(slot, current.synth, current.generator.value(), math_random);
}

void Mixr::regenerate_both(Random& math_random)
{
    if (locked_param("sources")) {
        return;
    }
    std::vector<std::optional<Mix_source>> sources = get_sources();
    for (std::optional<Mix_source>& current : sources) {
        if (!current.has_value() || !current->generator.has_value()) {
            continue;
        }
        std::optional<Mix_source> next = generate_source(current->synth, current->generator.value(), current->selected_generator, math_random);
        if (next.has_value()) {
            current = std::move(next);
        }
    }
    set_sources(sources);
}

void Mixr::after_recipe(const Recipe& recipe, Random& math_random)
{
    if (locked_param("sources")) {
        return;
    }
    std::vector<std::optional<Mix_source>> sources;
    for (const std::string& name : recipe.pair) {
        std::optional<Mix_source> source = generate_source(name, "*", {}, math_random);
        ERHE_VERIFY(source.has_value());
        sources.push_back(std::move(source));
    }
    set_sources(sources);
}

void Mixr::randomize_params(Random& math_random)
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    generate_recipe(recipes[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(recipes.size())))].id, math_random);
}

void Mixr::mutate_params(Random& math_random)
{
    set_param("balance", get_number("balance") + ((math_random() - 0.5) * 0.15), Locks::respect);
    if (locked_param("sources")) {
        return;
    }
    std::vector<std::optional<Mix_source>> sources = get_sources();
    for (std::optional<Mix_source>& current : sources) {
        const std::unique_ptr<Synth> source = current.has_value() ? make_source_synth(current->synth) : nullptr;
        if (source) {
            source->apply_params(current->params, Locks::ignore);
            source->mutate_params(math_random);
            current->params = source->get_params();
        }
    }
    set_sources(sources);
}

// js/audio/Mixr_DSP.js: two independently saved sounds, played together at a constant total gain
auto Mixr::render(Random&) const -> std::vector<float>
{
    const Params&                                p       = get_params();
    const std::vector<std::optional<Mix_source>> sources = get_sources();
    const double                                 seed    = p.contains("seed") ? p.get_number("seed") : 0.5;
    std::array<std::vector<float>, c_max_sources> pcm; // empty for an empty slot
    for (std::size_t slot = 0; slot < sources.size(); ++slot) {
        if (sources[slot].has_value()) {
            pcm[slot] = render_source(sources[slot].value(), sources[slot]->render_seed.value_or(seed));
        }
    }
    const double       balance  = Sound_dsp::value(p, "balance", 0.5);
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    const double       longest  = js::max(4410.0, static_cast<double>(pcm[0].size()), static_cast<double>(pcm[1].size()));
    std::vector<float> out      = Sound_dsp::make_buffer(js::min(Sound_dsp::rate * 12.0, longest));
    const bool         has_both = (sources.size() == c_max_sources) && sources[0].has_value() && sources[1].has_value();
    for (std::size_t slot = 0; slot < pcm.size(); ++slot) {
        const double gain = (has_both ? ((slot == 0) ? (1.0 - balance) : balance) : 1.0) * volume * 2.0;
        for (std::size_t i = 0; i < std::min(pcm[slot].size(), out.size()); ++i) {
            out[i] = js::fround(static_cast<double>(out[i]) + (static_cast<double>(pcm[slot][i]) * gain));
        }
    }
    const double length = static_cast<double>(out.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double position = static_cast<double>(i);
        out[i] = js::is_finite(out[i]) ? js::fround(Sound_dsp::clamp(out[i], -1.0, 1.0)) : 0.0f;
        if (position > (length - 128.0)) {
            out[i] = js::fround(static_cast<double>(out[i]) * ((length - 1.0 - position) / 127.0));
        }
    }
    return out;
}

auto Mixr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::mix;
}

auto Mixr::get_mix_synth() -> IMix_synth*
{
    return this;
}

} // namespace erhe::bfxr
