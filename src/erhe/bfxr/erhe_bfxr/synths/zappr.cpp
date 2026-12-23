#include "erhe_bfxr/synths/zappr.hpp"

namespace erhe::bfxr {

Zappr::Zappr()
    : Preset_synth{"Zappr"}
{
}

auto Zappr::is_ported() const -> bool
{
    return false;
}

auto Zappr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
