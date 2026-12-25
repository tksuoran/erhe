#include "json_read.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <string>

namespace {

[[nodiscard]] auto make_nested(const std::size_t depth) -> std::string
{
    return std::string(depth, '[') + std::string(depth, ']');
}

TEST(Json_read, a_text_is_read_to_the_depth_limit)
{
    EXPECT_FALSE(editor::parse_json(make_nested(editor::c_max_json_file_depth)).is_discarded());
    EXPECT_TRUE (editor::parse_json(make_nested(editor::c_max_json_file_depth + 1)).is_discarded());
    EXPECT_TRUE (editor::parse_json("{\"a\":").is_discarded());
    EXPECT_TRUE (editor::parse_json("").is_discarded());

    // Side by side is not nested, and brackets of a string are text
    std::string wide = "[";
    for (int i = 0; i < 1000; ++i) {
        wide += "[{}],";
    }
    wide += "\"" + std::string(1000, '[') + "\\\"" + std::string(1000, '{') + "\"]";
    const nlohmann::json value = editor::parse_json(wide);
    ASSERT_TRUE(value.is_array());
    EXPECT_EQ(value.size(), 1001u);
    EXPECT_EQ(value.back().get<std::string>().size(), 2001u);
}

TEST(Json_read, a_value_of_another_type_gives_the_fallback)
{
    const nlohmann::json object = editor::parse_json(R"({"text":"a","flag":true,"number":2.5,"integer":7,"below":-1,"above":18446744073709551615,"null":null})");
    EXPECT_EQ(editor::get_json_string(object, "text"), "a");
    EXPECT_EQ(editor::get_json_string(object, "integer", "b"), "b");
    EXPECT_EQ(editor::get_json_string(object, "missing", "b"), "b");
    EXPECT_TRUE(editor::get_json_bool(object, "flag", false));
    EXPECT_TRUE(editor::get_json_bool(object, "text", true));
    EXPECT_EQ(editor::get_json_number(object, "number", 1.0), 2.5);
    EXPECT_EQ(editor::get_json_number(object, "integer", 1.0), 7.0);
    EXPECT_EQ(editor::get_json_number(object, "null", 1.0), 1.0);
    EXPECT_EQ(editor::find_json_integer(object, "integer", 0, 7), 7);
    EXPECT_FALSE(editor::find_json_integer(object, "integer", 0, 6).has_value());
    EXPECT_FALSE(editor::find_json_integer(object, "below",   0, 6).has_value());
    EXPECT_FALSE(editor::find_json_integer(object, "number",  0, 6).has_value());
    EXPECT_FALSE(editor::find_json_integer(object, "above", 0, std::numeric_limits<std::int64_t>::max()).has_value());
    EXPECT_EQ(editor::get_json_string(editor::parse_json("[1]"), "text", "b"), "b"); // no object
}

} // namespace
