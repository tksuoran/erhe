#include "erhe_bfxr/synths/transfxr.hpp"

namespace erhe::bfxr {

Transfxr::Transfxr()
    : Synth{"Transfxr"}
{
}

auto Transfxr::is_ported() const -> bool
{
    return false;
}

auto Transfxr::render(Random&) const -> std::vector<float>
{
    return {};
}

auto Transfxr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::morph;
}

auto Transfxr::accepts_unknown_params() const -> bool
{
    return false;
}

} // namespace erhe::bfxr
