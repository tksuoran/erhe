#include "parameter_slider.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>

namespace bfxr {

namespace {

// toFixed(2)
[[nodiscard]] auto to_two_decimals(const double value) -> double
{
    return std::round(value * 100.0) / 100.0;
}

class Arrow_key
{
public:
    ImGuiKey key;
    int      direction;
};

constexpr std::array<Arrow_key, 4> c_arrow_keys{{
    {ImGuiKey_LeftArrow, -1}, {ImGuiKey_DownArrow, -1}, {ImGuiKey_RightArrow, 1}, {ImGuiKey_UpArrow, 1}
}};

}

Slider_scale::Slider_scale(const erhe::bfxr::Parameter_definition& parameter)
    : min          {parameter.min}
    , max          {parameter.max}
    , default_value{parameter.default_value.as_number()}
{
}

auto Slider_scale::get_tick(const int index) const -> double
{
    return min + (((max - min) * static_cast<double>(index)) / static_cast<double>(tick_count - 1));
}

auto Slider_scale::get_default_tick() const -> int
{
    int closest = 0;
    for (int i = 1; i < tick_count; ++i) {
        if (std::abs(get_tick(i) - default_value) < std::abs(get_tick(closest) - default_value)) {
            closest = i;
        }
    }
    return closest;
}

auto Slider_scale::get_fraction(const double value) const -> double
{
    return std::clamp((value - min) / (max - min), 0.0, 1.0);
}

auto Slider_scale::to_value(const double fraction) const -> double
{
    return snap(min + (fraction * (max - min)));
}

auto Slider_scale::snap(const double value) const -> double
{
    const double stepped = min + (std::round((value - min) / step) * step);
    const double rounded = to_two_decimals(std::clamp(stepped, min, max));
    for (int i = tick_count - 1; i >= 0; --i) {
        const double tick = get_tick(i);
        if (std::abs(tick - rounded) <= snap_distance) {
            return tick;
        }
    }
    return rounded;
}

auto Slider_scale::step_from(const double value, const int direction) const -> double
{
    return std::clamp(to_two_decimals(value) + (static_cast<double>(direction) * step), min, max);
}

void Parameter_slider::draw(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, const std::string_view tooltip, const float width)
{
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    if (window->SkipItems) {
        return;
    }
    const bool          is_disabled = tab.get_synth().param_is_disabled(parameter.name);
    const Slider_scale  scale{parameter};
    const ImGuiContext& context = *ImGui::GetCurrentContext();
    const ImGuiStyle&   style   = context.Style;
    const ImGuiID       id      = window->GetID("##slider");
    const ImVec2        corner  = window->DC.CursorPos;
    const ImRect        frame{corner, ImVec2{corner.x + width, corner.y + ImGui::GetFrameHeight()}};

    ImGui::BeginDisabled(is_disabled);
    ImGui::ItemSize(frame, style.FramePadding.y);
    const bool is_shown = ImGui::ItemAdd(frame, id);
    name_item_for_script(parameter.name, "slider");
    if (!is_shown) {
        ImGui::EndDisabled();
        return;
    }

    const bool is_hovered = ImGui::ItemHoverable(frame, id, context.LastItemData.ItemFlags);
    bool       is_typed   = ImGui::TempInputIsActive(id);
    if (!is_typed && is_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left, ImGuiInputFlags_None, id)) {
        ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
        if (context.IO.KeyCtrl) {
            is_typed      = true;
            m_typed_value = to_two_decimals(tab.get_synth().get_number(parameter.name));
        } else {
            ImGui::SetActiveID(id, window);
            ImGui::SetFocusID(id, window);
            ImGui::FocusWindow(window);
            m_dragged_tab   = &tab;
            m_dragged_id    = id;
            m_dragged_value = std::numeric_limits<double>::quiet_NaN();
        }
    }
    if (is_typed) {
        if (ImGui::TempInputScalar(frame, id, "##slider", ImGuiDataType_Double, &m_typed_value, "%.2f", &scale.min, &scale.max)) {
            tab.change_param(parameter.name, scale.snap(m_typed_value));
        }
        ImGui::EndDisabled();
        return;
    }

    const float unit         = std::max(1.0f, std::round(ImGui::GetFontSize() / 16.0f));
    const float handle_width = 5.0f * unit;
    const float track_min    = frame.Min.x + (0.5f * handle_width);
    const float track_width  = std::max(1.0f, width - handle_width);
    const float tick_top     = frame.Max.y - std::round(0.25f * (frame.Max.y - frame.Min.y));
    if (m_dragged_id == id) {
        drag(tab, parameter, scale, track_min, track_width, tick_top);
    } else if (!is_disabled) {
        press_keys(tab, parameter, scale, id);
    }

    const bool   is_dragged = m_dragged_id == id;
    const double value      = tab.get_synth().get_number(parameter.name);
    const float  handle_x   = track_min + (static_cast<float>(scale.get_fraction(value)) * track_width);
    ImDrawList&  draw_list  = *window->DrawList;
    ImGui::RenderNavCursor(frame, id);
    ImGui::RenderFrame(
        frame.Min, frame.Max,
        ImGui::GetColorU32(is_dragged ? ImGuiCol_FrameBgActive : is_hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg),
        true, style.FrameRounding
    );
    draw_list.AddRectFilled(frame.Min, ImVec2{handle_x, frame.Max.y}, ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.25f), style.FrameRounding);
    const int default_tick = scale.get_default_tick();
    for (int i = 0; i < Slider_scale::tick_count; ++i) {
        const float x = std::round(track_min + (static_cast<float>(scale.get_fraction(scale.get_tick(i))) * track_width));
        if (i == default_tick) {
            draw_list.AddRectFilled(ImVec2{x - unit, tick_top - unit}, ImVec2{x + (2.0f * unit), frame.Max.y}, ImGui::GetColorU32(ImGuiCol_PlotHistogram));
        } else {
            draw_list.AddRectFilled(ImVec2{x, tick_top}, ImVec2{x + unit, frame.Max.y}, ImGui::GetColorU32(ImGuiCol_Text, 0.35f));
        }
    }
    draw_list.AddRectFilled(
        ImVec2{handle_x - (0.5f * handle_width), frame.Min.y + unit}, ImVec2{handle_x + (0.5f * handle_width), frame.Max.y - unit},
        ImGui::GetColorU32(is_dragged ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab), style.GrabRounding
    );
    char      text[32];
    const int length = std::snprintf(text, sizeof(text), "%.2f", value);
    ImGui::RenderTextClipped(frame.Min, frame.Max, text, text + length, nullptr, ImVec2{0.5f, 0.5f});
    ImGui::EndDisabled();

    if (!is_dragged) {
        draw_tooltip(tooltip);
    }
}

// The sound is made at the release, also of a click that changes nothing, as on the page
void Parameter_slider::drag(
    Sound_tab&                              tab,
    const erhe::bfxr::Parameter_definition& parameter,
    const Slider_scale&                     scale,
    const float                             track_min,
    const float                             track_width,
    const float                             tick_top
)
{
    const ImGuiContext& context   = *ImGui::GetCurrentContext();
    const bool          is_active = context.ActiveId == m_dragged_id;
    if (is_active) {
        const ImVec2 mouse    = context.IO.MousePos;
        const double fraction = std::clamp(static_cast<double>((mouse.x - track_min) / track_width), 0.0, 1.0);
        double       value    = scale.to_value(fraction);
        if (mouse.y >= tick_top) { // a tick gives its own value
            const int    tick     = static_cast<int>(std::round(fraction * static_cast<double>(Slider_scale::tick_count - 1)));
            const double distance = std::abs(fraction - scale.get_fraction(scale.get_tick(tick))) * static_cast<double>(track_width);
            if (distance <= (0.1 * static_cast<double>(ImGui::GetFontSize()))) {
                value = scale.get_tick(tick);
            }
        }
        if (value != m_dragged_value) {
            m_dragged_value = value;
            tab.preview_param(parameter.name, value);
        }
    }
    if (!is_active || !context.IO.MouseDown[ImGuiMouseButton_Left]) {
        if (is_active) {
            ImGui::ClearActiveID();
        }
        finish_drag();
    }
}

void Parameter_slider::finish_drag()
{
    m_dragged_id = 0;
    m_dragged_tab->commit_params();
}

// ImGui takes the mouse from an item that is no longer drawn
void Parameter_slider::finish_hidden_drag()
{
    if ((m_dragged_id != 0) && (ImGui::GetActiveID() != m_dragged_id)) {
        finish_drag();
    }
}

void Parameter_slider::press_keys(
    Sound_tab&                              tab,
    const erhe::bfxr::Parameter_definition& parameter,
    const Slider_scale&                     scale,
    const ImGuiID                           id
)
{
    const ImGuiContext& context = *ImGui::GetCurrentContext();
    if ((context.NavId != id) || (context.ActiveId != 0)) {
        return;
    }
    for (const Arrow_key& arrow : c_arrow_keys) {
        ImGui::SetKeyOwner(arrow.key, id); // else ImGui goes to another item
        if (!ImGui::IsKeyPressed(arrow.key, ImGuiInputFlags_Repeat, id)) {
            continue;
        }
        // Some synths round a parameter; the key goes on to the next value that it can have
        const double before = tab.get_synth().get_number(parameter.name);
        double       value  = before;
        do {
            value = scale.step_from(value, arrow.direction);
            tab.preview_param(parameter.name, value);
        } while ((tab.get_synth().get_number(parameter.name) == before) && (value > scale.min) && (value < scale.max));
        tab.commit_params();
    }
}

} // namespace bfxr
