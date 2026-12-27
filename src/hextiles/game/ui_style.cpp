#include "game/ui_style.hpp"

#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

namespace hextiles {

namespace {

constexpr float question_button_width = 150.0f;

[[nodiscard]] auto is_touch() -> bool
{
    return get_ui_mode() == Ui_mode::touch;
}

[[nodiscard]] auto get_sized_button_width(const char* const label, const float width) -> float
{
    return is_touch() ? std::max({scaled(width), dp(104.0f), get_button_width(label)}) : scaled(width);
}

enum class Button_shape : unsigned int {
    rectangle = 0,
    hexagon
};

[[nodiscard]] auto get_touch_button_width(const char* const label, const float width, const Button_shape shape) -> float
{
    return get_sized_button_width(label, width) + ((shape == Button_shape::hexagon) ? dp(16.0f) : 0.0f);
}

// Never wider than the window: a longer text gets smaller
[[nodiscard]] auto touch_button(const char* const label, const float width, const Button_shape shape) -> bool
{
    std::array<char, 128>  text;
    const std::string_view shown = std::string_view{label}.substr(0, std::string_view{label}.find("##"));
    text[shown.copy(text.data(), text.size() - 1)] = '\0';

    Touch_place  place{Dp_rectangle{}};
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    place.min = corner;
    place.max = ImVec2{
        corner.x + std::min(get_touch_button_width(label, width, shape), std::max(1.0f, ImGui::GetContentRegionAvail().x)),
        corner.y + std::max(ImGui::GetFrameHeight(), get_touch_item_size())
    };
    return (shape == Button_shape::hexagon) ? hexagon_button(label, place, Button_look::normal, text.data()) : region_button(label, place, Button_look::normal, text.data());
}

}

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
    const float  height     = std::max(size.y, get_touch_item_size());
    const bool   is_pressed = ImGui::Selectable("##text", false, ImGuiSelectableFlags_None, ImVec2{0.0f, height});
    erhe::imgui::set_item_debug_label(std::string_view{text});
    ImGui::GetWindowDrawList()->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{position.x, position.y + (0.5f * (height - size.y))}, ImGui::GetColorU32(color), text, nullptr, wrap_width
    );
    return is_pressed;
}

auto get_button_width(const char* const label) -> float
{
    return ImGui::CalcTextSize(label, nullptr, true).x + (2.0f * ImGui::GetStyle().FramePadding.x);
}

auto get_check_width(const char* const label) -> float
{
    return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
}

auto get_field_width(const float width) -> float
{
    return is_touch() ? std::max(scaled(width) + (2.0f * ImGui::GetStyle().FramePadding.x), dp(72.0f)) : scaled(width);
}

auto get_combo_width(const float width) -> float
{
    return is_touch() ? (get_field_width(width) + ImGui::GetFrameHeight()) : scaled(width);
}

auto get_push_button_width(const char* const label) -> float
{
    if (!is_touch()) {
        return get_button_width(label);
    }
    const float height = std::max(ImGui::GetFrameHeight(), get_touch_item_size());
    const float regular = height * 2.0f / std::sqrt(3.0f);
    Touch_place place{Dp_rectangle{}};
    place.max = ImVec2{regular, height};
    const float inset = 2.0f * (get_hexagon_text_place(place).min.x - place.min.x);
    return std::ceil(std::max(regular, ImGui::CalcTextSize(label, nullptr, true).x + inset + dp(8.0f)));
}

auto push_button(const char* const label, const ImVec2 size) -> bool
{
    return push_button(label, size, Button_look::normal);
}

auto push_button(const char* const label, const ImVec2 size, const Button_look look) -> bool
{
    if (!is_touch()) {
        return ImGui::Button(label, size);
    }
    const float  height = std::max(ImGui::GetFrameHeight(), get_touch_item_size());
    float        width  = (size.x == 0.0f) ? get_push_button_width(label) : ImGui::CalcItemSize(size, 0.0f, 0.0f).x;
    // Never wider than the window, unless that takes its width from the button
    if ((ImGui::GetCurrentWindow()->Flags & ImGuiWindowFlags_AlwaysAutoResize) == 0) {
        width = std::min(width, std::max(1.0f, ImGui::GetContentRegionAvail().x));
    }
    Touch_place  place{Dp_rectangle{}};
    place.min = ImGui::GetCursorScreenPos();
    place.max = ImVec2{place.min.x + width, place.min.y + std::max(size.y, height)};

    std::array<char, 128> text;
    const std::string_view shown{label, static_cast<std::size_t>(ImGui::FindRenderedTextEnd(label) - label)};
    text[shown.copy(text.data(), text.size() - 1)] = '\0';

    const bool          is_go = look == Button_look::go;
    Button_colors       held  = get_button_colors(is_go ? Button_look::go : Button_look::selected);
    if (is_go) {
        held.fill = ImVec4{0.680f, 0.440f, 0.050f, 1.0f}; // brighter, and still dark enough for the text
    }
    return hexagon_button(label, place, get_button_colors(look), held, text.data());
}

void same_line_for(const float width, const float spacing)
{
    if (is_touch()) {
        const float gap   = (spacing < 0.0f) ? ImGui::GetStyle().ItemSpacing.x : spacing;
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if ((ImGui::GetItemRectMax().x + gap + width) > right) {
            return;
        }
    }
    ImGui::SameLine(0.0f, spacing);
}

auto sized_button(const char* const label, const float width) -> bool
{
    return is_touch() ? touch_button(label, width, Button_shape::rectangle) : ImGui::Button(label, ImVec2{get_sized_button_width(label, width), 0.0f});
}

auto hexagon_text_button(const char* const label, const float width) -> bool
{
    return touch_button(label, width, Button_shape::hexagon);
}

void same_line_for_sized_button(const char* const label, const float width)
{
    same_line_for(get_sized_button_width(label, width));
}

auto small_button(const char* const label) -> bool
{
    return is_touch() ? ImGui::Button(label) : ImGui::SmallButton(label);
}

auto row_selectable(const char* const label, const bool is_selected, const ImGuiSelectableFlags flags) -> bool
{
    return ImGui::Selectable(label, is_selected, flags, ImVec2{0.0f, is_touch() ? std::max(get_touch_item_size(), ImGui::GetTextLineHeight()) : 0.0f});
}

void begin_row_image(const float height)
{
    if (is_touch()) {
        ImGui::BeginGroup();
        ImGui::Dummy(ImVec2{0.0f, std::max(0.0f, 0.5f * (get_touch_item_size() - height) - ImGui::GetStyle().ItemSpacing.y)});
    }
}

void end_row_image()
{
    if (is_touch()) {
        ImGui::EndGroup();
    }
    ImGui::SameLine();
}

void push_child_text_wrap()
{
    ImGui::PushTextWrapPos(is_touch() ? 0.0f : -1.0f);
}

void align_text_to_row()
{
    if (is_touch()) {
        ImGui::AlignTextToFramePadding();
    }
}

void same_line_at(const float offset)
{
    const float least_text_width = 5.0f * ImGui::GetFontSize();
    if (!is_touch() || ((offset + least_text_width) <= (ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize))) {
        ImGui::SameLine(offset);
    }
    align_text_to_row();
}

void next_header_row(const float height)
{
    if (!is_touch()) {
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers, height);
        return;
    }
    // The cell padding of this row puts the text in its middle
    ImGui::PushStyleVarY(ImGuiStyleVar_CellPadding, 0.5f * (height - ImGui::GetTextLineHeight()));
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, height);
    ImGui::PopStyleVar();
}

void table_headers_row()
{
    if (!is_touch()) {
        ImGui::TableHeadersRow();
        return;
    }
    next_header_row(get_touch_item_size() + (2.0f * ImGui::GetStyle().CellPadding.y));
    for (int column = 0, end = ImGui::TableGetColumnCount(); column < end; ++column) {
        if (ImGui::TableSetColumnIndex(column)) {
            ImGui::PushID(column);
            ImGui::TableHeader(ImGui::TableGetColumnName(column));
            ImGui::PopID();
        }
    }
}

auto get_table_flags(const ImGuiTableFlags desktop_flags) -> ImGuiTableFlags
{
    constexpr ImGuiTableFlags for_a_mouse = ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable;
    return is_touch() ? ((desktop_flags & ~for_a_mouse) | ImGuiTableFlags_NoSavedSettings) : desktop_flags;
}

auto begin_question(const char* const title, const Question_place place, const float touch_width) -> bool
{
    const ImGuiViewport* const viewport = ImGui::GetMainViewport();
    if (!is_touch()) {
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
        return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    }
    const float width = std::min(dp(touch_width), viewport->Size.x - dp(32.0f));
    if (place == Question_place::upper) {
        ImGui::SetNextWindowPos(ImVec2{viewport->GetCenter().x, viewport->Pos.y + dp(16.0f)}, ImGuiCond_Always, ImVec2{0.5f, 0.0f});
    } else {
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2{0.5f, 0.5f});
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2{width, 0.0f}, ImVec2{width, viewport->Size.y - dp(32.0f)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{dp(24.0f), dp(24.0f)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, dp(1.0f));
    const bool is_open = ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!is_open) {
        return false;
    }
    ImGui::PushTextWrapPos(0.0f);
    const char* const title_end = std::strstr(title, "##");
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.375f);
    ImGui::TextUnformatted(title, title_end);
    ImGui::PopFont();
    return true;
}

void end_question()
{
    if (is_touch()) {
        ImGui::PopTextWrapPos();
    }
    ImGui::EndPopup();
}

auto question_button(const char* const label) -> bool
{
    return is_touch() ? hexagon_text_button(label, question_button_width) : sized_button(label, question_button_width);
}

void same_line_for_question_button(const char* const label)
{
    same_line_for(is_touch() ? get_touch_button_width(label, question_button_width, Button_shape::hexagon) : get_sized_button_width(label, question_button_width));
}

} // namespace hextiles
