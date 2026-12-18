#include "game/host_window.hpp"

#include "game/game.hpp"
#include "game/join_window.hpp"
#include "game/ui_style.hpp"
#include "map.hpp"
#include "map_editor/map_editor.hpp"
#include "menu_window.hpp"
#include "protocol.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"

#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_net/local_address.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstddef>
#include <random>

namespace hextiles {

namespace {

constexpr ImVec2      button_size{140.0f, 0.0f};
constexpr int         minimum_player_count = 2;
constexpr std::size_t max_shown_addresses  = 4;

// The lobby listens to IPv4 only (Host_settings::address)
void find_addresses(std::vector<std::string>& out_addresses)
{
    out_addresses.clear();
    for (const erhe::net::Local_address& address : erhe::net::get_local_addresses()) {
        if ((address.family == erhe::net::Address_family::ipv4) && (out_addresses.size() < max_shown_addresses)) {
            out_addresses.push_back(address.address);
        }
    }
}

}

Host_window::Host_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Map_editor&                  map_editor,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    const Tiles&                 tiles
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Host Game", "host_game"}
    , m_game         {game}
    , m_map_editor   {map_editor}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
    , m_tiles        {tiles}
{
    m_settings.player_name  = "Player 1";
    m_settings.port         = default_port;
    m_settings.player_limit = minimum_player_count;
    set_initial_placement("", 0.36f, 0.74f);
    hide_window();
}

void Host_window::open()
{
    const Connection_settings& last = m_game.get_connection_store().get_settings();
    m_settings.player_name = last.player_name.value_or(m_settings.player_name);
    m_settings.port        = last.host_port  .value_or(m_settings.port);

    check_name();

    std::random_device random_device;
    m_parameters.seed = (static_cast<uint64_t>(random_device()) << 32u) | static_cast<uint64_t>(random_device());
    m_host_result     = Host_result::ok;
    update_layout();
    show_window();
}

void Host_window::set_settings(const std::string& player_name, const int port, const int player_limit)
{
    m_settings.player_name  = player_name;
    m_settings.port         = port;
    m_settings.player_limit = player_limit;
    check_name();
}

void Host_window::check_name()
{
    m_is_name_valid = is_valid_player_name(m_settings.player_name);
}

auto Host_window::get_parameters() const -> const Game_parameters&
{
    return m_parameters;
}

void Host_window::set_parameters(const Game_parameters& parameters)
{
    m_parameters = parameters;
    update_game();
}

auto Host_window::is_lobby_open() const -> bool
{
    const Host_session* const host = m_game.get_host_session();
    return (host != nullptr) && (host->get_session_state() == Session_state::lobby);
}

void Host_window::open_lobby()
{
    m_game.request_host(m_settings);
}

void Host_window::on_lobby_opened(const Host_result result)
{
    m_host_result = result;
    if (m_host_result == Host_result::ok) {
        find_addresses(m_addresses);
    }
    update_game();
}

void Host_window::on_lobby_changed()
{
    update_layout(); // the number of players decides the start cities
}

void Host_window::update_game()
{
    if (is_lobby_open()) {
        m_host_result = m_game.get_host_session()->set_game(*m_map_editor.get_map(), m_parameters); // calls on_lobby_changed()
    } else {
        update_layout();
    }
}

void Host_window::update_layout()
{
    const int player_count = is_lobby_open() ? static_cast<int>(m_game.get_host_session()->get_lobby().player_names.size()) : 0;
    m_layout_result = make_city_layout(m_tiles, *m_map_editor.get_map(), m_parameters, std::max(player_count, minimum_player_count), m_layout);
}

void Host_window::imgui()
{
    ImGui::PushItemWidth(140.0f);
    settings_imgui();
    parameters_imgui();
    layout_imgui();
    if (is_lobby_open()) {
        addresses_imgui();
        ImGui::SeparatorText("Players");
        lobby_players_imgui(m_tile_renderer, m_game.get_host_session()->get_lobby(), 0);
    }
    ImGui::Spacing();
    start_imgui();
    ImGui::PopItemWidth();
}

void Host_window::addresses_imgui()
{
    ImGui::SeparatorText("What the Others Enter in Join Game");
    for (const std::string& address : m_addresses) {
        ImGui::Text("Address %s   Port %d", address.c_str(), m_settings.port);
    }
    if (m_addresses.empty()) {
        ImGui::TextColored(warning_color, "This computer has no network address");
    } else if (m_addresses.size() > 1) {
        ImGui::TextDisabled("One of them is right for the network of the others");
    }
}

void Host_window::settings_imgui()
{
    ImGui::BeginDisabled(is_lobby_open());
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::InputText("Your Name", &m_settings.player_name)) {
        check_name();
    }
    ImGui::InputInt("Port", &m_settings.port, 0, 0);
    ImGui::SliderInt("Player Limit", &m_settings.player_limit, minimum_player_count, max_player_count, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
}

void Host_window::parameters_imgui()
{
    constexpr float drag_speed = 0.2f;
    constexpr int   city_limit = max_city_count / 2;

    ImGui::SeparatorText("Game");
    Game_parameters& p       = m_parameters;
    bool             changed = false;
    const auto drag = [&changed](const char* const label, int& value, const int min_value, const int max_value) -> void {
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(60.0f);
        changed |= ImGui::DragInt(label, &value, drag_speed, min_value, max_value, "%d", ImGuiSliderFlags_AlwaysClamp);
    };
    if (ImGui::BeginTable("parameters", 2)) {
        drag("Coastal Cities",           p.coastal_city_count,    0, city_limit);
        drag("Land Cities",              p.land_city_count,       0, city_limit);
        drag("Starting Cities",          p.starting_city_count,   1, 10);
        drag("Minimum City Distance",    p.minimum_city_distance, 1, 15);
        drag("Protected Turns",          p.protection_turn_count, 0, 20);
        drag("Starting Technology",      p.starting_technology,   0, 66);
        drag("Technology Factor",        p.technology_factor,     5, 20);
        drag("Production Factor",        p.production_factor,     5, 20);
        ImGui::EndTable();
    }
    ImGui::SetNextItemWidth(220.0f);
    changed |= ImGui::InputScalar("Seed", ImGuiDataType_U64, &p.seed);
    if (changed) {
        update_game();
    }
}

void Host_window::layout_imgui()
{
    const Map& map = *m_map_editor.get_map();
    ImGui::SeparatorText("Map");
    ImGui::Text("The map of the map editor, %d x %d", map.width(), map.height());
    ImGui::SameLine();
    if (ImGui::Button("Generate Map")) {
        m_map_editor.generate_random_map();
        update_game();
    }
    const bool has_all_cities =
        (m_layout.coastal_city_count == m_parameters.coastal_city_count) &&
        (m_layout.land_city_count    == m_parameters.land_city_count);
    ImGui::TextColored(
        has_all_cities ? ImGui::GetStyle().Colors[ImGuiCol_Text] : warning_color,
        "Placed %d of %d coastal and %d of %d land cities",
        m_layout.coastal_city_count, m_parameters.coastal_city_count,
        m_layout.land_city_count,    m_parameters.land_city_count
    );
    ImGui::Text("Distance between start cities: %d or more", m_layout.minimum_start_city_distance);
}

void Host_window::start_imgui()
{
    const bool is_open = is_lobby_open();
    if (is_open) {
        const int  player_count = static_cast<int>(m_game.get_host_session()->get_lobby().player_names.size());
        const bool can_start    = (player_count >= minimum_player_count) && (m_layout_result == Setup_result::ok);
        ImGui::BeginDisabled(!can_start);
        if (ImGui::Button("Start", button_size)) {
            m_host_result = m_game.get_host_session()->start_game();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Close Lobby", button_size)) {
            m_game.request_leave();
        }
    } else {
        ImGui::BeginDisabled(!m_is_name_valid);
        if (ImGui::Button("Open Lobby", button_size)) {
            open_lobby();
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    const bool back_pressed = ImGui::Button("Back to Menu", button_size);

    if (!m_is_name_valid) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    } else if (m_layout_result != Setup_result::ok) {
        ImGui::TextColored(bad_color, "%s", c_str(m_layout_result));
    } else if (m_host_result == Host_result::setup_failed) {
        ImGui::TextColored(bad_color, "%s", c_str(m_game.get_host_session()->get_setup_result()));
    } else if (m_host_result != Host_result::ok) {
        ImGui::TextColored(bad_color, "%s", c_str(m_host_result));
    } else if (is_open && (m_game.get_host_session()->get_lobby().player_names.size() < static_cast<std::size_t>(minimum_player_count))) {
        ImGui::TextColored(waiting_color, "Waiting for the others");
    } else {
        ImGui::TextUnformatted("");
    }

    if (back_pressed) {
        m_menu_window.show_menu();
    }
}

} // namespace hextiles
