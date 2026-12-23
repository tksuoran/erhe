#include "erhe_bfxr/synths/rustlr.hpp"

namespace erhe::bfxr {

Rustlr::Rustlr()
    : Preset_synth{"Rustlr"}
{
}

auto Rustlr::is_ported() const -> bool
{
    return false;
}

auto Rustlr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
