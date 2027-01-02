#pragma once

#include "bot_style.hpp"
#include "game_setup.hpp"
#include "game_state.hpp"
#include "host_session.hpp"
#include "map.hpp"
#include "page_parts.hpp"
#include "page_window.hpp"
#include "random.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Game;
class Map_editor;
class Menu_window;
class Tile_renderer;
class Tiles;

enum class Map_choice : unsigned int {
    map_editor = 0,
    one_land_mass, // for bots, which are slow to cross water
    free_form
};

[[nodiscard]] auto parse_map_choice(std::string_view text) -> std::optional<Map_choice>; // "map_editor", "one_land_mass", "free_form"
[[nodiscard]] auto c_str           (Map_choice choice) -> const char*;                   // the same names

// Of the generated maps
enum class Land_map_size : unsigned int {
    size_64x36 = 0,
    size_50x50,
    size_96x54,
    size_128x72
};

[[nodiscard]] auto parse_land_map_size(std::string_view text) -> std::optional<Land_map_size>; // "96x54"

// Of Free Form
enum class Map_water : unsigned int {
    from_seed = 0,
    percent_25,
    percent_40,
    percent_55
};

[[nodiscard]] auto parse_map_water(std::string_view text) -> std::optional<Map_water>; // "from_seed", "25", "40", "55"

// The choices for a new game, and its lobby
// What stands at the buttons of the page; without a text there is none
class Footer_message
{
public:
    const ImVec4*    color{nullptr};
    std::string_view text;
};

class Host_window : public Page_window
{
public:
    Host_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Map_editor&                  map_editor,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        const Tiles&                 tiles
    );

    // Implements Page_window
    void content_imgui() override;
    void on_back() override; // to the menu
    void on_page_opened() override;
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;

    void open            (); // shows the window with a new seed
    void set_random_seed (uint64_t seed); // the new seeds of the window are the numbers of this one from here on
    void on_lobby_changed();
    void set_settings    (const std::string& player_name, int port, int player_limit);
    void set_role        (Host_role role); // with the map, the protection and the cities that suit it, where nothing else was set
    void set_map_choice  (Map_choice choice);
    void set_land_map_size(Land_map_size size); // of the generated maps, chosen or not; with the numbers of cities that suit it
    void set_map_water   (Map_water water); // of Free Form, chosen or not
    void set_turn_limit  (int seconds);
    void set_access      (Host_access access);
    void set_reach       (Host_reach reach); // the Internet also requires an invitation
    void set_public_address(const std::string& text); // for Host_reach::forwarded_by_hand, chosen or not
    void set_shown_place (std::vector<std::string> addresses, int port); // told in the lobby in place of those of this computer
    void set_start_time  (std::chrono::sys_seconds start_time);          // of the recording, in place of the present time
    void set_parameters  (const Game_parameters& parameters);
    void open_lobby      ();
    void on_continue_opened(const std::string& file_name); // the lobby of a game that goes on from this file
    void on_definitions_refused(const std::string& reason); // no lobby: a game can not have what the editors made
    void on_lobby_opened (Host_result result); // what open_lobby() led to, also when there is no lobby

    [[nodiscard]] auto get_parameters() const -> const Game_parameters&;
    [[nodiscard]] auto get_map       () const -> const Map&; // of the next game
    [[nodiscard]] auto get_map_choice() const -> Map_choice;
    [[nodiscard]] auto get_water_share() const -> float; // of the generated map, 0..1
    [[nodiscard]] auto get_player_limit() const -> int;
    [[nodiscard]] auto get_layout    () const -> const City_layout&;

private:
    void continued_imgui (); // in place of everything else
    void settings_imgui  ();
    void role_imgui      ();
    void fixed_settings_imgui(); // in place of the role and the settings while the lobby is open
    void lobby_imgui     (); // the players, and the addresses beside them
    void players_imgui   ();
    void bot_style_imgui (const char* label, float width);
    void parameters_imgui();
    void map_items_imgui      (); // of the open list
    void map_size_items_imgui ();
    void map_water_items_imgui();
    void placed_cities_imgui  ();
    void limit_max_turn_count (int old_max_turn_count);
    void start_game           ();
    [[nodiscard]] auto can_start() const -> bool;
    [[nodiscard]] auto is_reach_ok() const -> bool;

    // The page of the touch interface: the map and the rules at the left, the players at the right, the buttons under them
    void page_imgui          ();
    void page_settings_imgui ();
    void page_map_imgui      ();
    void page_more_imgui     (); // what is seldom changed
    void page_players_imgui  ();
    [[nodiscard]] auto make_footer_message() -> Footer_message; // the text is valid until the next call
    [[nodiscard]] auto get_open_seat_count() const -> int;
    void page_footer_imgui  (const Dp_rectangle& footer, float message_height, const Footer_message& message);
    void layout_imgui    ();
    void land_map_size_imgui();
    void map_water_imgui ();
    void start_imgui     ();
    void background_imgui();
    void addresses_imgui ();
    void reach_imgui     ();
    void public_address_imgui();
    void internet_imgui  (const erhe::net::Shared_key& key);
    void forwarded_imgui (const Public_address& public_address, const erhe::net::Shared_key& key);
    void router_imgui    (const erhe::net::Shared_key& key);
    auto invitation_imgui(const std::string& address, int port, const std::optional<erhe::net::Shared_key>& key) -> bool; // with its buttons; true when it is copied or shared; without a key of an open game
    [[nodiscard]] auto is_generated() const -> bool; // the map is made from the seed
    void roll_seed(); // and the land map of it, when there is one
    void make_land_map   ();
    void change_defaults (Map_choice choice, Land_map_size size); // the numbers of cities that are still those of the map so far
    void update_game     (); // after a change of the map or the parameters
    void update_layout   ();
    void check_name      (); // after a change of the name
    void check_public_address();
    void update_addresses(); // when a lobby opens
    [[nodiscard]] auto get_shown_port() const -> int;

    [[nodiscard]] auto is_lobby_open() const -> bool;
    [[nodiscard]] auto is_continued () const -> bool; // the own lobby is the one of a game that goes on
    [[nodiscard]] auto is_observer  () const -> bool;

    Game&          m_game;
    Map_editor&    m_map_editor;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    const Tiles&   m_tiles; // of the editors, for the next game

    Host_settings   m_settings;
    bool            m_is_name_valid{true};
    std::optional<Public_address> m_public_address; // of m_settings, empty when its text is none
    Map_choice      m_map_choice   {Map_choice::free_form};
    Land_map_size   m_land_map_size{Land_map_size::size_50x50};
    Map_water       m_map_water    {Map_water::from_seed};
    Game_parameters m_parameters;
    std::optional<Bot_style> m_bot_style; // of the next bot; empty: that of the seed
    Number_entry    m_entry;                  // of the steppers of the page
    bool            m_is_more_shown{false};
    bool            m_is_bot_wanted{false};   // Add Bot has opened the lobby, and the bot joins when it is there
    Host_result     m_host_result{Host_result::ok}; // of the last attempt to open the lobby or start the game

    std::string     m_definition_error; // of the last attempt to open the lobby
    std::string     m_footer_text;      // scratch
    std::string     m_continued_file;

    std::vector<std::string> m_addresses; // of this computer, when the lobby was opened
    std::vector<std::string> m_shown_addresses; // of set_shown_place()
    std::optional<int>       m_shown_port;
    std::string              m_invited_place;   // address and port of the last invitation that was copied
    std::string              m_internet_place;  // the same, of the last one for players elsewhere

    std::optional<Random> m_seed_source; // of set_random_seed(), else the system
    std::unique_ptr<Map> m_land_map; // of the seed, once a generated map was chosen

    // What the seed and the other parameters give on the map
    City_layout  m_layout;
    Setup_result m_layout_result{Setup_result::too_few_cities};
};

} // namespace power_deluxe
