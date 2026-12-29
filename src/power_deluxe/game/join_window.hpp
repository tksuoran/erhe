#pragma once

#include "types.hpp"

#include "page_window.hpp"
#include "erhe_net/shared_key.hpp"

#include <optional>
#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Client_session;
class Found_lobby;
class Game;
class Lobby_state;
class Menu_window;
class Rejoin_ticket;
class Tile_renderer;

constexpr int default_port = 34567;

[[nodiscard]] auto get_note(Seat_kind kind) -> const char*; // behind a name; empty for a human

// The players of a lobby with their colors and kinds, and whether the host observes. With the game of the host also a button that removes a bot.
void lobby_players_imgui(Tile_renderer& tile_renderer, const Lobby_state& lobby, int own_player, Game* host_game = nullptr);

// Says it when the open game has other definitions than this program
void own_definitions_imgui(const Game& game);
void own_definitions_note (const Game& game); // the same in one short line

// How the text came into the field: while it is typed, that of an open game can be the begin of one with a key
enum class Invitation_input : unsigned int {
    typing = 0,
    whole
};

class Join_window : public Page_window
{
public:
    Join_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer
    );

    // Implements Page_window
    void content_imgui() override;
    void on_back() override; // to the menu
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;

    void open       (); // shows the window with the games the player can come back to
    void set_address(const std::string& address, int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key);
    void set_ticket (const Rejoin_ticket& ticket); // of a game that is being joined again
    void connect    ();

private:
    // Where the last try to join began: its row or the fields tell how it ended
    enum class Attempt : unsigned int {
        fields = 0,
        lobby,
        ticket
    };

    void lobby_imgui(const Lobby_state& lobby, int own_player);
    void end_imgui  ();
    void rejoin_imgui();
    void open_lobbies_imgui(); // of the local network
    void search_state_imgui(); // when none is found
    void games_imgui       (); // both in one list, for the page
    void other_game_imgui  (); // the page: an invitation, or the fields
    void join_lobby        (const Found_lobby& lobby);
    [[nodiscard]] auto is_attempt(Attempt attempt, const std::string& address, int port) const -> bool;
    void check_name  (); // after a change of the name
    void invitation_imgui();
    void take_invitation (Invitation_input input);
    void key_imgui       (const char* label);
    void page_imgui      ();
    void name_imgui      (); // on the page
    void form_imgui      (); // the fields of the page
    [[nodiscard]] auto can_connect() const -> bool;
    void set_key     (const std::optional<erhe::net::Shared_key>& key);

    Game&          m_game;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;

    std::string m_player_name{"Player 2"};
    std::string m_address    {"127.0.0.1"};
    int         m_port       {default_port};
    bool        m_is_name_valid{true};
    Attempt     m_attempt    {Attempt::fields};
    std::string m_attempt_name; // of the player, for Attempt::ticket
    bool        m_is_form_open     {false}; // on the page
    bool        m_scrolls_to_form  {false};

    std::string m_invitation_text;        // empty again as soon as it was understood
    int         m_invitation_number{0};   // how many were
    std::string m_key_text;
    bool        m_is_key_valid     {true}; // also without a key
    std::optional<erhe::net::Shared_key> m_key;
};

} // namespace power_deluxe
