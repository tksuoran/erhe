#pragma once

#include "agent_settings.hpp"
#include "bot_player.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace hextiles {

class Tiles;

// `hextiles_agent --bot <seed>`: a Bot_player as a process. It rejoins after a lost connection, and is finished when the game is over
// or the host refuses it for good.
class Bot_process
{
public:
    Bot_process(const Tiles& tiles, const Agent_settings& settings, uint64_t seed);

    void start();
    void poll (int timeout_ms);
    void close();

    [[nodiscard]] auto is_finished() const -> bool;

private:
    void attempt(bool is_rejoin);
    void decide();

    Agent_settings                                       m_settings;
    Bot_player                                           m_bot;
    std::string                                          m_token;
    bool                                                 m_is_rejoin  {false};
    bool                                                 m_is_finished{false};
    int                                                  m_attempt_count{0};
    std::optional<bool>                                  m_retry_is_rejoin;
    std::chrono::steady_clock::time_point                m_retry_at;
};

} // namespace hextiles
