#pragma once

#include "game_setup.hpp"
#include "game_state.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <string>
#include <vector>

namespace erhe::imgui {
    class Imgui_windows;
}

namespace hextiles {

class Game;
class Map_editor;
class Map_window;
class Menu_window;
class Tile_renderer;
class Tiles;

class New_game_window : public erhe::imgui::Imgui_window
{
public:
    New_game_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Map_editor&                  map_editor,
        Map_window&                  map_window,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        Tiles&                       tiles
    );

    // Implements Imgui_window
    void imgui() override;

    // Shows the window with a new seed
    void open();

private:
    void update_layout();
    void start        ();

    Game&          m_game;
    Map_editor&    m_map_editor;
    Map_window&    m_map_window;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    Tiles&         m_tiles;

    std::vector<std::string> m_player_names;
    Game_parameters          m_parameters;
    bool                     m_reveal_map{false};

    // What the seed and the other parameters give on the map of the map editor
    City_layout  m_layout;
    Setup_result m_layout_result{Setup_result::too_few_cities};
};

} // namespace hextiles
