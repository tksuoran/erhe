#pragma once

#include "erhe_bfxr/preset_synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"

#include <functional>
#include <optional>
#include <string>

namespace erhe::bfxr {

class Jinglr final : public Preset_synth, public IPhrase_synth
{
public:
    Jinglr();

    void               set_param       (std::string_view name, const Parameter_value& value, Locks locks) override;
    void               apply_params    (const Params& params, Locks locks) override;
    void               generate_recipe (std::string_view id, Random& math_random) override;
    void               randomize_params(Random& math_random) override;
    void               mutate_params   (Random& math_random) override;
    [[nodiscard]] auto render          (Random& math_random) const -> std::vector<float> override;
    [[nodiscard]] auto get_custom_editor() const -> Custom_editor override;
    [[nodiscard]] auto get_phrase_synth() -> IPhrase_synth* override;

    // Implements IPhrase_synth
    void generate_fresh_phrase(Random& math_random) override;
    void generate_instrument(double type, Random& math_random) override;

protected:
    void after_recipe(const Recipe& recipe, Random& math_random) override;

private:
    void reseed_sound(const std::function<void()>& generate);
    void generate_phrase();

    // No value where the JavaScript throws: a rhythm that is no choice
    [[nodiscard]] auto compose_phrase() const -> std::optional<std::string>;

    bool m_batching{false}; // set_param() leaves the phrase alone
};

} // namespace erhe::bfxr
