#pragma once

#include <spdlog/spdlog.h>

#include <memory>

namespace power_deluxe {

extern std::shared_ptr<spdlog::logger> log_tiles;
extern std::shared_ptr<spdlog::logger> log_file;
extern std::shared_ptr<spdlog::logger> log_stream;
extern std::shared_ptr<spdlog::logger> log_game;
extern std::shared_ptr<spdlog::logger> log_pixel_lookup;

void initialize_core_logging();

} // namespace power_deluxe
