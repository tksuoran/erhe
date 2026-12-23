#include "parity.hpp"
#include "reference_tool.hpp"
#include "test_log.hpp"

#include "erhe_bfxr/synth_registry.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>
#include <spdlog/spdlog.h>

#include <cmath>
#include <cstdlib>
#include <functional>

namespace erhe::bfxr::test {

namespace {

class Parity_test : public testing::TestWithParam<std::string_view>
{
protected:
    using Check = std::function<std::optional<std::string>(const Golden_case& golden, std::size_t index)>;

    [[nodiscard]] auto get_definition() const -> const Synth_definition&
    {
        return get_definitions().get_synth(GetParam());
    }

    [[nodiscard]] auto is_ported() const -> bool
    {
        return make_synth(GetParam())->is_ported();
    }

    // Reports a failure per case. BFXR_PARITY_CASE picks cases by a part of their id.
    void for_each_case(const std::vector<Golden_case>& cases, const Check& check) const
    {
        constexpr std::size_t max_reported_count = 10;

        const char* const environment = std::getenv("BFXR_PARITY_CASE");
        const std::string filter      = (environment != nullptr) ? environment : "";
        std::size_t       run_count   = 0;
        std::size_t       fail_count  = 0;
        for (std::size_t i = 0; i < cases.size(); ++i) {
            if (cases[i].id.find(filter) == std::string::npos) {
                continue;
            }
            ++run_count;
            const std::optional<std::string> difference = check(cases[i], i);
            if (!difference.has_value()) {
                continue;
            }
            ++fail_count;
            if (fail_count <= max_reported_count) {
                ADD_FAILURE() << GetParam() << "/" << cases[i].id << ": " << difference.value();
            }
        }
        if (fail_count > 0) {
            ADD_FAILURE() << GetParam() << ": " << fail_count << " of " << run_count << " cases failed";
        }
        ASSERT_GT(run_count, 0u) << "no case id has " << filter;
        if (run_count < cases.size()) {
            GTEST_SKIP() << "BFXR_PARITY_CASE: only " << run_count << " of " << cases.size() << " cases ran";
        }
    }
};

[[nodiscard]] auto to_test_name(const testing::TestParamInfo<std::string_view>& info) -> std::string
{
    return std::string{info.param};
}

} // anonymous namespace

TEST_P(Parity_test, parameters)
{
    // Without methods of its own a synth generates with the base classes, which are ported
    if (!is_ported() && !get_definition().methods.empty()) {
        GTEST_SKIP() << GetParam() << " is not ported";
    }
    for_each_case(
        load_golden_cases(get_definition()),
        [this](const Golden_case& golden, std::size_t) {
            return compare_generated(get_definition(), golden, run_steps(get_definition(), golden));
        }
    );
}

TEST_P(Parity_test, fingerprints)
{
    if (!is_ported()) {
        GTEST_SKIP() << GetParam() << " is not ported";
    }
    for_each_case(
        load_golden_cases(get_definition()),
        [this](const Golden_case& golden, std::size_t) -> std::optional<std::string> {
            const Rendered_case rendered = render_case(*run_steps(get_definition(), golden).synth, golden);
            if (rendered.draws != golden.render_draws) {
                return fmt::format("random numbers drawn by render(): JavaScript {}, C++ {}", golden.render_draws, rendered.draws);
            }
            return compare_fingerprint(golden, rendered.samples);
        }
    );
}

TEST_P(Parity_test, buffers)
{
    if (!is_ported()) {
        GTEST_SKIP() << GetParam() << " is not ported";
    }
    if (!has_clone()) {
        GTEST_SKIP() << "ERHE_BFXR2_CLONE is not set";
    }
    const std::vector<Golden_case>      cases   = load_golden_cases(get_definition());
    const std::vector<Reference_buffer> buffers = get_reference_buffers(get_definition().name);
    ASSERT_EQ(buffers.size(), cases.size());
    Sample_statistics statistics;
    for_each_case(
        cases,
        [this, &buffers, &statistics](const Golden_case& golden, const std::size_t i) -> std::optional<std::string> {
            if (buffers[i].name != (get_definition().name + "/" + golden.id)) {
                return "the reference tool gave " + buffers[i].name;
            }
            const std::vector<float> samples = render_case(*run_steps(get_definition(), golden).synth, golden).samples;
            statistics.add(golden.id, buffers[i].samples, samples);
            return compare_samples(buffers[i].samples, samples);
        }
    );
    log_test->info("{}: {}", GetParam(), statistics.describe());
}

INSTANTIATE_TEST_SUITE_P(Synths, Parity_test, testing::ValuesIn(get_synth_names().begin(), get_synth_names().end()), to_test_name);

// The comparisons themselves

TEST(Comparison, a_sample_beyond_the_tolerance_is_found)
{
    const std::vector<float> expected(100, 0.25f);
    std::vector<float>       actual = expected;
    EXPECT_FALSE(compare_samples(expected, actual).has_value());

    actual[40] = 0.250009f;
    EXPECT_FALSE(compare_samples(expected, actual).has_value());

    actual[40] = 0.250012f;
    actual[70] = 0.24f;
    const std::optional<std::string> difference = compare_samples(expected, actual);
    ASSERT_TRUE(difference.has_value());
    EXPECT_NE(difference->find("2 of 100 samples"), std::string::npos) << difference.value();
    EXPECT_NE(difference->find("first at 40"),      std::string::npos) << difference.value();
    EXPECT_NE(difference->find("0.01 at 70"),       std::string::npos) << difference.value();
}

TEST(Comparison, a_length_or_a_nan_is_a_difference)
{
    const std::vector<float> expected(100, 0.25f);
    EXPECT_TRUE(compare_samples(expected, std::vector<float>(99, 0.25f)).has_value());
    EXPECT_TRUE(compare_samples(expected, std::vector<float>{}).has_value());

    std::vector<float> actual = expected;
    actual[3] = static_cast<float>(js::nan);
    EXPECT_TRUE (compare_samples(expected, actual).has_value());
    EXPECT_TRUE (compare_samples(actual, expected).has_value());
    EXPECT_FALSE(compare_samples(actual, actual).has_value());
}

TEST(Comparison, statistics_name_the_largest_difference)
{
    Sample_statistics statistics;
    statistics.add("first",  std::vector<float>(3, 0.25f), std::vector<float>(3, 0.25f));
    statistics.add("second", std::vector<float>{0.5f, 0.5f}, std::vector<float>{0.5f, 0.75f});
    EXPECT_EQ(statistics.describe(), "largest sample difference 0.25 in second; 80.000 % bit-equal, 1 of 5 samples differ");
}

TEST(Comparison, parameters_are_exact_without_a_tolerance)
{
    Params expected;
    expected.set("a", 0.1);
    expected.set("b", Transition{.start = 0.25, .end = 0.5, .curve = "Linear"});
    Params actual = expected;
    EXPECT_FALSE(compare_params(expected, actual, 0.0).has_value());

    actual.set("a", std::nextafter(0.1, 1.0));
    EXPECT_TRUE (compare_params(expected, actual, 0.0).has_value());
    EXPECT_FALSE(compare_params(expected, actual, pow_tolerance).has_value());

    actual.set("a", 0.1 + 1e-9);
    EXPECT_TRUE(compare_params(expected, actual, pow_tolerance).has_value());

    actual = expected;
    actual.set("b", Transition{.start = 0.25, .end = 0.5, .curve = "Smooth"});
    EXPECT_TRUE(compare_params(expected, actual, pow_tolerance).has_value());

    actual = expected;
    actual.set("c", 1.0);
    EXPECT_TRUE(compare_params(expected, actual, pow_tolerance).has_value());
}

} // namespace erhe::bfxr::test
