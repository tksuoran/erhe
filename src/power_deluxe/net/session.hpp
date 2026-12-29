#pragma once

#include "game_rules.hpp"
#include "player_view.hpp"
#include "protocol.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

enum class Session_state : unsigned int {
    closed = 0,
    connecting, // also while the host has not answered the join
    lobby,
    playing     // also after the game is over, see Player_view::winner
};

[[nodiscard]] auto c_str(Session_state state) -> const char*;

constexpr uint32_t no_request = 0;

class Tiles;

// TCP does not tell that a peer vanished without closing, so both ends send something in each interval
// and give up a connection that was silent for the limit
class Alive_timing
{
public:
    std::chrono::milliseconds interval     {std::chrono::seconds{5}};
    std::chrono::milliseconds silence_limit{std::chrono::seconds{30}};
};

// One player in a network game: Host_session on the computer of the host, Client_session on the others.
// A host in the observer role has a session without a player: no view and no commands.
// Handlers run inside poll() only. They may send commands, but not call poll(), open, close or destroy the session.
class Session
{
public:
    using View_handler   = std::function<void(const Player_view& view)>;
    using Result_handler = std::function<void(uint32_t request, Command_result result)>;

    using Lobby_handler  = std::function<void(const Lobby_state& lobby)>;
    using Away_handler   = std::function<void(std::span<const int> away_players)>;

    using Message_handler        = std::function<void(const Player_message& message)>;
    using Message_result_handler = std::function<void(uint32_t request, Message_result result)>;

    virtual ~Session() noexcept;

    Session(const Session&) = delete;
    auto operator=(const Session&) -> Session& = delete;

    // Call regularly, also after close(): it sends what is queued
    virtual void poll (int timeout_ms) = 0;
    virtual void close() = 0;

    // Returns the request the result handler gets, or no_request when there is no game or max_pending_commands wait.
    // The view handler gets the effects of the command before the result handler gets the result.
    [[nodiscard]] virtual auto send_command(const Game_command& command) -> uint32_t = 0;

    // Rule R20: to one player or to all (no_player), also outside the own turn and after the game. Returns the request the
    // message result handler gets, or no_request when no game runs or the text is not valid. The sender gets the message too.
    [[nodiscard]] virtual auto send_message(int receiver, const std::string& text) -> uint32_t = 0;

    // nullptr before the game starts and for a host that observes; after close() and a lost connection the last one
    [[nodiscard]] virtual auto get_view() const -> const Player_view* = 0;

    // Seconds left of the turn of this player; empty when there is no limit or it is not its turn
    [[nodiscard]] virtual auto get_turn_seconds_left() const -> std::optional<int>;

    // Called for each update; Player_view::events has only the news of the update
    void set_view_handler  (View_handler   handler);
    void set_result_handler(Result_handler handler);

    // Called for each change of the lobby, also inside open() and set_game() of a host
    void set_lobby_handler (Lobby_handler  handler);

    // Called when a player lost its connection or came back; on the turn of one who is away the game waits
    void set_away_handler  (Away_handler   handler);

    // Called for each new message, and for each old one when a game goes on
    void set_message_handler(Message_handler handler);

    void set_message_result_handler(Message_result_handler handler);

    // Called for everything that a window can show of the session and its game, before the other handler; not for signs of life
    void set_change_handler(std::function<void()> handler);

    // What the game is played with: the definitions the session was made with, or from the lobby on those of the recording or of the
    // host (doc/power_deluxe.md "Definitions"). They change only before the start; a view belongs to those of its time.
    [[nodiscard]] auto get_tiles          () const -> const std::shared_ptr<const Tiles>&;
    [[nodiscard]] auto has_own_definitions() const -> bool; // not those that the session was made with

    [[nodiscard]] auto get_messages     () const -> std::span<const Player_message>; // of the game, the oldest first
    [[nodiscard]] auto get_session_state() const -> Session_state;
    [[nodiscard]] auto get_lobby        () const -> const Lobby_state&; // after a rejoin only the names, the kinds and the role
    [[nodiscard]] auto get_player       () const -> int; // the player of this session; can change in the lobby; no_player for a host that observes
    [[nodiscard]] auto get_away_players () const -> std::span<const int>; // in order; also those who are out of the game
    [[nodiscard]] auto is_away          (int player) const -> bool;

protected:
    explicit Session(std::shared_ptr<const Tiles> tiles);

    void set_tiles    (std::shared_ptr<const Tiles> tiles); // of another game
    void reset_tiles  (); // back to those it was made with

    void report_change() const;
    void report_view  (const Player_view& view) const; // this and the next ones are changes too
    void report_result(uint32_t request, Command_result result) const;
    void report_lobby () const;
    void report_away  () const;
    void add_message          (const Player_message& message);
    void report_message_result(uint32_t request, Message_result result) const;

    Session_state    m_session_state{Session_state::closed};
    Lobby_state      m_lobby;
    int              m_player       {no_player};
    std::vector<int> m_away_players;
    std::vector<Player_message> m_messages;
    uint32_t         m_last_request {no_request};

private:
    std::shared_ptr<const Tiles> m_first_tiles; // it was made with
    std::shared_ptr<const Tiles> m_tiles;
    bool                         m_has_own_definitions{false};

    View_handler   m_view_handler;
    Result_handler m_result_handler;
    Lobby_handler  m_lobby_handler;
    Away_handler   m_away_handler;
    Message_handler        m_message_handler;
    Message_result_handler m_message_result_handler;
    std::function<void()>  m_change_handler;
};

} // namespace power_deluxe
