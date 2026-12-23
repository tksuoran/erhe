#pragma once

#include "erhe_bfxr/preset_synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"

namespace erhe::bfxr {

class Jinglr final : public Preset_synth, public IPhrase_synth
{
public:
    Jinglr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
    [[nodiscard]] auto get_custom_editor() const -> Custom_editor override;
    [[nodiscard]] auto get_phrase_synth() -> IPhrase_synth* override;

    // Implements IPhrase_synth
    void generate_fresh_phrase(Random& math_random) override;
    void generate_instrument(double type, Random& math_random) override;
};

} // namespace erhe::bfxr
