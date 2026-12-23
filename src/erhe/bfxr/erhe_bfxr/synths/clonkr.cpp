#include "erhe_bfxr/synths/clonkr.hpp"

namespace erhe::bfxr {

Clonkr::Clonkr()
    : Preset_synth{"Clonkr"}
{
}

auto Clonkr::is_ported() const -> bool
{
    return false;
}

auto Clonkr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
