#include "game/reports_window.hpp"

#include "game/ui_style.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "player_view.hpp"
#include "report.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <span>

namespace hextiles {

namespace {

[[nodiscard]] auto get_color(const Report_tone tone) -> const ImVec4&
{
    switch (tone) {
        case Report_tone::good: return good_color;
        case Report_tone::bad:  return bad_color;
        default:                return ImGui::GetStyle().Colors[ImGuiCol_Text];
    }
}

}

Reports_window::Reports_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Map_view_source&             source,
    Map_window&                  map_window
)
    : Imgui_window{imgui_renderer, imgui_windows, "Reports", "reports"}
    , m_source    {&source}
    , m_map_window{map_window}
{
    hide_window();
}

void Reports_window::set_source(Map_view_source& source)
{
    m_source = &source;
}

auto Reports_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Reports_window::imgui()
{
    const Report_log&             log     = m_source->get_reports();
    const std::span<const Report> reports = log.get_reports();
    const Player_view* const      view    = m_source->get_view();
    if (reports.empty() || (view == nullptr)) {
        ImGui::TextDisabled("Nothing to report");
        return;
    }
    for (const Report_log::Round& round : log.get_rounds()) {
        ImGui::PushID(static_cast<int>(round.begin));
        ImGui::TextDisabled("Turn %d, round %d of %s", round.turn, round.round, view->players[round.player].name.c_str());
        for (std::size_t i = round.begin; i < round.end; ++i) {
            const Report& report = reports[i];
            ImGui::PushID(static_cast<int>(i - round.begin));
            if (report.is_new) {
                ImGui::TextColored(new_color, "New");
                ImGui::SameLine(0.0f, 8.0f);
            }
            if (wrapped_selectable(report.text.c_str(), get_color(report.tone)) && report.location.has_value()) {
                m_map_window.scroll_to(report.location.value());
                m_source->select_hex(report.location.value());
            }
            ImGui::PopID();
        }
        ImGui::PopID();
    }
}

} // namespace hextiles
