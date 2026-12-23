#include "erhe_bfxr/synths/machinr.hpp"

namespace erhe::bfxr {

Machinr::Machinr()
    : Preset_synth{"Machinr"}
{
}

auto Machinr::is_ported() const -> bool
{
    return false;
}

auto Machinr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
