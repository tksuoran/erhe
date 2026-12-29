#pragma once

#include <spdlog/spdlog.h>

#include <memory>

namespace power_deluxe {

extern std::shared_ptr<spdlog::logger> log_session;

// Call once before any session, after initialize_core_logging(); also starts erhe::net
[[nodiscard]] auto initialize_sessions() -> bool;

} // namespace power_deluxe
