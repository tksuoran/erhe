#include "game/reports_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "map_view_source.hpp"
#include "map_window.hpp"
#include "page_parts.hpp"
#include "player_view.hpp"
#include "report.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace power_deluxe {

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

[[nodiscard]] auto with_alpha(ImVec4 color, const float alpha) -> ImU32
{
    color.w = alpha;
    return ImGui::GetColorU32(color);
}

// What kind of event a report tells of; size is the width and height of the mark
void draw_report_mark(ImDrawList& draw_list, const std::optional<Event_type> event, const ImVec2 center, const float size, const ImU32 color)
{
    const float half  = 0.5f * size;
    const float width = std::max(1.0f, 0.12f * size);
    const auto at = [&center, half](const float x, const float y) -> ImVec2 { return ImVec2{center.x + (x * half), center.y + (y * half)}; };
    if (!event.has_value()) { // a note: an envelope
        draw_list.AddRect(at(-1.0f, -0.65f), at(1.0f, 0.65f), color, 0.0f, width);
        draw_list.AddLine(at(-1.0f, -0.65f), at(0.0f,  0.1f), color, width);
        draw_list.AddLine(at( 0.0f,  0.1f),  at(1.0f, -0.65f), color, width);
        return;
    }
    switch (event.value()) {
        case Event_type::attack: { // crossed swords
            draw_list.AddLine(at(-0.8f, -0.8f), at( 0.8f, 0.8f), color, 1.5f * width);
            draw_list.AddLine(at( 0.8f, -0.8f), at(-0.8f, 0.8f), color, 1.5f * width);
            break;
        }
        case Event_type::ranged_attack: { // a target
            draw_list.AddCircle(center, 0.8f * half, color, 0, width);
            draw_list.AddCircleFilled(center, 0.25f * half, color);
            draw_list.AddLine(at(0.0f, -1.0f), at(0.0f, -0.55f), color, width);
            draw_list.AddLine(at(0.0f,  1.0f), at(0.0f,  0.55f), color, width);
            draw_list.AddLine(at(-1.0f, 0.0f), at(-0.55f, 0.0f), color, width);
            draw_list.AddLine(at( 1.0f, 0.0f), at( 0.55f, 0.0f), color, width);
            break;
        }
        case Event_type::unit_damaged: { // a warning
            draw_list.AddTriangle(at(0.0f, -0.9f), at(1.0f, 0.8f), at(-1.0f, 0.8f), color, width);
            draw_list.AddLine(at(0.0f, -0.25f), at(0.0f, 0.25f), color, width);
            draw_list.AddCircleFilled(at(0.0f, 0.55f), 0.8f * width, color);
            break;
        }
        case Event_type::unit_destroyed: { // a cross in a ring
            draw_list.AddCircle(center, 0.95f * half, color, 0, width);
            draw_list.AddLine(at(-0.4f, -0.4f), at( 0.4f, 0.4f), color, width);
            draw_list.AddLine(at( 0.4f, -0.4f), at(-0.4f, 0.4f), color, width);
            break;
        }
        case Event_type::city_captured: { // a flag
            draw_list.AddLine(at(-0.6f, -0.9f), at(-0.6f, 0.95f), color, width);
            draw_list.AddTriangleFilled(at(-0.55f, -0.9f), at(0.9f, -0.45f), at(-0.55f, 0.05f), color);
            break;
        }
        case Event_type::production_finished: { // a factory
            draw_list.AddRectFilled(at(-0.95f, 0.05f), at(0.95f, 0.85f), color);
            draw_list.AddTriangleFilled(at(-0.3f, 0.1f), at(0.3f, 0.1f), at(0.3f, -0.45f), color);
            draw_list.AddTriangleFilled(at( 0.35f, 0.1f), at(0.95f, 0.1f), at(0.95f, -0.45f), color);
            draw_list.AddRectFilled(at(-0.95f, -0.9f), at(-0.55f, 0.1f), color);
            break;
        }
        case Event_type::building_finished:
        case Event_type::building_ended: { // a hammer
            draw_list.AddLine(at(-0.75f, 0.85f), at(0.25f, -0.15f), color, 1.5f * width);
            draw_list.AddLine(at(-0.05f, -0.75f), at(0.8f, 0.1f), color, 3.0f * width);
            break;
        }
        case Event_type::terrain_damaged: { // a broken line
            draw_list.AddLine(at(-1.0f,  0.5f), at(-0.4f, -0.3f), color, width);
            draw_list.AddLine(at(-0.4f, -0.3f), at( 0.0f,  0.4f), color, width);
            draw_list.AddLine(at( 0.0f,  0.4f), at( 0.5f, -0.6f), color, width);
            draw_list.AddLine(at( 0.5f, -0.6f), at( 1.0f,  0.2f), color, width);
            break;
        }
        case Event_type::player_eliminated: { // out
            draw_list.AddCircle(center, 0.95f * half, color, 0, width);
            draw_list.AddLine(at(-0.65f, -0.65f), at(0.65f, 0.65f), color, width);
            break;
        }
        case Event_type::game_won: { // a star of two triangles
            draw_list.AddTriangleFilled(at(0.0f, -1.0f), at(0.85f, 0.5f), at(-0.85f, 0.5f), color);
            draw_list.AddTriangleFilled(at(0.0f,  1.0f), at(-0.85f, -0.5f), at(0.85f, -0.5f), color);
            break;
        }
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
    if (m_game.is_turn_to_confirm()) {
        return; // no report before the turn is confirmed
    }
    const bool is_touch = get_ui_mode() == Ui_mode::touch;
    if (m_game.has_recap()) {
        if (is_touch) {
            touch_recap_imgui();
        } else {
            recap_imgui();
        }
        ImGui::Separator();
    }
    ImGui::BeginChild("##reports", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None, ImGuiWindowFlags_NoNavInputs); // what is above it stays in view
    push_child_text_wrap();
    if (is_touch) {
        touch_reports_imgui();
    } else {
        reports_imgui();
    }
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

    ImGui::SetNextItemWidth(-1.0f);
    recap_speed_combo();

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

void Reports_window::recap_speed_combo()
{
    View_settings settings = m_game.get_view_settings();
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
}

// Five buttons that keep their places while the recap plays, then the speed, the position and how to get back
void Reports_window::touch_recap_imgui()
{
    Turn_recap&       recap      = m_game.get_recap();
    const bool        is_shown   = recap.is_open();
    const bool        is_playing = recap.is_playing();
    const std::size_t end        = m_game.get_recap_end();
    const std::size_t position   = is_shown ? recap.get_position() : end;
    const float       gap        = dp(4.0f);
    const float       width      = std::floor((ImGui::GetContentRegionAvail().x - (4.0f * gap)) / 5.0f);
    const ImVec2      size{width, std::max(dp(52.0f), ImGui::GetFrameHeight())};

    ImGui::BeginDisabled(position == 0);
    if (push_button("|<", size)) {
        m_game.show_recap();
        recap.go_to(0);
    }
    ImGui::SameLine(0.0f, gap);
    if (push_button("<", size)) {
        m_game.show_recap();
        recap.step(Search_direction::previous);
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, gap);
    if (push_button(is_playing ? "Pause###play" : "Play###play", size)) {
        if (is_playing) {
            recap.pause();
        } else {
            m_game.show_recap();
            recap.play();
        }
    }
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(position == end);
    if (push_button(">", size)) {
        recap.step(Search_direction::next);
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(!is_shown);
    if (is_shown ? primary_button("Now", size) : push_button("Now", size)) {
        m_game.end_recap();
    }
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(std::floor(0.5f * ImGui::GetContentRegionAvail().x));
    recap_speed_combo();
    ImGui::SameLine(0.0f, gap);
    int                  slider_position = static_cast<int>(position);
    std::array<char, 32> format;
    *fmt::format_to_n(format.data(), format.size() - 1, "%d of {}", end).out = '\0';
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderInt("##recap position", &slider_position, 0, static_cast<int>(end), format.data(), ImGuiSliderFlags_AlwaysClamp)) {
        m_game.show_recap();
        recap.go_to(static_cast<std::size_t>(slider_position));
    }
    erhe::imgui::set_item_debug_label("Recap Position");

    if (is_shown) {
        ImGui::TextColored(new_color, "Looking back. Tap Now to end it.");
    } else {
        ImGui::TextDisabled("Since your last turn");
    }
}

void Reports_window::report_shown(const Report& report, const bool is_clicked)
{
    if (is_clicked) {
        m_clicked = report; // acted on after the list, since a replay makes its reports again
    }
    const Turn_recap& recap = m_game.get_recap();
    if (recap.is_open() && (report.position == recap.get_position())) { // what the map shows
        if (get_ui_mode() == Ui_mode::desktop) { // the rows of the panel are plain text: those still to come are gray
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(new_color));
        }
        if (m_scrolls) {
            ImGui::SetScrollHereY();
            m_scrolls = false;
        }
    }
}

void Reports_window::go_to_clicked()
{
    if (!m_clicked.has_value()) {
        return;
    }
    const Report& report = m_clicked.value();
    if (report.position.has_value()) {
        m_source->go_to_report(report); // a replay moves to it, and the view shows the units as they were
    }
    if (report.location.has_value()) {
        m_map_window.scroll_to(report.location.value());
        m_source->select_hex(report.location.value());
    }
    m_clicked.reset();
}

// One row: the mark of the kind, the sentence, and below it the turn and the place; a new one has a dot
void Reports_window::touch_report_row(const Player_view& view, const Report& report, const Report_log::Player_turn& player_turn)
{
    const Turn_recap& recap       = m_game.get_recap();
    const bool        is_to_come  = recap.is_open() && (report.position.value_or(0) > recap.get_position());
    const ImVec4&     color       = is_to_come ? ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] : get_color(report.tone);
    const float       padding     = dp(6.0f);
    const float       mark_width  = dp(32.0f);
    const float       dot_width   = dp(16.0f);
    const float       font_size   = ImGui::GetFontSize();
    const float       small_size  = std::floor(0.85f * font_size);
    const ImVec2      start       = ImGui::GetCursorScreenPos();
    const float       width       = ImGui::GetContentRegionAvail().x;
    const float       text_width  = std::max(1.0f, width - mark_width - dot_width);
    const ImVec2      text_size   = ImGui::CalcTextSize(report.text.c_str(), nullptr, false, text_width);

    std::array<char, 160> meta{};
    const std::string&    name = view.players[static_cast<std::size_t>(player_turn.player)].name;
    char*                 out  = fmt::format_to_n(meta.data(), meta.size() - 1, "Turn {}, {}", player_turn.turn, name).out;
    if (report.location.has_value()) {
        const std::string& city  = view.get_city_name(report.location.value());
        const std::size_t  space = static_cast<std::size_t>((meta.data() + meta.size() - 1) - out);
        if (city.empty()) {
            static_cast<void>(fmt::format_to_n(out, space, " at ({}, {})", report.location.value().x, report.location.value().y));
        } else {
            static_cast<void>(fmt::format_to_n(out, space, " at {}", city));
        }
    }
    const ImVec2 meta_size = ImGui::GetFont()->CalcTextSizeA(small_size, FLT_MAX, text_width, meta.data());
    const float  height    = std::max(dp(56.0f), text_size.y + meta_size.y + (2.0f * padding));

    const bool is_pressed = ImGui::InvisibleButton("##report", ImVec2{width, height});
    erhe::imgui::set_item_debug_label(report.text);
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const ImVec2      corner{start.x + width, start.y + height};
    if (ImGui::IsItemActive()) {
        draw_list->AddRectFilled(start, corner, ImGui::GetColorU32(ImGuiCol_HeaderActive));
    }
    draw_list->AddLine(ImVec2{start.x, corner.y}, corner, ImGui::GetColorU32(ImGuiCol_Separator), dp(1.0f));
    const float top = start.y + std::floor(0.5f * (height - text_size.y - meta_size.y));
    draw_report_mark(*draw_list, report.event, ImVec2{start.x + (0.5f * mark_width) - dp(2.0f), start.y + (0.5f * height)}, dp(20.0f), ImGui::GetColorU32(color));
    draw_list->AddText(ImGui::GetFont(), font_size, ImVec2{start.x + mark_width, top}, ImGui::GetColorU32(color), report.text.c_str(), nullptr, text_width);
    draw_list->AddText(ImGui::GetFont(), small_size, ImVec2{start.x + mark_width, top + text_size.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), meta.data(), nullptr, text_width);
    if (report.is_new) {
        draw_list->AddCircleFilled(ImVec2{corner.x - (0.5f * dot_width), start.y + (0.5f * height)}, dp(5.0f), ImGui::GetColorU32(new_color));
    }
    report_shown(report, is_pressed);
}

// In the order of the desktop: the newest turn of a player first, and what happened in it in its order
void Reports_window::touch_reports_imgui()
{
    const Report_log&             log     = m_source->get_reports();
    const std::span<const Report> reports = log.get_reports();
    const Player_view* const      view    = m_source->get_view();
    if (reports.empty() || (view == nullptr)) {
        ImGui::TextDisabled("Nothing to report yet. What happens to your units and cities is listed here.");
        return;
    }
    const Turn_recap& recap = m_game.get_recap();
    m_scrolls        = recap.is_open() && (recap.get_position() != m_shown_position);
    m_shown_position = recap.get_position();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f); // the rows touch each other
    for (const Report_log::Player_turn& player_turn : log.get_player_turns()) {
        for (std::size_t i = player_turn.begin; i < player_turn.end; ++i) {
            ImGui::PushID(static_cast<int>(i));
            touch_report_row(*view, reports[i], player_turn);
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
    go_to_clicked();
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
    m_scrolls        = recap.is_open() && (position != m_shown_position);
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
            const bool is_pressed = wrapped_selectable(report.text.c_str(), is_to_come ? ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] : get_color(report.tone));
            report_shown(report, is_pressed);
            ImGui::PopID();
        }
        ImGui::PopID();
    }
    go_to_clicked();
}

} // namespace power_deluxe
