#include "erhe_bfxr/synths/boomr.hpp"

namespace erhe::bfxr {

Boomr::Boomr()
    : Preset_synth{"Boomr"}
{
}

auto Boomr::is_ported() const -> bool
{
    return false;
}

auto Boomr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
