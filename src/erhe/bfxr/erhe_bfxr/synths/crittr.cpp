#include "erhe_bfxr/synths/crittr.hpp"

namespace erhe::bfxr {

Crittr::Crittr()
    : Preset_synth{"Crittr"}
{
}

auto Crittr::is_ported() const -> bool
{
    return false;
}

auto Crittr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
