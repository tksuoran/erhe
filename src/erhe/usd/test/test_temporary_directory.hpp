#pragma once

#include <filesystem>

namespace erhe_usd_test {

// A temporary directory of this test process alone (doc/testing.md "Suites");
// created on first use, removed by the test environment at exit.
[[nodiscard]] auto process_temporary_directory() -> const std::filesystem::path&;

void remove_process_temporary_directory();

} // namespace erhe_usd_test
