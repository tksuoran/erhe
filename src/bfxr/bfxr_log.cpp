#include "bfxr_log.hpp"

#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>

namespace bfxr {

std::shared_ptr<spdlog::logger> log_audio   = std::make_shared<spdlog::logger>("bfxr.audio");
std::shared_ptr<spdlog::logger> log_files   = std::make_shared<spdlog::logger>("bfxr.files");
std::shared_ptr<spdlog::logger> log_startup = std::make_shared<spdlog::logger>("bfxr.startup");

void initialize_logging()
{
    log_audio   = erhe::log::make_logger("bfxr.audio");
    log_files   = erhe::log::make_logger("bfxr.files");
    log_startup = erhe::log::make_logger("bfxr.startup");
}

} // namespace bfxr
