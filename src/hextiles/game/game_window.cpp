#include "game/game_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "game_recording.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "menu_window.hpp"
#include "page_parts.hpp"
#include "tile_renderer.hpp"
#include "touch_layout.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace hextiles {

namespace {

constexpr int         player_icon_unit_type = 7; // Panzer
constexpr const char* outcome_popup         = "Game Over###outcome"; // one popup with two titles
constexpr const char* disconnected_popup    = "Disconnected###outcome";
constexpr const char* resign_popup          = "Resign the game?";
constexpr const char* resign_other_popup    = "Resign another player?";
constexpr const char* idle_cities_popup     = "Cities without production";
constexpr const char* fuel_warning_popup    = "Low on fuel";
constexpr int         max_shown_idle_cities = 8;
constexpr float       column_spacing = 16.0f; // between two texts in one line

// Keeps the next text or button in the line when it fits into the window
void same_line_if_fits(const char* const label)
{
    const float width = get_push_button_width(label);
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if ((ImGui::GetItemRectMax().x + column_spacing + width) <= right) {
        ImGui::SameLine(0.0f, scaled(column_spacing));
    }
}

}

Game_window::Game_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Game", "game"}
    , m_game         {game}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
{
    hide_window();
}

auto Game_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Game_window::start()
{
    m_has_shown_outcome = false;
    m_resigning_player  = 0;
    if (get_ui_mode() == Ui_mode::desktop) { // the touch interface has its panel
        show_window();
    }
}

void Game_window::imgui()
{
    if (m_game.is_reviewing()) {
        reviewing_imgui();
        return;
    }
    const Session* const session = m_game.get_session();
    if (session == nullptr) {
        return;
    }
    if (m_game.is_observer() && (session->get_session_state() == Session_state::playing)) {
        observer_imgui(*m_game.get_host_session());
        return;
    }
    const bool               is_closed = session->get_session_state() == Session_state::closed;
    const Player_view* const view      = is_closed ? nullptr : m_game.get_control().get_view(); // the last one tells nothing of the game now
    own_definitions_note(m_game);
    if (view != nullptr) {
        turn_imgui(*view);
        commands_imgui(*view);
        lists_imgui();
        messages_imgui();
        away_players_imgui(*view);
        fuel_warning_imgui();
    }
    closed_imgui();
    if (m_game.get_host_session() != nullptr) {
        recording_imgui(*m_game.get_host_session());
    }
    resign_imgui();
    leave_imgui();
    outcome_question_imgui(view);
}

void Game_window::closed_imgui()
{
    if (m_game.get_session()->get_session_state() == Session_state::closed) {
        big_text((m_game.get_rejoin_ticket() != nullptr) ? "Disconnected" : "The game has ended", bad_color);
        rejoin_button();
    }
}

void Game_window::outcome_question_imgui(const Player_view* const view)
{
    if ((view == nullptr) || (view->winner != no_player) || view->players[view->player].eliminated) {
        outcome_imgui(view);
    }
}

// Nothing without a seat in a game: observing and recordings are not in the touch interface (D8 of doc/plans/hextiles_android.md)
auto Game_window::get_own_view() -> const Player_view*
{
    const Session* const session = m_game.get_session();
    const bool           is_open = (session != nullptr) && (session->get_session_state() != Session_state::closed);
    return is_open ? m_game.get_control().get_view() : nullptr;
}

void Game_window::game_tab_imgui()
{
    if (m_game.get_session() == nullptr) {
        return;
    }
    const Player_view* const view = get_own_view();
    own_definitions_note(m_game);
    closed_imgui();
    if (view != nullptr) {
        turn_imgui(*view);
        players_imgui(*view);
        lists_imgui();
        messages_imgui();
        away_players_imgui(*view);
    }
    if (m_game.get_host_session() != nullptr) {
        recording_imgui(*m_game.get_host_session());
    }
    resign_imgui();
    leave_game_imgui();
}

void Game_window::questions_imgui()
{
    if (m_game.get_session() == nullptr) {
        return;
    }
    const Player_view* const view = get_own_view();
    if (view != nullptr) {
        fuel_warning_imgui();
        idle_cities_imgui(*view);
    }
    outcome_question_imgui(view);
}

void Game_window::map_notices_imgui(const Dp_rectangle& map)
{
    const Turn_recap& recap        = m_game.get_recap();
    const bool        is_recap     = recap.is_open() && !recap.is_holding();
    const int         unread_count = m_game.get_control().get_unread_message_count();
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNavInputs;
    const float top    = dp(map.position.y + 8.0f);
    const float height = std::max(dp(52.0f), ImGui::GetFrameHeight());

    if (is_recap) {
        ImGui::SetNextWindowPos(ImVec2{dp(map.position.x + (0.5f * map.size.x)), top}, ImGuiCond_Always, ImVec2{0.5f, 0.0f});
        if (ImGui::Begin("Recap Notice", nullptr, flags)) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(new_color, "Looking back at what the others did");
            if (push_button("Skip Recap", ImVec2{-1.0f, height})) {
                m_game.show_now();
                Player_control&   control = m_game.get_control();
                const Unit* const unit    = control.get_selected_unit();
                if ((unit != nullptr) && control.is_own_turn()) {
                    control.pick_unit(unit->id); // the map goes to it, as at the start of a turn
                }
            }
        }
        ImGui::End();
    }

    if ((unread_count > 0) && (get_own_view() != nullptr)) {
        std::array<char, 32> label;
        *fmt::format_to_n(label.data(), label.size() - 1, "{} new message{}###unread", unread_count, (unread_count == 1) ? "" : "s").out = '\0';
        ImGui::SetNextWindowPos(ImVec2{dp(map.right() - 8.0f), top}, ImGuiCond_Always, ImVec2{1.0f, 0.0f});
        // Narrower than what is left of the notice of the recap
        if (ImGui::Begin("Unread Messages", nullptr, flags)) {
            if (push_button(label.data(), ImVec2{0.0f, height})) {
                m_game.get_messages_window().open();
            }
        }
        ImGui::End();
    }
}

void Game_window::end_turn()
{
    const Player_view* const view = m_game.get_control().get_view();
    if (view == nullptr) {
        return;
    }
    m_game.show_now();
    if (get_idle_city_count(*view) > 0) {
        ImGui::OpenPopup(idle_cities_popup);
    } else {
        m_game.get_control().end_round();
    }
}

void Game_window::players_imgui(const Player_view& view)
{
    ImGui::SeparatorText("Players");
    for (int player = 0; player < static_cast<int>(view.players.size()); ++player) {
        const Public_player& public_player = view.players[static_cast<std::size_t>(player)];
        const ImVec4&        color         = ImGui::GetStyle().Colors[(player == view.current_player) ? ImGuiCol_Text : ImGuiCol_TextDisabled];
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        ImGui::TextColored(color, "%s%s%s", public_player.name.c_str(), (player == view.player) ? " (you)" : "", public_player.eliminated ? " (out of the game)" : "");
    }
}

void Game_window::observer_imgui(Host_session& host)
{
    const Replay_control& replay = m_game.get_replay_control();
    if (replay.is_open()) {
        big_text("Observing", good_color);
        ImGui::TextWrapped("The Replay window has the pace, the steps and whose eyes you look through.");
    } else {
        const Public_status status = host.get_public_status();
        big_text((status.winner != no_player) ? "The game is over" : "Hosting", waiting_color);
        if (!replay.get_error().empty()) {
            ImGui::TextWrapped("%s", replay.get_error().c_str());
        } else {
            ImGui::TextWrapped("You cannot watch this game, because a human plays in it. Only a game of AI agents and bots can be watched.");
        }
        ImGui::Spacing();
        const std::vector<std::string>& names = host.get_lobby().player_names;
        if (status.winner != no_player) {
            ImGui::TextWrapped("%s has won the game %s", names[status.winner].c_str(), describe_win_reason(status.win_reason));
        } else {
            ImGui::TextWrapped("Turn %d of %s", status.turn, names[status.current_player].c_str());
        }
    }
    own_definitions_note(m_game);
    observer_players_imgui(host);
    ImGui::Spacing();
    recording_imgui(host);
    leave_imgui();
}

void Game_window::recording_imgui(const Host_session& host)
{
    if (!host.get_recording_error().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("The game is not recorded: %s", host.get_recording_error().c_str());
        ImGui::PopStyleColor();
    } else if (!host.get_recording_path().empty()) {
        ImGui::TextDisabled("Recorded in %s", host.get_recording_path().filename().string().c_str());
        ImGui::SetItemTooltip("%s", host.get_recording_path().string().c_str());
    }
    const erhe::net::Port_mapping_status internet = m_game.get_internet_status();
    if (internet.state == erhe::net::Port_mapping_state::open) {
        ImGui::TextDisabled("Open to the Internet");
    } else if (internet.state == erhe::net::Port_mapping_state::lost) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("Not open to the Internet any more, so players elsewhere can be cut off. %s", get_failure_text(internet.failure));
        ImGui::PopStyleColor();
    }
}

void Game_window::reviewing_imgui()
{
    const Replay_control&  replay    = m_game.get_replay_control();
    const Game_recording*  recording = replay.get_recording();
    const Player_view* const view    = replay.get_view();
    big_text("Reviewing", good_color);
    ImGui::TextWrapped("%s", m_game.get_reviewed_path().filename().string().c_str());
    ImGui::TextWrapped("The Replay window has the timeline, the pace and whose eyes you look through.");
    own_definitions_note(m_game);
    if (!replay.get_error().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("%s", replay.get_error().c_str());
        ImGui::PopStyleColor();
    }
    if ((recording != nullptr) && (view != nullptr)) {
        ImGui::SeparatorText("Players");
        for (int player = 0; player < static_cast<int>(recording->header.players.size()); ++player) {
            m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
            ImGui::SameLine();
            const bool    is_out = view->players[static_cast<std::size_t>(player)].eliminated;
            const ImVec4& color  = ImGui::GetStyle().Colors[(player == view->current_player) ? ImGuiCol_Text : ImGuiCol_TextDisabled];
            ImGui::TextColored(color, "%s%s%s", recording->header.players[static_cast<std::size_t>(player)].name.c_str(), get_note(recording->header.players[static_cast<std::size_t>(player)].kind), is_out ? " (out of the game)" : "");
            count_imgui(replay.get_player_counts(), player);
        }
        if (replay.is_finished() && (view->winner != no_player)) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s has won the game %s", view->players[static_cast<std::size_t>(view->winner)].name.c_str(), describe_win_reason(get_win_reason(*view)));
        } else {
            turn_limit_imgui(*view);
        }
    }
    ImGui::Spacing();
    if (ImGui::Button("Battle Oracle")) {
        m_menu_window.show_battle_oracle();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close Recording")) {
        m_menu_window.show_menu();
    }
}

// Who is out is told as of the moment that is shown
void Game_window::observer_players_imgui(Host_session& host)
{
    const Public_status      status = host.get_public_status();
    const Lobby_state&       lobby  = host.get_lobby();
    const Player_view* const view   = m_game.get_replay_control().get_view();
    const int current_player = (view != nullptr) ? view->current_player : status.current_player;
    ImGui::SeparatorText("Players");
    for (int player = 0; player < static_cast<int>(lobby.player_names.size()); ++player) {
        const bool is_out = (view != nullptr) ? view->players[player].eliminated : status.eliminated[player];
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        const ImVec4& color = ImGui::GetStyle().Colors[(player == current_player) ? ImGuiCol_Text : ImGuiCol_TextDisabled];
        ImGui::TextColored(color, "%s%s%s", lobby.player_names[player].c_str(), get_note(lobby.player_kinds[player]), is_out ? " (out of the game)" : "");
        count_imgui((view != nullptr) ? m_game.get_replay_control().get_player_counts() : std::span<const Player_count>{status.player_counts}, player);
        if (!status.eliminated[player] && host.is_away(player)) {
            away_imgui(lobby.player_names[player], player);
        }
    }
    resign_away_player_imgui(lobby.player_names[m_resigning_player]);
}

void Game_window::rejoin_button()
{
    const Rejoin_ticket* const ticket = m_game.get_rejoin_ticket();
    if ((ticket != nullptr) && question_button("Rejoin")) {
        m_game.request_rejoin(*ticket); // hides this window
        ImGui::CloseCurrentPopup();     // nothing happens outside the popup
    }
}

void Game_window::turn_imgui(const Player_view& view)
{
    if (view.winner != no_player) {
        const bool has_won = view.winner == view.player;
        big_text(has_won ? "You have won!" : "You have lost", has_won ? good_color : bad_color);
        if (!has_won) {
            ImGui::TextWrapped("%s has won the game", view.players[view.winner].name.c_str());
        }
        ImGui::TextWrapped("The game ended %s", describe_win_reason(get_win_reason(view)));
    } else if (view.current_player == view.player) {
        big_text("Your turn", good_color);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, waiting_color);
        const bool is_away = m_game.get_session()->is_away(view.current_player);
        ImGui::TextWrapped("Waiting for %s%s", view.players[view.current_player].name.c_str(), is_away ? ", who is away" : "");
        ImGui::PopStyleColor();
    }

    ImGui::Text("Turn %d", view.turn);
    same_line_for(ImGui::CalcTextSize("Technology 100").x, scaled(column_spacing));
    ImGui::Text("Technology %d", view.technology);
    if (view.turn <= view.parameters.protection_turn_count) {
        ImGui::TextDisabled("No attacks until turn %d", view.parameters.protection_turn_count + 1);
    }
    turn_limit_imgui(view);
}

// Rule R19. Who has the most cities is not told while the game runs, only the own count.
void Game_window::turn_limit_imgui(const Player_view& view)
{
    const int max_turn_count = view.parameters.max_turn_count;
    if ((max_turn_count == 0) || (view.winner != no_player)) {
        return;
    }
    const int turns_left = get_turns_left(max_turn_count, view.turn);
    if (turns_left > 0) {
        ImGui::Text("%d turn%s left of %d", turns_left, (turns_left == 1) ? "" : "s", max_turn_count);
    } else {
        ImGui::TextWrapped("The turn limit %d ended in a tie: the first turn that breaks it is the last", max_turn_count);
    }
    ImGui::SetItemTooltip("Then the player with the most cities wins, with equal cities the one with the most units");
    if (view.player != no_player) {
        const std::ptrdiff_t city_count = std::count_if(
            view.own_units.begin(), view.own_units.end(), [this](const Unit& unit) -> bool { return is_city(*m_game.get_view_source().get_tiles(), unit); }
        );
        ImGui::Text("You have %d cit%s", static_cast<int>(city_count), (city_count == 1) ? "y" : "ies");
    }
}

// Nothing without the counts
void Game_window::count_imgui(const std::span<const Player_count> counts, const int player)
{
    if (static_cast<std::size_t>(player) < counts.size()) {
        const Player_count& count = counts[static_cast<std::size_t>(player)];
        ImGui::TextDisabled("      %d cit%s, %d unit%s", count.cities, (count.cities == 1) ? "y" : "ies", count.units, (count.units == 1) ? "" : "s");
    }
}

auto Game_window::get_idle_city_count(const Player_view& view) const -> int
{
    const Tiles& tiles = *m_game.get_control().get_tiles();
    return static_cast<int>(std::count_if(
        view.own_units.begin(),
        view.own_units.end(),
        [&tiles](const Unit& unit) -> bool { return is_city(tiles, unit) && (unit.production == Unit_none); }
    ));
}

void Game_window::end_round_imgui(const Player_view& view)
{
    if (ImGui::Button("End Turn", ImVec2{-1.0f, ImGui::GetFrameHeight() * 1.3f})) {
        end_turn();
    }
    idle_cities_imgui(view);
}

void Game_window::idle_cities_imgui(const Player_view& view)
{
    Player_control& control = m_game.get_control();
    if (!begin_question(idle_cities_popup)) {
        return;
    }
    const int idle_count = get_idle_city_count(view);
    ImGui::TextColored(warning_color, "%d cit%s nothing. End the turn anyway?", idle_count, (idle_count == 1) ? "y produces" : "ies produce");
    const bool is_touch = get_ui_mode() == Ui_mode::touch;
    ImGui::TextDisabled(is_touch ? "Tap a city to go to it:" : "Click a city to go to it:");
    if (is_touch) {
        touch_idle_cities_imgui(view);
    }
    int shown_count = 0;
    for (const Unit& unit : view.own_units) {
        if (is_touch || !is_city(*control.get_tiles(), unit) || (unit.production != Unit_none)) {
            continue;
        }
        if (shown_count == max_shown_idle_cities) {
            ImGui::TextDisabled("and %d more", idle_count - shown_count);
            break;
        }
        ++shown_count;
        ImGui::PushID(static_cast<int>(unit.id));
        if (row_selectable(unit.name.empty() ? "City" : unit.name.c_str(), false)) { // closes the popup
            control.pick_unit(unit.id);
        }
        ImGui::PopID();
    }
    ImGui::Spacing();
    if (question_button("End Anyway")) {
        control.end_round();
        ImGui::CloseCurrentPopup();
    }
    same_line_for_question_button("Go Back");
    // The question is over when the time of the turn is
    if (question_button("Go Back") || !control.is_own_turn()) {
        ImGui::CloseCurrentPopup();
    }
    end_question();
}

// All of them, as rows that scroll, so that the buttons below stay in sight; a tap goes to the city and its City tab
void Game_window::touch_idle_cities_imgui(const Player_view& view)
{
    Player_control& control      = m_game.get_control();
    const float     row_height   = std::max(dp(52.0f), ImGui::GetFrameHeight());
    const float     below        = std::max(get_touch_item_size(), ImGui::GetFrameHeight()) + dp(48.0f); // the buttons and the padding
    const float     room         = ImGui::GetMainViewport()->Size.y - dp(32.0f) - ImGui::GetCursorPosY() - below;
    const float     rows_height  = row_height * static_cast<float>(get_idle_city_count(view));
    const float     list_height  = std::min(rows_height, std::max(row_height, room));
    unit_id_t       picked       = no_unit_id;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,         ImVec2{ImGui::GetStyle().ItemSpacing.x, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2{0.0f, 0.5f});
    if (ImGui::BeginChild("##idle_cities", ImVec2{0.0f, list_height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoSavedSettings)) {
        for (const Unit& unit : view.own_units) {
            if (!is_city(*control.get_tiles(), unit) || (unit.production != Unit_none)) {
                continue;
            }
            std::array<char, 32> place;
            *fmt::format_to_n(place.data(), place.size() - 1, "at {}, {}", unit.location.x, unit.location.y).out = '\0';
            ImGui::PushID(static_cast<int>(unit.id));
            if (ImGui::Selectable(unit.name.empty() ? "City" : unit.name.c_str(), false, ImGuiSelectableFlags_None, ImVec2{0.0f, row_height})) {
                picked = unit.id;
            }
            const ImVec2 min  = ImGui::GetItemRectMin();
            const ImVec2 max  = ImGui::GetItemRectMax();
            const ImVec2 size = ImGui::CalcTextSize(place.data());
            ImDrawList* const draw_list = ImGui::GetWindowDrawList();
            draw_list->AddText(ImVec2{max.x - size.x - dp(8.0f), min.y + (0.5f * (max.y - min.y - size.y))}, ImGui::GetColorU32(ImGuiCol_TextDisabled), place.data());
            draw_list->AddLine(ImVec2{min.x, max.y}, max, ImGui::GetColorU32(ImGuiCol_Separator), dp(1.0f));
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    if (picked != no_unit_id) {
        control.pick_unit(picked);
        ImGui::CloseCurrentPopup();
    }
}

void Game_window::commands_imgui(const Player_view& view)
{
    Player_control& control       = m_game.get_control();
    const int       waiting_count = control.get_waiting_count();
    const float     spacing       = ImGui::GetStyle().ItemSpacing.x;
    const float     half_width    = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;

    // Not disabled while a command is on its way, which would flicker
    ImGui::BeginDisabled(!control.is_own_turn());
    if (ImGui::Button("Previous Unit", ImVec2{half_width, 0.0f})) {
        m_game.show_now();
        control.select_next(Search_direction::previous);
    }
    ImGui::SameLine();
    if (ImGui::Button("Next Unit", ImVec2{half_width, 0.0f})) {
        m_game.show_now();
        control.select_next(Search_direction::next);
    }
    end_round_imgui(view);
    ImGui::EndDisabled();
    const int  new_count        = control.get_reports().get_new_count();
    const bool has_waiting_unit = control.is_own_turn() && (waiting_count > 0);
    if (has_waiting_unit) {
        ImGui::TextDisabled("%d unit%s can still act", waiting_count, (waiting_count == 1) ? "" : "s");
    }
    if (new_count > 0) {
        if (has_waiting_unit) {
            ImGui::SameLine(0.0f, scaled(column_spacing));
        }
        ImGui::TextColored(new_color, "%d new report%s", new_count, (new_count == 1) ? "" : "s");
    } else if (!has_waiting_unit) {
        ImGui::TextDisabled(" "); // what is below stays in its place
    }
    if (!control.get_message().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", control.get_message().c_str());
        ImGui::PopStyleColor();
    }
}

void Game_window::lists_imgui()
{
    if (push_button("Units")) {
        m_game.get_units_window().toggle_window_visibility();
    }
    ImGui::SetItemTooltip("All units with their condition and their values");
    same_line_for(get_push_button_width("Cities"));
    if (push_button("Cities")) {
        m_game.get_cities_window().toggle_window_visibility();
    }
    ImGui::SetItemTooltip("All cities with what they produce");
    same_line_for(get_push_button_width("Messages"));
}

void Game_window::messages_imgui()
{
    if (push_button("Messages")) {
        m_game.get_messages_window().open();
    }
    ImGui::SetItemTooltip("Write to the other players, and read what they wrote");
    const int unread_count = m_game.get_control().get_unread_message_count();
    if (unread_count > 0) {
        same_line_for(ImGui::CalcTextSize("10 new messages").x, scaled(column_spacing));
        ImGui::TextColored(new_color, "%d new message%s", unread_count, (unread_count == 1) ? "" : "s");
    }
}

void Game_window::away_players_imgui(const Player_view& view)
{
    for (int player = 0; player < static_cast<int>(view.players.size()); ++player) {
        const Public_player& public_player = view.players[player];
        if (!public_player.eliminated && m_game.get_session()->is_away(player)) {
            away_imgui(public_player.name, player);
        }
    }
    resign_away_player_imgui(view.players[m_resigning_player].name);
}

void Game_window::away_imgui(const std::string& name, const int player)
{
    ImGui::TextColored(warning_color, "%s is away", name.c_str());
    const Host_session* const host = m_game.get_host_session();
    if ((host == nullptr) || (host->get_public_status().winner != no_player)) {
        return;
    }
    const std::string label = fmt::format("Resign {}", name);
    same_line_if_fits(label.c_str());
    ImGui::PushID(player);
    if (push_button(label.c_str())) {
        m_resigning_player   = player;
        m_opens_resign_popup = true; // the popup belongs to the window, not to this ID
    }
    ImGui::PopID();
}

void Game_window::resign_away_player_imgui(const std::string& name)
{
    if (m_opens_resign_popup) {
        m_opens_resign_popup = false;
        ImGui::OpenPopup(resign_other_popup);
    }
    if (!begin_question(resign_other_popup)) {
        return;
    }
    ImGui::Text("The units and cities of %s are removed, and %s cannot continue to play.", name.c_str(), name.c_str());
    const bool is_away = m_game.get_session()->is_away(m_resigning_player);
    if (is_away && question_button("Resign Player")) {
        static_cast<void>(m_game.get_host_session()->resign_away_player(m_resigning_player)); // the next view shows it
        ImGui::CloseCurrentPopup();
    }
    same_line_for_question_button("Keep Waiting");
    // The question is over when the player is back
    if (question_button("Keep Waiting") || !is_away) {
        ImGui::CloseCurrentPopup();
    }
    end_question();
}

void Game_window::resign_imgui()
{
    ImGui::Spacing();
    if (m_game.get_control().is_playing()) {
        if (push_button("Resign")) {
            ImGui::OpenPopup(resign_popup);
        }
        same_line_for(get_push_button_width("Leave Game"));
    }
    if (begin_question(resign_popup)) {
        ImGui::TextUnformatted("This ends the game for you: your units and cities are removed. You can watch the others play on.");
        ImGui::TextUnformatted("To go on later, take Leave Game instead.");
        if (question_button("Give Up")) {
            m_game.get_control().resign();
            ImGui::CloseCurrentPopup();
        }
        same_line_for_question_button("Play On");
        if (question_button("Play On")) {
            ImGui::CloseCurrentPopup();
        }
        end_question();
    }
}

// What becomes of the game
void Game_window::leave_text_imgui()
{
    const Host_session* const host = m_game.get_host_session();
    if (host == nullptr) {
        ImGui::TextUnformatted("You can come back with Rejoin in the Join Game window while the host plays on.");
        return;
    }
    if (host->get_public_status().winner != no_player) {
        ImGui::TextUnformatted("The game is over. Menu > Replays shows it again.");
    } else if (host->get_recording_error().empty() && !host->get_recording_path().empty()) {
        ImGui::TextUnformatted("The game is saved. Continue it later with Menu > Continue Game.");
    } else {
        ImGui::TextColored(bad_color, "The game is not saved, and it cannot be continued later.");
    }
    const std::size_t here_count = m_game.get_bot_count() + (m_game.is_observer() ? 0 : 1);
    if (host->get_lobby().player_names.size() > here_count) {
        ImGui::TextUnformatted("It stops for the other players too.");
    }
}

void Game_window::leave_imgui()
{
    if (ImGui::Button("Battle Oracle")) {
        m_menu_window.show_battle_oracle();
    }
    ImGui::SetItemTooltip("What every unit does to every other one; the game goes on");
    ImGui::SameLine();
    leave_game_imgui();
}

void Game_window::leave_game_imgui(const ImVec2& button_size)
{
    if (push_button("Leave Game", button_size)) {
        ImGui::OpenPopup("Leave the game?");
    }
    if (begin_question("Leave the game?")) {
        leave_text_imgui();
        if (question_button("Leave")) {
            ImGui::CloseCurrentPopup();
            m_menu_window.show_menu();
        }
        same_line_for_question_button("Stay");
        if (question_button("Stay")) {
            ImGui::CloseCurrentPopup();
        }
        end_question();
    }
}

void Game_window::fuel_warning_imgui()
{
    const std::optional<Fuel_question>& question = m_game.get_fuel_question();
    if (question.has_value() && !ImGui::IsPopupOpen(fuel_warning_popup)) {
        ImGui::OpenPopup(fuel_warning_popup);
    }
    if (!begin_question(fuel_warning_popup)) {
        return;
    }
    if (!question.has_value()) {
        ImGui::CloseCurrentPopup(); // answered or dropped elsewhere
        end_question();
        return;
    }
    const Player_control& control = m_game.get_control();
    const Unit* const     unit    = control.get_known_state().find_unit(question.value().unit);
    const char* const     name    = (unit != nullptr) ? control.get_tiles()->get_unit_type(unit->type).name.c_str() : "The unit";
    ImGui::TextColored(warning_color, "From there the fuel of %s does not bring it back to an own city or carrier.", name);
    ImGui::TextUnformatted("It can be lost when the fuel runs out.");
    std::optional<Fuel_answer> answer;
    if (question_button("Ignore")) {
        answer = Fuel_answer::ignore;
    }
    ImGui::SetItemTooltip("Make the move");
    same_line_for_question_button("Cancel");
    if (question_button("Cancel")) {
        answer = Fuel_answer::cancel;
    }
    same_line_for_question_button("Return to Refuel");
    if (question_button("Return to Refuel")) {
        answer = Fuel_answer::return_to_refuel;
    }
    ImGui::SetItemTooltip("Go to the nearest own city or carrier with room");
    if (get_ui_mode() == Ui_mode::desktop) {
        ImGui::TextDisabled("Options > Warn Before Fuel Runs Out turns this question off");
    }
    if (answer.has_value()) {
        ImGui::CloseCurrentPopup();
        m_game.answer_fuel_question(answer.value());
    }
    end_question();
}

void Game_window::outcome_counts_imgui(const Player_view& view)
{
    for (int player = 0; player < static_cast<int>(view.player_counts.size()); ++player) {
        const Player_count& count = view.player_counts[static_cast<std::size_t>(player)];
        ImGui::BulletText("%s: %d cit%s, %d unit%s", view.players[static_cast<std::size_t>(player)].name.c_str(), count.cities, (count.cities == 1) ? "y" : "ies", count.units, (count.units == 1) ? "" : "s");
    }
}

void Game_window::touch_outcome_counts_imgui(const Player_view& view)
{
    if (view.player_counts.empty() || !ImGui::BeginTable("outcome", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_NoSavedSettings)) {
        return;
    }
    ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Cities", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Cities ").x);
    ImGui::TableSetupColumn("Units",  ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Units ").x);
    ImGui::TableNextRow(); // texts, not headers that a finger could take for buttons
    for (const char* const heading : {"Player", "Cities", "Units"}) {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", heading);
    }
    for (int player = 0; player < static_cast<int>(view.player_counts.size()); ++player) {
        const Player_count& count     = view.player_counts[static_cast<std::size_t>(player)];
        const bool          is_winner = player == view.winner;
        const glm::vec4     rgba      = m_tile_renderer.get_player_color(player);
        ImGui::TableNextRow();
        if (is_winner) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(ImVec4{new_color.x, new_color.y, new_color.z, 0.16f}));
        }
        ImGui::TableNextColumn();
        ImGui::TextColored(
            ImVec4{rgba.x, rgba.y, rgba.z, 1.0f}, "%s%s", view.players[static_cast<std::size_t>(player)].name.c_str(), (player == view.player) ? " (you)" : ""
        );
        if (is_winner) {
            ImGui::SameLine();
            ImGui::TextColored(new_color, "Winner");
        }
        ImGui::TableNextColumn();
        ImGui::Text("%d", count.cities);
        ImGui::TableNextColumn();
        ImGui::Text("%d", count.units);
    }
    ImGui::EndTable();
}

void Game_window::touch_outcome_buttons_imgui()
{
    const float  gap = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 size{std::floor(0.5f * (ImGui::GetContentRegionAvail().x - gap)), std::max(dp(56.0f), ImGui::GetFrameHeight())};
    if (primary_button("Back to Menu", size)) {
        ImGui::CloseCurrentPopup();
        m_menu_window.show_menu();
    }
    ImGui::SameLine();
    if (push_button("Look at the Map", size)) {
        ImGui::CloseCurrentPopup();
    }
}

void Game_window::outcome_imgui(const Player_view* const view)
{
    if (!m_has_shown_outcome) {
        m_has_shown_outcome = true;
        ImGui::OpenPopup(outcome_popup);
    }
    const bool can_rejoin = m_game.get_rejoin_ticket() != nullptr;
    const bool is_touch   = get_ui_mode() == Ui_mode::touch;
    if (!begin_question(can_rejoin ? disconnected_popup : outcome_popup)) {
        return;
    }
    if ((view == nullptr) || ((view->winner == no_player) && !view->players[view->player].eliminated)) {
        const Client_session* const client = m_game.get_client_session();
        big_text(can_rejoin ? "Disconnected" : "The game has ended", bad_color);
        ImGui::TextUnformatted((client != nullptr) ? client->get_end_text() : c_str(Session_end::closed_by_user));
        if (can_rejoin) {
            ImGui::TextUnformatted("The host keeps your place in the game while it plays on.");
        }
    } else if (view->winner == view->player) {
        big_text("Victory!", good_color);
        ImGui::Text("You have won %s.", describe_win_reason(get_win_reason(*view)));
        if (is_touch) {
            touch_outcome_counts_imgui(*view);
        } else {
            outcome_counts_imgui(*view);
        }
    } else {
        big_text("Defeat", bad_color);
        if (view->winner != no_player) {
            ImGui::Text("%s has won the game %s.", view->players[view->winner].name.c_str(), describe_win_reason(get_win_reason(*view)));
            if (is_touch) {
                touch_outcome_counts_imgui(*view);
            } else {
                outcome_counts_imgui(*view);
            }
        } else {
            ImGui::TextUnformatted("You have lost your last unit and city. The others play on.");
            if (m_game.get_host_session() != nullptr) {
                ImGui::TextColored(warning_color, "Back to Menu ends the game for all players.");
            }
        }
    }
    ImGui::Spacing();
    rejoin_button();
    if (is_touch) {
        touch_outcome_buttons_imgui();
    } else {
        if (question_button("Back to Menu")) {
            ImGui::CloseCurrentPopup();
            m_menu_window.show_menu();
        }
        same_line_for_question_button("Look at the Map");
        if (question_button("Look at the Map")) {
            ImGui::CloseCurrentPopup();
        }
    }
    end_question();
}

} // namespace hextiles
