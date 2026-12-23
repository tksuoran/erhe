#pragma once

#include <memory>

namespace spdlog { class logger; }

namespace bfxr {

extern std::shared_ptr<spdlog::logger> log_audio;
extern std::shared_ptr<spdlog::logger> log_files;
extern std::shared_ptr<spdlog::logger> log_startup;

// Sends the lines to the sinks of erhe::log; they are dropped until then
void initialize_logging();

} // namespace bfxr
