#pragma once

#include <spdlog/spdlog.h>

#include <memory>

namespace power_deluxe {

extern std::shared_ptr<spdlog::logger> log_agent;

void initialize_agent_logging();

} // namespace power_deluxe
