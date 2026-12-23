#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Clonkr final : public Preset_synth
{
public:
    Clonkr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
