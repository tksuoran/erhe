#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Glitchr final : public Preset_synth
{
public:
    Glitchr();

    void               apply_params(const Params& params, Locks locks) override;
    [[nodiscard]] auto render      (Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
