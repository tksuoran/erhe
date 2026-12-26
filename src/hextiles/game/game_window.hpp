#pragma once

#include "erhe_imgui/imgui_window.hpp"

#include <imgui/imgui.h>

#include <span>
#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Dp_rectangle;
class Game;
class Host_session;
class Menu_window;
class Player_count;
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

    void start(); // for a new game; shows the window of the desktop

    // For the touch interface, which has its own places for them (doc/hextiles.md "Touch interface")
    void game_tab_imgui  (); // all but the commands of the turn
    void questions_imgui (); // the popups, in the window that also calls end_turn()
    void map_notices_imgui(const Dp_rectangle& map); // windows over the map: a recap that is shown, and unread messages
    void leave_game_imgui(const ImVec2& button_size = ImVec2{0.0f, 0.0f});
    void end_turn        (); // asks first when a city produces nothing

private:
    [[nodiscard]] auto get_own_view() -> const Player_view*; // nullptr when the session is closed
    void closed_imgui      ();
    void outcome_question_imgui(const Player_view* view); // once, when the game is over for this player
    void idle_cities_imgui (const Player_view& view); // the question of end_turn()
    void touch_idle_cities_imgui(const Player_view& view); // its rows in touch mode
    void players_imgui     (const Player_view& view);
    void observer_imgui(Host_session& host); // for a host without a seat
    void observer_players_imgui(Host_session& host);
    void reviewing_imgui(); // a recording from a file, with no session
    void recording_imgui(const Host_session& host); // where the game is written, or why it is not
    void turn_imgui    (const Player_view& view);
    void turn_limit_imgui(const Player_view& view);
    void count_imgui   (std::span<const Player_count> counts, int player);
    void commands_imgui(const Player_view& view);
    void end_round_imgui(const Player_view& view); // asks first when a city produces nothing
    [[nodiscard]] auto get_idle_city_count(const Player_view& view) const -> int;
    void lists_imgui   (); // opens the windows of the units and the cities
    void messages_imgui(); // opens the window of the messages, with how many are not read
    void away_players_imgui(const Player_view& view); // a line for each, with Resign for the host
    void leave_imgui   ();
    void leave_text_imgui();
    void fuel_warning_imgui(); // the question of Game::order_selected()
    void resign_imgui  ();
    void away_imgui    (const std::string& name, int player); // behind the name; the host can resign the player
    void resign_away_player_imgui(const std::string& name);
    void outcome_imgui (const Player_view* view);
    void outcome_counts_imgui(const Player_view& view);
    void touch_outcome_counts_imgui (const Player_view& view); // a table with the winner marked
    void touch_outcome_buttons_imgui();
    void rejoin_button ();

    Game&          m_game;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    bool           m_has_shown_outcome{false};
    int            m_resigning_player {0}; // whom the host is asked about
    bool           m_opens_resign_popup{false};
};

} // namespace hextiles
