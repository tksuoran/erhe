#include "erhe_bfxr/bfxr_log.hpp"

#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>

namespace erhe::bfxr {

// Has no sinks, and so drops its lines, until initialize_logging()
std::shared_ptr<spdlog::logger> log_synth = std::make_shared<spdlog::logger>("erhe.bfxr.synth");

void initialize_logging()
{
    log_synth = erhe::log::make_logger("erhe.bfxr.synth");
}

} // namespace erhe::bfxr
