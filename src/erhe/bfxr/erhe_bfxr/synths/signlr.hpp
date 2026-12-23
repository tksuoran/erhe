#pragma once

#include "erhe_bfxr/preset_synth.hpp"

namespace erhe::bfxr {

class Signlr final : public Preset_synth
{
public:
    Signlr();

    void               set_param        (std::string_view name, const Parameter_value& value, Locks locks) override;
    [[nodiscard]] auto param_is_disabled(std::string_view name) const -> bool override;
    [[nodiscard]] auto render           (Random& math_random) const -> std::vector<float> override;

private:
    [[nodiscard]] auto pings() const -> std::vector<float>;
};

} // namespace erhe::bfxr
