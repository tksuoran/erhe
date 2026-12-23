#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bfxr {

namespace {

constexpr std::string_view c_lock_tooltip =
    "Lock/unlock parameter. This prevents it from being changed when you hit Randomize/Mutate. Press L to toggle lock on *all* parameters.";

void draw_padlock(const ImVec2 center, const float height, const bool is_locked)
{
    ImDrawList&     draw_list  = *ImGui::GetWindowDrawList();
    const ImU32     color      = ImGui::GetColorU32(ImGuiCol_Text, is_locked ? 1.0f : 0.35f);
    const float     half_width = 0.26f * height;
    const float     thickness  = std::max(1.0f, 0.09f * height);
    const float     radius     = half_width - thickness;
    const float     body_top   = center.y - (0.02f * height);
    const float     shackle_y  = body_top - (0.12f * height);
    const float     side       = is_locked ? 0.0f : (2.0f * radius); // an open shackle stands beside the body
    constexpr float pi         = std::numbers::pi_v<float>;
    draw_list.AddRectFilled(ImVec2{center.x - half_width, body_top}, ImVec2{center.x + half_width, center.y + (0.34f * height)}, color, thickness);
    draw_list.PathLineTo(ImVec2{center.x + side - radius, body_top});
    draw_list.PathArcTo (ImVec2{center.x + side, shackle_y}, radius, pi, 2.0f * pi);
    draw_list.PathLineTo(ImVec2{center.x + side + radius, is_locked ? body_top : (shackle_y + (0.06f * height))});
    draw_list.PathStroke(color, thickness);
}

}

void begin_row_style()
{
    const float em = ImGui::GetFontSize();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{std::round(0.25f * em), std::round(0.0625f * em)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2{std::round(0.25f * em), std::round(0.125f * em)});
}

void end_row_style()
{
    ImGui::PopStyleVar(2);
}

void draw_tooltip(const std::string_view text)
{
    if (text.empty() || !ImGui::BeginItemTooltip()) {
        return;
    }
    ImGui::PushTextWrapPos(22.0f * ImGui::GetFontSize());
    erhe::imgui::recorded_text(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void name_item_for_script(const std::string_view name, const std::string_view part)
{
    if (erhe::imgui::is_item_recording()) {
        erhe::imgui::set_item_debug_label(fmt::format("{}.{}", name, part));
    }
}

void report_chosen_item(const Item_choice choice)
{
    ImGuiContext&              g       = *ImGui::GetCurrentContext(); // the macro uses this name
    const ImGuiItemStatusFlags checked = (choice == Item_choice::chosen) ? ImGuiItemStatusFlags_Checked : ImGuiItemStatusFlags_None;
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, "", g.LastItemData.StatusFlags | ImGuiItemStatusFlags_Checkable | checked);
}

void draw_parameter_label(const erhe::bfxr::Parameter_definition& parameter, const std::string_view tooltip)
{
    ImGui::AlignTextToFramePadding();
    erhe::imgui::recorded_text(parameter.display_name);
    draw_tooltip(tooltip);
}

void draw_lock_button(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, const float width, const float height)
{
    if (ImGui::InvisibleButton("##lock", ImVec2{width, height}, ImGuiButtonFlags_EnableNav)) {
        tab.toggle_lock(parameter.name);
    }
    name_item_for_script(parameter.name, "lock");
    const bool   is_locked = tab.get_synth().locked_param(parameter.name);
    const ImVec2 min       = ImGui::GetItemRectMin();
    const ImVec2 max       = ImGui::GetItemRectMax();
    if (ImGui::IsItemHovered()) {
        ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_ButtonHovered), ImGui::GetStyle().FrameRounding);
    }
    draw_padlock(ImVec2{std::round(0.5f * (min.x + max.x)), 0.5f * (min.y + max.y)}, height, is_locked);
    report_chosen_item(is_locked ? Item_choice::chosen : Item_choice::other);
    draw_tooltip(c_lock_tooltip);
}

} // namespace bfxr
