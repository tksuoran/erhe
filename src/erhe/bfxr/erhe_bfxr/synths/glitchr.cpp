#include "erhe_bfxr/synths/glitchr.hpp"

namespace erhe::bfxr {

Glitchr::Glitchr()
    : Preset_synth{"Glitchr"}
{
}

auto Glitchr::is_ported() const -> bool
{
    return false;
}

auto Glitchr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
