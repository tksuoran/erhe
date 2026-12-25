#pragma once

#include "erhe_file/damaged_file.hpp"

#include <spdlog/spdlog.h>

#include <memory>
#include <string_view>

namespace erhe::file {

extern std::shared_ptr<spdlog::logger> log_file;

void initialize_logging();

// The same, after the log levels of the program were read from its configuration file
void initialize_logging(std::string_view configuration_path, Damaged_file_copy damaged_file_copy = Damaged_file_copy::make);

}
