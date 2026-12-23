#include "test_log.hpp"

#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>

namespace erhe::bfxr::test {

std::shared_ptr<spdlog::logger> log_test;

void initialize_test_log()
{
    log_test = erhe::log::make_logger("erhe.bfxr.test");
    log_test->set_level(spdlog::level::info);
}

} // namespace erhe::bfxr::test
