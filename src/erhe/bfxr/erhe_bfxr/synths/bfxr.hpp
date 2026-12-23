#pragma once

#include "erhe_bfxr/synth.hpp"

namespace erhe::bfxr {

class Bfxr final : public Synth
{
public:
    Bfxr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
