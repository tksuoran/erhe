#include "transform/amount_scale.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace editor;

namespace {

[[nodiscard]] auto make_amount(const float end) -> Amount_scale
{
    return Amount_scale{Amount_scale_parameters{.end = end, .greatest = end, .length = 500.0f}};
}

} // anonymous namespace

TEST(Amount_scale, amount_has_more_room_near_zero)
{
    const Amount_scale scale = make_amount(1.0f);
    EXPECT_EQ(scale.get_value(0.0f), 0.0f);
    EXPECT_EQ(scale.get_value(500.0f), 1.0f);
    EXPECT_NEAR(scale.get_value(50.0f), 0.01f, 1e-4f); // a tenth of the way is a hundredth
}

TEST(Amount_scale, ends_at_its_ends)
{
    const Amount_scale scale = make_amount(0.37f);
    EXPECT_EQ(scale.get_value(-200.0f), 0.0f);
    EXPECT_EQ(scale.get_value( 900.0f), 0.37f);
    EXPECT_EQ(scale.get_place(-1.0f),   0.0f);
    EXPECT_EQ(scale.get_place( 1.0f), 500.0f);
}

TEST(Amount_scale, grows_with_every_pixel_or_stays)
{
    for (const float end : {0.0137f, 1.0f, 333.0f}) {
        const Amount_scale scale = make_amount(end);
        float last = 0.0f;
        for (int x = 0; x <= 500; ++x) {
            const float value = scale.get_value(static_cast<float>(x));
            EXPECT_GE(value, last) << "end " << end << " at " << x;
            if (x > 20) {
                EXPECT_GT(value, last) << "end " << end << " at " << x;
                EXPECT_NEAR(scale.get_place(value), static_cast<float>(x), 1.0f); // the rounding is within a pixel
            }
            last = value;
        }
    }
}

TEST(Amount_scale, values_are_short_decimals)
{
    const Amount_scale scale = make_amount(1.0f);
    for (int x = 10; x <= 500; ++x) {
        const double value = scale.get_value(static_cast<float>(x));
        EXPECT_NEAR(value * 1.0e4, std::round(value * 1.0e4), 1e-2);
    }
}

TEST(Amount_scale, signed_and_reversed)
{
    const Amount_scale scale{Amount_scale_parameters{.end = 2.0f, .least = -2.0f, .greatest = 2.0f, .length = 400.0f, .direction = -1.0f}};
    EXPECT_EQ(scale.get_value(  0.0f),  2.0f);
    EXPECT_EQ(scale.get_value(400.0f), -2.0f);
    EXPECT_EQ(scale.get_value(300.0f), -scale.get_value(100.0f));
    EXPECT_NEAR(scale.get_place(0.0f), 200.0f, 1e-3f);
}

TEST(Amount_scale, fraction_is_even)
{
    const Amount_scale scale{Amount_scale_parameters{.kind = Amount_scale_kind::fraction, .least = -1.0f, .length = 400.0f}};
    EXPECT_NEAR(scale.get_value(250.0f),  0.25f, 5e-3f);
    EXPECT_NEAR(scale.get_value(  0.0f), -1.0f,  1e-6f);
}

TEST(Amount_scale, ticks)
{
    std::vector<Amount_tick> ticks;
    make_amount(0.37f).get_ticks(ticks);
    const auto has = [&ticks](const float value, const bool is_major) {
        return std::ranges::any_of(ticks, [&](const Amount_tick& tick) { return (tick.value == value) && (tick.is_major == is_major); });
    };
    EXPECT_TRUE(has(0.0f, true) && has(0.01f, true) && has(0.2f, true) && has(0.3f, false));
    EXPECT_TRUE(std::ranges::none_of(ticks, [](const Amount_tick& tick) { return (tick.value > 0.37f) || (tick.value < 0.0f); }));
}
