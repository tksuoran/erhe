#pragma once

#include <memory>

namespace spdlog { class logger; }

namespace erhe::bfxr {

extern std::shared_ptr<spdlog::logger> log_synth;

void initialize_logging();

} // namespace erhe::bfxr
