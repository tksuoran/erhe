#pragma once

#include <memory>

namespace spdlog { class logger; }

namespace erhe::bfxr {

extern std::shared_ptr<spdlog::logger> log_synth;

// Sends the lines to the sinks of erhe::log. A program that only decodes need not call it.
// Not beside threads that decode: it replaces log_synth.
void initialize_logging();

} // namespace erhe::bfxr
