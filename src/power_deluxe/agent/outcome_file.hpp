#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace power_deluxe {

enum class Agent_outcome : unsigned int {
    waiting = 0, // no game has started for this agent
    in_game,     // the game runs, also while the connection is lost
    out,         // the player is out of a game that goes on
    game_over,
    ended        // no more tries, and the game was not over; the detail has the reason
};

[[nodiscard]] auto c_str(Agent_outcome outcome) -> const char*;

// outcome.txt in the state directory, for the program that started the agent: the outcome, and a line of detail (doc/power_deluxe.md "Agent program")
class Outcome_file
{
public:
    explicit Outcome_file(const std::filesystem::path& directory);

    void set(Agent_outcome outcome, const std::string& detail); // writes the file

    [[nodiscard]] auto get() const -> std::optional<Agent_outcome>; // as this process has set it

private:
    std::filesystem::path        m_directory;
    std::optional<Agent_outcome> m_outcome;
};

} // namespace power_deluxe
