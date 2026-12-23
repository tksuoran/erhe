#include "erhe_bfxr/synths/breathr.hpp"

namespace erhe::bfxr {

Breathr::Breathr()
    : Preset_synth{"Breathr"}
{
}

auto Breathr::is_ported() const -> bool
{
    return false;
}

auto Breathr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
