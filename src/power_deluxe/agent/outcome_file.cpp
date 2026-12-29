#include "outcome_file.hpp"

#include "agent_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <system_error>

namespace power_deluxe {

auto c_str(const Agent_outcome outcome) -> const char*
{
    switch (outcome) {
        case Agent_outcome::waiting:   return "waiting";
        case Agent_outcome::in_game:   return "in_game";
        case Agent_outcome::out:       return "out";
        case Agent_outcome::game_over: return "game_over";
        case Agent_outcome::ended:     return "ended";
        default:                       return "?";
    }
}

Outcome_file::Outcome_file(const std::filesystem::path& directory)
    : m_directory{directory}
{
}

void Outcome_file::set(const Agent_outcome outcome, const std::string& detail)
{
    m_outcome = outcome;
    std::error_code error;
    std::filesystem::create_directories(m_directory, error);
    if (error || !erhe::file::write_file_via_temp(m_directory / "outcome.txt", fmt::format("{}\n{}\n", c_str(outcome), detail))) {
        log_agent->warn("The outcome '{}' could not be written to {}", c_str(outcome), m_directory.string());
    }
}

auto Outcome_file::get() const -> std::optional<Agent_outcome>
{
    return m_outcome;
}

} // namespace power_deluxe
