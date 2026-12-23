#include "required_synths.hpp"
#include "test_log.hpp"

#include "erhe_bfxr/bfxr_log.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    // A program that only decodes sets up no logging, and an error line must not need it
    erhe::bfxr::make_synth("Birdr")->set_param("unknown", 0.0, erhe::bfxr::Locks::ignore);

    // make_logger() reads its configuration through erhe::file, which logs
    erhe::log::initialize_log_sinks();
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    erhe::bfxr::initialize_logging();
    erhe::bfxr::test::initialize_test_log();

    testing::InitGoogleTest(&argc, argv);
    const int result = RUN_ALL_TESTS();

    const std::vector<std::string> missing = erhe::bfxr::test::find_missing_runs(erhe::bfxr::test::get_required_synths());
    for (const std::string& text : missing) {
        erhe::bfxr::test::log_test->error("BFXR_REQUIRED_SYNTHS: {}", text);
    }
    return missing.empty() ? result : 1;
}
