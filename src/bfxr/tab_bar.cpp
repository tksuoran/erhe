#include "tab_bar.hpp"
#include "collection.hpp"

#include "erhe_imgui/imgui_helpers.hpp"

#include <imgui/imgui.h>

#include <cmath>
#include <memory>

namespace bfxr {

Tab_bar::Tab_bar(Collection_model& model)
    : m_model{model}
{
}

void Tab_bar::draw()
{
    const float            em         = ImGui::GetFontSize();
    const ImVec2           padding    {std::round(0.35f * em), std::round(0.2f * em)}; // the window has whole pixels
    const float            spacing    = std::round(0.2f * em);
    const float            right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const Sound_tab* const active_tab = &m_model.get_active_tab();
    Sound_tab*             clicked_tab{nullptr};
    bool                   is_first   {true};

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{spacing, spacing});
    for (const std::unique_ptr<Sound_tab>& tab : m_model.get_tabs()) {
        const erhe::bfxr::Synth_definition& definition = tab->get_synth().get_definition();
        const char* const                   label      = definition.display_name.c_str();
        const float                         width      = ImGui::CalcTextSize(label).x + (2.0f * padding.x);
        const erhe::imgui::Item_mode        mode       = (tab.get() == active_tab) ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
        if (!is_first && ((ImGui::GetItemRectMax().x + spacing + width) <= right_edge)) {
            ImGui::SameLine();
        }
        is_first = false;
        erhe::imgui::begin_button_style(mode);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
        if (ImGui::Button(label)) {
            clicked_tab = tab.get();
        }
        ImGui::PopStyleVar();
        erhe::imgui::end_button_style(mode);
        if (!definition.tooltip.empty()) {
            ImGui::SetItemTooltip("%s", definition.tooltip.c_str());
        }
    }
    ImGui::PopStyleVar();

    if (clicked_tab != nullptr) {
        m_model.click_tab(*clicked_tab);
    }
}

} // namespace bfxr
