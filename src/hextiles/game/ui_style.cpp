#include "game/ui_style.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <string_view>

namespace hextiles {

void big_text(const char* const text, const ImVec4& color)
{
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    erhe::imgui::recorded_text(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

auto wrapped_selectable(const char* const text, const ImVec4& color) -> bool
{
    const ImVec2 position   = ImGui::GetCursorScreenPos();
    const float  wrap_width = ImGui::GetContentRegionAvail().x;
    const ImVec2 size       = ImGui::CalcTextSize(text, nullptr, false, wrap_width);
    const bool   is_pressed = ImGui::Selectable("##text", false, ImGuiSelectableFlags_None, ImVec2{0.0f, size.y});
    erhe::imgui::set_item_debug_label(std::string_view{text});
    ImGui::GetWindowDrawList()->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), position, ImGui::GetColorU32(color), text, nullptr, wrap_width
    );
    return is_pressed;
}

} // namespace hextiles
