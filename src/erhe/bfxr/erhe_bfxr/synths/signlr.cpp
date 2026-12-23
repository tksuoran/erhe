#include "erhe_bfxr/synths/signlr.hpp"

namespace erhe::bfxr {

Signlr::Signlr()
    : Preset_synth{"Signlr"}
{
}

auto Signlr::is_ported() const -> bool
{
    return false;
}

auto Signlr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
