#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Zappr final : public Preset_synth
{
public:
    Zappr();

    void               set_param(std::string_view name, const Parameter_value& value, Locks locks) override;
    [[nodiscard]] auto render   (Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
