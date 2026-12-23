#pragma once

#include "erhe_bfxr/preset_synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"

namespace erhe::bfxr {

class Mixr final : public Preset_synth, public IMix_synth
{
public:
    Mixr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
    [[nodiscard]] auto get_custom_editor() const -> Custom_editor override;
    [[nodiscard]] auto get_mix_synth() -> IMix_synth* override;

    // Implements IMix_synth
    [[nodiscard]] auto get_sources() const -> std::vector<std::optional<Mix_source>> override;
    [[nodiscard]] auto get_synth_names() const -> std::vector<std::string> override;
    auto set_source(int slot, const Synth* synth, std::string_view name) -> bool override;
    auto set_generator(int slot, std::string_view synth_name, std::string_view generator, Random& math_random) -> bool override;
    auto regenerate_source(int slot, Random& math_random) -> bool override;
    void regenerate_both(Random& math_random) override;
};

} // namespace erhe::bfxr
