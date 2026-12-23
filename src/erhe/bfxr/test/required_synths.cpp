#include "required_synths.hpp"

#include "erhe_bfxr/synth_registry.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace erhe::bfxr::test {

auto get_required_synths() -> std::vector<std::string>
{
    const char* const        environment = std::getenv("BFXR_REQUIRED_SYNTHS");
    std::istringstream       stream{(environment != nullptr) ? environment : ""};
    std::vector<std::string> synths;
    std::string              name;
    while (std::getline(stream, name, ',')) {
        synths.push_back(name);
    }
    return synths;
}

auto find_missing_runs(const std::vector<std::string>& synths) -> std::vector<std::string>
{
    std::vector<std::string>       missing;
    const testing::UnitTest* const unit_test = testing::UnitTest::GetInstance();
    for (const std::string& synth : synths) {
        if (std::ranges::find(get_synth_names(), synth) == get_synth_names().end()) {
            missing.push_back("\"" + synth + "\" is not a synth");
            continue;
        }
        // The tests of a synth are "<suite>.<kind>/<synth>"
        const std::string suffix = "/" + synth;
        for (int i = 0; i < unit_test->total_test_suite_count(); ++i) {
            const testing::TestSuite* const suite = unit_test->GetTestSuite(i);
            for (int j = 0; j < suite->total_test_count(); ++j) {
                const testing::TestInfo* const test = suite->GetTestInfo(j);
                if (!std::string{test->name()}.ends_with(suffix) || test->is_in_another_shard()) {
                    continue;
                }
                if (!test->should_run() || test->result()->Skipped()) {
                    missing.push_back(std::string{suite->name()} + "." + test->name() + (test->should_run() ? " was skipped" : " was filtered out"));
                }
            }
        }
    }
    return missing;
}

} // namespace erhe::bfxr::test
