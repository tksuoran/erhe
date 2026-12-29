#include "core_log.hpp"
#include "agent_log.hpp"
#include "session_log.hpp"

#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    // make_logger() reads its configuration through erhe::file, which logs
    erhe::log::initialize_log_sinks();
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    power_deluxe::initialize_core_logging();
    power_deluxe::initialize_agent_logging();
    if (!power_deluxe::initialize_sessions()) {
        return 1;
    }

    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
