#pragma once

#include "erhe_bfxr/synth.hpp"

namespace erhe::bfxr {

// js/synths/PresetSynth.js: a synth whose presets are the recipes of its definition
class Preset_synth : public Synth
{
public:
    using Synth::Synth;

    void               apply_params          (const Params& params, Locks locks) override;
    auto               create_random_template(Random& math_random) -> std::string override;
    auto               call_generator        (std::string_view name, Random& math_random) -> bool override;
    [[nodiscard]] auto has_generator         (std::string_view name) const -> bool override;

    // Does nothing for an id that is no recipe
    virtual void generate_recipe(std::string_view id, Random& math_random);

protected:
    [[nodiscard]] auto accepts_unknown_params() const -> bool override;

    virtual void after_recipe(const Recipe& recipe, Random& math_random);

    // recipe.name.replace(/[^a-zA-Z0-9]/g, '')
    [[nodiscard]] static auto get_file_name(const Recipe& recipe) -> std::string;

private:
    [[nodiscard]] auto find_recipe(std::string_view generator_name) const -> const Recipe*;
};

} // namespace erhe::bfxr
