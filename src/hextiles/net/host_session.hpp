#pragma once

#include "game_setup.hpp"
#include "game_state.hpp"
#include "map.hpp"
#include "session.hpp"
#include "view_update.hpp"

#include "erhe_net/server.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hextiles {

class Tiles;

class Host_settings
{
public:
    std::string               address         {"0.0.0.0"};
    int                       port            {0};
    std::string               player_name;                  // of the host
    int                       player_limit    {max_player_count};
    int                       waiting_limit   {8};          // connections that have not joined
    std::chrono::milliseconds join_timeout    {std::chrono::seconds{10}};
    Alive_timing              alive_timing;
};

enum class Host_result : unsigned int {
    ok = 0,
    bad_player_name,
    bad_player_count,
    listen_failed,
    not_in_lobby,
    no_map,
    setup_failed, // get_setup_result() tells why
    not_playing,
    player_not_away,
    player_is_out
};

[[nodiscard]] auto c_str(Host_result result) -> const char*;

// Has the only full state of the game, executes the commands of all players and sends each its view.
// The host's own player is player 0. What a client sends is untrusted.
class Host_session : public Session
{
public:
    explicit Host_session(const Tiles& tiles);
    ~Host_session() noexcept override;

    // Opens the lobby with the host in it
    [[nodiscard]] auto open(const Host_settings& settings) -> Host_result;

    // In the lobby only; everyone there sees the size of the map and the parameters, but not the seed
    [[nodiscard]] auto set_game(const Map& map, const Game_parameters& parameters) -> Host_result;

    // With the players in the lobby; nobody can join after this
    [[nodiscard]] auto start_game() -> Host_result;

    [[nodiscard]] auto get_setup_result() const -> Setup_result; // of the last start_game()

    // For a player who does not come back (rule R14); the next poll() does it
    [[nodiscard]] auto resign_away_player(int player) -> Host_result;

    // Implements Session
    void poll (int timeout_ms) override;
    void close() override;
    [[nodiscard]] auto send_command(const Game_command& command) -> uint32_t override;
    [[nodiscard]] auto get_view    () const -> const Player_view* override;

private:
    // A place in the game; its index is the player
    class Seat
    {
    public:
        std::string              name;
        erhe::net::Connection_id connection    {erhe::net::Connection_id::none}; // none: the host, or a player who is away
        std::string              token;                                          // to come back with; empty for the host
        Player_view              view;                                           // what the player has now
        std::vector<Known_event> new_events;                                     // not yet in the view, at most max_new_event_count
        bool                     update_pending{false};
        std::deque<Result_message> waiting_results; // behind the pending update, at most max_pending_commands
    };

    // Every connection, joined or not
    class Peer
    {
    public:
        erhe::net::Connection_id              connection   {erhe::net::Connection_id::none};
        std::chrono::steady_clock::time_point join_deadline;
        std::chrono::steady_clock::time_point last_heard;
        int                                   message_count{0}; // in this poll
        bool                                  has_joined   {false};
        bool                                  is_refused   {false};
    };

    void on_connected   (erhe::net::Connection_id connection, const std::string& address);
    void on_message     (erhe::net::Connection_id connection, std::span<const std::byte> message);
    void on_disconnected(erhe::net::Connection_id connection, erhe::net::Disconnect_reason reason);

    void handle(Peer& peer, const Join_message&    message);
    void handle(Peer& peer, const Rejoin_message&  message);
    void handle(Peer& peer, const Command_message& message);
    void handle(Peer& peer, const Alive_message&   message);

    void refuse            (Peer& peer, Refusal_reason reason);
    void send              (erhe::net::Connection_id connection, std::string_view message);
    void send_lobby        ();
    void send_start        (int player); // the next update_view() sends the whole view
    void set_connection    (int player, erhe::net::Connection_id connection);
    void execute_command   (int player, uint32_t request, const Game_command& command);
    void add_events        ();
    void update_view       (int player);
    void send_results      (int player); // unless its update is pending
    void run_local_commands();
    void run_resignations  ();
    void refuse_late_peers ();
    void keep_alive        ();

    // Checks what joining and rejoining have in common
    [[nodiscard]] auto find_refusal    (const Peer& peer, int version, uint64_t definition_hash) const -> std::optional<Refusal_reason>;
    [[nodiscard]] auto find_seat       (const std::string& token) const -> std::optional<int>;
    [[nodiscard]] auto run_command     (int player, const Game_command& command) -> Command_result;
    [[nodiscard]] auto find_peer       (erhe::net::Connection_id connection) -> Peer*;
    [[nodiscard]] auto find_seat       (erhe::net::Connection_id connection) const -> std::optional<int>;
    [[nodiscard]] auto get_player_count() const -> int;

    const Tiles&                m_tiles;
    erhe::net::Server           m_server;
    Host_settings               m_settings;
    std::optional<Map>          m_map;
    Game_parameters             m_parameters;
    Setup_result                m_setup_result{Setup_result::ok};
    Game_state                  m_state;
    std::vector<Seat>           m_seats;
    std::vector<Peer>           m_peers;
    std::deque<Command_message> m_local_commands; // of the host's player, executed by poll()
    std::vector<int>            m_resigned_players; // by resign_away_player(), executed by poll()
    std::chrono::steady_clock::time_point m_next_alive;
    std::vector<Game_event>     m_events;         // of the last command
    Player_view                 m_next_view;      // scratch of update_view()
    View_update                 m_update;         // scratch of update_view()
};

} // namespace hextiles
