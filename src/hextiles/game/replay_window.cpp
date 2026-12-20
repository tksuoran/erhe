#include "game/replay_window.hpp"

#include "tile_renderer.hpp"

#include "game/ui_style.hpp"
#include "report.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace hextiles {

namespace {

constexpr float column_spacing = 16.0f;
constexpr float map_share      = 0.78f; // of the height, when the window is put below the map

}

Replay_window::Replay_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Replay_control&              control,
    Tile_renderer&               tile_renderer
)
    : Imgui_window  {imgui_renderer, imgui_windows, "Replay", "replay"}
    , m_control     {control}
    , m_tile_renderer{tile_renderer}
{
    set_initial_placement("", 0.6f, 0.12f);
    set_show_in_menu(false);
    hide_window();
}

auto Replay_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

auto Replay_window::is_available() const -> bool
{
    return m_control.is_open();
}

void Replay_window::start()
{
    set_show_in_menu(true);
    show_window();
}

void Replay_window::stop()
{
    set_show_in_menu(false);
    hide_window();
}

void Replay_window::on_begin()
{
    const char* const title = get_title().c_str();
    if ((ImGui::FindWindowByName(title) == nullptr) && (ImGui::FindWindowSettingsByID(ImHashStr(title)) == nullptr)) {
        m_wants_dock = true;
    }
}

void Replay_window::imgui()
{
    if (m_wants_dock) {
        m_wants_dock = false;
        ImGuiWindow* const map_window = ImGui::FindWindowByName("Map");
        if ((map_window != nullptr) && (map_window->DockNode != nullptr)) {
            ImGui::DockContextQueueDock(
                ImGui::GetCurrentContext(), map_window, map_window->DockNode, ImGui::GetCurrentWindow(), ImGuiDir_Down, map_share, false
            );
        }
    }
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return;
    }
    status_imgui(*view);
    transport_imgui();
    speed_imgui();
    view_imgui(*view); // changes the view, so after what shows it
    timeline_imgui(*view);
    jump_imgui();
}

void Replay_window::status_imgui(const Player_view& view)
{
    const std::size_t behind_count = m_control.get_end() - m_control.get_position();
    std::array<char, 96> text;
    if (m_control.is_finished() && (view.winner != no_player)) {
        *fmt::format_to_n(text.data(), text.size() - 1, "{} has won the game", view.players[view.winner].name).out = '\0';
        big_text(text.data(), good_color);
    } else if (!m_control.is_playing()) {
        big_text("Paused", waiting_color);
    } else if (behind_count == 0) {
        big_text("Live", good_color);
    } else {
        *fmt::format_to_n(text.data(), text.size() - 1, "Playing, {} behind", behind_count).out = '\0';
        big_text(text.data(), new_color);
    }
    const float text_y       = ImGui::GetItemRectMin().y + (0.25f * ImGui::GetFontSize()); // in the middle of the big text
    const auto  beside_title = [text_y]() -> void { ImGui::SetCursorScreenPos(ImVec2{ImGui::GetCursorScreenPos().x, text_y}); };
    ImGui::SameLine(scaled(340.0f));
    beside_title();
    ImGui::Text("Turn %d, round %d of %s", view.turn, view.round, view.players[view.current_player].name.c_str());
    ImGui::SameLine(0.0f, scaled(2.0f * column_spacing));
    beside_title();
    ImGui::TextDisabled("Command %d of %d", static_cast<int>(m_control.get_position()), static_cast<int>(m_control.get_end()));
    if (view.turn <= view.parameters.protection_turn_count) {
        ImGui::SameLine(0.0f, scaled(2.0f * column_spacing));
        beside_title();
        ImGui::TextDisabled("No attacks until turn %d", view.parameters.protection_turn_count + 1);
    }
    if (view.winner != no_player) {
        ImGui::SameLine(0.0f, scaled(2.0f * column_spacing));
        beside_title();
        ImGui::Text("The game ended %s", describe_win_reason(get_win_reason(view)));
    } else if (view.parameters.max_turn_count > 0) {
        ImGui::SameLine(0.0f, scaled(2.0f * column_spacing));
        beside_title();
        ImGui::TextDisabled("Turn limit %d", view.parameters.max_turn_count);
    }
    if (!m_control.get_error().empty()) {
        ImGui::TextColored(bad_color, "%s", m_control.get_error().c_str());
    }
}

void Replay_window::step_button(const char* const label, const char* const tooltip, const Replay_unit unit, const Search_direction direction)
{
    const bool is_possible = (direction == Search_direction::next)
        ? (m_control.get_position() < m_control.get_end())
        : (m_control.get_position() > 0);
    ImGui::BeginDisabled(!is_possible);
    if (ImGui::Button(label)) {
        m_control.step(unit, direction);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", tooltip);
    ImGui::SameLine();
}

void Replay_window::transport_imgui()
{
    const ImVec2 play_size{ImGui::CalcTextSize("Pause").x + (4.0f * ImGui::GetStyle().FramePadding.x), 0.0f}; // the same for both labels

    step_button("< Turn",    "To the beginning of the turn, or of the one before it",  Replay_unit::turn,    Search_direction::previous);
    step_button("< Round",   "To the beginning of the round, or of the one before it", Replay_unit::round,   Search_direction::previous);
    step_button("< Command", "One command back",                                       Replay_unit::command, Search_direction::previous);
    ImGui::BeginDisabled(m_control.is_finished());
    if (ImGui::Button(m_control.is_playing() ? "Pause###play" : "Play###play", play_size)) {
        if (m_control.is_playing()) {
            m_control.pause();
        } else {
            m_control.play();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    step_button("Command >", "One command forward",               Replay_unit::command, Search_direction::next);
    step_button("Round >",   "To the beginning of the next round", Replay_unit::round,   Search_direction::next);
    step_button("Turn >",    "To the beginning of the next turn",  Replay_unit::turn,    Search_direction::next);
    if (m_control.get_source() == Replay_source::file) {
        if (ImGui::Button("End")) {
            m_control.go_to(m_control.get_end());
        }
        ImGui::SetItemTooltip("To the last command");
    } else {
        ImGui::BeginDisabled(m_control.is_finished());
        if (ImGui::Button("Live")) {
            m_control.go_live();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("To what happens now");
    }
}

void Replay_window::speed_imgui()
{
    ImGui::SameLine(0.0f, scaled(2.0f * column_spacing));
    ImGui::SetNextItemWidth(scaled(140.0f));
    if (ImGui::BeginCombo("##speed", c_str(m_control.get_speed()))) {
        for (int i = 0; i < replay_speed_count; ++i) {
            const Replay_speed speed = static_cast<Replay_speed>(i);
            if (ImGui::Selectable(c_str(speed), speed == m_control.get_speed())) {
                m_control.set_speed(speed);
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Speed"); // ImGui tells the recorder no label of a combo
    }
    ImGui::SetItemTooltip("Commands shown in a second");
}

namespace {

constexpr ImVec4 marker_colors[replay_marker_count] = {
    {1.00f, 0.50f, 0.30f, 1.0f}, // battle
    {1.00f, 0.90f, 0.35f, 1.0f}, // capture
    {0.80f, 0.55f, 1.00f, 1.0f}  // elimination
};

}

void Replay_window::jump_button(const char* const label, const char* const tooltip, const Replay_marker marker, const Search_direction direction)
{
    const bool is_possible = m_control.get_timeline().find_marker(marker, m_control.get_position(), direction).has_value();
    ImGui::BeginDisabled(!is_possible);
    ImGui::PushStyleColor(ImGuiCol_Text, marker_colors[static_cast<int>(marker)]);
    if (ImGui::Button(label)) {
        m_control.jump(marker, direction);
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", tooltip);
    ImGui::SameLine();
}

void Replay_window::jump_imgui()
{
    jump_button("< Battle",       "To the end of the battle before this position",   Replay_marker::battle,      Search_direction::previous);
    jump_button("Battle >",       "To the end of the next battle",                   Replay_marker::battle,      Search_direction::next);
    jump_button("< Capture",      "To the capture of a city before this position",   Replay_marker::capture,     Search_direction::previous);
    jump_button("Capture >",      "To the next capture of a city",                   Replay_marker::capture,     Search_direction::next);
    jump_button("< Elimination",  "To the elimination of a player before this position", Replay_marker::elimination, Search_direction::previous);
    jump_button("Elimination >",  "To the next elimination of a player",             Replay_marker::elimination, Search_direction::next);
    ImGui::NewLine();
}

// The turns are ticks, the band has the color of the player whose round it is, and the lanes below it hold the markers.
// The columns are cached for the width (Replay_timeline::get_columns()), so a frame draws about one rectangle for each run of them.
void Replay_window::timeline_imgui(const Player_view& view)
{
    const float  width     = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
    const float  height    = std::round(ImGui::GetFrameHeight() * 2.0f);
    const ImVec2 origin    = ImGui::GetCursorScreenPos();
    const ImVec2 lower_end{origin.x + width, origin.y + height};
    ImGui::InvisibleButton("Timeline", ImVec2{width, height});
    const bool is_hovered = ImGui::IsItemHovered();

    const std::size_t end = m_control.get_end();
    const float       x_to_position = (end > 0) ? (static_cast<float>(end) / width) : 0.0f;
    const auto        get_position  = [&origin, x_to_position, end](const float x) -> std::size_t {
        return std::min(end, static_cast<std::size_t>(std::max(0.0f, std::round((x - origin.x) * x_to_position))));
    };
    if (ImGui::IsItemActivated()) {
        m_control.begin_scrub();
    }
    if (ImGui::IsItemActive()) {
        m_control.scrub_to(get_position(ImGui::GetIO().MousePos.x));
    }
    if (ImGui::IsItemDeactivated()) {
        m_control.end_scrub();
    }

    const int                                 pixel_width = static_cast<int>(width);
    const std::span<const Timeline_column>    columns     = m_control.get_timeline().get_columns(pixel_width, end);
    ImDrawList* const                         draw_list   = ImGui::GetWindowDrawList();
    const float                               band_height = std::round(height * 0.38f);
    const float                               lane_height = std::round((height - band_height - 4.0f) / static_cast<float>(replay_marker_count));
    draw_list->AddRectFilled(origin, lower_end, IM_COL32(24, 24, 28, 255));

    // The band, in runs of columns of one player
    for (std::size_t first = 0; first < columns.size();) {
        std::size_t last = first + 1;
        while ((last < columns.size()) && (columns[last].player == columns[first].player)) {
            ++last;
        }
        if (columns[first].player >= 0) {
            const glm::vec4 color = m_tile_renderer.get_player_color(columns[first].player); // as the units of the player
            draw_list->AddRectFilled(
                ImVec2{origin.x + static_cast<float>(first), origin.y + 1.0f},
                ImVec2{origin.x + static_cast<float>(last),  origin.y + band_height},
                ImGui::GetColorU32(ImVec4{color.r, color.g, color.b, 1.0f})
            );
        }
        first = last;
    }
    for (std::size_t column = 0; column < columns.size(); ++column) {
        const float x = origin.x + static_cast<float>(column);
        if (columns[column].is_turn_start) {
            draw_list->AddLine(ImVec2{x, origin.y + 1.0f}, ImVec2{x, origin.y + band_height}, IM_COL32(0, 0, 0, 200));
        }
        for (int marker = 0; marker < replay_marker_count; ++marker) {
            if ((columns[column].marker_mask & (1u << marker)) != 0u) {
                const float y = origin.y + band_height + 2.0f + (lane_height * static_cast<float>(marker));
                draw_list->AddRectFilled(ImVec2{x, y}, ImVec2{x + 2.0f, y + lane_height - 1.0f}, ImGui::GetColorU32(marker_colors[marker]));
            }
        }
    }

    // Where the replay is
    const float position_x = origin.x + ((end > 0) ? (static_cast<float>(m_control.get_position()) / static_cast<float>(end)) * width : 0.0f);
    draw_list->AddLine(ImVec2{position_x, origin.y}, ImVec2{position_x, lower_end.y}, IM_COL32(0, 0, 0, 255), 5.0f); // dark under light: readable on any band
    draw_list->AddLine(ImVec2{position_x, origin.y}, ImVec2{position_x, lower_end.y}, IM_COL32(255, 255, 255, 255), 2.0f);
    draw_list->AddRect(origin, lower_end, IM_COL32(90, 90, 100, 255));

    if (is_hovered || ImGui::IsItemActive()) {
        const std::size_t                command = get_position(ImGui::GetIO().MousePos.x);
        const Replay_index_entry* const  entry   = m_control.get_index_entry(std::min(command, end > 0 ? (end - 1) : std::size_t{0}));
        if (entry != nullptr) {
            ImGui::SetTooltip(
                "Command %d of %d: turn %d, round %d of %s",
                static_cast<int>(command), static_cast<int>(end), entry->turn, entry->round, view.players[entry->current_player].name.c_str()
            );
        } else {
            ImGui::SetTooltip("Command %d of %d", static_cast<int>(command), static_cast<int>(end));
        }
    }
}

void Replay_window::view_imgui(const Player_view& view)
{
    constexpr const char* c_whole_map = "Whole map";
    std::array<char, 96>  label;
    const auto get_label = [&view, &label](const int player) -> const char* {
        if (player == no_player) {
            return c_whole_map;
        }
        *fmt::format_to_n(label.data(), label.size() - 1, "What {} sees", view.players[player].name).out = '\0';
        return label.data();
    };
    int selected_player = m_control.get_view_player();
    ImGui::SameLine(0.0f, scaled(column_spacing));
    ImGui::SetNextItemWidth(scaled(200.0f));
    if (ImGui::BeginCombo("##view", get_label(selected_player))) {
        for (int player = no_player; player < static_cast<int>(view.players.size()); ++player) {
            ImGui::PushID(player);
            if (ImGui::Selectable(get_label(player), player == selected_player)) {
                selected_player = player;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("View"); // ImGui tells the recorder no label of a combo
    }
    m_control.set_view_player(selected_player); // does nothing when it is the same
}

} // namespace hextiles
