#include "erhe_bfxr/synths/choirr.hpp"

namespace erhe::bfxr {

Choirr::Choirr()
    : Preset_synth{"Choirr"}
{
}

auto Choirr::is_ported() const -> bool
{
    return false;
}

auto Choirr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
