#include "game/host_window.hpp"

#include "game/game.hpp"
#include "game/join_window.hpp"
#include "game/ui_style.hpp"
#include "android_activity.hpp"
#include "listen_address.hpp"
#include "map.hpp"
#include "map_editor/map_editor.hpp"
#include "menu_window.hpp"
#include "page_parts.hpp"
#include "touch_ui.hpp"
#include "protocol.hpp"
#include "random.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_net/local_address.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <random>

namespace power_deluxe {

namespace {

constexpr int         minimum_player_count = 2;
constexpr std::size_t max_shown_addresses  = 4;

constexpr float button_width = 140.0f;

class Land_map_dimensions
{
public:
    int         width;
    int         height;
    const char* name;
};

constexpr std::array<Land_map_dimensions, 3> c_land_map_sizes{{{64, 36, "64x36"}, {96, 54, "96x54"}, {128, 72, "128x72"}}}; // in the order of Land_map_size

constexpr std::array<const char*, 3> c_map_choices{"Map from the Map Editor", "One Land Mass", "Free Form"}; // in the order of Map_choice
constexpr std::array<const char*, 3> c_map_choice_names{"map_editor", "one_land_mass", "free_form"}; // for scripts

constexpr float one_land_mass_water_share = 0.25f; // little water leaves the land connected
constexpr float least_water_share         = 0.25f; // of Map_water::from_seed
constexpr float most_water_share          = 0.60f;

class Map_water_choice
{
public:
    float       share; // unused by from_seed
    const char* label;
    const char* name;  // for scripts
};

constexpr std::array<Map_water_choice, 4> c_map_waters{{{0.0f, "From Seed", "from_seed"}, {0.25f, "25 %", "25"}, {0.40f, "40 %", "40"}, {0.55f, "55 %", "55"}}}; // in the order of Map_water

[[nodiscard]] auto get_water_share_of_seed(const uint64_t seed) -> float
{
    Random      random{~seed}; // other numbers than those of the land and the cities
    const float unit = static_cast<float>(random.next() >> 40u) / static_cast<float>(uint64_t{1} << 24u); // [0, 1)
    return least_water_share + (unit * (most_water_share - least_water_share));
}

// An observed game has a short protection (rule R4)
[[nodiscard]] auto get_default_protection(const Host_role role) -> int
{
    return (role == Host_role::observer) ? 2 : Game_parameters{}.protection_turn_count;
}

// Cities by the area of the map; Game_parameters has the numbers for 96x54
[[nodiscard]] auto scale_city_count(const int count, const Land_map_size size) -> int
{
    const Land_map_dimensions& of_default = c_land_map_sizes[static_cast<std::size_t>(Land_map_size::size_96x54)];
    const Land_map_dimensions& dimensions = c_land_map_sizes[static_cast<std::size_t>(size)];
    const int                  area       = of_default.width * of_default.height;
    return ((count * dimensions.width * dimensions.height) + (area / 2)) / area;
}

[[nodiscard]] auto get_default_parameters(const Map_choice choice, const Land_map_size size) -> Game_parameters
{
    Game_parameters parameters;
    if (choice != Map_choice::map_editor) {
        parameters.minimum_city_distance = 5;
        parameters.coastal_city_count    = scale_city_count(parameters.coastal_city_count,  size);
        parameters.land_city_count       = scale_city_count(parameters.land_city_count,     size);
        parameters.starting_city_count   = scale_city_count(parameters.starting_city_count, size);
    }
    return parameters;
}

void change_default(int& value, const int from, const int to)
{
    if (value == from) {
        value = to;
    }
}

[[nodiscard]] auto make_place_text(const std::string& address, const int port) -> std::string
{
    return fmt::format("{}:{}", address, port);
}

void local_address_warning(const Public_address& public_address)
{
    if (erhe::net::get_ipv4_scope(public_address.address) == erhe::net::Ipv4_scope::local) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("This is a private address: players elsewhere cannot reach it, except in the same VPN");
        ImGui::PopStyleColor();
    }
}

// What another player enters in Join Game
void address_text(const float scale, const std::string& address, const int port)
{
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * scale);
    ImGui::Text("Address %s   Port %d", address.c_str(), port);
    ImGui::PopFont();
}

constexpr float footer_gap = 16.0f; // dp

[[nodiscard]] auto get_footer_button_width(const float footer_width) -> float // dp
{
    return std::min(240.0f, 0.5f * (footer_width - footer_gap));
}

// Of Map_water::from_seed, which tells the share that the seed gives
[[nodiscard]] auto make_seed_water_label(const uint64_t seed) -> std::array<char, 32>
{
    std::array<char, 32> label{};
    fmt::format_to_n(label.data(), label.size() - 1, "From Seed ({:.0f} %)", get_water_share_of_seed(seed) * 100.0f);
    return label;
}

// The lobby listens to IPv4 only (Host_settings::address); at one address it is reached there alone
void find_addresses(const std::string& listen_address, std::vector<std::string>& out_addresses)
{
    out_addresses.clear();
    if (!is_all_interfaces(listen_address)) {
        out_addresses.push_back(listen_address);
        return;
    }
    for (const erhe::net::Local_address& address : erhe::net::get_local_addresses()) {
        if ((address.family == erhe::net::Address_family::ipv4) && (out_addresses.size() < max_shown_addresses)) {
            out_addresses.push_back(address.address);
        }
    }
}

}

auto c_str(const Map_choice choice) -> const char*
{
    return c_map_choice_names[static_cast<std::size_t>(choice)];
}

auto parse_map_choice(const std::string_view text) -> std::optional<Map_choice>
{
    for (std::size_t i = 0; i < c_map_choice_names.size(); ++i) {
        if (text == c_map_choice_names[i]) {
            return static_cast<Map_choice>(i);
        }
    }
    return std::nullopt;
}

auto parse_land_map_size(const std::string_view text) -> std::optional<Land_map_size>
{
    for (std::size_t i = 0; i < c_land_map_sizes.size(); ++i) {
        if (text == c_land_map_sizes[i].name) {
            return static_cast<Land_map_size>(i);
        }
    }
    return std::nullopt;
}

auto parse_map_water(const std::string_view text) -> std::optional<Map_water>
{
    for (std::size_t i = 0; i < c_map_waters.size(); ++i) {
        if (text == c_map_waters[i].name) {
            return static_cast<Map_water>(i);
        }
    }
    return std::nullopt;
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
    : Page_window   {imgui_renderer, imgui_windows, "Host Game", "host_game"}
    , m_game         {game}
    , m_map_editor   {map_editor}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
    , m_tiles        {tiles}
{
    m_settings.player_name  = "Player 1";
    m_settings.port         = default_port;
    m_settings.player_limit = max_player_count; // the game can start with fewer
    m_parameters = get_default_parameters(m_map_choice, m_land_map_size);
    m_parameters.enemy_health = Enemy_health::shown; // the rules default stays hidden, as in older recordings
    roll_seed(); // the Window menu can show the window without open()
    set_initial_placement("", 0.36f, 0.94f);
    hide_window();
}

void Host_window::open()
{
    const Connection_settings& last = m_game.get_connection_store().get_settings();
    m_settings.player_name = last.player_name.value_or(m_settings.player_name);
    m_settings.port        = last.host_port  .value_or(m_settings.port);
    m_settings.access      = last.host_access.value_or(m_settings.access);

    set_public_address(last.public_address.value_or(m_settings.public_address));
    set_reach(last.host_reach.value_or(m_settings.reach));

    check_name();

    roll_seed();
    m_is_bot_wanted   = false;
    m_host_result     = Host_result::ok;
    m_definition_error.clear();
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

void Host_window::set_role(const Host_role role)
{
    if (role == m_settings.role) {
        return;
    }
    change_default(m_parameters.protection_turn_count, get_default_protection(m_settings.role), get_default_protection(role));
    m_settings.role = role;
    set_map_choice((role == Host_role::observer) ? Map_choice::one_land_mass : Map_choice::free_form);
}

void Host_window::change_defaults(const Map_choice choice, const Land_map_size size)
{
    const Game_parameters from = get_default_parameters(m_map_choice, m_land_map_size);
    const Game_parameters to   = get_default_parameters(choice, size);
    change_default(m_parameters.coastal_city_count,    from.coastal_city_count,    to.coastal_city_count);
    change_default(m_parameters.land_city_count,       from.land_city_count,       to.land_city_count);
    change_default(m_parameters.minimum_city_distance, from.minimum_city_distance, to.minimum_city_distance);
    change_default(m_parameters.starting_city_count,   from.starting_city_count,   to.starting_city_count);
}

void Host_window::set_map_choice(const Map_choice choice)
{
    change_defaults(choice, m_land_map_size);
    const bool is_new_form = (choice != m_map_choice);
    m_map_choice = choice;
    if (is_generated() && (is_new_form || !m_land_map)) {
        make_land_map();
    }
    update_game();
}

void Host_window::make_land_map()
{
    const Land_map_dimensions& dimensions = c_land_map_sizes[static_cast<std::size_t>(m_land_map_size)];
    if (!m_land_map) {
        m_land_map = std::make_unique<Map>();
    }
    m_land_map->reset(dimensions.width, dimensions.height);
    m_map_editor.generate_map(*m_land_map, m_parameters.seed, (m_map_choice == Map_choice::free_form) ? Land_form::free_form : Land_form::one_land_mass, get_water_share());
}

auto Host_window::is_generated() const -> bool
{
    return m_map_choice != Map_choice::map_editor;
}

void Host_window::set_random_seed(const uint64_t seed)
{
    m_seed_source.emplace(seed);
    roll_seed();
}

void Host_window::roll_seed()
{
    if (m_seed_source.has_value()) {
        m_parameters.seed = m_seed_source.value().next();
    } else {
        std::random_device random_device;
        m_parameters.seed = (static_cast<uint64_t>(random_device()) << 32u) | static_cast<uint64_t>(random_device());
    }
    if (is_generated()) {
        make_land_map();
    }
}

void Host_window::set_land_map_size(const Land_map_size size)
{
    if (size == m_land_map_size) {
        return;
    }
    change_defaults(m_map_choice, size);
    m_land_map_size = size;
    if (is_generated()) {
        make_land_map();
        update_game();
    }
}

void Host_window::set_map_water(const Map_water water)
{
    if (water == m_map_water) {
        return;
    }
    m_map_water = water;
    if (m_map_choice == Map_choice::free_form) {
        make_land_map();
        update_game();
    }
}

void Host_window::set_turn_limit(const int seconds)
{
    m_settings.turn_limit = std::chrono::seconds{std::clamp(seconds, 0, max_turn_limit_seconds)};
}

void Host_window::set_access(const Host_access access)
{
    m_settings.access = get_required_access(m_settings.reach, access);
}

void Host_window::set_reach(const Host_reach reach)
{
    m_settings.reach = reach;
    set_access(m_settings.access);
}

void Host_window::set_public_address(const std::string& text)
{
    m_settings.public_address = text;
    check_public_address();
}

void Host_window::set_shown_place(std::vector<std::string> addresses, const int port)
{
    m_shown_addresses = std::move(addresses);
    m_shown_port      = port;
}

void Host_window::set_start_time(const std::chrono::sys_seconds start_time)
{
    m_settings.start_time = start_time;
}

void Host_window::update_addresses()
{
    if (m_shown_port.has_value()) {
        m_addresses = m_shown_addresses;
    } else {
        find_addresses(m_game.get_listen_address(), m_addresses);
    }
}

auto Host_window::get_shown_port() const -> int
{
    return m_shown_port.value_or(m_game.get_host_port());
}

void Host_window::check_public_address()
{
    m_public_address = parse_public_address(m_settings.public_address);
}

auto Host_window::is_observer() const -> bool
{
    return m_settings.role == Host_role::observer;
}

auto Host_window::get_map() const -> const Map&
{
    return is_generated() ? *m_land_map : *m_map_editor.get_map();
}

auto Host_window::get_map_choice() const -> Map_choice
{
    return m_map_choice;
}

auto Host_window::get_player_limit() const -> int
{
    return m_settings.player_limit;
}

auto Host_window::get_water_share() const -> float
{
    if (m_map_choice != Map_choice::free_form) {
        return one_land_mass_water_share;
    }
    return (m_map_water == Map_water::from_seed) ? get_water_share_of_seed(m_parameters.seed) : c_map_waters[static_cast<std::size_t>(m_map_water)].share;
}

auto Host_window::get_layout() const -> const City_layout&
{
    return m_layout;
}

auto Host_window::get_parameters() const -> const Game_parameters&
{
    return m_parameters;
}

void Host_window::set_parameters(const Game_parameters& parameters)
{
    const bool is_new_seed = (parameters.seed != m_parameters.seed);
    m_parameters = parameters;
    if (is_new_seed && is_generated()) {
        make_land_map();
    }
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

void Host_window::on_continue_opened(const std::string& file_name)
{
    m_continued_file = file_name;
    m_host_result    = Host_result::ok;
    m_invited_place.clear();
    m_internet_place.clear();
    update_addresses();
    show_window();
}

auto Host_window::is_continued() const -> bool
{
    return (m_game.get_host_session() != nullptr) && m_game.get_host_session()->is_continued();
}

void Host_window::continued_imgui()
{
    Host_session&      host  = *m_game.get_host_session();
    const Lobby_state& lobby = host.get_lobby();
    ImGui::SeparatorText("Continue a Game");
    ImGui::TextWrapped("%s", m_continued_file.c_str());
    ImGui::Text("It goes on in turn %d, and is recorded in a new file", lobby.turn);
    own_definitions_imgui(m_game);
    addresses_imgui();
    ImGui::SeparatorText("Players");
    lobby_players_imgui(m_tile_renderer, lobby, host.get_player());
    ImGui::TextWrapped("Each player comes back with Join Game and the old name; bots are there by themselves.");
    int open_count = 0;
    for (int player = 0; player < static_cast<int>(lobby.seat_states.size()); ++player) {
        if (lobby.seat_states[static_cast<std::size_t>(player)] != Seat_state::open) {
            continue;
        }
        ++open_count;
        ImGui::PushID(player);
        if (sized_button(fmt::format("Drop {}", lobby.player_names[static_cast<std::size_t>(player)]).c_str(), button_width)) {
            m_host_result = host.drop_seat(player);
        }
        ImGui::SetItemTooltip("Do not wait: the player starts away, and can still come back with the name");
        ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(open_count > 0);
    if (sized_button("Start", button_width)) {
        start_game();
    }
    ImGui::EndDisabled();
    same_line_for_sized_button("Close Lobby", button_width);
    if (sized_button("Close Lobby", button_width)) {
        m_menu_window.show_menu();
    }
    if (open_count > 0) {
        ImGui::TextColored(waiting_color, "Waiting for %d player%s", open_count, (open_count == 1) ? "" : "s");
    } else if (m_host_result != Host_result::ok) {
        ImGui::TextColored(bad_color, "%s", c_str(m_host_result));
    }
}

void Host_window::on_definitions_refused(const std::string& reason)
{
    m_is_bot_wanted = false;
    m_definition_error = reason;
}

void Host_window::on_lobby_opened(const Host_result result)
{
    m_definition_error.clear();
    m_host_result = result;
    if (m_host_result == Host_result::ok) {
        m_invited_place.clear();
        m_internet_place.clear();
        update_addresses();
        if (m_is_bot_wanted) {
            m_game.request_add_bot(m_bot_style);
        }
    }
    m_is_bot_wanted = false;
    update_game();
}

void Host_window::on_lobby_changed()
{
    if (is_continued()) {
        return;
    }
    update_layout(); // the number of players decides the start cities
}

void Host_window::update_game()
{
    if (is_lobby_open()) {
        m_host_result = m_game.get_host_session()->set_game(get_map(), m_parameters); // calls on_lobby_changed()
        if (m_host_result != Host_result::ok) {
            update_layout(); // tells why, and disables Start
        }
    } else {
        update_layout();
    }
}

void Host_window::update_layout()
{
    const int player_count = is_lobby_open() ? static_cast<int>(m_game.get_host_session()->get_lobby().player_names.size()) : 0;
    const Tiles& tiles = is_lobby_open() ? *m_game.get_host_session()->get_tiles() : m_tiles; // the editors do not change those of the lobby
    m_layout_result = make_city_layout(tiles, get_map(), m_parameters, std::max(player_count, minimum_player_count), m_layout);
}

void Host_window::on_back()
{
    m_menu_window.show_menu();
}

void Host_window::on_page_opened()
{
    m_entry.reset();
}

auto Host_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

auto Host_window::can_start() const -> bool
{
    const int player_count = static_cast<int>(m_game.get_host_session()->get_lobby().player_names.size());
    return (player_count >= minimum_player_count) && (m_layout_result == Setup_result::ok);
}

// Manual Port Forwarding needs the address that the others use
auto Host_window::is_reach_ok() const -> bool
{
    return (m_settings.reach != Host_reach::forwarded_by_hand) || m_public_address.has_value();
}

void Host_window::start_game()
{
    m_host_result = m_game.get_host_session()->start_game();
    if (m_host_result == Host_result::ok) {
        m_game.on_hosted_game_started();
    }
}

void Host_window::page_imgui()
{
    // As high as its buttons need, which a large font makes higher than a finger does
    const float           button_height = std::max(64.0f, std::ceil(ImGui::GetFrameHeight() / get_pixels_per_dp()));
    const Dp_rectangle&   body          = get_page_layout().wide_page_body;
    const Footer_message  message       = make_footer_message();
    const bool            is_single     = get_page_columns(body, button_height).is_single();
    const auto            get_height    = [&message](const float width) -> float {
        const char* const begin = message.text.data();
        return std::ceil(ImGui::CalcTextSize(begin, begin + message.text.size(), false, dp(std::max(1.0f, width))).y / get_pixels_per_dp());
    };
    const float           room_width    = body.size.x - (2.0f * (get_footer_button_width(body.size.x) + footer_gap)); // between the buttons
    const bool            is_above      = !message.text.empty() && (is_single || (get_height(room_width) > button_height));
    const float           message_height = is_above ? (get_height(body.size.x) + 8.0f) : 0.0f;
    const Page_columns    columns       = get_page_columns(body, button_height + message_height);
    const auto            settings      = [this, &columns]() -> void {
        if (begin_region("##left", columns.left)) {
            if (is_lobby_open() && is_continued()) {
                ImGui::SeparatorText("Continue a Game");
                ImGui::TextWrapped("%s", m_continued_file.c_str());
                ImGui::Text("It goes on in turn %d, and is recorded in a new file", m_game.get_host_session()->get_lobby().turn);
                ImGui::TextWrapped("Each player comes back with Join Game and the old name; bots are there by themselves.");
            } else {
                page_settings_imgui();
            }
        }
        end_region();
    };
    const auto players = [this, &columns]() -> void {
        if (begin_region(columns.right_name, columns.right)) {
            page_players_imgui();
        }
        end_region();
    };
    if (is_single && is_lobby_open()) { // the others and the invitations are what a lobby is for
        players();
        settings();
    } else {
        settings();
        players();
    }
    page_footer_imgui(columns.footer, message_height, message);
}

void Host_window::page_settings_imgui()
{
    ImGui::SeparatorText("Map and Rules");
    if (is_lobby_open()) {
        fixed_settings_imgui();
    } else {
        if (m_game.get_player_naming() == Player_naming::by_color) {
            m_settings.player_name = get_color_name(0);
            check_name();
        } else {
            const float width = get_row_field_width();
            begin_row("Your Name", ImVec2{width, ImGui::GetFrameHeight()});
            ImGui::SetNextItemWidth(width);
            if (ImGui::InputText("##name", &m_settings.player_name)) {
                check_name();
            }
            erhe::imgui::set_item_debug_label("Your Name");
            end_row();
        }
        static_cast<void>(stepper_row(m_entry, "Players", m_settings.player_limit, minimum_player_count, max_player_count));
    }
    page_map_imgui();
    if (push_button(m_is_more_shown ? "Fewer Settings" : "More Settings", ImVec2{ImGui::GetContentRegionAvail().x, 0.0f})) {
        m_is_more_shown = !m_is_more_shown;
    }
    if (m_is_more_shown) {
        page_more_imgui();
    }
}

void Host_window::page_map_imgui()
{
    const float  width = get_row_field_width();
    const ImVec2 size{width, ImGui::GetFrameHeight()};
    begin_row("Map", size);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##map", c_map_choices[static_cast<std::size_t>(m_map_choice)])) {
        map_items_imgui();
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Map");
    }
    end_row();
    if (is_generated()) { // a page starts with a generated map, and only a script chooses that of the editor
        begin_row("Map Size", size);
        ImGui::SetNextItemWidth(width);
        if (ImGui::BeginCombo("##map_size", c_land_map_sizes[static_cast<std::size_t>(m_land_map_size)].name)) {
            map_size_items_imgui();
            ImGui::EndCombo();
        } else {
            erhe::imgui::set_item_debug_label("Map Size");
        }
        end_row();
    }
    if (m_map_choice == Map_choice::free_form) {
        const std::array<char, 32> seed_label = make_seed_water_label(m_parameters.seed);
        begin_row("Water", size);
        ImGui::SetNextItemWidth(width);
        if (ImGui::BeginCombo("##water", (m_map_water == Map_water::from_seed) ? seed_label.data() : c_map_waters[static_cast<std::size_t>(m_map_water)].label)) {
            map_water_items_imgui();
            ImGui::EndCombo();
        } else {
            erhe::imgui::set_item_debug_label("Water");
        }
        end_row();
    }
    if (push_button("New Seed", ImVec2{ImGui::GetContentRegionAvail().x, 0.0f})) {
        roll_seed();
        update_game();
    }
    explanation(is_generated() ? "Another map, other cities and other chances" : "Other cities and other chances; the map stays as it is");
    placed_cities_imgui();
}

void Host_window::page_more_imgui()
{
    if (!is_lobby_open()) {
        static_cast<void>(stepper_row(m_entry, "Port", m_settings.port, 1, 65535));
        int turn_limit = static_cast<int>(m_settings.turn_limit.count());
        if (stepper_row(m_entry, "Seconds per Turn", turn_limit, 0, max_turn_limit_seconds, 10)) {
            set_turn_limit(turn_limit);
        }
        explanation("For AI agents and bots; a human has no limit. 0 is no limit.");
        reach_imgui();
        ImGui::BeginDisabled(m_settings.reach != Host_reach::local_network);
        const bool is_invitation_required = m_settings.access == Host_access::by_invitation;
        if (switch_row("Require Invitation", is_invitation_required)) {
            set_access(is_invitation_required ? Host_access::open : Host_access::by_invitation);
        }
        ImGui::EndDisabled();
        explanation("Only players with the invitation can join, and the connection is encrypted.");
        if (m_settings.reach == Host_reach::forwarded_by_hand) {
            public_address_imgui();
        }
    }

    constexpr int    city_limit = max_city_count / 2;
    Game_parameters& p          = m_parameters;
    bool             changed    = false;
    const auto step = [this, &changed](const char* const label, int& value, const int min_value, const int max_value) -> void {
        changed |= stepper_row(m_entry, label, value, min_value, max_value);
    };
    step("Coastal Cities",        p.coastal_city_count,    0, city_limit);
    step("Land Cities",           p.land_city_count,       0, city_limit);
    step("Starting Cities",       p.starting_city_count,   1, 10);
    step("Minimum City Distance", p.minimum_city_distance, 1, 15);
    step("Protected Turns",       p.protection_turn_count, 0, 20);
    step("Starting Technology",   p.starting_technology,   0, 66);
    step("Technology Factor",     p.technology_factor,     5, 20);
    step("Production Factor",     p.production_factor,     5, 20);
    const int old_max_turn_count = p.max_turn_count;
    step("Turn Limit",            p.max_turn_count,        0, highest_max_turn_count);
    limit_max_turn_count(old_max_turn_count);
    explanation("After this turn the player with the most cities wins. 0 is no limit.");

    const float width = get_row_field_width();
    begin_row("Seed", ImVec2{width, ImGui::GetFrameHeight()});
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputScalar("##seed", ImGuiDataType_U64, &p.seed)) {
        if (is_generated()) {
            make_land_map();
        }
        changed = true;
    }
    erhe::imgui::set_item_debug_label("Seed");
    end_row();
    const bool is_health_shown = p.enemy_health == Enemy_health::shown;
    if (switch_row("Show Enemy Health", is_health_shown)) {
        p.enemy_health = is_health_shown ? Enemy_health::hidden : Enemy_health::shown;
        changed        = true;
    }
    if (changed) {
        update_game();
    }
}

void Host_window::page_players_imgui()
{
    ImGui::SeparatorText("Players");
    const bool is_open = is_lobby_open();
    if (is_open) {
        Host_session& host = *m_game.get_host_session();
        lobby_players_imgui(m_tile_renderer, host.get_lobby(), host.get_player(), &m_game);
    } else {
        ImGui::TextWrapped("%s (host) (you)", m_settings.player_name.c_str());
    }
    if (is_open && is_continued()) {
        Host_session&      host  = *m_game.get_host_session();
        const Lobby_state& lobby = host.get_lobby();
        for (int player = 0; player < static_cast<int>(lobby.seat_states.size()); ++player) {
            if (lobby.seat_states[static_cast<std::size_t>(player)] != Seat_state::open) {
                continue;
            }
            ImGui::PushID(player);
            std::array<char, 64> label{};
            fmt::format_to_n(label.data(), label.size() - 1, "Drop {}", lobby.player_names[static_cast<std::size_t>(player)]);
            if (push_button(label.data(), ImVec2{ImGui::GetContentRegionAvail().x, 0.0f})) {
                m_host_result = host.drop_seat(player);
            }
            explanation("Do not wait: the player starts away, and can still come back with the name");
            ImGui::PopID();
        }
    } else {
        const float width = get_row_field_width();
        ImGui::BeginDisabled(is_open ? !m_game.can_add_bot() : (!m_is_name_valid || !is_reach_ok() || m_is_bot_wanted));
        if (push_button("Add Bot", ImVec2{ImGui::GetContentRegionAvail().x, std::max(dp(56.0f), ImGui::GetFrameHeight())})) {
            if (is_open) {
                m_game.request_add_bot(m_bot_style);
            } else {
                m_is_bot_wanted = true;
                open_lobby();
            }
        }
        begin_row("Style", ImVec2{width, ImGui::GetFrameHeight()});
        bot_style_imgui("##style", width);
        end_row();
        ImGui::EndDisabled();
        if (!is_open) {
            explanation("Add Bot opens the lobby with these settings");
        }
    }
    own_definitions_imgui(m_game);
    if (is_open) {
        addresses_imgui();
    }
    background_imgui();
}

// Close Lobby at the left and what goes on at the right, with the reason between them when it does not work
auto Host_window::make_footer_message() -> Footer_message
{
    m_footer_text.clear();
    const bool is_open    = is_lobby_open();
    const int  open_count = get_open_seat_count();
    if (!m_is_name_valid) {
        fmt::format_to(std::back_inserter(m_footer_text), "A name has 1 to {} characters and no space at its ends", max_name_length);
        return {&warning_color, m_footer_text};
    }
    if (!is_open && !is_reach_ok()) {
        return {&warning_color, "Enter the public address, or choose Own Network"};
    }
    if (!m_definition_error.empty()) {
        fmt::format_to(std::back_inserter(m_footer_text), "These definitions cannot be hosted: {}", m_definition_error);
        return {&bad_color, m_footer_text};
    }
    if (m_host_result != Host_result::ok) {
        return {&bad_color, (m_host_result == Host_result::setup_failed) ? c_str(m_game.get_host_session()->get_setup_result()) : c_str(m_host_result)};
    }
    if (is_open && is_continued() && (open_count > 0)) {
        fmt::format_to(std::back_inserter(m_footer_text), "Waiting for {} player{}", open_count, (open_count == 1) ? "" : "s");
        return {&waiting_color, m_footer_text};
    }
    if (is_open && !is_continued() && (m_layout_result != Setup_result::ok)) { // a game that goes on has its map
        return {&bad_color, c_str(m_layout_result)};
    }
    return {};
}

// Of a game that goes on: who it waits for
auto Host_window::get_open_seat_count() const -> int
{
    if (!is_lobby_open()) {
        return 0;
    }
    const std::vector<Seat_state>& seat_states = m_game.get_host_session()->get_lobby().seat_states;
    return static_cast<int>(std::count(seat_states.begin(), seat_states.end(), Seat_state::open));
}

// The message is over the buttons with a height, else between them
void Host_window::page_footer_imgui(const Dp_rectangle& footer, const float message_height, const Footer_message& message)
{
    Touch_place  place{footer};
    const ImVec2 message_start{place.min};
    place.min.y += dp(message_height);
    const float  gap     = dp(footer_gap);
    const ImVec2 button_size{std::floor(dp(get_footer_button_width(footer.size.x))), place.get_size().y};
    const bool   is_open = is_lobby_open();

    if (is_open) {
        ImGui::SetCursorScreenPos(place.min);
        if (push_button("Close Lobby", button_size)) {
            m_menu_window.show_menu();
        }
    }

    ImGui::SetCursorScreenPos(ImVec2{place.max.x - button_size.x, place.min.y});
    if (is_open) {
        ImGui::BeginDisabled(is_continued() ? (get_open_seat_count() > 0) : !can_start());
        if (primary_button("Start", button_size)) {
            start_game();
        }
        ImGui::EndDisabled();
    } else {
        ImGui::BeginDisabled(!m_is_name_valid || !is_reach_ok());
        if (primary_button("Open Lobby", button_size)) {
            m_is_bot_wanted = false;
            open_lobby();
        }
        ImGui::EndDisabled();
    }

    if (message.text.empty()) {
        return;
    }
    const bool  is_above = message_height > 0.0f;
    const float width    = is_above ? place.get_size().x : (place.get_size().x - (2.0f * (button_size.x + gap)));
    ImGui::SetCursorScreenPos(is_above ? message_start : ImVec2{place.min.x + button_size.x + gap, place.min.y});
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(1.0f, width));
    ImGui::PushStyleColor(ImGuiCol_Text, *message.color);
    ImGui::TextUnformatted(message.text.data(), message.text.data() + message.text.size());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

void Host_window::content_imgui()
{
    if (is_page()) {
        page_imgui();
        return;
    }
    if (is_lobby_open() && is_continued()) {
        continued_imgui();
        return;
    }
    ImGui::PushItemWidth(get_field_width(140.0f));
    if (is_lobby_open()) {
        fixed_settings_imgui();
    } else {
        role_imgui();
        settings_imgui();
    }
    parameters_imgui();
    layout_imgui();
    if (is_lobby_open()) {
        lobby_imgui();
    }
    ImGui::Spacing();
    start_imgui();
    ImGui::PopItemWidth();
}

void Host_window::fixed_settings_imgui()
{
    const int         turn_limit      = static_cast<int>(m_settings.turn_limit.count());
    const std::string turn_limit_text = (turn_limit > 0) ? fmt::format("{} seconds per turn", turn_limit) : std::string{"no turn time limit"};
    const std::string role            = is_observer() ? std::string{"You observe"} : fmt::format("You play as {}", m_settings.player_name);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled(
        "%s   |   Port %d   |   Up to %d players   |   %s   |   %s",
        role.c_str(), get_shown_port(), m_settings.player_limit, turn_limit_text.c_str(),
        m_game.get_host_session()->get_key().has_value() ? "Invitation required" : "Open to all in the network"
    );
    ImGui::PopTextWrapPos();
    ImGui::SetItemTooltip("Close the lobby to change these");
}

// doc/power_deluxe.md "In the background"
void Host_window::background_imgui()
{
    if (get_ui_mode() == Ui_mode::touch) {
        ImGui::TextWrapped("You can use other programs while you host: a notification shows that the game stays open. It stops for all players when you close this program.");
    }
}

void Host_window::lobby_imgui()
{
    background_imgui();
    const float least_width = scaled(900.0f); // of an invitation beside a player
    if (is_page() || (ImGui::GetContentRegionAvail().x < least_width) || !ImGui::BeginTable("lobby", 2)) {
        players_imgui();
        addresses_imgui();
        return;
    }
    ImGui::TableSetupColumn("players",   ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("addresses", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    ImGui::TableNextColumn();
    players_imgui();
    ImGui::TableNextColumn();
    ImGui::PushTextWrapPos(0.0f);
    addresses_imgui();
    ImGui::PopTextWrapPos();
    ImGui::EndTable();
}

void Host_window::players_imgui()
{
    const Host_session& host = *m_game.get_host_session();
    ImGui::SeparatorText("Players");
    lobby_players_imgui(m_tile_renderer, host.get_lobby(), host.get_player(), &m_game);
    ImGui::BeginDisabled(!m_game.can_add_bot());
    if (sized_button("Add Bot", button_width)) {
        m_game.request_add_bot(m_bot_style);
    }
    ImGui::SetItemTooltip("A computer player that runs in this program");
    same_line_for(get_combo_width(120.0f) + get_button_width("Style"));
    bot_style_imgui("Style", get_combo_width(120.0f));
    ImGui::EndDisabled();
}

void Host_window::bot_style_imgui(const char* const label, const float width)
{
    constexpr const char* by_seed = "By Seed";
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(label, m_bot_style.has_value() ? get_label(m_bot_style.value()) : by_seed)) {
        if (row_selectable(by_seed, !m_bot_style.has_value())) {
            m_bot_style.reset();
        }
        ImGui::SetItemTooltip("Each bot gets another style, which the seed of the game decides and the lobby does not tell");
        for (unsigned int i = 0; i < bot_style_count; ++i) {
            const Bot_style style = static_cast<Bot_style>(i);
            if (row_selectable(get_label(style), m_bot_style == style)) {
                m_bot_style = style;
            }
            ImGui::SetItemTooltip("%s", get_description(style));
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Style");
        ImGui::SetItemTooltip("How the next bot plays");
    }
}

void Host_window::addresses_imgui()
{
    const std::optional<erhe::net::Shared_key>& key = m_game.get_host_session()->get_key();
    const char* const heading = key.has_value() ? "Invitations for the Others" : "What the Others Enter in Join Game";
    ImGui::SeparatorText(!is_page() ? heading : "Invitations"); // a column is narrow with a large font
    for (const std::string& address : m_addresses) {
        static_cast<void>(invitation_imgui(address, get_shown_port(), key));
    }
    if (m_addresses.empty()) {
        ImGui::TextColored(warning_color, "This computer has no network address");
    } else if (m_addresses.size() > 1) {
        ImGui::TextDisabled("Give the other players the address that is in their network");
    }
    if (key.has_value()) {
        internet_imgui(key.value());
        ImGui::TextDisabled("Anyone with the invitation can join, so send it only to the players");
    }
}

auto Host_window::invitation_imgui(const std::string& address, const int port, const std::optional<erhe::net::Shared_key>& key) -> bool
{
    const std::string place  = make_place_text(address, port);
    bool              is_copied = false;
    bool              is_shared = false;
    ImGui::PushID(address.c_str());
    address_text(is_page() ? 1.375f : 1.0f, address, port);
    if (is_page()) {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float half    = std::floor(0.5f * (ImGui::GetContentRegionAvail().x - spacing));
        const float width   = std::max({half, get_push_button_width("Copy Invitation"), get_push_button_width("Share Invitation")});
        is_copied = push_button("Copy Invitation", ImVec2{width, 0.0f});
        same_line_for(width);
        is_shared = push_button("Share Invitation", ImVec2{width, 0.0f});
    } else {
        same_line_for(get_push_button_width("Copy Invitation"));
        is_copied = push_button("Copy Invitation");
        ImGui::SetItemTooltip("Copies one line with the address, the port and the key if there is one, which the others paste in Join Game");
    }
    if (is_copied || is_shared) {
        const std::string text = key.has_value()
            ? make_invitation_text(Invitation{.address = address, .port = port, .key = key.value()})
            : make_open_invitation_text(address, port);
        if (is_copied || !share_text(text)) { // without a list of programs to send it with it is copied
            ImGui::SetClipboardText(text.c_str());
            m_invited_place = place;
        }
    }
    if (place == m_invited_place) {
        if (!is_page()) {
            ImGui::SameLine();
        }
        ImGui::TextColored(good_color, "Copied");
    }
    ImGui::PopID();
    return is_copied || is_shared;
}

void Host_window::internet_imgui(const erhe::net::Shared_key& key)
{
    ImGui::SeparatorText("For Players Elsewhere, over the Internet");
    ImGui::PushID("internet"); // the address can be one of those above
    const std::optional<Public_address>& public_address = m_game.get_public_address();
    if (public_address.has_value()) {
        forwarded_imgui(public_address.value(), key);
    } else {
        router_imgui(key);
    }
    ImGui::PopID();
}

void Host_window::forwarded_imgui(const Public_address& public_address, const erhe::net::Shared_key& key)
{
    const int lobby_port  = get_shown_port();
    const int router_port = public_address.port.value_or(lobby_port);
    static_cast<void>(invitation_imgui(public_address.address, router_port, key));
    if (router_port == lobby_port) {
        ImGui::TextWrapped("Your router has to forward TCP port %d to this computer. Power Deluxe does not check it.", lobby_port);
    } else {
        ImGui::TextWrapped("Your router has to forward its TCP port %d to port %d of this computer. Power Deluxe does not check it.", router_port, lobby_port);
    }
    local_address_warning(public_address);
}

void Host_window::router_imgui(const erhe::net::Shared_key& key)
{
    using erhe::net::Port_mapping_state;
    const erhe::net::Port_mapping_status status = m_game.get_internet_status();
    switch (status.state) {
        case Port_mapping_state::closed:
        case Port_mapping_state::closing: {
            if (is_page()) { // which asks no router (D8)
                break;
            }
            if (ImGui::Button("Open Port in Router", ImVec2{scaled(180.0f), 0.0f})) {
                m_game.open_to_internet();
            }
            ImGui::SetItemTooltip("Asks the router to let players elsewhere connect to this game, until you leave it");
            break;
        }
        case Port_mapping_state::asking: {
            ImGui::TextColored(waiting_color, "Asking the router to open the port");
            break;
        }
        case Port_mapping_state::open: {
            ImGui::TextColored(good_color, "Open to the Internet. This is the invitation for players elsewhere:");
            const std::string place = make_place_text(status.public_address, status.external_port);
            if (invitation_imgui(status.public_address, status.external_port, key)) {
                m_internet_place = place;
            }
            if (!m_internet_place.empty() && (m_internet_place != place)) {
                ImGui::TextColored(warning_color, "The address or the port has changed: send a new invitation");
            }
            break;
        }
        case Port_mapping_state::failed:
        case Port_mapping_state::lost: {
            const bool is_lost = status.state == Port_mapping_state::lost;
            ImGui::TextColored(bad_color, is_lost ? "Not open to the Internet any more; the router is asked again" : "Not open to the Internet");
            ImGui::SameLine();
            if (push_button("Try Again")) {
                m_game.open_to_internet();
            }
            ImGui::SetItemTooltip("Players in the same network can join all the same");
            ImGui::TextWrapped("%s", get_failure_text(status.failure));
            break;
        }
    }
}

void Host_window::role_imgui()
{
    if (ImGui::RadioButton("Play", !is_observer())) {
        set_role(Host_role::player);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Observe", is_observer())) {
        set_role(Host_role::observer);
    }
    ImGui::SameLine(0.0f, scaled(16.0f));
    ImGui::TextDisabled(is_observer() ? "You watch a game of AI agents and bots" : "You are the first player");
}

void Host_window::settings_imgui()
{
    ImGui::SetNextItemWidth(get_field_width(220.0f));
    if (!is_observer() && ImGui::InputText("Your Name", &m_settings.player_name)) {
        check_name();
    }
    ImGui::SetNextItemWidth(get_field_width(80.0f));
    ImGui::InputInt("Port", &m_settings.port, 0, 0);
    same_line_for(get_field_width(100.0f) + get_button_width("Player Limit"), scaled(16.0f));
    ImGui::SetNextItemWidth(get_field_width(100.0f));
    ImGui::SliderInt("Player Limit", &m_settings.player_limit, minimum_player_count, max_player_count, "%d", ImGuiSliderFlags_AlwaysClamp);
    same_line_for(get_field_width(60.0f) + get_button_width("Seconds per Turn"), scaled(16.0f));
    ImGui::SetNextItemWidth(get_field_width(60.0f));
    int turn_limit = static_cast<int>(m_settings.turn_limit.count());
    if (ImGui::InputInt("Seconds per Turn", &turn_limit, 0, 0)) {
        set_turn_limit(turn_limit);
    }
    ImGui::SetItemTooltip("For AI agents and bots; a human has no limit. 0 is no limit.");
    reach_imgui();
    ImGui::BeginDisabled(m_settings.reach != Host_reach::local_network);
    bool is_invitation_required = m_settings.access == Host_access::by_invitation;
    if (ImGui::Checkbox("Require Invitation", &is_invitation_required)) {
        set_access(is_invitation_required ? Host_access::by_invitation : Host_access::open);
    }
    ImGui::SetItemTooltip("Only players with the invitation from the lobby can join, and the connection is encrypted.");
    ImGui::EndDisabled();
    if (m_settings.reach == Host_reach::forwarded_by_hand) {
        public_address_imgui();
    }
}

void Host_window::reach_imgui()
{
    class Choice
    {
    public:
        Host_reach  reach;
        const char* label;
        const char* tooltip;
    };
    constexpr std::array<Choice, 3> c_choices{{
        {Host_reach::local_network,     "Own Network",       "For players in the same network"},
        {Host_reach::opened_by_router,  "Open to the Internet",  "Asks the router to let players elsewhere connect to this game, until you leave it. They need an invitation."},
        {Host_reach::forwarded_by_hand, "Manual Port Forwarding", "For players elsewhere, when you have forwarded the port in the settings of your router. The router is not asked. They need an invitation."}
    }};
    for (const Choice& choice : c_choices) {
        if (is_page() && (choice.reach == Host_reach::opened_by_router)) { // D8 of doc/plans/power_deluxe_android.md
            continue;
        }
        if (choice.reach != c_choices.front().reach) {
            same_line_for(get_check_width(choice.label), scaled(16.0f));
        }
        if (ImGui::RadioButton(choice.label, m_settings.reach == choice.reach)) {
            set_reach(choice.reach);
        }
        ImGui::SetItemTooltip("%s", choice.tooltip);
    }
}

void Host_window::public_address_imgui()
{
    ImGui::SetNextItemWidth(get_field_width(320.0f));
    if (ImGui::InputTextWithHint("Public Address", "Address or address:port", &m_settings.public_address)) {
        check_public_address();
    }
    ImGui::SetItemTooltip("The address of your router on the Internet, or a name that leads to it. With a port when the router forwards another one than that of the lobby.");
    if (m_public_address.has_value()) {
        local_address_warning(m_public_address.value());
    } else if (!m_settings.public_address.empty()) {
        ImGui::TextColored(warning_color, "Not a host name or an IPv4 address, alone or with :port");
    }
}

// A limit has at least one turn with attacks; below that a drag or a stepper goes on to 0 or comes from it
void Host_window::limit_max_turn_count(const int old_max_turn_count)
{
    Game_parameters& p = m_parameters;
    if ((p.max_turn_count > 0) && (p.max_turn_count <= p.protection_turn_count)) {
        p.max_turn_count = (p.max_turn_count < old_max_turn_count) ? 0 : (p.protection_turn_count + 1);
    }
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
        ImGui::SetNextItemWidth(get_field_width(60.0f));
        changed |= ImGui::DragInt(label, &value, drag_speed, min_value, max_value, "%d", ImGuiSliderFlags_AlwaysClamp);
    };
    const float column_width = is_page() ? (get_field_width(60.0f) + get_button_width("Minimum City Distance")) : scaled(320.0f);
    const int   column_count = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / column_width), is_page() ? 1 : 2, 4);
    if (ImGui::BeginTable("parameters", column_count)) {
        drag("Coastal Cities",           p.coastal_city_count,    0, city_limit);
        drag("Land Cities",              p.land_city_count,       0, city_limit);
        drag("Starting Cities",          p.starting_city_count,   1, 10);
        drag("Minimum City Distance",    p.minimum_city_distance, 1, 15);
        drag("Protected Turns",          p.protection_turn_count, 0, 20);
        drag("Starting Technology",      p.starting_technology,   0, 66);
        drag("Technology Factor",        p.technology_factor,     5, 20);
        drag("Production Factor",        p.production_factor,     5, 20);
        const int old_max_turn_count = p.max_turn_count;
        drag("Turn Limit",               p.max_turn_count,        0, highest_max_turn_count);
        ImGui::SetItemTooltip("After this turn the player with the most cities wins, with equal cities the one with the most units. 0 is no limit.");
        limit_max_turn_count(old_max_turn_count);
        ImGui::EndTable();
    }
    ImGui::SetNextItemWidth(get_field_width(220.0f));
    if (ImGui::InputScalar("Seed", ImGuiDataType_U64, &p.seed)) {
        if (is_generated()) {
            make_land_map();
        }
        changed = true;
    }
    ImGui::SetItemTooltip("Makes the map of One Land Mass and Free Form and the cities, and decides the chances of the game");
    same_line_for(get_button_width("New Seed"));
    if (ImGui::Button("New Seed")) {
        roll_seed();
        changed = true;
    }
    ImGui::SetItemTooltip(is_generated() ? "Another map, other cities and other chances" : "Other cities and other chances; the map stays as it is");
    same_line_for(get_check_width("Show Enemy Health"), scaled(24.0f));
    bool is_health_shown = p.enemy_health == Enemy_health::shown;
    if (ImGui::Checkbox("Show Enemy Health", &is_health_shown)) {
        p.enemy_health = is_health_shown ? Enemy_health::shown : Enemy_health::hidden;
        changed        = true;
    }
    ImGui::SetItemTooltip("Every player sees the hit points of the enemy units in sight, also as health bars on the map");
    if (changed) {
        update_game();
    }
}

void Host_window::land_map_size_imgui()
{
    ImGui::SetNextItemWidth(get_combo_width(90.0f));
    if (ImGui::BeginCombo("##map_size", c_land_map_sizes[static_cast<std::size_t>(m_land_map_size)].name)) {
        map_size_items_imgui();
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Map Size");
    }
}

void Host_window::map_water_imgui()
{
    const std::array<char, 32> seed_label = make_seed_water_label(m_parameters.seed);
    const char* const          preview    = (m_map_water == Map_water::from_seed) ? seed_label.data() : c_map_waters[static_cast<std::size_t>(m_map_water)].label;
    ImGui::SetNextItemWidth(get_combo_width(190.0f));
    if (ImGui::BeginCombo("Water", preview)) {
        map_water_items_imgui();
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Water");
        ImGui::SetItemTooltip("How much of the map is water, about. Little water gives large lands, much water gives islands.");
    }
}

void Host_window::map_size_items_imgui()
{
    for (std::size_t i = 0; i < c_land_map_sizes.size(); ++i) {
        const Land_map_size size = static_cast<Land_map_size>(i);
        if (row_selectable(c_land_map_sizes[i].name, size == m_land_map_size)) {
            set_land_map_size(size);
        }
    }
}

void Host_window::map_water_items_imgui()
{
    const std::array<char, 32> seed_label = make_seed_water_label(m_parameters.seed);
    for (std::size_t i = 0; i < c_map_waters.size(); ++i) {
        const Map_water water = static_cast<Map_water>(i);
        if (row_selectable((water == Map_water::from_seed) ? seed_label.data() : c_map_waters[i].label, water == m_map_water)) {
            set_map_water(water);
        }
    }
}

void Host_window::map_items_imgui()
{
    for (std::size_t i = 0; i < c_map_choices.size(); ++i) {
        const Map_choice choice = static_cast<Map_choice>(i);
        if (is_page() && (choice == Map_choice::map_editor)) { // D8
            continue;
        }
        if (row_selectable(c_map_choices[i], choice == m_map_choice) && (choice != m_map_choice)) {
            set_map_choice(choice);
        }
    }
}

void Host_window::layout_imgui()
{
    ImGui::SeparatorText("Map");
    ImGui::SetNextItemWidth(get_combo_width(220.0f));
    if (ImGui::BeginCombo("##map", c_map_choices[static_cast<std::size_t>(m_map_choice)])) {
        map_items_imgui();
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Map"); // ImGui tells the recorder no label of a combo
        ImGui::SetItemTooltip("One Land Mass: all land can be reached on foot. Free Form: whatever land the seed makes, islands or continents.");
    }
    same_line_for(get_combo_width(90.0f));
    if (is_generated()) {
        land_map_size_imgui();
    } else {
        ImGui::Text("%d x %d", get_map().width(), get_map().height());
        ImGui::SameLine();
        if (ImGui::Button("Generate Map")) {
            m_map_editor.generate_random_map(m_parameters.seed);
            update_game();
        }
        ImGui::SetItemTooltip("Replaces the map in the map editor by the one that this seed makes");
    }
    if (m_map_choice == Map_choice::free_form) {
        same_line_for(get_combo_width(190.0f) + get_button_width("Water"));
        map_water_imgui();
    }
    if (is_observer() && (m_map_choice != Map_choice::one_land_mass)) {
        ImGui::TextColored(warning_color, "Bots are slow to cross water: a game on islands can last long");
    }
    placed_cities_imgui();
}

void Host_window::placed_cities_imgui()
{
    const bool has_all_cities =
        (m_layout.coastal_city_count == m_parameters.coastal_city_count) &&
        (m_layout.land_city_count    == m_parameters.land_city_count);
    ImGui::TextColored(
        has_all_cities ? ImGui::GetStyle().Colors[ImGuiCol_Text] : warning_color,
        "Placed %d of %d coastal and %d of %d land cities",
        m_layout.coastal_city_count, m_parameters.coastal_city_count,
        m_layout.land_city_count,    m_parameters.land_city_count
    );
    same_line_for(get_button_width("Start cities: 10 or more apart"), scaled(24.0f));
    ImGui::Text("Start cities: %d or more apart", m_layout.minimum_start_city_distance);
}

void Host_window::start_imgui()
{
    const bool is_open    = is_lobby_open();
    const bool is_name_ok = m_is_name_valid || is_observer();
    if (is_open) {
        ImGui::BeginDisabled(!can_start());
        if (sized_button("Start", button_width)) {
            start_game();
        }
        ImGui::EndDisabled();
        same_line_for_sized_button("Close Lobby", button_width);
        if (sized_button("Close Lobby", button_width)) {
            m_game.request_leave();
        }
    } else {
        ImGui::BeginDisabled(!is_name_ok || !is_reach_ok());
        if (sized_button("Open Lobby", button_width)) {
            open_lobby();
        }
        ImGui::EndDisabled();
    }
    bool back_pressed = false;
    if (!is_page()) { // which has its Back button
        ImGui::SameLine();
        back_pressed = sized_button("Back to Menu", button_width);
    }

    if (!is_name_ok) {
        ImGui::TextColored(warning_color, "A name has 1 to %d characters and no space at its ends", max_name_length);
    } else if (!is_open && !is_reach_ok()) {
        ImGui::TextColored(warning_color, "Enter the public address, or choose Own Network");
    } else if (m_layout_result != Setup_result::ok) {
        ImGui::TextColored(bad_color, "%s", c_str(m_layout_result));
    } else if (!m_definition_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, bad_color);
        ImGui::TextWrapped("No game can be played with the unit and terrain types as they are now: %s", m_definition_error.c_str());
        ImGui::PopStyleColor();
    } else if (m_host_result == Host_result::setup_failed) {
        ImGui::TextColored(bad_color, "%s", c_str(m_game.get_host_session()->get_setup_result()));
    } else if (m_host_result != Host_result::ok) {
        ImGui::TextColored(bad_color, "%s", c_str(m_host_result));
    } else if (is_open && (m_game.get_host_session()->get_lobby().player_names.size() < static_cast<std::size_t>(minimum_player_count))) {
        ImGui::TextColored(waiting_color, is_observer() ? "Waiting for two players; Add Bot adds one" : "Waiting for the others");
    } else {
        ImGui::TextUnformatted("");
    }

    if (back_pressed) {
        m_menu_window.show_menu();
    }
}

} // namespace power_deluxe
