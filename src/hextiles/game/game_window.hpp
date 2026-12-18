#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Game;
class Menu_window;
class Player_view;
class Tile_renderer;

// Whose turn it is, the players, and what concerns no single unit
class Game_window : public erhe::imgui::Imgui_window
{
public:
    Game_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer
    );

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

    void start(); // shows the window for a new game

private:
    void turn_imgui    (const Player_view& view);
    void commands_imgui();
    void players_imgui (const Player_view& view);
    void leave_imgui   ();
    void resign_imgui  ();
    void resign_away_player_imgui(const Player_view& view);
    void outcome_imgui (const Player_view* view);

    [[nodiscard]] auto rejoin_button() -> bool;

    Game&          m_game;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    bool           m_has_shown_outcome{false};
    int            m_resigning_player {0}; // whom the host is asked about
};

} // namespace hextiles
