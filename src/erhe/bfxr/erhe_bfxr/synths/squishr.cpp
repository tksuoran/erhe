#include "erhe_bfxr/synths/squishr.hpp"

namespace erhe::bfxr {

Squishr::Squishr()
    : Preset_synth{"Squishr"}
{
}

auto Squishr::is_ported() const -> bool
{
    return false;
}

auto Squishr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
