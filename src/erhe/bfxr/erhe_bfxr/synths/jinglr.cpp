#include "erhe_bfxr/synths/jinglr.hpp"

namespace erhe::bfxr {

Jinglr::Jinglr()
    : Preset_synth{"Jinglr"}
{
}

auto Jinglr::is_ported() const -> bool
{
    return false;
}

auto Jinglr::render(Random&) const -> std::vector<float>
{
    return {};
}

auto Jinglr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::phrase;
}

auto Jinglr::get_phrase_synth() -> IPhrase_synth*
{
    return this;
}

void Jinglr::generate_fresh_phrase(Random&)
{
}

void Jinglr::generate_instrument(double, Random&)
{
}

} // namespace erhe::bfxr
