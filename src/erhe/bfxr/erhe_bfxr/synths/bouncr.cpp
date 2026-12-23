#include "erhe_bfxr/synths/bouncr.hpp"

namespace erhe::bfxr {

Bouncr::Bouncr()
    : Preset_synth{"Bouncr"}
{
}

auto Bouncr::is_ported() const -> bool
{
    return false;
}

auto Bouncr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
