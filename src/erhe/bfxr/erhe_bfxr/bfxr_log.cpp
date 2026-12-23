#include "erhe_bfxr/bfxr_log.hpp"

#include "erhe_log/log.hpp"

namespace erhe::bfxr {

std::shared_ptr<spdlog::logger> log_synth;

void initialize_logging()
{
    log_synth = erhe::log::make_logger("erhe.bfxr.synth");
}

} // namespace erhe::bfxr
