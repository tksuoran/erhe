#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Bouncr final : public Preset_synth
{
public:
    Bouncr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
