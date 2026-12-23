#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Breathr final : public Preset_synth
{
public:
    Breathr();

    void               set_param             (std::string_view name, const Parameter_value& value, Locks locks) override;
    void               apply_params          (const Params& params, Locks locks) override;
    auto               create_random_template(Random& math_random) -> std::string override;
    [[nodiscard]] auto param_is_hidden       (std::string_view name) const -> bool override;
    [[nodiscard]] auto render                (Random& math_random) const -> std::vector<float> override;
};

} // namespace erhe::bfxr
