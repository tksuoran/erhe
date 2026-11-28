#include "erhe_terrain/terrain_log.hpp"
#include "erhe_log/log.hpp"

namespace erhe::terrain {

std::shared_ptr<spdlog::logger> log_terrain;

void initialize_logging()
{
    using namespace erhe::log;
    log_terrain = make_logger("erhe.terrain");
}

}
