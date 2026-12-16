#include "animation/time_axis.hpp"

#include <imgui/imgui.h>

#include <cmath>
#include <cstdio>

namespace editor {

void Time_axis::draw_ticks(
    ImDrawList&    draw_list,
    const float    y_top,
    const float    y_bottom,
    const float    label_y,
    const uint32_t grid_color,
    const uint32_t label_color
) const
{
    const float step       = get_tick_step();
    const float first_tick = std::ceil(m_time_min / step) * step;
    for (float t = first_tick; t <= m_time_max; t += step) {
        const float x = time_to_x(t);
        draw_list.AddLine(ImVec2{x, y_top}, ImVec2{x, y_bottom}, grid_color);
        char label[32];
        snprintf(label, sizeof(label), "%g", (std::abs(t) < (step * 0.5f)) ? 0.0 : static_cast<double>(t)); // no "-0"
        draw_list.AddText(ImVec2{x + 3.0f, label_y}, label_color, label);
    }
}

void Time_axis::draw_playhead_marker(ImDrawList& draw_list, const float time, const float y_top, const float y_bottom, const uint32_t color) const
{
    if ((time < m_time_min) || (time > m_time_max)) {
        return;
    }
    const float x = time_to_x(time);
    draw_list.AddLine(ImVec2{x, y_top}, ImVec2{x, y_bottom}, color, 1.5f);
    draw_list.AddTriangleFilled(ImVec2{x - 5.0f, y_top}, ImVec2{x + 5.0f, y_top}, ImVec2{x, y_top + 8.0f}, color);
    char label[32];
    snprintf(label, sizeof(label), "%.3f", static_cast<double>(time));
    const ImVec2 text_size = ImGui::CalcTextSize(label);
    const bool   fits      = (x + 9.0f + text_size.x) < (m_screen_x + m_width);
    const ImVec2 text_min{fits ? (x + 7.0f) : (x - 7.0f - text_size.x), y_top + 3.0f};
    draw_list.AddRectFilled( // over the labels of the ticks
        ImVec2{fits ? (x + 1.0f) : (text_min.x - 2.0f), text_min.y}, ImVec2{fits ? (text_min.x + text_size.x + 2.0f) : (x - 1.0f), text_min.y + text_size.y}, ImGui::GetColorU32(ImGuiCol_WindowBg)
    );
    draw_list.AddText(text_min, color, label);
}

} // namespace editor
