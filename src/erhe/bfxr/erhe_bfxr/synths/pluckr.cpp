#include "erhe_bfxr/synths/pluckr.hpp"

namespace erhe::bfxr {

Pluckr::Pluckr()
    : Preset_synth{"Pluckr"}
{
}

auto Pluckr::is_ported() const -> bool
{
    return false;
}

auto Pluckr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
