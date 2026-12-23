#include "bfxr_log.hpp"

#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>

namespace bfxr {

std::shared_ptr<spdlog::logger> log_audio = std::make_shared<spdlog::logger>("bfxr.audio");

void initialize_logging()
{
    log_audio = erhe::log::make_logger("bfxr.audio");
}

} // namespace bfxr
