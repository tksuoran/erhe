#include "erhe_bfxr/synths/footsteppr.hpp"

namespace erhe::bfxr {

Footsteppr::Footsteppr()
    : Synth{"Footsteppr"}
{
}

auto Footsteppr::is_ported() const -> bool
{
    return false;
}

auto Footsteppr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
