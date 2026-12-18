#include "session_log.hpp"

#include "erhe_log/log.hpp"
#include "erhe_net/connection.hpp"
#include "erhe_net/net_log.hpp"

namespace hextiles {

std::shared_ptr<spdlog::logger> log_session;

auto initialize_sessions() -> bool
{
    log_session = erhe::log::make_logger("hextiles.session");
    erhe::net::initialize_logging();
    return erhe::net::initialize_net();
}

} // namespace hextiles
