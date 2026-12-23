#include "template_panel.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include <imgui/imgui.h>

#include <cmath>

namespace bfxr {

void Template_panel::draw(Sound_tab& tab)
{
    const float                            em      = ImGui::GetFontSize();
    const erhe::bfxr::Template_definition* clicked = nullptr;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{std::round(0.25f * em), std::round(0.125f * em)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2{0.0f, std::round(0.125f * em)});
    for (const erhe::bfxr::Template_definition& button : tab.get_synth().get_definition().templates) {
        ImGui::PushID(button.generator.c_str());
        if (ImGui::Button(button.name.c_str(), ImVec2{ImGui::GetContentRegionAvail().x, 0.0f})) {
            clicked = &button;
        }
        ImGui::PopID();
        draw_tooltip(button.tooltip);
    }
    ImGui::PopStyleVar(2);
    if (clicked != nullptr) {
        tab.click_template(clicked->generator);
    }
}

void Template_panel::draw_options(Sound_tab& tab)
{
    bool is_on = tab.is_create_new_sound();
    if (ImGui::Checkbox("Create new sound", &is_on)) {
        tab.toggle_create_new_sound();
    }
}

} // namespace bfxr
