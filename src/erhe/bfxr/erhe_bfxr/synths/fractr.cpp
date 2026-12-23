#include "erhe_bfxr/synths/fractr.hpp"

namespace erhe::bfxr {

Fractr::Fractr()
    : Preset_synth{"Fractr"}
{
}

auto Fractr::is_ported() const -> bool
{
    return false;
}

auto Fractr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
