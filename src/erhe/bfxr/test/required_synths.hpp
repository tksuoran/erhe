#pragma once

#include <string>
#include <vector>

// BFXR_REQUIRED_SYNTHS, for which a skipped test is a failure (doc/erhe/bfxr.md "Parity test")
namespace erhe::bfxr::test {

[[nodiscard]] auto get_required_synths() -> std::vector<std::string>;

// The tests of these synths that did not run, and the names that are no synth; after RUN_ALL_TESTS()
[[nodiscard]] auto find_missing_runs(const std::vector<std::string>& synths) -> std::vector<std::string>;

} // namespace erhe::bfxr::test
