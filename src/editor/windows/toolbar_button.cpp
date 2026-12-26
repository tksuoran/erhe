#include "windows/toolbar_button.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

namespace editor {

void item_tooltip(const char* const text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", text);
    }
}

auto toolbar_toggle_button(
    ImFont* const     icon_font,
    const float       font_size,
    const char* const icon_label,
    const char* const text_label,
    const char* const name,
    const bool        value
) -> bool
{
    const erhe::imgui::Item_mode mode = value ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
    erhe::imgui::begin_button_style(mode);
    bool pressed = false;
    if (icon_font != nullptr) {
        ImGui::PushFont(icon_font, font_size);
        pressed = ImGui::Button(icon_label);
        ImGui::PopFont();
    } else {
        pressed = ImGui::Button(text_label);
    }
    erhe::imgui::end_button_style(mode);
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(
        g.LastItemData.ID, name, g.LastItemData.StatusFlags | ImGuiItemStatusFlags_Checkable | (value ? ImGuiItemStatusFlags_Checked : 0)
    );
    erhe::imgui::set_item_debug_label(name);
    return pressed;
}

} // namespace editor
