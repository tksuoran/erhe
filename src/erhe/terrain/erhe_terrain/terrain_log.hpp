#pragma once

#include <spdlog/spdlog.h>

#include <memory>

namespace erhe::terrain {

extern std::shared_ptr<spdlog::logger> log_terrain;

void initialize_logging();

}
