#pragma once

#include "agent_connection.hpp"
#include "agent_settings.hpp"
#include "bot_player.hpp"
#include "host_silence.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace power_deluxe {

class Tiles;

// `power_deluxe_agent --bot <seed>`: a Bot_player as a process. It rejoins after a lost connection, and is finished when the game is over,
// the host refuses it for good or gives no answer for too long.
class Bot_process
{
public:
    Bot_process(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const Agent_settings& settings, uint64_t seed);

    void start();
    void poll (int timeout_ms);
    void close();

    [[nodiscard]] auto is_finished   () const -> bool;
    [[nodiscard]] auto get_error     () const -> const std::string&; // why it finished without the end of the game, or empty

private:
    void attempt(Entry_kind entry);
    void decide();
    void fail(const std::string& reason);

    const Program_clock&                                 m_clock;
    Agent_settings                                       m_settings;
    Bot_player                                           m_bot;
    std::string                                          m_token;
    Host_silence                                         m_silence;
    std::string                                          m_error;
    Entry_kind                                           m_entry      {Entry_kind::join};
    bool                                                 m_is_finished{false};
    int                                                  m_attempt_count{0};
    std::optional<Entry_kind>                            m_retry;
    Program_clock::Time_point                            m_retry_at;
};

} // namespace power_deluxe
