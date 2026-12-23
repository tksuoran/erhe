#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Signlr final : public Preset_synth
{
public:
    Signlr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
