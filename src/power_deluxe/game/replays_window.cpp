#include "game/replays_window.hpp"

#include "android_activity.hpp"
#include "bot_style.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "menu_window.hpp"
#include "page_parts.hpp"
#include "touch_layout.hpp"
#include "game_state.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <optional>

namespace power_deluxe {

namespace {

constexpr const char* manage_popup = "Saved Game##manage";

constexpr ImGuiTableFlags table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV;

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
    Menu_window&                 menu_window
)
    : Page_window  {imgui_renderer, imgui_windows, "Replays", "replays"}
    , m_game        {game}
    , m_menu_window {menu_window}
{
    set_initial_placement("", 0.6f, 0.6f);
    hide_window();
}

auto Replays_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Replays_window::open(const Recording_filter filter)
{
    m_filter = filter;
    m_place  = Recording_place::current;
    m_managed.clear();
    m_message.clear();
    refresh();
    show_window();
}

void Replays_window::refresh()
{
    const std::filesystem::path directory = (m_place == Recording_place::archived) ? (m_game.get_recording_directory() / c_archive_directory) : m_game.get_recording_directory();
    m_summaries        = list_recordings(m_game.get_program_definitions(), directory);
    m_unreadable_count = 0;
    if ((m_filter == Recording_filter::unfinished) && (m_place == Recording_place::current)) {
        std::erase_if(
            m_summaries,
            [this](const Recording_summary& summary) -> bool {
                const bool is_readable = (summary.recording_status == Recording_status::ok) || (summary.recording_status == Recording_status::locked);
                m_unreadable_count += is_readable ? 0 : 1;
                return (summary.recording_status != Recording_status::ok) || summary.is_finished;
            }
        );
    }
    m_rows.clear();
    for (const Recording_summary& summary : m_summaries) {
        Row row;
        row.file = summary.path.filename().string();
        row.date = (summary.started > 0) ? format_recording_time(summary.started) : std::string{};
        for (const Recorded_player& player : summary.players) {
            if (!row.players.empty()) {
                row.players += ", ";
            }
            // A style by the seed stays a secret until the game is over
            const bool        is_secret = (player.style_display == Style_display::by_seed) && !summary.is_finished;
            const std::string style     = player.style.empty() ? std::string{} : fmt::format(", {}", is_secret ? std::string{"By Seed"} : get_style_label(player.style));
            row.players += fmt::format("{} ({}{})", player.name, get_kind_text(player.kind), style);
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

void Replays_window::on_back()
{
    if (m_place == Recording_place::archived) {
        m_place = Recording_place::current;
        m_message.clear();
        refresh();
        return;
    }
    hide_window();
    m_menu_window.show_menu();
}

auto Replays_window::get_page_title() const -> const char*
{
    if (m_place == Recording_place::archived) {
        return "Archived Games";
    }
    return (m_filter == Recording_filter::unfinished) ? "Continue Game" : "Replays";
}

auto Replays_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

void Replays_window::page_imgui()
{
    if (push_button("Refresh", ImVec2{dp(160.0f), 0.0f})) {
        refresh();
    }
    if (m_place == Recording_place::current) {
        ImGui::SameLine();
        if (push_button("Archived", ImVec2{dp(160.0f), 0.0f})) {
            m_place = Recording_place::archived;
            m_message.clear();
            refresh();
        }
    }
    ImGui::TextDisabled("%d game%s, the newest first", static_cast<int>(m_rows.size()), (m_rows.size() == 1) ? "" : "s");
    if (!m_message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("%s", m_message.c_str());
        ImGui::PopStyleColor();
    }
    if (m_rows.empty() && (m_place == Recording_place::archived)) {
        ImGui::TextWrapped("No game is archived. Manage puts a game of the list here.");
    } else if (m_rows.empty()) {
        ImGui::TextWrapped(
            "%s", (m_filter == Recording_filter::unfinished)
                ? "No game waits to go on. Choose Host Game in the menu: every game that this program hosts is saved while it is played."
                : "No game is recorded yet. Choose Host Game in the menu: every game that this program hosts is recorded."
        );
    }
    if (m_unreadable_count > 0) {
        ImGui::TextDisabled("%d file%s cannot be read; Replays tells why", m_unreadable_count, (m_unreadable_count == 1) ? "" : "s");
    }
    const float button_width = std::max(dp(120.0f), get_button_width("Continue"));
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Row& row = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        const ImVec2 start      = ImGui::GetCursorScreenPos();
        const float  width      = ImGui::GetContentRegionAvail().x;
        const float  text_width = width - button_width - ImGui::GetStyle().ItemSpacing.x;
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_width);
        const int turn = std::max(1, m_summaries[i].turn); // 0: no turn has ended
        if (row.can_continue && (m_place == Recording_place::current)) {
            ImGui::Text("%s   Turn %d", row.date.empty() ? row.file.c_str() : row.date.c_str(), turn);
        } else {
            ImGui::Text("%s   %s", row.date.empty() ? row.file.c_str() : row.date.c_str(), row.state.c_str());
        }
        ImGui::TextWrapped("%s", row.players.c_str());
        if ((m_filter == Recording_filter::all) || (m_place == Recording_place::archived)) {
            ImGui::TextDisabled("%s", row.result.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        // Continue above Manage at the right; a game that is being played has neither
        const bool  has_continue  = row.can_continue && (m_place == Recording_place::current);
        const bool  has_manage    = (m_summaries[i].recording_status != Recording_status::locked);
        const float button_height = std::max(dp(48.0f), ImGui::GetFrameHeight()); // a higher one has long points
        const float buttons       = (has_continue ? button_height : 0.0f) + (has_manage ? button_height : 0.0f) + ((has_continue && has_manage) ? ImGui::GetStyle().ItemSpacing.y : 0.0f);
        const float height        = std::max({ImGui::GetItemRectSize().y, buttons, dp(56.0f)});
        float       button_y      = start.y + std::max(0.0f, 0.5f * (height - buttons));
        if (has_continue) {
            ImGui::SetCursorScreenPos(ImVec2{start.x + width - button_width, button_y});
            if (primary_button("Continue", ImVec2{button_width, button_height})) {
                m_game.request_continue(m_summaries[i].path, std::nullopt, std::nullopt, std::nullopt, Start_policy::by_hand);
            }
            button_y += button_height + ImGui::GetStyle().ItemSpacing.y;
        }
        bool is_manage_tapped = false;
        if (has_manage) {
            ImGui::SetCursorScreenPos(ImVec2{start.x + width - button_width, button_y});
            is_manage_tapped = push_button("Manage", ImVec2{button_width, button_height});
        }
        ImGui::SetCursorScreenPos(ImVec2{start.x, start.y + height});
        ImGui::Dummy(ImVec2{0.0f, 0.0f});
        ImGui::PopID();
        if (is_manage_tapped) {
            m_managed  = m_summaries[i].path;
            m_question = Game_question::actions;
            m_message.clear();
            ImGui::OpenPopup(manage_popup);
        }
    }
    manage_question_imgui();
}

void Replays_window::manage_question_imgui()
{
    if (m_managed.empty() || !begin_question(manage_popup)) {
        return;
    }
    bool is_done = false;
    if (m_question == Game_question::actions) {
        ImGui::TextWrapped("%s", m_managed.stem().string().c_str());
        const bool is_archived = (m_place == Recording_place::archived);
        if (question_button(is_archived ? "Restore" : "Archive")) {
            const bool is_moved = is_archived ? restore_recording(m_managed) : archive_recording(m_managed);
            if (!is_moved) {
                m_message = is_archived ? "The game could not be restored" : "The game could not be archived";
            }
            is_done = true;
        }
        same_line_for_question_button("Email");
        if (question_button("Email")) {
            if (!email_file(std::filesystem::absolute(m_managed).string())) {
                m_message = "No mail program can be opened here";
            }
            is_done = true;
        }
        same_line_for_question_button("Delete");
        if (question_button("Delete")) {
            m_question = Game_question::erase;
        }
        same_line_for_question_button("Cancel");
        is_done = question_button("Cancel") || is_done;
    } else {
        ImGui::TextWrapped("Delete this game for good? It cannot be brought back.");
        if (question_button("Delete Game")) {
            if (!delete_recording(m_managed)) {
                m_message = "The game could not be deleted";
            } else {
                remove_shared_file(m_managed.string());
            }
            is_done = true;
        }
        same_line_for_question_button("Keep");
        is_done = question_button("Keep") || is_done;
    }
    if (is_done) {
        m_managed.clear();
        ImGui::CloseCurrentPopup();
        refresh();
    }
    end_question();
}

void Replays_window::content_imgui()
{
    if (is_page()) {
        page_imgui();
        return;
    }
    if (m_filter == Recording_filter::unfinished) {
        ImGui::SeparatorText("Continue Game");
    }
    if (ImGui::Button("Refresh")) {
        refresh();
    }
    ImGui::SameLine();
    if (ImGui::Button("Back to Menu")) {
        on_back();
    }
    ImGui::SameLine();
    align_text_to_row();
    ImGui::TextDisabled("%d game%s in %s", static_cast<int>(m_rows.size()), (m_rows.size() == 1) ? "" : "s", m_game.get_recording_directory().string().c_str());
    if (!m_message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("%s", m_message.c_str());
        ImGui::PopStyleColor();
    }
    if (m_filter == Recording_filter::unfinished) {
        unfinished_imgui();
        return;
    }
    if (m_rows.empty()) {
        ImGui::TextWrapped("Every game that this program hosts is recorded here, and a game of bots or AI agents can be watched again.");
        return;
    }
    table_imgui();
}

// What the rows of both lists begin with
void Replays_window::date_and_players_imgui(const Row& row)
{
    ImGui::TableNextColumn();
    align_text_to_row(); // and the columns after it
    ImGui::TextUnformatted(row.date.empty() ? row.file.c_str() : row.date.c_str());
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", row.players.c_str());
}

namespace {

[[nodiscard]] auto get_date_width() -> float
{
    return std::ceil(ImGui::CalcTextSize("0000-00-00 00:00:00").x);
}

}

void Replays_window::unfinished_imgui()
{
    ImGui::TextWrapped("%s", m_rows.empty() ? "No game waits to go on. Every game that this program hosts is saved here while it is played." : "Games without a winner. They go on where they were stopped.");
    if (m_unreadable_count > 0) {
        ImGui::TextDisabled("%d file%s cannot be read; Replays tells why", m_unreadable_count, (m_unreadable_count == 1) ? "" : "s");
    }
    if (m_rows.empty() || !ImGui::BeginTable("##unfinished", 4, table_flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Date",    ImGuiTableColumnFlags_WidthFixed, get_date_width());
    ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Turn",    ImGuiTableColumnFlags_WidthFixed, scaled(60.0f));
    ImGui::TableSetupColumn("",        ImGuiTableColumnFlags_WidthFixed, scaled(100.0f));
    table_headers_row();
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        date_and_players_imgui(m_rows[i]);
        ImGui::TableNextColumn();
        ImGui::Text("%d", std::max(1, m_summaries[i].turn)); // 0: no turn has ended
        ImGui::TableNextColumn();
        continue_button(i);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void Replays_window::continue_button(const std::size_t row)
{
    if (ImGui::Button("Continue")) {
        m_game.request_continue(m_summaries[row].path, std::nullopt, std::nullopt, std::nullopt, Start_policy::by_hand);
    }
    ImGui::SetItemTooltip("Opens a lobby in which the players take their old places, and the game goes on where it was stopped");
}

void Replays_window::table_imgui()
{
    if (!ImGui::BeginTable("##recordings", 5, table_flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Date",    ImGuiTableColumnFlags_WidthFixed, get_date_width());
    ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("Result",  ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Turns",   ImGuiTableColumnFlags_WidthFixed, scaled(150.0f));
    ImGui::TableSetupColumn("",        ImGuiTableColumnFlags_WidthFixed, scaled(150.0f));
    table_headers_row();
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const Row& row = m_rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        date_and_players_imgui(row);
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
        }
        if (row.can_continue) {
            continue_button(i);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace power_deluxe
