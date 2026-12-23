#include "volume_panel.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>

namespace bfxr {

void Volume_panel::draw(Sound_tab& tab)
{
    bool is_on = tab.is_play_on_change();
    if (ImGui::Checkbox("Play on change", &is_on)) {
        tab.toggle_play_on_change();
    }
    draw_tooltip("Whether the sound should play whenever a parameter is changed.");

    constexpr std::string_view tooltip = "Adjust the volume of the currently selected sound.";
    const erhe::bfxr::Parameter_definition* const volume = tab.get_synth().get_definition().find_parameter("masterVolume");
    ERHE_VERIFY(volume != nullptr);
    draw_parameter_label(*volume, tooltip);
    ImGui::PushID(volume->name.c_str());
    m_slider.draw(tab, *volume, tooltip, ImGui::GetContentRegionAvail().x);
    ImGui::PopID();
}

void Volume_panel::finish_hidden_drag()
{
    m_slider.finish_hidden_drag();
}

} // namespace bfxr
