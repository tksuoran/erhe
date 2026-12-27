#pragma once

#include "game_recording.hpp"
#include "game_setup.hpp"
#include "game_state.hpp"
#include "invitation.hpp"
#include "map.hpp"
#include "recording_file.hpp"
#include "session.hpp"
#include "view_update.hpp"

#include "erhe_net/server.hpp"
#include "erhe_net/shared_key.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hextiles {

class Continued_game;
class Tiles;

class Host_settings
{
public:
    std::string               address         {"0.0.0.0"};
    int                       port            {0};
    std::string               player_name;                  // of the host; not used when it observes
    Host_role                 role            {Host_role::player};
    Host_access               access          {Host_access::open};
    Host_reach                reach           {Host_reach::local_network}; // the session does not open the port: see Internet_port
    std::string               public_address;               // as typed, of Host_reach::forwarded_by_hand; for invitations, the session does not use it
    int                       player_limit    {max_player_count};
    int                       waiting_limit   {16};         // connections that have not joined
    int                       waiting_limit_per_address{8}; // of these; the players of one network can have one address
    std::chrono::milliseconds join_timeout    {std::chrono::seconds{10}};
    Alive_timing              alive_timing;
    std::chrono::seconds      turn_limit      {60};         // per turn for seats that are not human; 0 is none
    std::filesystem::path     recording_directory;          // every game is written there as it is played; empty: not written
    std::optional<std::chrono::sys_seconds> start_time;     // of the recording; empty is now
    std::optional<erhe::net::Shared_key> key;             // of Host_access::by_invitation, for a game that goes on; empty: a new one
    std::shared_ptr<const Continued_game> continued_game; // goes on in place of a new game: it has the role, the seats, the map and the parameters
    std::function<std::chrono::steady_clock::time_point()> clock; // of every timeout of the host; empty is steady_clock::now()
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
    player_is_out,
    game_goes_on,    // its map and parameters can not be chosen
    seats_are_open,  // each one has to be taken or dropped
    nobody_is_there,
    seat_not_open,
    no_key,
    bad_public_address
};

[[nodiscard]] auto c_str(Host_result result) -> const char*;

// What the view of every player has, for a host without a view
class Public_status
{
public:
    int                                turn          {0}; // 0: no game was started
    int                                current_player{no_player};
    int                                winner        {no_player};
    Win_reason                         win_reason    {Win_reason::none};
    std::array<bool, max_player_count> eliminated    {};
    std::vector<Player_count>          player_counts; // when the game is over, as in Player_view
};

// Has the only full state of the game, executes the commands of all players and sends each its view.
// In the player role the host's own player is player 0; in the observer role every player is a connection. What a client sends is untrusted.
class Host_session : public Session
{
public:
    explicit Host_session(std::shared_ptr<const Tiles> tiles); // the definitions of a new game; one that goes on has its own
    ~Host_session() noexcept override;

    // Opens the lobby, with the host in it when it plays
    [[nodiscard]] auto open(const Host_settings& settings) -> Host_result;

    // Of the lobby and its game, made by open() when only invited players can join; otherwise empty. It is a secret (doc/hextiles.md "Invitations").
    [[nodiscard]] auto get_key() const -> const std::optional<erhe::net::Shared_key>&;

    // In the lobby only; everyone there sees the size of the map and the parameters, but not the seed
    [[nodiscard]] auto set_game(const Map& map, const Game_parameters& parameters) -> Host_result;

    // With the players in the lobby; nobody can join after this
    [[nodiscard]] auto start_game() -> Host_result;

    // In the lobby of a game that goes on: the host does not wait for the player of an open seat. It starts away, and the player can
    // still take the seat with its name, also when the game runs.
    [[nodiscard]] auto drop_seat(int player) -> Host_result;

    [[nodiscard]] auto is_continued() const -> bool; // the game, or the one that the lobby is for, goes on from a recording

    [[nodiscard]] auto get_setup_result() const -> Setup_result; // of the last start_game()

    // The observing gate: the recording of the running game, also after its end, when the host observes and no seat is
    // human; otherwise nullptr. The only way from the state of the game to a screen beside get_public_status(); it grows in poll().
    // A new game has a new recording, so the one returned stays as it is for who still holds it.
    [[nodiscard]] auto get_live_recording() const -> std::shared_ptr<const Game_recording>;

    // Called in poll() for each command, note and message that the recording of the running game gets, also while the gate is closed
    void set_recording_handler(std::function<void()> handler);

    [[nodiscard]] auto get_public_status() const -> Public_status;

    [[nodiscard]] auto get_connection_count() const -> std::size_t; // joined or not, without those that the host has ended

    [[nodiscard]] auto has_waiting_update(int player) const -> bool; // its last changes did not fit into the queue of its connection

    // Why the recording of the game is not written to a file, or empty; the game goes on
    [[nodiscard]] auto get_recording_error() const -> const std::string&;
    [[nodiscard]] auto get_recording_path () const -> const std::filesystem::path&; // of the game that runs or ran last; empty when none

    // For a player who does not come back (rule R14); the next poll() does it
    [[nodiscard]] auto resign_away_player(int player) -> Host_result;

    // The program did not run for this long, so nobody could play or be heard: it counts neither as time of the turn nor as silence
    void add_standstill(std::chrono::steady_clock::duration duration);

    // Implements Session
    void poll (int timeout_ms) override;
    void close() override;
    [[nodiscard]] auto send_command(const Game_command& command) -> uint32_t override;
    [[nodiscard]] auto send_message(int receiver, const std::string& text) -> uint32_t override;
    [[nodiscard]] auto get_view    () const -> const Player_view* override;

private:
    // A place in the game; its index is the player
    class Seat
    {
    public:
        std::string              name;
        Seat_kind                kind          {Seat_kind::human};
        std::string              style;                            // of a bot
        Style_display            style_display {Style_display::shown};
        Seat_kind                recorded_kind {Seat_kind::human}; // in the game that goes on
        bool                     is_dropped    {false};            // the same: the lobby does not wait for its player
        erhe::net::Connection_id connection    {erhe::net::Connection_id::none}; // none: the host, or a player who is away
        std::string              token;                                          // to come back with; empty for the host
        Player_view              view;                                           // what the player has now
        std::vector<Known_event> new_events;                                     // not yet in the view, at most max_view_event_count
        bool                     update_pending{false};
        int                      note_count{0};
        int                      message_count      {0}; // written in the game (rule R20)
        int                      turn_message_count{0}; // in this turn, whoever plays it
        int                      turn_order_count  {0}; // accepted ones in this turn, of those with is_free_order()
        int                      message_number     {0}; // of the last one that the player wrote or got
        bool                     sent_command{false};  // in its current turn, also a refused one
        int                      silent_cutoff_count{0}; // turns in a row that the host ended and in which it sent nothing
        std::deque<Result_message> waiting_results; // behind the pending update, at most max_pending_commands
    };

    // Every connection, joined or not
    class Peer
    {
    public:
        erhe::net::Connection_id              connection   {erhe::net::Connection_id::none};
        std::string                           address;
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
    void handle(Peer& peer, const Note_message&    message);
    void handle(Peer& peer, const Alive_message&   message);
    void handle(Peer& peer, const Send_message_message& message);

    void refuse            (Peer& peer, Refusal_reason reason, const std::vector<std::string>& free_names = {});
    void send              (erhe::net::Connection_id connection, std::string_view message);
    void send_definitions  (erhe::net::Connection_id connection, uint64_t definition_hash); // to a client that has others
    void send_lobby        ();
    void add_continued_seats();
    void start_continued   (); // the state, the recording and the away players
    void open_recording_file(std::string_view old_lines);
    void begin_game        ();
    void enter_game        (int player, erhe::net::Connection_id connection); // of one who joins or comes back while the game runs
    void take_seat         (Peer& peer, const Join_message& message); // in a game that goes on
    void send_start        (int player); // the next update_view() sends the whole view
    void set_connection    (int player, erhe::net::Connection_id connection);
    void execute_command   (int player, uint32_t request, const Game_command& command);
    void add_events        ();
    static void drop_old_strikes(std::vector<Known_event>& events);
    void update_view       (int player);
    void send_results      (int player); // unless its update is pending
    void run_local_commands();
    void run_local_messages();
    void deliver_message   (int player, const Recorded_message& message);
    void resend_messages   (int player); // the newest of the game, to one who comes back
    void run_resignations  ();
    void refuse_late_peers ();
    void keep_alive        ();
    void run_turn_limit    ();
    void on_turn_changed   (); // after a command that was accepted
    void check_recording_writer();
    void send_turn_limit   (int player);
    [[nodiscard]] auto now () const -> std::chrono::steady_clock::time_point;
    [[nodiscard]] auto has_limit(int player) const -> bool;

    // Checks what joining and rejoining have in common
    [[nodiscard]] auto find_refusal    (const Peer& peer, int version) const -> std::optional<Refusal_reason>;
    [[nodiscard]] auto find_seat       (const std::string& token) const -> std::optional<int>;
    [[nodiscard]] auto run_command     (int player, Command_issuer issuer, const Game_command& command) -> Command_result;
    [[nodiscard]] auto take_message    (int player, const Send_message_message& message) -> Message_result; // records and delivers it
    [[nodiscard]] auto find_peer       (erhe::net::Connection_id connection) -> Peer*;
    [[nodiscard]] auto find_seat       (erhe::net::Connection_id connection) const -> std::optional<int>;
    [[nodiscard]] auto get_seat_state  (int player) const -> Seat_state;
    [[nodiscard]] auto is_free_for     (int player, Seat_kind kind) const -> bool; // in a game that goes on
    [[nodiscard]] auto get_free_names    (Seat_kind kind) const -> std::vector<std::string>; // of a game that goes on
    [[nodiscard]] auto get_player_count() const -> int;
    [[nodiscard]] auto is_local        (int player) const -> bool; // the host's own player

    uint64_t                    m_definition_hash{0}; // of get_tiles(), since open()
    erhe::net::Server           m_server;
    std::optional<erhe::net::Shared_key> m_key;
    Host_settings               m_settings;
    std::optional<Map>          m_map;
    bool                        m_is_continued{false};
    Game_parameters             m_parameters;
    Setup_result                m_setup_result{Setup_result::ok};
    Game_state                  m_state;
    std::shared_ptr<Game_recording> m_recording; // of every game, also when the gate is closed
    std::unique_ptr<Recording_writer> m_recording_writer; // holds the lock of the file until close()
    std::function<void()>       m_recording_handler;
    std::string                 m_recording_error;
    std::filesystem::path       m_recording_path;
    std::vector<Seat>           m_seats;
    std::vector<Peer>           m_peers;
    std::deque<Command_message> m_local_commands; // of the host's player, executed by poll()
    std::deque<Send_message_message> m_local_messages; // the same
    std::vector<int>            m_resigned_players; // by resign_away_player(), executed by poll()
    std::chrono::steady_clock::time_point m_next_alive;
    int                                   m_clock_turn  {0};  // the turn and the player whose turn the clock counts
    int                                   m_clock_player{no_player};
    std::chrono::steady_clock::time_point m_turn_began;
    std::vector<Game_event>     m_events;         // of the last command
    Player_view                 m_next_view;      // scratch of update_view()
    View_update                 m_update;         // scratch of update_view()
};

} // namespace hextiles
