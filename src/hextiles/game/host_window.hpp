#pragma once

#include "game_setup.hpp"
#include "game_state.hpp"
#include "host_session.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <string>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Game;
class Map_editor;
class Menu_window;
class Tile_renderer;
class Tiles;

// The choices for a new game, and its lobby
class Host_window : public erhe::imgui::Imgui_window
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

    // Implements Imgui_window
    void imgui() override;

    void open            (); // shows the window with a new seed
    void on_lobby_changed();
    void set_settings    (const std::string& player_name, int port, int player_limit);
    void set_parameters  (const Game_parameters& parameters);
    void open_lobby      ();
    void on_lobby_opened (Host_result result); // what open_lobby() led to, also when there is no lobby

    [[nodiscard]] auto get_parameters() const -> const Game_parameters&;

private:
    void settings_imgui  ();
    void parameters_imgui();
    void layout_imgui    ();
    void start_imgui     ();
    void addresses_imgui ();
    void update_game     (); // after a change of the map or the parameters
    void update_layout   ();
    void check_name      (); // after a change of the name

    [[nodiscard]] auto is_lobby_open() const -> bool;

    Game&          m_game;
    Map_editor&    m_map_editor;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    const Tiles&   m_tiles;

    Host_settings   m_settings;
    bool            m_is_name_valid{true};
    Game_parameters m_parameters;
    Host_result     m_host_result{Host_result::ok}; // of the last attempt to open the lobby or start the game

    std::vector<std::string> m_addresses; // of this computer, when the lobby was opened

    // What the seed and the other parameters give on the map of the map editor
    City_layout  m_layout;
    Setup_result m_layout_result{Setup_result::too_few_cities};
};

} // namespace hextiles
