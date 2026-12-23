#include "erhe_bfxr/synths/mixr.hpp"

namespace erhe::bfxr {

Mixr::Mixr()
    : Preset_synth{"Mixr"}
{
}

auto Mixr::is_ported() const -> bool
{
    return false;
}

auto Mixr::render(Random&) const -> std::vector<float>
{
    return {};
}

auto Mixr::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::mix;
}

auto Mixr::get_mix_synth() -> IMix_synth*
{
    return this;
}

auto Mixr::get_sources() const -> std::vector<std::optional<Mix_source>>
{
    return {};
}

auto Mixr::get_synth_names() const -> std::vector<std::string>
{
    return {};
}

auto Mixr::set_source(int, const Synth*, std::string_view) -> bool
{
    return false;
}

auto Mixr::set_generator(int, std::string_view, std::string_view, Random&) -> bool
{
    return false;
}

auto Mixr::regenerate_source(int, Random&) -> bool
{
    return false;
}

void Mixr::regenerate_both(Random&)
{
}

} // namespace erhe::bfxr
