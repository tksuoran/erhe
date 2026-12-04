#pragma once

#include <spdlog/spdlog.h>

#include <memory>

namespace erhe::voxel {

extern std::shared_ptr<spdlog::logger> log_openvdb;

// Creates the loggers; run after erhe::log::initialize_log_sinks() and before the first Grid.
void initialize_logging();

} // namespace erhe::voxel
