#include "erhe_bfxr/definitions.hpp"

#include "erhe_bfxr/embedded_data.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/synth_registry.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace erhe::bfxr {

using Json = nlohmann::ordered_json;

namespace {

[[nodiscard]] auto get_file(const std::string& name) -> std::string_view
{
    for (const Embedded_file& file : get_embedded_files()) {
        if (file.name == name) {
            return file.data;
        }
    }
    ERHE_FATAL("%s is not in the library", name.c_str());
}

[[nodiscard]] auto to_strings(const Json& json) -> std::vector<std::string>
{
    return json.get<std::vector<std::string>>();
}

[[nodiscard]] auto to_parameter(const Json& json) -> Parameter_definition
{
    const std::string    type = json.at("type").get<std::string>();
    Parameter_definition parameter;
    parameter.name          = json.at("name"        ).get<std::string>();
    parameter.display_name  = json.at("display_name").get<std::string>();
    parameter.tooltip       = json.at("tooltip"     ).get<std::string>();
    parameter.default_value = value_from_json(json.at("default"));
    if (type == "RANGE") {
        parameter.type   = Parameter_type::range;
        parameter.min    = json.at("min").get<double>();
        parameter.max    = json.at("max").get<double>();
        parameter.header = json.at("header").get<bool>();
    } else if (type == "BUTTONSELECT") {
        parameter.type    = Parameter_type::button_select;
        parameter.columns = json.at("columns").get<int>();
        parameter.header  = json.at("header").get<bool>();
        for (const Json& choice : json.at("values")) {
            parameter.choices.push_back(
                Parameter_choice{
                    .name    = choice.at("name"   ).get<std::string>(),
                    .tooltip = choice.at("tooltip").get<std::string>(),
                    .value   = choice.at("value"  ).get<double>()
                }
            );
        }
        parameter.min = 0.0;
        parameter.max = static_cast<double>(parameter.choices.size());
    } else if (type == "TEXT") {
        parameter.type       = Parameter_type::text;
        parameter.max_length = json.at("max_length").get<std::size_t>();
    } else if (type == "KNOB_TRANSITION") {
        parameter.type   = Parameter_type::transition;
        parameter.min    = json.at("min").get<double>();
        parameter.max    = json.at("max").get<double>();
        parameter.curves = to_strings(json.at("curves"));
    } else {
        ERHE_FATAL("Unknown parameter type %s", type.c_str());
    }
    return parameter;
}

[[nodiscard]] auto to_recipe(const Json& json) -> Recipe
{
    Recipe recipe;
    recipe.id   = json.at("id"  ).get<std::string>();
    recipe.name = json.at("name").get<std::string>();
    recipe.tip  = json.value("tip", std::string{}); // the template has the text shown
    for (const auto& [name, value] : json.at("values").items()) {
        Recipe_value& recipe_value = recipe.values.emplace_back();
        recipe_value.name     = name;
        recipe_value.is_array = value.is_array();
        if (recipe_value.is_array) {
            recipe_value.numbers = value.get<std::vector<double>>();
        } else {
            recipe_value.numbers.push_back(value.get<double>());
        }
    }
    if (json.contains("pair")) {
        recipe.pair = to_strings(json.at("pair"));
    }
    return recipe;
}

[[nodiscard]] auto is_array_index(const std::string& name) -> bool
{
    return
        !name.empty() && (name.size() < 10) && ((name == "0") || (name.front() != '0')) &&
        std::ranges::all_of(name, [](const char c) { return (c >= '0') && (c <= '9'); });
}

// The object insert_templates.js builds from one .bcol file
[[nodiscard]] auto to_template_bounds(const std::string& name, const std::string& synth_name, const Json& collection) -> Template_bounds
{
    Json files = Json::object();
    for (const Json& file : collection.at(synth_name).at("files")) {
        files[file.at(0).get<std::string>()] = Json::parse(file.at(1).get<std::string>());
    }

    Template_bounds bounds;
    bounds.name = name;
    for (const auto& [extended_name, params] : files.items()) {
        const std::string variety_name = extended_name.substr(0, extended_name.find('_'));
        auto              variety      = std::ranges::find(bounds.varieties, variety_name, &Template_variety::name);
        const bool        is_new       = (variety == bounds.varieties.end());
        if (is_new) {
            variety = bounds.varieties.insert(variety, Template_variety{.name = variety_name, .values = {}});
        }
        for (const auto& [parameter_name, json] : params.items()) {
            const std::vector<Parameter_value>* const known = variety->values.find(parameter_name);
            if ((known == nullptr) && !is_new) {
                ERHE_FATAL("Template %s: %s is not in the first sound of its variety", name.c_str(), parameter_name.c_str());
            }
            std::vector<Parameter_value> values = (known != nullptr) ? *known : std::vector<Parameter_value>{};
            const Parameter_value        value  = value_from_json(json);
            // indexOf() finds no equal object
            if ((value.find_transition() != nullptr) || (std::ranges::find(values, value) == values.end())) {
                values.push_back(value);
            }
            variety->values.set(parameter_name, std::move(values));
        }
    }

    // JavaScript lists keys that are array indices first, in ascending order
    const auto names = std::ranges::stable_partition(bounds.varieties, is_array_index, &Template_variety::name);
    std::sort(
        bounds.varieties.begin(), names.begin(),
        [](const Template_variety& a, const Template_variety& b) { return std::stol(a.name) < std::stol(b.name); }
    );
    return bounds;
}

[[nodiscard]] auto load_template_bounds(const std::string& synth_name) -> std::vector<Template_bounds>
{
    const std::string  prefix = "templates/" + synth_name + "/";
    constexpr std::string_view  suffix = ".bcol";
    std::vector<Template_bounds>  result;
    for (const Embedded_file& file : get_embedded_files()) {
        if (file.name.starts_with(prefix) && file.name.ends_with(suffix)) {
            const std::string name{file.name.substr(prefix.size(), file.name.size() - prefix.size() - suffix.size())};
         result.push_back(to_template_bounds(name, synth_name, Json::parse(file.data)));
        }
    }
    return result;
}

[[nodiscard]] auto load_synth(const std::string& name) -> Synth_definition
{
    const std::shared_ptr<const Json> file = std::make_shared<const Json>(
        Json::parse(get_file("definitions/" + name + ".json"))
    );
    const Json& json = *file;

    Synth_definition synth;
    synth.name              = json.at("name"        ).get<std::string>();
    synth.display_name      = json.at("display_name").get<std::string>();
    synth.version           = json.at("version"     ).get<std::string>();
    synth.tooltip           = json.value("tooltip", std::string{}); // some synths have none
    synth.loop_preview      = json.at("loop_preview").get<bool>();
    synth.header_properties = to_strings(json.at("header_properties"));
    synth.permalocked       = to_strings(json.at("permalocked"));
    synth.hide_params       = to_strings(json.at("hide_params"));
    synth.methods           = to_strings(json.at("methods"));
    synth.json              = file;
    for (const Json& parameter : json.at("parameters")) {
        synth.parameters.push_back(to_parameter(parameter));
    }
    for (const Json& entry : json.at("templates")) {
        synth.templates.push_back(
            Template_definition{
                .name      = entry.at("name"     ).get<std::string>(),
                .tooltip   = entry.at("tooltip"  ).get<std::string>(),
                .generator = entry.at("generator").get<std::string>(),
                .file_name = entry.at("file_name").get<std::string>()
            }
        );
    }
    for (const Json& recipe : json.at("recipes")) {
        synth.recipes.push_back(to_recipe(recipe));
    }
    synth.template_bounds = load_template_bounds(name);
    return synth;
}

} // anonymous namespace

auto Synth_definition::find_parameter(const std::string_view parameter_name) const -> const Parameter_definition*
{
    const auto i = std::ranges::find(parameters, parameter_name, &Parameter_definition::name);
    return (i != parameters.end()) ? &*i : nullptr;
}

Definitions::Definitions()
{
    const Json index = Json::parse(get_file("definitions/index.json"));
    m_legacy_tabs = to_strings(index.at("legacy_tabs"));
    for (const std::string& name : to_strings(index.at("synths"))) {
        if (!is_left_out(name)) {
            m_synths.push_back(load_synth(name));
        }
    }
}

auto Definitions::get_synths() const -> const std::vector<Synth_definition>&
{
    return m_synths;
}

auto Definitions::find_synth(const std::string_view name) const -> const Synth_definition*
{
    const auto i = std::ranges::find(m_synths, name, &Synth_definition::name);
    return (i != m_synths.end()) ? &*i : nullptr;
}

auto Definitions::get_synth(const std::string_view name) const -> const Synth_definition&
{
    const Synth_definition* const synth = find_synth(name);
    ERHE_VERIFY(synth != nullptr);
    return *synth;
}

auto Definitions::get_display_name(const std::string_view name) const -> std::string
{
    const Synth_definition* const synth = find_synth(name);
    return (synth != nullptr) ? synth->display_name : std::string{name};
}

auto Definitions::get_legacy_tabs() const -> const std::vector<std::string>&
{
    return m_legacy_tabs;
}

auto Definitions::get_puredata_patch(const std::string_view name) const -> std::string_view
{
    return get_file("puredata/" + std::string{name} + ".pd");
}

auto get_definitions() -> const Definitions&
{
    static const Definitions definitions;
    return definitions;
}

} // namespace erhe::bfxr
