#include "golden.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <limits>

namespace erhe::bfxr::test {

TEST(Js_math, round_halves_up)
{
    EXPECT_EQ(js::round( 2.5), 3.0);
    EXPECT_EQ(js::round(-2.5), -2.0);
    EXPECT_EQ(js::round( 0.49999999999999994), 0.0);
    EXPECT_EQ(js::round( 2.4), 2.0);
    EXPECT_EQ(js::round(-2.6), -3.0);
    EXPECT_TRUE(js::is_nan(js::round(js::nan)));
}

TEST(Js_math, min_and_max_give_nan)
{
    EXPECT_EQ(js::max(1.0, 3.0, 2.0), 3.0);
    EXPECT_EQ(js::min(1.0, 3.0, 2.0, 0.5), 0.5);
    EXPECT_TRUE(js::is_nan(js::max(1.0, js::nan)));
    EXPECT_TRUE(js::is_nan(js::min(js::nan, 1.0, 2.0)));
    EXPECT_TRUE(js::is_nan(js::clamp(js::nan, 0.0, 1.0)));
}

TEST(Js_math, integer_conversions_wrap)
{
    EXPECT_EQ(js::to_int32(3.9), 3);
    EXPECT_EQ(js::to_int32(-3.9), -3);
    EXPECT_EQ(js::to_int32(2147483648.0), std::numeric_limits<std::int32_t>::min());
    EXPECT_EQ(js::to_uint32(-1.0), 4294967295u);
    EXPECT_EQ(js::to_uint32(4294967296.0 + 5.0), 5u);
    EXPECT_EQ(js::to_int32(js::nan), 0);
    EXPECT_EQ(js::imul(-1, 5), -5);
    EXPECT_EQ(js::imul(0x7fffffff, 2), -2);
}

TEST(Js_math, pow_of_one_and_reads_outside)
{
    EXPECT_TRUE(js::is_nan(js::pow(1.0, js::nan)));
    EXPECT_TRUE(js::is_nan(js::pow(-1.0, std::numeric_limits<double>::infinity())));
    EXPECT_EQ(js::pow(js::nan, 0.0), 1.0);

    std::array<float, 2> values{1.0f, 2.0f};
    EXPECT_EQ(js::read(values, 1.0), 2.0);
    EXPECT_TRUE(js::is_nan(js::read(values, 2.0)));
    EXPECT_TRUE(js::is_nan(js::read(values, -1.0)));
    EXPECT_TRUE(js::is_nan(js::read(values, 0.5)));
    js::write(values, 2.0, 5.0);
    js::write(values, 0.0, 5.0);
    EXPECT_EQ(values[0], 5.0f);
}

TEST(Js_json, numbers_print_as_in_javascript)
{
    EXPECT_EQ(js::number_to_string(0.5), "0.5");
    EXPECT_EQ(js::number_to_string(-0.0), "0");
    EXPECT_EQ(js::number_to_string(42731.0), "42731");
    EXPECT_EQ(js::number_to_string(100.0), "100");
    EXPECT_EQ(js::number_to_string(-1234.5678), "-1234.5678");
    EXPECT_EQ(js::number_to_string(0.1 + 0.2), "0.30000000000000004");
    EXPECT_EQ(js::number_to_string(0.000001), "0.000001");
    EXPECT_EQ(js::number_to_string(0.0000001), "1e-7");
    EXPECT_EQ(js::number_to_string(1.5e-9), "1.5e-9");
    EXPECT_EQ(js::number_to_string(1e20), "100000000000000000000");
    EXPECT_EQ(js::number_to_string(1e21), "1e+21");
    EXPECT_EQ(js::number_to_string(1.7976931348623157e308), "1.7976931348623157e+308");
}

TEST(Js_json, to_fixed_matches_javascript)
{
    const nlohmann::ordered_json file = read_json(get_golden_directory() / "files" / "to_fixed.json");
    ASSERT_FALSE(file.at("values").empty());
    for (const nlohmann::ordered_json& entry : file.at("values")) {
        const std::string value  = entry.at("value" ).get<std::string>();
        const int         digits = entry.at("digits").get<int>();
        EXPECT_EQ(js::to_fixed(from_hex_float(value), digits), entry.at("text").get<std::string>()) << value << ", " << digits << " digits";
    }
}

TEST(Js_json, parse_gives_an_error_for_what_it_cannot_take)
{
    const auto nested = [](const std::size_t depth, const std::string& inner) {
        return std::string(depth, '[') + inner + std::string(depth, ']');
    };
    constexpr std::size_t limit = js::max_nesting;
    std::string           error;
    for (const std::string& text : {nested(limit, ""), nested(limit, "1"), nested(limit - 1, "{\"a\":\"[[[[\"}")}) {
        const std::optional<nlohmann::ordered_json> json = js::parse(text, error);
        ASSERT_TRUE(json.has_value()) << error;
        EXPECT_EQ(js::stringify(json.value()), text);
    }
    for (const std::string& text : {nested(limit + 1, ""), nested(limit, "{}"), nested(1000000, "1"), std::string(1000000, '[')}) {
        error.clear();
        EXPECT_FALSE(js::parse(text, error).has_value());
        EXPECT_EQ(error, "JSON nested deeper than 64 levels");
    }
    for (const std::string& text : {
        "", " ", "{", "[", "[1", "[1,]", "[,1]", "[1 2]", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{a:1}", "{1:1}", "{\"a\":1} x", "[1]]",
        "nan", "NaN", "Infinity", "tru", "truex", "+1", "01", "1.", ".5", "-", "1e", "\"", "\"a", "\"a\\", "\"\\\"", "\"\\x\"", "\"\\u12g4\"",
        "\"\\u-123\"", "\"\\ud83", "\"\n\"", "\"\xff\"", "'a'"
    }) {
        error.clear();
        EXPECT_FALSE(js::parse(text, error).has_value()) << text;
        EXPECT_FALSE(error.empty()) << text;
    }
    EXPECT_FALSE(js::parse(std::string_view{"1\0", 2}, error).has_value());
    EXPECT_FALSE(js::parse(std::string_view{"\"\0\"", 3}, error).has_value());
}

TEST(Js_json, parse_reads_as_json_parse)
{
    const auto read = [](const std::string_view text) -> std::string {
        std::string                                 error;
        const std::optional<nlohmann::ordered_json> json = js::parse(text, error);
        return json.has_value() ? js::stringify(json.value()) : error;
    };
    EXPECT_EQ(read(" { \"b\" : [ 1.50 , -2e1,true ,false,null ] ,\t\"a\":{ } , \"c\":[ ]}\r\n"), R"({"b":[1.5,-20,true,false,null],"a":{},"c":[]})");
    EXPECT_EQ(read(R"({"a":1,"b":2,"a":3})"), R"({"a":3,"b":2})");
    EXPECT_EQ(read(R"("\"\\\/\n\u0041\\u0041")"), R"("\"\\/\nA\\u0041")");
    EXPECT_EQ(read("\xef\xbb\xbf[1]"), "[1]");
    EXPECT_EQ(read("1e-999"), "0");
}

TEST(Js_json, a_number_beyond_double_is_infinite)
{
    std::string error;
    const std::string digits(400, '9');
    for (const std::string& text : {std::string{"1e999"}, digits}) {
        const std::optional<nlohmann::ordered_json> json = js::parse("[" + text + ",-" + text + "]", error);
        ASSERT_TRUE(json.has_value()) << error;
        EXPECT_EQ(json->at(0).get<double>(), std::numeric_limits<double>::infinity());
        EXPECT_EQ(json->at(1).get<double>(), -std::numeric_limits<double>::infinity());
    }
}

TEST(Js_json, half_a_surrogate_pair_is_replaced)
{
    const auto read = [](const std::string_view text) -> std::string {
        std::string                                 error;
        const std::optional<nlohmann::ordered_json> json = js::parse(text, error);
        return json.has_value() ? json->get<std::string>() : error;
    };
    const std::string replacement = "\xef\xbf\xbd";
    const std::string emoji       = "\xf0\x9f\x98\x80";
    EXPECT_EQ(read(R"("\ud83d\uDE00")"),       emoji);
    EXPECT_EQ(read(R"("a\ud83d")"),            "a" + replacement);
    EXPECT_EQ(read(R"("\ud83db")"),            replacement + "b");
    EXPECT_EQ(read(R"("\ude00\ud83d")"),       replacement + replacement);
    EXPECT_EQ(read(R"("\ud83d\ud83d\ude00")"), replacement + emoji);
    EXPECT_EQ(read(R"("\ud83d\n\\ud83d")"),    replacement + "\n\\ud83d");
}

TEST(Js_json, stringify_keeps_order_and_escapes)
{
    const nlohmann::ordered_json json = nlohmann::ordered_json::parse(R"({"b":[1.0,null,true],"a":"x\"\n\u00d7","c":{}})");
    EXPECT_EQ(js::stringify(json), "{\"b\":[1,null,true],\"a\":\"x\\\"\\n\xc3\x97\",\"c\":{}}");
}

TEST(Js_json, slice_counts_utf16_units)
{
    EXPECT_EQ(js::slice("abc", 2), "ab");
    EXPECT_EQ(js::slice("a\xc3\x97" "b", 2), "a\xc3\x97");
    // An emoji is two units and is never cut in half
    EXPECT_EQ(js::slice("a\xf0\x9f\x98\x80", 2), "a");
    EXPECT_EQ(js::slice("a\xf0\x9f\x98\x80", 3), "a\xf0\x9f\x98\x80");
}

TEST(Js_json, params_round_trip)
{
    const std::string text = R"({"n":0.25,"t":"x","k":{"start":0.1,"end":1,"curve":"Smooth"},"other":[1,2]})";
    EXPECT_EQ(js::stringify(params_from_json(nlohmann::ordered_json::parse(text))), text);
}

} // namespace erhe::bfxr::test
