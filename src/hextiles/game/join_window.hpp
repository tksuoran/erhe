#pragma once

#include "types.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Client_session;
class Game;
class Lobby_state;
class Menu_window;
class Tile_renderer;

constexpr int default_port = 34567;

[[nodiscard]] auto get_note(Seat_kind kind) -> const char*; // behind a name; empty for a human

// The players of a lobby with their colors and kinds, and whether the host observes
void lobby_players_imgui(Tile_renderer& tile_renderer, const Lobby_state& lobby, int own_player);

// Says it when the open game has other definitions than this program
void own_definitions_imgui(const Game& game);
void own_definitions_note (const Game& game); // the same in one short line

class Join_window : public erhe::imgui::Imgui_window
{
public:
    Join_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer
    );

    // Implements Imgui_window
    void imgui() override;

    void open       (); // shows the window with the games the player can come back to
    void set_address(const std::string& address, int port, const std::string& player_name);
    void connect    ();

private:
    void lobby_imgui(const Lobby_state& lobby, int own_player);
    void end_imgui  (const Client_session& client);
    void rejoin_imgui();
    void check_name  (); // after a change of the name

    Game&          m_game;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;

    std::string m_player_name{"Player 2"};
    std::string m_address    {"127.0.0.1"};
    int         m_port       {default_port};
    bool        m_is_name_valid{true};
};

} // namespace hextiles
