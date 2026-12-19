#include "game/replays_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "menu_window.hpp"
#include "game_state.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <ctime>
#include <optional>

namespace hextiles {

namespace {

[[nodiscard]] auto get_kind_text(const Seat_kind kind) -> const char*
{
    switch (kind) {
        case Seat_kind::agent: return "AI agent";
        case Seat_kind::bot:   return "bot";
        default:               return "human";
    }
}

}

auto format_recording_time(const std::int64_t started) -> std::string
{
    const std::time_t time = static_cast<std::time_t>(started);
    std::tm           local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return fmt::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
}

Replays_window::Replays_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Menu_window&                 menu_window,
    const Tiles&                 tiles
)
    : Imgui_window  {imgui_renderer, imgui_windows, "Replays", "replays"}
    , m_tiles       {tiles}
    , m_game        {game}
    , m_menu_window {menu_window}
{
    set_initial_placement("", 0.6f, 0.6f);
    hide_window();
}

auto Replays_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Replays_window::open()
{
    m_message.clear();
    refresh();
    show_window();
}

void Replays_window::refresh()
{
    m_summaries = list_recordings(m_tiles, m_game.get_recording_directory());
    m_rows.clear();
    for (const Recording_summary& summary : m_summaries) {
        Row row;
        row.file = summary.path.filename().string();
        row.date = (summary.started > 0) ? format_recording_time(summary.started) : std::string{};
        for (const Recorded_player& player : summary.players) {
            if (!row.players.empty()) {
                row.players += ", ";
            }
            row.players += fmt::format("{} ({})", player.name, get_kind_text(player.kind));
        }
        if (summary.recording_status == Recording_status::ok) {
            row.can_open = true;
            if (summary.is_finished) {
                row.result = (summary.winner != no_player) ? fmt::format("{} won{}", summary.players[static_cast<std::size_t>(summary.winner)].name, (summary.win_reason == Win_reason::turn_limit) ? " by the turn limit" : "") : std::string{"No winner"};
                row.state  = (summary.turn > 0) ? fmt::format("Turn {}", summary.turn) : std::string{};
            } else {
                row.can_continue = true;
                row.result = "Not finished";
                row.state  = (summary.turn > 0) ? fmt::format("Ends in turn {}", summary.turn) : std::string{"Ends early"};
            }
        } else if (summary.recording_status == Recording_status::locked) {
            row.result = "Being played";
        } else {
            row.result = summary.message;
        }
        m_rows.push_back(std::move(row));
    }
}

void Replays_window::set_message(const std::string& text)
{
    m_message = text;
}

auto Replays_window::get_row_count() const -> std::size_t
{
    return m_rows.size();
}

auto Replays_window::get_message() const -> const std::string&
{
    return m_message;
}

auto Replays_window::get_summaries() const -> const std::vector<Recording_summary>&
{
    return m_summaries;
}

void Replays_window::imgui()
{
    if (ImGui::Button("Refresh")) {
        refresh();
    }
    ImGui::SameLine();
    if (ImGui::Button("Back to Menu")) {
        hide_window();
        m_menu_window.show_menu();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d game%s in %s", static_cast<int>(m_rows.size()), (m_rows.size() == 1) ? "" : "s", m_game.get_recording_directory().string().c_str());
    if (!m_message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("%s", m_message.c_str());
        ImGui::PopStyleColor();
    }
    if (m_rows.empty()) {
        ImGui::TextWrapped("Every game that this program hosts is recorded here, and a game of bots or AI agents can be watched again.");
        return;
    }
    constexpr ImGuiTableFlags table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV;
    if (!ImGui::BeginTable("##recordings", 5, table_flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Date",    ImGuiTableColumnFlags_WidthFixed, 150.0f);
    ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("Result",  ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Turns",   ImGuiTableColumnFlags_WidthFixed, 150.0f);
    ImGui::TableSetupColumn("",        ImGuiTableColumnFlags_WidthFixed, 150.0f);
    ImGui::TableHeadersRow();
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Row& row = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.date.empty() ? row.file.c_str() : row.date.c_str());
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", row.players.c_str());
        ImGui::TableNextColumn();
        if (row.can_open || (m_summaries[i].recording_status == Recording_status::locked)) {
            ImGui::TextWrapped("%s", row.result.c_str());
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
            ImGui::TextWrapped("%s", row.result.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.state.c_str());
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!row.can_open);
        if (ImGui::Button("Open")) {
            m_game.request_open_recording(m_summaries[i].path);
        }
        ImGui::EndDisabled();
        if (row.can_continue) {
            ImGui::SameLine();
            if (ImGui::Button("Continue")) {
                m_game.request_continue(m_summaries[i].path, std::nullopt, std::nullopt, Start_policy::by_hand);
            }
            ImGui::SetItemTooltip("Opens a lobby in which the players take their old places, and the game goes on where it was stopped");
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace hextiles
