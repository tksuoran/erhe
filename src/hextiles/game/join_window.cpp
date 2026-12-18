#include "game/join_window.hpp"

#include "client_session.hpp"
#include "connection_store.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "menu_window.hpp"
#include "protocol.hpp"
#include "rejoin_store.hpp"
#include "tile_renderer.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <span>

namespace hextiles {

namespace {

constexpr int player_icon_unit_type = 7; // Panzer

}

void lobby_players_imgui(Tile_renderer& tile_renderer, const Lobby_state& lobby, const int own_player)
{
    for (int player = 0; player < static_cast<int>(lobby.player_names.size()); ++player) {
        tile_renderer.unit_image(tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        ImGui::Text("%s%s%s", lobby.player_names[player].c_str(), (player == 0) ? " (host)" : "", (player == own_player) ? " (you)" : "");
    }
    const int free_count = lobby.max_player_count - static_cast<int>(lobby.player_names.size());
    if (free_count > 0) {
        ImGui::TextDisabled("%d more can join", free_count);
    }
}

Join_window::Join_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Join Game", "join_game"}
    , m_game         {game}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
{
    set_initial_placement("", 0.25f, 0.55f);
    hide_window();
}

void Join_window::open()
{
    const Connection_settings& last = m_game.get_connection_store().get_settings();
    m_player_name = last.player_name.value_or(m_player_name);
    m_address     = last.address    .value_or(m_address);
    m_port        = last.port       .value_or(m_port);
    m_game.get_rejoin_store().load();
    show_window();
}

void Join_window::set_address(const std::string& address, const int port, const std::string& player_name)
{
    m_address     = address;
    m_port        = port;
    m_player_name = player_name;
}

void Join_window::connect()
{
    static_cast<void>(m_game.join(m_address, m_port, m_player_name)); // the session has the reason when it fails
}

void Join_window::imgui()
{
    constexpr ImVec2 button_size{130.0f, 0.0f};

    const Client_session* const client  = m_game.get_client_session();
    const Session_state         state   = (client != nullptr) ? client->get_session_state() : Session_state::closed;
    const bool                  is_open = state != Session_state::closed;
    const bool                  is_name_valid = is_valid_player_name(m_player_name);

    ImGui::PushItemWidth(200.0f);
    ImGui::BeginDisabled(is_open);
    ImGui::InputText("Your Name", &m_player_name);
    ImGui::InputText("Address of the Host", &m_address);
    ImGui::InputInt("Port", &m_port, 0, 0);
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (!is_name_valid) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    }

    ImGui::Spacing();
    if (is_open) {
        if (ImGui::Button("Cancel", button_size)) {
            m_game.leave();
        }
    } else {
        ImGui::BeginDisabled(!is_name_valid || m_address.empty());
        if (ImGui::Button("Connect", button_size)) {
            connect();
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("Back to Menu", button_size)) {
        m_menu_window.show_menu();
        return;
    }

    ImGui::Spacing();
    if (state == Session_state::connecting) {
        ImGui::TextColored(waiting_color, "Connecting...");
    } else if (state == Session_state::lobby) {
        lobby_imgui(client->get_lobby(), client->get_player());
    } else if (state == Session_state::closed) {
        if (client != nullptr) {
            end_imgui(*client);
        }
        rejoin_imgui();
    }
}

void Join_window::rejoin_imgui()
{
    const std::span<const Rejoin_ticket> tickets = m_game.get_rejoin_store().get_tickets();
    if (tickets.empty()) {
        return;
    }
    const Rejoin_ticket* pressed = nullptr;
    ImGui::SeparatorText("Games You Can Come Back To");
    for (const Rejoin_ticket& ticket : tickets) {
        ImGui::PushID(&ticket);
        if (ImGui::Button("Rejoin")) {
            pressed = &ticket;
        }
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::Text("%s at %s port %d", ticket.player_name.c_str(), ticket.address.c_str(), ticket.port);
    }
    if (pressed != nullptr) {
        m_game.rejoin(*pressed);
    }
}

void Join_window::lobby_imgui(const Lobby_state& lobby, const int own_player)
{
    ImGui::SeparatorText("Players");
    lobby_players_imgui(m_tile_renderer, lobby, own_player);
    ImGui::SeparatorText("Game");
    if (lobby.map_width > 0) {
        const Public_parameters& p = lobby.parameters;
        ImGui::Text("Map %d x %d",                          lobby.map_width, lobby.map_height);
        ImGui::Text("Cities: %d coastal, %d land",          p.coastal_city_count, p.land_city_count);
        ImGui::Text("Cities of each player at the start: %d", p.starting_city_count);
        ImGui::Text("Distance between cities: %d or more",  p.minimum_city_distance);
        ImGui::Text("Turns under protection: %d",           p.protection_turn_count);
        ImGui::Text("Technology at the start: %d",          p.starting_technology);
        ImGui::Text("Technology factor: %d",                p.technology_factor);
        ImGui::Text("Production factor: %d",                p.production_factor);
    }
    ImGui::Spacing();
    ImGui::TextColored(waiting_color, "Waiting for the host to start the game");
}

void Join_window::end_imgui(const Client_session& client)
{
    const Session_end end = client.get_end();
    if ((end == Session_end::none) || (end == Session_end::closed_by_user)) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
    if (end == Session_end::refused) {
        ImGui::TextWrapped("%s: %s", c_str(end), c_str(client.get_refusal()));
    } else {
        ImGui::TextWrapped("%s", c_str(end));
    }
    ImGui::PopStyleColor();
}

} // namespace hextiles
