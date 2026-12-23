#pragma once

#include "erhe_bfxr/synth.hpp"

namespace erhe::bfxr {

class Transfxr final : public Synth
{
public:
    Transfxr();

    [[nodiscard]] auto is_ported() const -> bool override;
    [[nodiscard]] auto render(Random& math_random) const -> std::vector<float> override;
    [[nodiscard]] auto get_custom_editor() const -> Custom_editor override;

protected:
    [[nodiscard]] auto accepts_unknown_params() const -> bool override;
};

} // namespace erhe::bfxr
