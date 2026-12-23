#include "erhe_bfxr/synths/whooshr.hpp"

namespace erhe::bfxr {

Whooshr::Whooshr()
    : Preset_synth{"Whooshr"}
{
}

auto Whooshr::is_ported() const -> bool
{
    return false;
}

auto Whooshr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
