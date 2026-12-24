#include "level/kit_check_text.hpp"

#include <gtest/gtest.h>

#include <cmath>

namespace editor {

TEST(Kit_check_text, a_number_has_a_fixed_count_of_decimals)
{
    EXPECT_EQ(print_check_length(0.2713026f),    "0.271");
    EXPECT_EQ(print_check_length(-0.0004f),      "0.000");
    EXPECT_EQ(print_check_length(-1.5f),         "-1.500");
    EXPECT_EQ(print_check_angle (45.0f),         "45.00");
    EXPECT_EQ(print_check_number(65.0f,      0), "65");
    EXPECT_EQ(print_check_number(0.123456f,  6), "0.123456");
}

TEST(Kit_check_text, a_value_that_fails_never_prints_as_one_that_holds)
{
    EXPECT_EQ(print_short_length(0.7f,     0.8f), "0.700");
    EXPECT_EQ(print_short_length(0.79996f, 0.8f), "0.799");
    EXPECT_EQ(print_short_length(std::nextafter(0.8f, 0.0f), 0.8f), "0.799");
    EXPECT_EQ(print_long_length (0.40001f, 0.4f), "0.401");
    EXPECT_EQ(print_long_length (0.5f,     0.4f), "0.500");
    EXPECT_EQ(print_steep_angle (45.001f, 45.0f), "45.01");
    EXPECT_EQ(print_short_length(-0.0001f, 0.0f), "-0.001");
    EXPECT_EQ(print_failed_check_number(97.0f, Kit_check_failure::greater, 96.0f, 0), "97");
}

} // namespace editor
