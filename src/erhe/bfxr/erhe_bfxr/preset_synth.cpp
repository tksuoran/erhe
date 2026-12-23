#include "erhe_bfxr/preset_synth.hpp"

#include <algorithm>

namespace erhe::bfxr {

void Preset_synth::apply_params(const Params& params, const Locks locks)
{
    for (const Parameter_definition& info : get_definition().parameters) {
        if (const Parameter_value* const value = params.find(info.name); value != nullptr) {
            set_param(info.name, *value, locks);
        }
    }
}

auto Preset_synth::accepts_unknown_params() const -> bool
{
    return false;
}

auto Preset_synth::create_random_template(Random& math_random) -> std::string
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    const Recipe&              recipe  = recipes[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(recipes.size())))];
    generate_recipe(recipe.id, math_random);
    return get_file_name(recipe);
}

auto Preset_synth::call_generator(const std::string_view name, Random& math_random) -> bool
{
    if (const Recipe* const recipe = find_recipe(name); recipe != nullptr) {
        generate_recipe(recipe->id, math_random);
        return true;
    }
    return Synth::call_generator(name, math_random);
}

auto Preset_synth::has_generator(const std::string_view name) const -> bool
{
    return (find_recipe(name) != nullptr) || Synth::has_generator(name);
}

void Preset_synth::generate_recipe(const std::string_view id, Random& math_random)
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    const auto                 recipe  = std::ranges::find(recipes, id, &Recipe::id);
    if (recipe == recipes.end()) {
        return;
    }
    reset_params(Locks::respect);
    for (const Recipe_value& entry : recipe->values) {
        const Parameter_definition* const info = get_param_info(entry.name);
        if (info == nullptr) {
            continue;
        }
        const std::vector<double>& range = entry.numbers;
        double                     value = range.front();
        if (entry.is_array) {
            const double random = math_random();
            value = (info->type == Parameter_type::button_select)
                ? range[static_cast<std::size_t>(js::floor(random * static_cast<double>(range.size())))]
                : (range[0] + (random * (range[1] - range[0])));
        }
        set_param(entry.name, value, Locks::respect);
    }
    set_param("seed", math_random(), Locks::respect);
    after_recipe(*recipe, math_random);
}

void Preset_synth::after_recipe(const Recipe&, Random&)
{
}

auto Preset_synth::get_file_name(const Recipe& recipe) -> std::string
{
    std::string file_name;
    for (const char c : recipe.name) {
        if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9'))) {
            file_name += c;
        }
    }
    return file_name;
}

auto Preset_synth::find_recipe(const std::string_view generator_name) const -> const Recipe*
{
    constexpr std::string_view prefix = "generate_";
    if (!generator_name.starts_with(prefix)) {
        return nullptr;
    }
    const std::vector<Recipe>& recipes = get_definition().recipes;
    const auto i = std::ranges::find(recipes, generator_name.substr(prefix.size()), &Recipe::id);
    return (i != recipes.end()) ? &*i : nullptr;
}

} // namespace erhe::bfxr
