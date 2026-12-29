#include "page_parts.hpp"

#include "game/ui_style.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui_internal.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace power_deluxe {

namespace {

constexpr float column_gap = 16.0f;
constexpr float edge       = 8.0f; // the body region has this much padding above and below

[[nodiscard]] auto get_control_height() -> float
{
    return std::max(get_touch_item_size(), ImGui::GetFrameHeight());
}

// Names "<label> <what>" for scripts; the text is made only while the items are recorded
void name_item(const char* const label, const char* const what)
{
    if (!erhe::imgui::is_item_recording()) {
        return;
    }
    std::array<char, 80> buffer{};
    const fmt::format_to_n_result<char*> result = fmt::format_to_n(buffer.data(), buffer.size() - 1, "{} {}", label, what);
    erhe::imgui::set_item_debug_label(std::string_view{buffer.data(), static_cast<std::size_t>(result.out - buffer.data())});
}

}

auto Page_columns::is_single() const -> bool
{
    return left.position.x == right.position.x;
}

auto get_page_columns(const Dp_rectangle& body, const float footer_height) -> Page_columns
{
    const float  width      = 0.5f * (body.size.x - column_gap);
    const float  top        = body.position.y + edge;
    const float  bottom     = body.bottom() - edge;
    const float  footer_top = bottom - footer_height;
    const float  height     = ((footer_height > 0.0f) ? (footer_top - edge) : bottom) - top;
    Page_columns columns;
    constexpr float least_width = 640.0f; // of a page with two columns
    if (body.size.x < least_width) {
        columns.left       = Dp_rectangle{.position = {body.position.x, top}, .size = {body.size.x, height}};
        columns.right      = columns.left;
        columns.right_name = "##left";
    } else {
        columns.left  = Dp_rectangle{.position = {body.position.x, top},      .size = {width, height}};
        columns.right = Dp_rectangle{.position = {body.right() - width, top}, .size = {width, height}};
    }
    if (footer_height > 0.0f) {
        columns.footer = Dp_rectangle{.position = {body.position.x, footer_top}, .size = {body.size.x, footer_height}};
    }
    return columns;
}

void begin_row(const char* const label, const ImVec2 control_size)
{
    ImGui::BeginGroup();
    const ImVec2 start       = ImGui::GetCursorScreenPos();
    const float  width       = ImGui::GetContentRegionAvail().x;
    const float  label_width = std::max(1.0f, width - control_size.x - ImGui::GetStyle().ItemSpacing.x);
    const float  text_height = ImGui::CalcTextSize(label, nullptr, true, label_width).y;
    const float  height      = std::max(control_size.y, text_height);
    ImGui::SetCursorScreenPos(ImVec2{start.x, start.y + (0.5f * (height - text_height))});
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + label_width);
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2{start.x + width - control_size.x, start.y + (0.5f * (height - control_size.y))});
}

void end_row()
{
    ImGui::EndGroup();
}

auto get_row_field_width() -> float
{
    return std::max(dp(200.0f), 0.55f * ImGui::GetContentRegionAvail().x);
}

void Number_entry::reset()
{
    id          = 0;
    wants_focus = false;
}

auto stepper_row(Number_entry& entry, const char* const label, int& value, const int minimum, const int maximum, const int step) -> bool
{
    const ImGuiID id          = ImGui::GetID(label);
    const float   button      = get_control_height();
    const float   value_width = std::max(dp(96.0f), ImGui::CalcTextSize("000000").x + (2.0f * ImGui::GetStyle().FramePadding.x));
    const float   step_width  = std::ceil(button * 2.0f / std::sqrt(3.0f)); // of a regular hexagon
    const float   gap         = dp(4.0f);
    const int     old_value   = value;
    begin_row(label, ImVec2{(2.0f * step_width) + value_width + (2.0f * gap), button});
    ImGui::PushID(label);

    ImGui::BeginDisabled(value <= minimum);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (push_button("-##minus", ImVec2{step_width, button})) {
        value = std::max(minimum, value - step);
    }
    ImGui::PopItemFlag();
    name_item(label, "-");
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, gap);

    if (entry.id == id) {
        ImGui::SetNextItemWidth(value_width);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ImGui::GetStyle().FramePadding.x, 0.5f * (button - ImGui::GetFontSize())});
        if (entry.wants_focus) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::InputInt("##typed", &entry.value, 0, 0);
        ImGui::PopStyleVar();
        name_item(label, "typed");
        if (ImGui::IsItemDeactivated()) {
            value = std::clamp(entry.value, minimum, maximum);
            entry.reset();
        } else if (ImGui::IsItemActive()) {
            entry.wants_focus = false;
        }
    } else {
        std::array<char, 16> text{};
        fmt::format_to_n(text.data(), text.size() - 1, "{}##value", value);
        if (ImGui::Button(text.data(), ImVec2{value_width, button})) {
            entry.id          = id;
            entry.value       = value;
            entry.wants_focus = true;
        }
        name_item(label, "value");
    }
    ImGui::SameLine(0.0f, gap);

    ImGui::BeginDisabled(value >= maximum);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (push_button("+##plus", ImVec2{step_width, button})) {
        value = std::min(maximum, value + step);
    }
    ImGui::PopItemFlag();
    name_item(label, "+");
    ImGui::EndDisabled();

    ImGui::PopID();
    end_row();
    return value != old_value;
}

auto switch_row(const char* const label, const bool is_on) -> bool
{
    const ImVec2 start        = ImGui::GetCursorScreenPos();
    const float  width        = ImGui::GetContentRegionAvail().x;
    const ImVec2 track        {dp(52.0f), dp(28.0f)};
    const float  label_width  = std::max(1.0f, width - track.x - ImGui::GetStyle().ItemSpacing.x);
    const float  text_height  = ImGui::CalcTextSize(label, nullptr, true, label_width).y;
    const float  height       = std::max(get_control_height(), text_height);
    const bool   is_pressed   = ImGui::InvisibleButton(label, ImVec2{width, height});
    erhe::imgui::set_item_debug_label(label);
    ImDrawList* const   draw_list = ImGui::GetWindowDrawList();
    const ImVec4* const colors    = ImGui::GetStyle().Colors;
    if (ImGui::IsItemActive()) {
        draw_list->AddRectFilled(start, ImVec2{start.x + width, start.y + height}, ImGui::GetColorU32(colors[ImGuiCol_HeaderActive]), ImGui::GetStyle().FrameRounding);
    }
    draw_list->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{start.x, start.y + (0.5f * (height - text_height))},
        ImGui::GetColorU32(colors[ImGuiCol_Text]), label, ImGui::FindRenderedTextEnd(label), label_width
    );
    const ImVec2 corner{start.x + width - track.x, start.y + (0.5f * (height - track.y))};
    const float  radius = 0.5f * track.y;
    draw_list->AddRectFilled(corner, ImVec2{corner.x + track.x, corner.y + track.y}, ImGui::GetColorU32(colors[is_on ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg]), radius);
    draw_list->AddRect      (corner, ImVec2{corner.x + track.x, corner.y + track.y}, ImGui::GetColorU32(colors[ImGuiCol_Border]), radius, dp(1.0f));
    draw_list->AddCircleFilled(
        ImVec2{is_on ? (corner.x + track.x - radius) : (corner.x + radius), corner.y + radius},
        radius - dp(4.0f),
        ImGui::GetColorU32(colors[is_on ? ImGuiCol_Text : ImGuiCol_TextDisabled])
    );
    return is_pressed;
}

auto primary_button(const char* const label, const ImVec2 size) -> bool
{
    return push_button(label, size, Button_look::go);
}

void explanation(const char* const text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

} // namespace power_deluxe
