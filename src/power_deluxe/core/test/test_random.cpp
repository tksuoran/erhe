#include "random.hpp"

#include <gtest/gtest.h>

#include <array>

using power_deluxe::Random;

TEST(Random, reference_values)
{
    // The published test vector of SplitMix64
    Random random{1234567};
    EXPECT_EQ(random.next(), 6457827717110365317ull);
    EXPECT_EQ(random.next(), 3203168211198807973ull);
    EXPECT_EQ(random.next(), 9817491932198370423ull);
}

TEST(Random, uniform_is_the_same_on_every_platform)
{
    Random random{1};
    std::array<int, 8> values{};
    for (int& value : values) {
        value = random.uniform(100);
    }
    const std::array<int, 8> expected{56, 74, 97, 44, 44, 76, 87, 52};
    EXPECT_EQ(values, expected);
}

TEST(Random, uniform_covers_the_range)
{
    Random             random{42};
    std::array<int, 6> histogram{};
    for (int i = 0; i < 6000; ++i) {
        const int value = random.uniform(6);
        ASSERT_GE(value, 0);
        ASSERT_LT(value, 6);
        ++histogram[value];
    }
    for (const int count : histogram) {
        EXPECT_GT(count, 850);
        EXPECT_LT(count, 1150);
    }
    EXPECT_EQ(random.uniform(1), 0);
}
