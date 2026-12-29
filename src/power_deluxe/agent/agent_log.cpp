#include "agent_log.hpp"

#include "erhe_log/log.hpp"

namespace power_deluxe {

std::shared_ptr<spdlog::logger> log_agent;

void initialize_agent_logging()
{
    log_agent = erhe::log::make_logger("power_deluxe.agent");
}

} // namespace power_deluxe
