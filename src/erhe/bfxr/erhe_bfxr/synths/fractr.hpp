#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Fractr final : public Preset_synth
{
public:
    Fractr();

    void               apply_params    (const Params& params, Locks locks) override;
    void               set_param       (std::string_view name, const Parameter_value& value, Locks locks) override;
    void               randomize_params(Random& math_random) override;
    void               generate_recipe (std::string_view id, Random& math_random) override;
    [[nodiscard]] auto render          (Random& math_random) const -> std::vector<float> override;

private:
    void generate_pixel_disintegrate(Random& math_random);
};

} // namespace erhe::bfxr
