#include "game/game_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "menu_window.hpp"
#include "tile_renderer.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <string>

namespace hextiles {

namespace {

constexpr int         player_icon_unit_type = 7; // Panzer
constexpr const char* outcome_popup         = "Game Over###outcome"; // one popup with two titles
constexpr const char* disconnected_popup    = "Disconnected###outcome";
constexpr const char* resign_popup          = "Resign the game?";
constexpr const char* resign_other_popup    = "Resign another player?";
constexpr ImVec2      popup_button_size{150.0f, 0.0f};

[[nodiscard]] auto get_end_text(const Client_session& client) -> const char*
{
    return (client.get_end() == Session_end::refused) ? c_str(client.get_refusal()) : c_str(client.get_end());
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
    show_window();
}

void Game_window::imgui()
{
    const Session* const session = m_game.get_session();
    if (session == nullptr) {
        return;
    }
    const bool               is_closed = session->get_session_state() == Session_state::closed;
    const Player_view* const view      = is_closed ? nullptr : m_game.get_control().get_view(); // the last one tells nothing of the game now
    if (view != nullptr) {
        turn_imgui(*view);
        commands_imgui();
        players_imgui(*view);
    }
    if (is_closed) {
        big_text((m_game.get_rejoin_ticket() != nullptr) ? "Disconnected" : "The game has ended", bad_color);
        if (rejoin_button()) {
            return;
        }
    }
    resign_imgui();
    leave_imgui();
    if (is_closed || (view == nullptr) || (view->winner != no_player) || view->players[view->player].eliminated) {
        outcome_imgui(view);
    }
}

// Returns whether the player comes back, which ends the session the window shows
auto Game_window::rejoin_button() -> bool
{
    const Rejoin_ticket* const ticket = m_game.get_rejoin_ticket();
    if ((ticket == nullptr) || !ImGui::Button("Rejoin", popup_button_size)) {
        return false;
    }
    m_game.rejoin(*ticket); // hides this window
    return true;
}

void Game_window::turn_imgui(const Player_view& view)
{
    if (view.winner != no_player) {
        big_text((view.winner == view.player) ? "You have won!" : "You have lost", (view.winner == view.player) ? good_color : bad_color);
    } else if (view.current_player == view.player) {
        big_text("Your turn", good_color);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, waiting_color);
        const bool is_away = m_game.get_session()->is_away(view.current_player);
        ImGui::TextWrapped("Waiting for %s%s", view.players[view.current_player].name.c_str(), is_away ? ", who is away" : "");
        ImGui::PopStyleColor();
    }

    Game_parameters parameters;
    parameters.protection_turn_count = view.parameters.protection_turn_count;
    ImGui::Text("Turn %d, round %d of %d", view.turn, view.round, get_round_count(parameters, view.turn));
    ImGui::Text("Technology %d", view.technology);
    if (view.turn <= view.parameters.protection_turn_count) {
        ImGui::SameLine();
        ImGui::TextDisabled("  No attacks until turn %d", view.parameters.protection_turn_count + 1);
    }
}

void Game_window::commands_imgui()
{
    Player_control& control       = m_game.get_control();
    const int       waiting_count = control.get_waiting_count();
    const float     spacing       = ImGui::GetStyle().ItemSpacing.x;
    const float     half_width    = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;

    // Not disabled while a command is on its way, which would flicker
    ImGui::BeginDisabled(!control.is_own_turn());
    if (ImGui::Button("Previous Unit", ImVec2{half_width, 0.0f})) {
        control.select_next(Search_direction::previous);
    }
    ImGui::SameLine();
    if (ImGui::Button("Next Unit", ImVec2{half_width, 0.0f})) {
        control.select_next(Search_direction::next);
    }
    if (ImGui::Button("End Round", ImVec2{-1.0f, ImGui::GetFrameHeight() * 1.3f})) {
        control.end_round();
    }
    ImGui::EndDisabled();
    if (control.is_own_turn() && (waiting_count > 0)) {
        ImGui::TextDisabled("%d unit%s can still move", waiting_count, (waiting_count == 1) ? "" : "s");
    } else {
        ImGui::TextDisabled(" ");
    }
    const int new_count = control.get_reports().get_new_count();
    if (new_count > 0) {
        ImGui::TextColored(new_color, "%d new report%s", new_count, (new_count == 1) ? "" : "s");
    }
    if (!control.get_message().empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", control.get_message().c_str());
        ImGui::PopStyleColor();
    }
}

void Game_window::players_imgui(const Player_view& view)
{
    bool opens_resign_popup = false;
    ImGui::SeparatorText("Players");
    for (int player = 0; player < static_cast<int>(view.players.size()); ++player) {
        const Public_player& public_player = view.players[player];
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        const bool        is_away = !public_player.eliminated && m_game.get_session()->is_away(player);
        const char* const note    = public_player.eliminated ? " (out of the game)" : ((player == view.player) ? " (you)" : "");
        if (player == view.current_player) {
            ImGui::Text("%s%s", public_player.name.c_str(), note);
        } else {
            ImGui::TextDisabled("%s%s", public_player.name.c_str(), note);
        }
        if (is_away) {
            ImGui::SameLine();
            ImGui::TextColored(warning_color, "away");
            if ((m_game.get_host_session() != nullptr) && (view.winner == no_player)) {
                ImGui::PushID(player);
                if (ImGui::Button(fmt::format("Resign {}", public_player.name).c_str())) {
                    m_resigning_player = player;
                    opens_resign_popup = true;
                }
                ImGui::PopID();
            }
        }
    }
    if (opens_resign_popup) {
        ImGui::OpenPopup(resign_other_popup);
    }
    resign_away_player_imgui(view);
}

void Game_window::resign_away_player_imgui(const Player_view& view)
{
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(resign_other_popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const std::string& name = view.players[m_resigning_player].name;
    ImGui::Text("The units and cities of %s are removed, and %s can not play on.", name.c_str(), name.c_str());
    const bool is_away = m_game.get_session()->is_away(m_resigning_player);
    if (is_away && ImGui::Button("Resign Player", popup_button_size)) {
        static_cast<void>(m_game.get_host_session()->resign_away_player(m_resigning_player)); // the next view shows it
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    // The question is over when the player is back
    if (ImGui::Button("Keep Waiting", popup_button_size) || !is_away) {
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
        ImGui::TextUnformatted("Your units and cities are removed. You can watch the others play on.");
        if (ImGui::Button("Give Up", popup_button_size)) {
            m_game.get_control().resign();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Play On", popup_button_size)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Game_window::leave_imgui()
{
    if (ImGui::Button("Leave Game")) {
        ImGui::OpenPopup("Leave the game?");
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Leave the game?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted((m_game.get_host_session() != nullptr) ? "The game ends for all players." : "You can come back with Rejoin in the Join Game window while the host plays on.");
        if (ImGui::Button("Leave", popup_button_size)) {
            ImGui::CloseCurrentPopup();
            m_menu_window.show_menu();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stay", popup_button_size)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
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
        ImGui::TextUnformatted((client != nullptr) ? get_end_text(*client) : c_str(Session_end::closed_by_user));
        if (can_rejoin) {
            ImGui::TextUnformatted("The host keeps your place in the game while it plays on.");
        }
    } else if (view->winner == view->player) {
        big_text("Victory!", good_color);
        ImGui::TextUnformatted("You are the last player in the game.");
    } else {
        big_text("Defeat", bad_color);
        if (view->winner != no_player) {
            ImGui::Text("%s has won the game.", view->players[view->winner].name.c_str());
        } else {
            ImGui::TextUnformatted("You have lost your last unit and city. The others play on.");
        }
    }
    ImGui::Spacing();
    if (rejoin_button()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    if (ImGui::Button("Back to Menu", popup_button_size)) {
        ImGui::CloseCurrentPopup();
        m_menu_window.show_menu();
    }
    ImGui::SameLine();
    if (ImGui::Button("Look at the Map", popup_button_size)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace hextiles
