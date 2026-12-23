#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Crittr final : public Preset_synth
{
public:
    Crittr();

    void               set_param       (std::string_view name, const Parameter_value& value, Locks locks) override;
    void               randomize_params(Random& math_random) override;
    [[nodiscard]] auto render          (Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
