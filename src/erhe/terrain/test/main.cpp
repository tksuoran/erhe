#include "erhe_terrain/terrain_log.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include "erhe_verify/verify.hpp"

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    erhe::log::initialize_log_sinks();

    // make_logger() reads the logging config through erhe::file, which logs
    // through erhe::file::log_file: bootstrap that one with a plain logger.
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");

    erhe::terrain::initialize_logging();

    erhe_disable_core_dumps(); // the death tests
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
