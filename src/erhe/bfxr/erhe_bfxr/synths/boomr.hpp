#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Boomr final : public Preset_synth
{
public:
    Boomr();

    void               apply_params    (const Params& params, Locks locks) override;
    void               randomize_params(Random& math_random) override;
    [[nodiscard]] auto render          (Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
