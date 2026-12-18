#pragma once

#include "game_rules.hpp"
#include "player_view.hpp"
#include "protocol.hpp"

#include <cstdint>
#include <functional>

namespace hextiles {

enum class Session_state : unsigned int {
    closed = 0,
    connecting, // also while the host has not answered the join
    lobby,
    playing     // also after the game is over, see Player_view::winner
};

[[nodiscard]] auto c_str(Session_state state) -> const char*;

constexpr uint32_t no_request = 0;

// One player in a network game: Host_session on the computer of the host, Client_session on the others.
// Handlers run inside poll() only. They may send commands, but not call poll(), open, close or destroy the session.
class Session
{
public:
    using View_handler   = std::function<void(const Player_view& view)>;
    using Result_handler = std::function<void(uint32_t request, Command_result result)>;

    using Lobby_handler  = std::function<void(const Lobby_state& lobby)>;

    virtual ~Session() noexcept;

    Session(const Session&) = delete;
    auto operator=(const Session&) -> Session& = delete;

    // Call regularly, also after close(): it sends what is queued
    virtual void poll (int timeout_ms) = 0;
    virtual void close() = 0;

    // Returns the request the result handler gets, or no_request when there is no game or max_pending_commands wait.
    // The view handler gets the effects of the command before the result handler gets the result.
    [[nodiscard]] virtual auto send_command(const Game_command& command) -> uint32_t = 0;

    // nullptr before the game starts
    [[nodiscard]] virtual auto get_view() const -> const Player_view* = 0;

    // Called for each update; Player_view::events has only the news of the update
    void set_view_handler  (View_handler   handler);
    void set_result_handler(Result_handler handler);

    // Called for each change of the lobby, also inside open() and set_game() of a host
    void set_lobby_handler (Lobby_handler  handler);

    [[nodiscard]] auto get_session_state() const -> Session_state;
    [[nodiscard]] auto get_lobby        () const -> const Lobby_state&;
    [[nodiscard]] auto get_player       () const -> int; // the player of this session; can change in the lobby

protected:
    Session();

    void report_view  (const Player_view& view) const;
    void report_result(uint32_t request, Command_result result) const;
    void report_lobby () const;

    Session_state m_session_state{Session_state::closed};
    Lobby_state   m_lobby;
    int           m_player      {no_player};
    uint32_t      m_last_request{no_request};

private:
    View_handler   m_view_handler;
    Result_handler m_result_handler;
    Lobby_handler  m_lobby_handler;
};

} // namespace hextiles
