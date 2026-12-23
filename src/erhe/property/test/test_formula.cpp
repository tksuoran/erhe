#include "erhe_property/formula.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using erhe::property::Formula;

namespace {

constexpr std::array<std::string_view, 5> c_names{"a", "b", "c", "d", "e"};

[[nodiscard]] auto compile(const std::string_view text) -> std::unique_ptr<Formula>
{
    std::string              error;
    std::unique_ptr<Formula> formula = Formula::compile(text, c_names, error);
    EXPECT_EQ(formula == nullptr, !error.empty()) << text << ": " << error;
    return formula;
}

[[nodiscard]] auto get_error(const std::string_view text) -> std::string
{
    std::string error;
    EXPECT_EQ(Formula::compile(text, c_names, error), nullptr) << text;
    return error;
}

} // anonymous namespace

TEST(Formula, evaluates_over_its_variables)
{
    const std::array<double, 5> values{2.0, 3.0, 5.0, 0.25, 7.0};
    for (const auto& [text, expected] : std::initializer_list<std::pair<const char*, double>>{
        {"a + b * c", 17.0}, {"-(a - b)", 1.0}, {"clamp(a, b, c)", 3.0}, {"max(a, c) / d", 20.0}, {"ceil(c / a)", 3.0}, {"round(-2.5)", -3.0},
        {"select(lt(a, b), c, d)", 5.0}, {"c % a", 1.0}, {"a ^ b", 8.0}, {"e", 7.0}, {"exp(0)", 1.0}, {" 4 ", 4.0}, {"sqrt a + 2", std::sqrt(2.0) + 2.0}
    }) {
        const std::unique_ptr<Formula> formula = compile(text);
        ASSERT_NE(formula, nullptr);
        EXPECT_EQ(formula->evaluate(values), expected) << text;
    }
}

TEST(Formula, tells_the_variables_it_reads)
{
    const std::unique_ptr<Formula> formula = compile("clamp(1e2 * b, sin(2), max(d, exp(1)))");
    ASSERT_NE(formula, nullptr);
    std::string used;
    for (std::size_t i = 0; i < c_names.size(); ++i) {
        used += formula->uses(i) ? c_names[i] : std::string_view{};
    }
    EXPECT_EQ(used, "bd");
}

TEST(Formula, refuses_what_is_not_one_formula)
{
    EXPECT_EQ(get_error("a +"),      "syntax error near position 3");
    EXPECT_EQ(get_error("a + ab"),   "syntax error near position 6");
    EXPECT_EQ(get_error("min(a)"),   "syntax error near position 6");
    EXPECT_EQ(get_error("a, b"),     "more than one formula: a comma at position 2");
    EXPECT_EQ(get_error("a \xc3\x97 b"), "a character that is not ASCII at position 3");
    EXPECT_EQ(get_error(std::string_view{"a\0b", 3}), "a character that is not ASCII at position 2");
    for (const char* const text : {"", "  ", "()", "(a", "a)", "a b", "2 a", "a = b", "sin", "{x}"}) {
        EXPECT_FALSE(get_error(text).empty()) << text;
    }
}

TEST(Formula, gives_what_is_not_finite_to_its_caller)
{
    const std::array<double, 5> values{0.0, 1.0, -1.0, 0.0, 0.0};
    EXPECT_TRUE(std::isnan(compile("a / d")->evaluate(values)));
    EXPECT_TRUE(std::isnan(compile("sqrt(c)")->evaluate(values)));
    EXPECT_TRUE(std::isinf(compile("b / a")->evaluate(values)));
}

TEST(Formula, has_the_bits_of_double_arithmetic)
{
    const std::array<double, 5> values{0.1, 0.2, 0.3, 1.0 / 3.0, 0.0};
    const volatile double product = values[0] * values[1]; // rounded alone: no contraction to a fused operation
    const double          sum     = product + values[2];
    const double          result  = compile("a * b + c")->evaluate(values);
    EXPECT_EQ(std::memcmp(&result, &sum, sizeof(double)), 0);
}

TEST(Formula, formulas_of_one_text_run_on_several_threads)
{
    std::vector<std::thread>  threads;
    std::array<double, 4>     sums{};
    for (std::size_t t = 0; t < sums.size(); ++t) {
        threads.emplace_back([t, &sums]() {
            std::string                    error;
            const std::unique_ptr<Formula> formula = Formula::compile("a * b + sin(c)", c_names, error);
            for (int i = 0; i < 20000; ++i) {
                sums[t] += formula->evaluate(std::array<double, 5>{static_cast<double>(i), static_cast<double>(t), 0.0, 0.0, 0.0});
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (std::size_t t = 0; t < sums.size(); ++t) {
        EXPECT_EQ(sums[t], static_cast<double>(t) * 199990000.0);
    }
}
