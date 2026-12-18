#include "agent_log.hpp"

#include "erhe_log/log.hpp"

namespace hextiles {

std::shared_ptr<spdlog::logger> log_agent;

void initialize_agent_logging()
{
    log_agent = erhe::log::make_logger("hextiles.agent");
}

} // namespace hextiles
