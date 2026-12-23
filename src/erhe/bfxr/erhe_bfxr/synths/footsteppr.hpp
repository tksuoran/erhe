#pragma once

#include "erhe_bfxr/synth.hpp"

namespace erhe::bfxr {

class Footsteppr final : public Synth
{
public:
    Footsteppr();

    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
