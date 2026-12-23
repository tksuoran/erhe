#include "erhe_bfxr/synths/swarmr.hpp"

namespace erhe::bfxr {

Swarmr::Swarmr()
    : Preset_synth{"Swarmr"}
{
}

auto Swarmr::is_ported() const -> bool
{
    return false;
}

auto Swarmr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
