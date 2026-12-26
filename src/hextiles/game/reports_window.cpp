#include "game/reports_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "player_view.hpp"
#include "report.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>

namespace hextiles {

namespace {

[[nodiscard]] auto get_color(const Report_tone tone) -> const ImVec4&
{
    switch (tone) {
        case Report_tone::good: return good_color;
        case Report_tone::bad:  return bad_color;
        case Report_tone::note: return waiting_color;
        default:                return ImGui::GetStyle().Colors[ImGuiCol_Text];
    }
}

}

Reports_window::Reports_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Map_view_source&             source,
    Map_window&                  map_window
)
    : Imgui_window{imgui_renderer, imgui_windows, "Reports", "reports"}
    , m_game      {game}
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
    if (m_game.has_recap()) {
        recap_imgui();
        ImGui::Separator();
    }
    ImGui::BeginChild("##reports", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None, ImGuiWindowFlags_NoNavInputs); // what is above it stays in view
    push_child_text_wrap();
    reports_imgui();
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

void Reports_window::recap_imgui()
{
    Turn_recap&       recap      = m_game.get_recap();
    const bool        is_shown   = recap.is_open();
    const bool        is_playing = recap.is_playing();
    const std::size_t end        = m_game.get_recap_end();
    const std::size_t position   = is_shown ? recap.get_position() : end;
    const float       spacing    = ImGui::GetStyle().ItemInnerSpacing.x;

    const ImVec2 step_size{1.2f * ImGui::GetFrameHeight(), 0.0f};
    const ImVec2 play_size{ImGui::CalcTextSize("Pause").x + (4.0f * ImGui::GetStyle().FramePadding.x), 0.0f}; // the same for both labels
    ImGui::BeginDisabled(position == 0);
    if (ImGui::Button("|<", step_size)) {
        m_game.show_recap();
        recap.go_to(0);
    }
    ImGui::SetItemTooltip("To the end of your last turn");
    same_line_for(step_size.x, spacing);
    if (ImGui::Button("<", step_size)) {
        m_game.show_recap();
        recap.step(Search_direction::previous);
    }
    ImGui::SetItemTooltip("One step back");
    ImGui::EndDisabled();
    same_line_for(play_size.x, spacing);
    if (ImGui::Button(is_playing ? "Pause###play" : "Play###play", play_size)) {
        if (is_playing) {
            recap.pause();
        } else {
            m_game.show_recap();
            recap.play();
        }
    }
    ImGui::SetItemTooltip("Shows on the map what you saw of the others since your last turn");
    same_line_for(step_size.x, spacing);
    ImGui::BeginDisabled(position == end);
    if (ImGui::Button(">", step_size)) {
        recap.step(Search_direction::next);
    }
    ImGui::SetItemTooltip("One step forward");
    ImGui::EndDisabled();
    same_line_for(get_button_width("Now"), spacing);
    ImGui::BeginDisabled(!is_shown);
    if (ImGui::Button("Now")) {
        m_game.show_now();
    }
    ImGui::SetItemTooltip("Back to your units as they are now; a right click on the map and the keys of the game do the same");
    ImGui::EndDisabled();
    same_line_for(get_combo_width(90.0f), spacing);

    View_settings settings = m_game.get_view_settings();
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##speed", c_str(settings.recap_speed))) {
        for (int i = 0; i < recap_speed_count; ++i) {
            const Recap_speed speed = static_cast<Recap_speed>(i);
            if (row_selectable(c_str(speed), speed == settings.recap_speed)) {
                settings.recap_speed = speed;
                m_game.set_view_settings(settings);
                m_game.save_view_settings();
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Recap Speed"); // ImGui tells the recorder no label of a combo
    }

    int                  slider_position = static_cast<int>(position);
    std::array<char, 64> format;
    *fmt::format_to_n(format.data(), format.size() - 1, "{}%d of {}{}", is_shown ? "Looking back: " : "", end, is_shown ? "" : " since your last turn").out = '\0';
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderInt("##recap position", &slider_position, 0, static_cast<int>(end), format.data(), ImGuiSliderFlags_AlwaysClamp)) {
        m_game.show_recap();
        recap.go_to(static_cast<std::size_t>(slider_position));
    }
    erhe::imgui::set_item_debug_label("Recap Position");
}

void Reports_window::reports_imgui()
{
    const Report_log&             log     = m_source->get_reports();
    const std::span<const Report> reports = log.get_reports();
    const Player_view* const      view    = m_source->get_view();
    if (reports.empty() || (view == nullptr)) {
        ImGui::TextDisabled("Nothing to report");
        return;
    }
    const Turn_recap&     recap         = m_game.get_recap();
    const std::size_t     position      = recap.get_position();
    bool                  scrolls       = recap.is_open() && (position != m_shown_position);
    std::optional<Report> clicked;
    m_shown_position = position;
    for (const Report_log::Player_turn& player_turn : log.get_player_turns()) {
        ImGui::PushID(static_cast<int>(player_turn.begin));
        ImGui::TextDisabled("Turn %d of %s", player_turn.turn, view->players[player_turn.player].name.c_str());
        for (std::size_t i = player_turn.begin; i < player_turn.end; ++i) {
            const Report& report = reports[i];
            ImGui::PushID(static_cast<int>(i - player_turn.begin));
            if (report.is_new) {
                align_text_to_row();
                ImGui::TextColored(new_color, "New");
                ImGui::SameLine(0.0f, scaled(8.0f));
            }
            const bool is_to_come = recap.is_open() && (report.position.value_or(0) > position);
            if (wrapped_selectable(report.text.c_str(), is_to_come ? ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] : get_color(report.tone))) {
                clicked = report; // acted on below, since a replay makes its reports again
            }
            if (recap.is_open() && (report.position == position)) { // what the map shows
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(new_color));
                if (scrolls) {
                    ImGui::SetScrollHereY();
                    scrolls = false;
                }
            }
            ImGui::PopID();
        }
        ImGui::PopID();
    }
    if (clicked.has_value()) {
        if (clicked.value().position.has_value()) {
            m_source->go_to_report(clicked.value()); // a replay moves to it, and the view shows the units as they were
        }
        if (clicked.value().location.has_value()) {
            m_map_window.scroll_to(clicked.value().location.value());
            m_source->select_hex(clicked.value().location.value());
        }
    }
}

} // namespace hextiles
