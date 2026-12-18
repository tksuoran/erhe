#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace hextiles {

class Agent_settings
{
public:
    std::string           address{"127.0.0.1"};
    int                   port   {0};
    std::string           name;
    std::filesystem::path state_directory; // the Rejoin_store of this agent
};

// The name as one path element: other characters than letters, digits, '-' and '_' become '_', and a name that changed
// gets a hash of the original so that two names do not meet
[[nodiscard]] auto make_path_name(std::string_view name) -> std::string;

// state/hextiles/agents/<path name>
[[nodiscard]] auto make_default_state_directory(std::string_view name) -> std::filesystem::path;

// The log file of the process, logs/agent_<path name>.txt
[[nodiscard]] auto make_log_path(std::string_view name) -> std::filesystem::path;

// From the working directory and the directories above it, then from those of the executable: the first res/hextiles; empty when none
[[nodiscard]] auto find_definitions_directory(const std::filesystem::path& executable) -> std::filesystem::path;

} // namespace hextiles
