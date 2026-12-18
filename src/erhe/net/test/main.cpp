#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"
#include "erhe_net/connection.hpp"
#include "erhe_net/net_log.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    // make_logger() reads its configuration through erhe::file, which logs
    erhe::log::initialize_log_sinks();
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    erhe::net::initialize_logging();
    if (!erhe::net::initialize_net()) {
        return 1;
    }

    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
