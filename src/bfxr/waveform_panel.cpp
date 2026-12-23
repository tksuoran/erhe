#include "waveform_panel.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace bfxr {

// drawWaveform(): one line through the maximum and minimum of each bar in turn, the first bar at the bottom
void Waveform_panel::draw(Sound_tab& tab)
{
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail  = ImGui::GetContentRegionAvail();
    const ImVec2 size   {std::max(1.0f, avail.x), std::max(1.0f, avail.y)};
    ImGui::Dummy(size);

    const std::vector<double>& silhouette = tab.get_silhouette();
    const int                  bar_count  = std::min(static_cast<int>(silhouette.size() / 2), Sound_renderer::waveform_bar_count);
    const float                bar_height = size.y / static_cast<float>(Sound_renderer::waveform_bar_count);
    const float                thickness  = std::max(1.0f, bar_height); // the line of the page is one bar wide
    const float                half_width = 0.5f * size.x;
    const float                center     = origin.x + half_width;
    const float                bottom     = origin.y + size.y;
    const ImU32                color      = ImGui::GetColorU32(ImGuiCol_PlotLines);
    ImDrawList&                draw_list  = *ImGui::GetWindowDrawList();
    ImVec2                     previous_end{};
    for (int bar = 0; bar < bar_count; ++bar) {
        const float  maximum = std::clamp(static_cast<float>(silhouette[static_cast<std::size_t>(2 * bar)    ]), -1.0f, 1.0f);
        const float  minimum = std::clamp(static_cast<float>(silhouette[static_cast<std::size_t>(2 * bar + 1)]), -1.0f, 1.0f);
        const float  y       = bottom - ((static_cast<float>(bar) + 0.5f) * bar_height);
        const ImVec2 start   {center + (maximum * half_width), y};
        const ImVec2 end     {center + (minimum * half_width), y};
        // A line per segment: a thick polyline has spikes where it turns back
        if (bar > 0) {
            draw_list.AddLine(previous_end, start, color, thickness);
        }
        draw_list.AddLine(start, end, color, thickness);
        previous_end = end;
    }

    if (tab.is_rendering()) {
        ImGui::SetCursorScreenPos(origin);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        erhe::imgui::recorded_text("Rendering...");
        ImGui::PopStyleColor();
    }
}

} // namespace bfxr
