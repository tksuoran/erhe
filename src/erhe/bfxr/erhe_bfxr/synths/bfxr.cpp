#include "erhe_bfxr/synths/bfxr.hpp"

namespace erhe::bfxr {

Bfxr::Bfxr()
    : Synth{"Bfxr"}
{
}

auto Bfxr::is_ported() const -> bool
{
    return false;
}

auto Bfxr::render(Random&) const -> std::vector<float>
{
    return {};
}

} // namespace erhe::bfxr
