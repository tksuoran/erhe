#include "erhe_bfxr/synths/riftr.hpp"

namespace erhe::bfxr {

Riftr::Riftr()
    : Preset_synth{"Riftr"}
{
}

auto Riftr::is_ported() const -> bool
{
    return false;
}

auto Riftr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
