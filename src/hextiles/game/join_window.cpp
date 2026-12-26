#include "game/join_window.hpp"

#include "client_session.hpp"
#include "connection_store.hpp"
#include "bot_style.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "invitation.hpp"
#include "menu_window.hpp"
#include "protocol.hpp"
#include "rejoin_store.hpp"
#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <span>

namespace hextiles {

namespace {

constexpr int         player_icon_unit_type = 7; // Panzer
constexpr const char* c_own_definitions     = "This game has its own unit and terrain definitions, which are not those of this program.";

}

// What the seat says of itself; nothing for a human
[[nodiscard]] auto get_note(const Seat_kind kind) -> const char*
{
    switch (kind) {
        case Seat_kind::agent: return " - AI agent";
        case Seat_kind::bot:   return " - bot";
        default:               return "";
    }
}

void lobby_players_imgui(Tile_renderer& tile_renderer, const Lobby_state& lobby, const int own_player, Game* const host_game)
{
    const bool is_observed = lobby.host_role == Host_role::observer;
    if (is_observed) {
        const bool has_human = std::find(lobby.player_kinds.begin(), lobby.player_kinds.end(), Seat_kind::human) != lobby.player_kinds.end();
        ImGui::PushStyleColor(ImGuiCol_Text, waiting_color);
        ImGui::TextWrapped("%s", has_human ? "The host does not play, and cannot watch while a human plays" : "The host does not play and watches the whole game");
        ImGui::PopStyleColor();
    }
    for (int player = 0; player < static_cast<int>(lobby.player_names.size()); ++player) {
        tile_renderer.unit_image(tile_renderer.get_single_unit_tile(player, player_icon_unit_type), 2);
        ImGui::SameLine();
        const bool is_host = !is_observed && (player == 0);
        ImGui::Text(
            "%s%s%s%s",
            lobby.player_names[player].c_str(), is_host ? " (host)" : "", (player == own_player) ? " (you)" : "", get_note(lobby.player_kinds[player])
        );
        if (!lobby.player_styles.empty() && !lobby.player_styles[static_cast<std::size_t>(player)].empty()) {
            const std::string&             name  = lobby.player_styles[static_cast<std::size_t>(player)];
            const std::optional<Bot_style> style = parse_bot_style(name);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::Text(", %s", style.has_value() ? get_label(style.value()) : (name == c_style_by_seed) ? "By Seed" : name.c_str());
            if (style.has_value()) {
                ImGui::SetItemTooltip("%s", get_description(style.value()));
            }
        }
        if ((host_game != nullptr) && host_game->can_remove_bot(lobby.player_names[player])) {
            same_line_for(get_button_width("Remove"), scaled(16.0f));
            ImGui::PushID(player);
            if (small_button("Remove")) {
                host_game->request_remove_bot(lobby.player_names[player]);
            }
            ImGui::PopID();
        }
        const Seat_state seat_state = lobby.seat_states.empty() ? Seat_state::taken : lobby.seat_states[static_cast<std::size_t>(player)];
        if (seat_state != Seat_state::taken) {
            ImGui::SameLine(0.0f, scaled(16.0f));
            ImGui::TextColored((seat_state == Seat_state::open) ? waiting_color : warning_color, (seat_state == Seat_state::open) ? "not here yet" : "starts away");
        }
    }
    const int free_count = lobby.max_player_count - static_cast<int>(lobby.player_names.size());
    if (free_count > 0) {
        ImGui::TextDisabled("%d more can join", free_count);
    }
}

void own_definitions_imgui(const Game& game)
{
    if (game.has_own_definitions()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", c_own_definitions);
        ImGui::PopStyleColor();
    }
}

void own_definitions_note(const Game& game)
{
    if (game.has_own_definitions()) {
        ImGui::TextColored(warning_color, "Own definitions");
        ImGui::SetItemTooltip("%s", c_own_definitions);
    }
}

Join_window::Join_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer
)
    : Page_window   {imgui_renderer, imgui_windows, "Join Game", "join_game"}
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
    check_name();
    m_game.get_rejoin_store().load();
    show_window();
}

void Join_window::set_address(const std::string& address, const int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key)
{
    m_address     = address;
    m_port        = port;
    m_player_name = player_name;
    set_key(key);
    check_name();
}

void Join_window::set_key(const std::optional<erhe::net::Shared_key>& key)
{
    m_key          = key;
    m_key_text     = key.has_value() ? make_key_text(key.value()) : std::string{};
    m_is_key_valid = true;
}

// Takes an invitation and fills in the fields below it
void Join_window::invitation_imgui()
{
    ImGui::PushID(m_invitation_number); // the field forgets the text that it was edited with
    const bool is_edited = ImGui::InputTextWithHint("Invitation", "Paste it here", &m_invitation_text);
    ImGui::PopID();
    if (is_edited) {
        const std::optional<Invitation> invitation = parse_invitation(m_invitation_text);
        if (invitation.has_value()) {
            m_address = invitation.value().address;
            m_port    = invitation.value().port;
            set_key(invitation.value().key);
            m_invitation_text.clear();
            ++m_invitation_number;
        }
    }
    if (!m_invitation_text.empty()) {
        ImGui::TextColored(warning_color, "This is not a complete invitation");
    }
}

void Join_window::check_name()
{
    m_is_name_valid = is_valid_player_name(m_player_name);
}

void Join_window::connect()
{
    m_game.request_join(m_address, m_port, m_player_name, m_key);
}

void Join_window::on_back()
{
    m_menu_window.show_menu();
}

void Join_window::content_imgui()
{
    constexpr float button_width = 130.0f;

    const Client_session* const client  = m_game.get_client_session();
    const Session_state         state   = (client != nullptr) ? client->get_session_state() : Session_state::closed;
    const bool                  is_open = state != Session_state::closed;

    ImGui::PushItemWidth(get_field_width(200.0f));
    ImGui::BeginDisabled(is_open);
    if (ImGui::InputText("Your Name", &m_player_name)) {
        check_name();
    }
    invitation_imgui();
    ImGui::InputText("Address of the Host", &m_address);
    ImGui::InputInt("Port", &m_port, 0, 0);
    if (ImGui::InputTextWithHint("Key", "None", &m_key_text, ImGuiInputTextFlags_Password)) {
        m_key          = parse_key_text(m_key_text);
        m_is_key_valid = m_key_text.empty() || m_key.has_value();
    }
    ImGui::SetItemTooltip("Comes with the invitation; only a game that requires one has a key");
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (!m_is_name_valid) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    }
    if (!m_is_key_valid) {
        ImGui::TextColored(warning_color, "This is not a complete key");
    }

    ImGui::Spacing();
    if (is_open) {
        if (sized_button("Cancel", button_width)) {
            m_game.request_leave();
        }
    } else {
        ImGui::BeginDisabled(!m_is_name_valid || !m_is_key_valid || !m_invitation_text.empty() || m_address.empty());
        if (sized_button("Connect", button_width)) {
            connect();
        }
        ImGui::EndDisabled();
    }
    if (!is_page()) { // which has its Back button
        ImGui::SameLine();
        if (sized_button("Back to Menu", button_width)) {
            m_menu_window.show_menu();
        }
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
    ImGui::SeparatorText("Games You Can Come Back To");
    for (const Rejoin_ticket& ticket : tickets) {
        ImGui::PushID(&ticket);
        if (ImGui::Button("Rejoin")) {
            m_game.request_rejoin(ticket);
        }
        ImGui::PopID();
        ImGui::SameLine();
        align_text_to_row();
        ImGui::Text("%s at %s port %d", ticket.player_name.c_str(), ticket.address.c_str(), ticket.port);
    }
}

void Join_window::lobby_imgui(const Lobby_state& lobby, const int own_player)
{
    if (lobby.turn > 0) {
        ImGui::Text("The game goes on in turn %d", lobby.turn);
    }
    own_definitions_imgui(m_game);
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
        if (p.max_turn_count > 0) {
            ImGui::Text("Turn limit: %d, then the most cities win", p.max_turn_count);
        } else {
            ImGui::TextUnformatted("No turn limit");
        }
        ImGui::TextUnformatted((p.enemy_health == Enemy_health::shown) ? "The health of enemies in sight is shown" : "The health of enemies is hidden");
    }
    ImGui::Spacing();
    ImGui::TextColored(waiting_color, "Waiting for the host to start the game");
}

void Join_window::end_imgui(const Client_session& client)
{
    if ((client.get_end() == Session_end::none) || (client.get_end() == Session_end::closed_by_user)) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
    ImGui::TextWrapped("%s", client.get_end_text());
    for (const std::string& name : client.get_free_names()) {
        ImGui::BulletText("%s is free", name.c_str());
    }
    ImGui::PopStyleColor();
}

} // namespace hextiles
