#pragma once

#include <memory>

namespace spdlog { class logger; }

namespace erhe::bfxr::test {

extern std::shared_ptr<spdlog::logger> log_test; // to the console, every level

void initialize_test_log();

} // namespace erhe::bfxr::test
