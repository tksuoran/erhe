#include "erhe_bfxr/synths/birdr.hpp"

namespace erhe::bfxr {

Birdr::Birdr()
    : Preset_synth{"Birdr"}
{
}

auto Birdr::is_ported() const -> bool
{
    return false;
}

auto Birdr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
