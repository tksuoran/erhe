#include "game/game_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "game_recording.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "menu_window.hpp"
#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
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

[[nodiscard]] auto get_popup_button_size() -> ImVec2
{
    return ImVec2{scaled(150.0f), 0.0f};
}

// Keeps the next text or button in the line when it fits into the window
void same_line_if_fits(const char* const label)
{
    const float width = ImGui::CalcTextSize(label).x + (2.0f * ImGui::GetStyle().FramePadding.x);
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
    show_window();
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
        players_imgui(*view);
        fuel_warning_imgui();
    }
    if (is_closed) {
        big_text((m_game.get_rejoin_ticket() != nullptr) ? "Disconnected" : "The game has ended", bad_color);
        rejoin_button();
    }
    if (m_game.get_host_session() != nullptr) {
        recording_imgui(*m_game.get_host_session());
    }
    resign_imgui();
    leave_imgui();
    if (is_closed || (view == nullptr) || (view->winner != no_player) || view->players[view->player].eliminated) {
        outcome_imgui(view);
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
            ImGui::TextWrapped("You can not watch this game, because a human plays in it. Only a game of AI agents and bots can be watched.");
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
    if ((ticket != nullptr) && ImGui::Button("Rejoin", get_popup_button_size())) {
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
    ImGui::SameLine(0.0f, scaled(column_spacing));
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
    Player_control& control = m_game.get_control();
    if (ImGui::Button("End Turn", ImVec2{-1.0f, ImGui::GetFrameHeight() * 1.3f})) {
        m_game.show_now();
        if (get_idle_city_count(view) > 0) {
            ImGui::OpenPopup(idle_cities_popup);
        } else {
            control.end_round();
        }
    }

    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(idle_cities_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const int idle_count = get_idle_city_count(view);
    ImGui::TextColored(warning_color, "%d cit%s nothing. End the turn anyway?", idle_count, (idle_count == 1) ? "y produces" : "ies produce");
    ImGui::TextDisabled("Click a city to go to it:");
    int shown_count = 0;
    for (const Unit& unit : view.own_units) {
        if (!is_city(*control.get_tiles(), unit) || (unit.production != Unit_none)) {
            continue;
        }
        if (shown_count == max_shown_idle_cities) {
            ImGui::TextDisabled("and %d more", idle_count - shown_count);
            break;
        }
        ++shown_count;
        ImGui::PushID(static_cast<int>(unit.id));
        if (ImGui::Selectable(unit.name.empty() ? "City" : unit.name.c_str())) { // closes the popup
            control.pick_unit(unit.id);
        }
        ImGui::PopID();
    }
    ImGui::Spacing();
    if (ImGui::Button("End Anyway", get_popup_button_size())) {
        control.end_round();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    // The question is over when the time of the turn is
    if (ImGui::Button("Go Back", get_popup_button_size()) || !control.is_own_turn()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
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
    if (ImGui::Button("Units")) {
        m_game.get_units_window().toggle_window_visibility();
    }
    ImGui::SetItemTooltip("All units with their condition and their values");
    ImGui::SameLine();
    if (ImGui::Button("Cities")) {
        m_game.get_cities_window().toggle_window_visibility();
    }
    ImGui::SetItemTooltip("All cities with what they produce");
    ImGui::SameLine();
}

void Game_window::messages_imgui()
{
    if (ImGui::Button("Messages")) {
        m_game.get_messages_window().open();
    }
    ImGui::SetItemTooltip("Write to the other players, and read what they wrote");
    const int unread_count = m_game.get_control().get_unread_message_count();
    if (unread_count > 0) {
        ImGui::SameLine(0.0f, scaled(column_spacing));
        ImGui::TextColored(new_color, "%d new message%s", unread_count, (unread_count == 1) ? "" : "s");
    }
}

void Game_window::players_imgui(const Player_view& view)
{
    ImGui::SeparatorText("Players");
    for (int player = 0; player < static_cast<int>(view.players.size()); ++player) {
        const Public_player& public_player = view.players[player];
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        const bool        is_away = !public_player.eliminated && m_game.get_session()->is_away(player);
        const bool        is_own  = player == view.player;
        const char* const note    = public_player.eliminated ? (is_own ? " (you, out of the game)" : " (out of the game)") : (is_own ? " (you)" : "");
        if (player == view.current_player) {
            ImGui::Text("%s%s", public_player.name.c_str(), note);
        } else {
            ImGui::TextDisabled("%s%s", public_player.name.c_str(), note);
        }
        count_imgui(view.player_counts, player);
        if (is_away) {
            away_imgui(public_player.name, player);
        }
    }
    resign_away_player_imgui(view.players[m_resigning_player].name);
}

void Game_window::away_imgui(const std::string& name, const int player)
{
    same_line_if_fits("away");
    ImGui::TextColored(warning_color, "away");
    const Host_session* const host = m_game.get_host_session();
    if ((host == nullptr) || (host->get_public_status().winner != no_player)) {
        return;
    }
    const std::string label = fmt::format("Resign {}", name);
    same_line_if_fits(label.c_str());
    ImGui::PushID(player);
    if (ImGui::Button(label.c_str())) {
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
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(resign_other_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::Text("The units and cities of %s are removed, and %s can not play on.", name.c_str(), name.c_str());
    const bool is_away = m_game.get_session()->is_away(m_resigning_player);
    if (is_away && ImGui::Button("Resign Player", get_popup_button_size())) {
        static_cast<void>(m_game.get_host_session()->resign_away_player(m_resigning_player)); // the next view shows it
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    // The question is over when the player is back
    if (ImGui::Button("Keep Waiting", get_popup_button_size()) || !is_away) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Game_window::resign_imgui()
{
    ImGui::Spacing();
    if (m_game.get_control().is_playing()) {
        if (ImGui::Button("Resign")) {
            ImGui::OpenPopup(resign_popup);
        }
        ImGui::SameLine();
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal(resign_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("This ends the game for you: your units and cities are removed. You can watch the others play on.");
        ImGui::TextUnformatted("To go on later, take Leave Game instead.");
        if (ImGui::Button("Give Up", get_popup_button_size())) {
            m_game.get_control().resign();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Play On", get_popup_button_size())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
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
        ImGui::TextUnformatted("The game is saved. Go on later with Menu > Continue Game.");
    } else {
        ImGui::TextColored(bad_color, "The game is not saved, and it can not go on later.");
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
    if (ImGui::Button("Leave Game")) {
        ImGui::OpenPopup("Leave the game?");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Leave the game?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        leave_text_imgui();
        if (ImGui::Button("Leave", get_popup_button_size())) {
            ImGui::CloseCurrentPopup();
            m_menu_window.show_menu();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stay", get_popup_button_size())) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Game_window::fuel_warning_imgui()
{
    const std::optional<Fuel_question>& question = m_game.get_fuel_question();
    if (question.has_value() && !ImGui::IsPopupOpen(fuel_warning_popup)) {
        ImGui::OpenPopup(fuel_warning_popup);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(fuel_warning_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    if (!question.has_value()) {
        ImGui::CloseCurrentPopup(); // answered or dropped elsewhere
        ImGui::EndPopup();
        return;
    }
    const Player_control& control = m_game.get_control();
    const Unit* const     unit    = control.get_known_state().find_unit(question.value().unit);
    const char* const     name    = (unit != nullptr) ? control.get_tiles()->get_unit_type(unit->type).name.c_str() : "The unit";
    ImGui::TextColored(warning_color, "From there the fuel of %s does not bring it back to an own city or carrier.", name);
    ImGui::TextUnformatted("It can be lost when the fuel runs out.");
    std::optional<Fuel_answer> answer;
    if (ImGui::Button("Ignore", get_popup_button_size())) {
        answer = Fuel_answer::ignore;
    }
    ImGui::SetItemTooltip("Make the move");
    ImGui::SameLine();
    if (ImGui::Button("Cancel", get_popup_button_size())) {
        answer = Fuel_answer::cancel;
    }
    ImGui::SameLine();
    if (ImGui::Button("Return to Refuel", get_popup_button_size())) {
        answer = Fuel_answer::return_to_refuel;
    }
    ImGui::SetItemTooltip("Go to the nearest own city or carrier with room");
    ImGui::TextDisabled("Options > Warn Before Fuel Runs Out turns this question off");
    if (answer.has_value()) {
        ImGui::CloseCurrentPopup();
        m_game.answer_fuel_question(answer.value());
    }
    ImGui::EndPopup();
}

void Game_window::outcome_counts_imgui(const Player_view& view)
{
    for (int player = 0; player < static_cast<int>(view.player_counts.size()); ++player) {
        const Player_count& count = view.player_counts[static_cast<std::size_t>(player)];
        ImGui::BulletText("%s: %d cit%s, %d unit%s", view.players[static_cast<std::size_t>(player)].name.c_str(), count.cities, (count.cities == 1) ? "y" : "ies", count.units, (count.units == 1) ? "" : "s");
    }
}

void Game_window::outcome_imgui(const Player_view* const view)
{
    if (!m_has_shown_outcome) {
        m_has_shown_outcome = true;
        ImGui::OpenPopup(outcome_popup);
    }
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    const bool can_rejoin = m_game.get_rejoin_ticket() != nullptr;
    if (!ImGui::BeginPopupModal(can_rejoin ? disconnected_popup : outcome_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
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
        outcome_counts_imgui(*view);
    } else {
        big_text("Defeat", bad_color);
        if (view->winner != no_player) {
            ImGui::Text("%s has won the game %s.", view->players[view->winner].name.c_str(), describe_win_reason(get_win_reason(*view)));
            outcome_counts_imgui(*view);
        } else {
            ImGui::TextUnformatted("You have lost your last unit and city. The others play on.");
            if (m_game.get_host_session() != nullptr) {
                ImGui::TextColored(warning_color, "Back to Menu ends the game for all players.");
            }
        }
    }
    ImGui::Spacing();
    rejoin_button();
    if (ImGui::Button("Back to Menu", get_popup_button_size())) {
        ImGui::CloseCurrentPopup();
        m_menu_window.show_menu();
    }
    ImGui::SameLine();
    if (ImGui::Button("Look at the Map", get_popup_button_size())) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace hextiles
