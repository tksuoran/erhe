#pragma once

#include "agent_settings.hpp"
#include "client_session.hpp"
#include "rejoin_store.hpp"

#include <chrono>
#include <memory>
#include <optional>
#include <string>

namespace hextiles {

class Agent_tools;
class Tiles;

enum class Connection_state : unsigned int {
    connecting = 0, // no game yet: the host is not answering, or a connection is made
    lobby,          // joined, the game has not started
    playing,        // the session of the tools is open
    lost,           // the connection broke in a game; the tools hold the last view and a new session tries to rejoin
    ended           // nothing more is tried; get_status_text() says why
};

// How a session of the agent ended, and what to do next
enum class Next_step : unsigned int {
    retry_same = 0, // the same entry again, after a delay
    rejoin,         // with the ticket
    join_new,       // the ticket is not valid; as a new player
    stop
};

[[nodiscard]] auto decide_next_step(
    bool           was_in_game,
    bool           was_rejoin,
    bool           is_game_over,
    Session_end    end,
    Refusal_reason refusal
) -> Next_step;

// The time before try number attempt (1 is the first retry): grows to a limit
[[nodiscard]] auto get_retry_delay(int attempt) -> std::chrono::milliseconds;

// The one seat of this process: joins as an agent, rejoins with the ticket of the state directory, and rejoins by itself after
// a lost connection (doc/hextiles.md "Agent program"). The tools keep the last session until a new one has started.
class Agent_connection
{
public:
    Agent_connection(const Tiles& tiles, Agent_tools& tools, const Agent_settings& settings);
    ~Agent_connection() noexcept;
    Agent_connection(const Agent_connection&) = delete;
    auto operator=(const Agent_connection&) -> Agent_connection& = delete;

    void start();
    void poll (int timeout_ms);
    void close();

    [[nodiscard]] auto get_state      () const -> Connection_state;
    [[nodiscard]] auto get_status_text() const -> std::string; // no game: what the process does; with a game: why the view is old, or empty
    [[nodiscard]] auto send_note      (const std::string& text) -> bool;

private:
    class Slot;

    void begin_attempt(bool is_rejoin);
    void on_session_start(Slot& slot);
    void on_session_end  (Slot& slot, Session_end end);
    void decide(Slot& slot);
    void schedule_retry(bool is_rejoin);
    void drop_ticket();
    [[nodiscard]] auto make_slot() -> std::unique_ptr<Slot>;

    const Tiles&   m_tiles;
    Agent_tools&   m_tools;
    Agent_settings m_settings;
    Rejoin_store   m_store;

    std::optional<Rejoin_ticket> m_ticket;
    std::unique_ptr<Slot>        m_active;  // the session of the tools
    std::unique_ptr<Slot>        m_pending; // a session that has not started a game yet

    std::optional<bool>                                  m_retry_is_rejoin; // a try is waiting for its time
    std::chrono::steady_clock::time_point                m_retry_at;
    int                                                  m_attempt_count{0}; // tries since the last connection
    std::optional<std::string>                           m_ended_text;
    bool                                                 m_is_closed{false};
};

} // namespace hextiles
