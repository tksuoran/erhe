#include "erhe_property/formula.hpp"
#include "erhe_utility/seeded_random.hpp"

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

TEST(Formula, a_draw_is_that_of_the_stream_of_its_seed)
{
    const std::unique_ptr<Formula> formula = compile("draw(a, b)");
    ASSERT_NE(formula, nullptr);
    for (const int seed : {0, 1, -7, std::numeric_limits<int>::max(), std::numeric_limits<int>::min()}) {
        erhe::utility::Seeded_random random{seed};
        for (int number = 0; number < 50; ++number) {
            const std::array<double, 5> values{static_cast<double>(seed), static_cast<double>(number)};
            EXPECT_EQ(formula->evaluate(values), static_cast<double>(random.next_unit())) << seed << ", " << number;
        }
    }
    erhe::utility::Seeded_random late{3};
    late.skip(1'000'000'000'000ull);
    EXPECT_EQ(formula->evaluate(std::array{3.0, 1.0e12, 0.0, 0.0, 0.0}), static_cast<double>(late.next_unit()));
    EXPECT_TRUE(formula->uses(0));
    EXPECT_TRUE(formula->uses(1));
    EXPECT_FALSE(formula->uses(2));
    EXPECT_TRUE (formula->has_draw());
    EXPECT_TRUE (compile("1 + max(draw(3, c), 0)")->has_draw());
    EXPECT_FALSE(compile("max(a, b) + sin(c)")->has_draw());
    EXPECT_FALSE(compile("draw(5, 2)")->has_draw());
    EXPECT_EQ(compile("draw(5, 2)")->evaluate(std::array<double, 5>{}), formula->evaluate(std::array{5.0, 2.0, 0.0, 0.0, 0.0}));
}

TEST(Formula, a_whole_draw_is_the_remainder_of_the_bits_of_the_draw)
{
    const std::unique_ptr<Formula> formula = compile("draw_int(a, b, c)");
    ASSERT_NE(formula, nullptr);
    EXPECT_TRUE(formula->has_draw());
    for (const uint32_t count : {1u, 2u, 3u, 7u, 1000001u, 4294967295u}) {
        erhe::utility::Seeded_random random{-7};
        for (int k = 0; k < 20; ++k) {
            const double expected = static_cast<double>(random.next_u32() % count);
            EXPECT_EQ(formula->evaluate(std::array{-7.0, static_cast<double>(k), static_cast<double>(count), 0.0, 0.0}), expected) << k << " of " << count;
        }
    }
    for (const double count : {0.0, -2.0, 2.5, 4294967296.0, std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_TRUE(std::isnan(formula->evaluate(std::array{1.0, 0.0, count, 0.0, 0.0}))) << count;
        EXPECT_NE(formula->get_problem().find("the count is a whole number from 1"), std::string::npos) << formula->get_problem();
    }
    EXPECT_TRUE(std::isnan(formula->evaluate(std::array{1.0, -1.0, 2.0, 0.0, 0.0})));
    EXPECT_NE(formula->get_problem().find("a draw takes a whole number"), std::string::npos);
    static_cast<void>(formula->evaluate(std::array{1.0, 0.0, 2.0, 0.0, 0.0}));
    EXPECT_EQ(formula->get_problem(), "");
    EXPECT_TRUE(Formula::has_name("draw_int"));
}

TEST(Formula, a_named_stream_has_draws_of_its_own)
{
    const std::unique_ptr<Formula> unit  = compile("stream_draw('rock, (cells)', a, b)");
    const std::unique_ptr<Formula> whole = compile("a + stream_draw_int ( 'x', b, c, 5) - stream_draw_int('rock, (cells)', b, c, 7)");
    ASSERT_NE(unit, nullptr);
    ASSERT_NE(whole, nullptr);
    EXPECT_TRUE(unit->has_draw());
    erhe::utility::Seeded_random units {9, erhe::utility::Seeded_random::get_stream("rock, (cells)")};
    erhe::utility::Seeded_random wholes{9, erhe::utility::Seeded_random::get_stream("rock, (cells)")};
    erhe::utility::Seeded_random other {9, erhe::utility::Seeded_random::get_stream("x")};
    for (int k = 0; k < 20; ++k) {
        const double number = static_cast<double>(k);
        EXPECT_EQ(unit->evaluate(std::array{9.0, number, 0.0, 0.0, 0.0}), static_cast<double>(units.next_unit()));
        EXPECT_EQ(whole->evaluate(std::array{1.0, 9.0, number, 0.0, 0.0}), 1.0 + static_cast<double>(other.next_u32() % 5u) - static_cast<double>(wholes.next_u32() % 7u));
    }
    EXPECT_TRUE(std::isnan(unit->evaluate(std::array{9.0, -1.0, 0.0, 0.0, 0.0})));
    EXPECT_NE(unit->get_problem().find("a draw takes a whole number"), std::string::npos);
    EXPECT_TRUE(Formula::has_name("stream_draw"));
    EXPECT_TRUE(Formula::has_name("stream_draw_int"));
    for (const char* const text : {"stream_draw(1, a, b)", "stream_draw('', a, b)", "stream_draw('x, a, b)", "stream_draw", "draw('x', b)", "'x'", "stream_draw('x', a)", "stream_draw('x', 'y', b)", "stream_draw('x', a, b"}) {
        EXPECT_EQ(compile(text), nullptr) << text;
    }
}

TEST(Formula, a_draw_that_is_none_gives_no_number_and_says_why)
{
    const std::unique_ptr<Formula> hidden = compile("lt(draw(a, b), 2)"); // a comparison with a NaN is 0
    ASSERT_NE(hidden, nullptr);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const auto& [seed, number] : std::initializer_list<std::pair<double, double>>{{1.0, -1.0}, {1.0, 0.5}, {0.5, 1.0}, {3.0e9, 1.0}, {1.0, 1.0e17}, {nan, 1.0}, {1.0, nan}}) {
        EXPECT_TRUE(std::isnan(hidden->evaluate(std::array{seed, number, 0.0, 0.0, 0.0}))) << seed << ", " << number;
        EXPECT_NE(hidden->get_problem().find("a draw takes a whole number"), std::string::npos);
        EXPECT_EQ(hidden->evaluate(std::array{1.0, 1.0, 0.0, 0.0, 0.0}), 1.0);
        EXPECT_EQ(hidden->get_problem(), "");
    }
    EXPECT_EQ(get_error("a + draw(1, -1)"), "draw(1, -1): a draw takes a whole number as its seed and a whole number from 0 as its number");
    EXPECT_NE(get_error("draw(1)"), "");
}
