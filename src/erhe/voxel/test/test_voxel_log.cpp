#include "erhe_voxel/voxel.hpp"
#include "erhe_voxel/voxel_log.hpp"
#include "erhe_log/log.hpp"

#include <gtest/gtest.h>
#include <openvdb/util/logging.h>

#include <deque>
#include <string>

namespace {

auto tail_log_contains(const std::string& text) -> bool
{
    bool found = false;
    erhe::log::get_tail_store_log().access_entries(
        [&](std::deque<erhe::log::Entry>& entries) {
            for (const erhe::log::Entry& entry : entries) {
                if (
                    (entry.logger == "erhe.voxel.openvdb") &&
                    (entry.message.find(text) != std::string::npos)
                ) {
                    found = true;
                }
            }
        }
    );
    return found;
}

} // anonymous namespace

TEST(Voxel_log, openvdb_warning_reaches_erhe_log)
{
    // Creating a Grid registers the sink and removes the console sink.
    const erhe::voxel::Grid_create_info create_info{};
    const erhe::voxel::Grid grid{create_info};
    EXPECT_EQ(openvdb::logging::findSink(openvdb::logging::ConsoleSink::defaultName()), nullptr);

    // The test has no logging.json, so the category starts at err.
    erhe::voxel::log_openvdb->set_level(spdlog::level::warn);
    const std::string message = "voxel_log_test_marker_warn";
    OPENVDB_LOG_WARN(message);
    EXPECT_TRUE(tail_log_contains(message));
}
