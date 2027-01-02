#include "transform/amount_scale.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace editor;

namespace {

[[nodiscard]] auto at(const float x) -> glm::vec2 { return glm::vec2{x, 77.0f}; }

[[nodiscard]] auto make_amount(const float end, const float value = 0.0f) -> Amount_scale
{
    return Amount_scale{Amount_scale_parameters{.pointer = at(300.0f), .value = value, .end = end, .greatest = end, .length = 500.0f}};
}

} // anonymous namespace

TEST(Amount_scale, starts_at_its_value_to_the_bit)
{
    for (const float value : {0.0f, 0.123456789f, 0.5f, 2.5f}) {
        const Amount_scale scale = make_amount(1.0f, value);
        EXPECT_EQ(scale.get_value(at(300.0f)), value);
        EXPECT_EQ(scale.get_value(glm::vec2{300.0f, -500.0f}), value); // only the axis counts
        EXPECT_NEAR(scale.get_place(value), 300.0f, 1e-3f);
    }
    EXPECT_FALSE(Amount_scale{}.is_active());
}

TEST(Amount_scale, amount_has_more_room_near_zero)
{
    const Amount_scale scale = make_amount(1.0f);
    EXPECT_EQ(scale.get_value(at(800.0f)), 1.0f);
    EXPECT_NEAR(scale.get_value(at(350.0f)), 0.01f, 1e-4f); // a tenth of the way is a hundredth
    EXPECT_EQ(scale.get_value(at(301.0f)), 0.0f);
    EXPECT_EQ(scale.get_value(at(200.0f)), 0.0f); // nothing below 0
    EXPECT_GT(scale.get_value(at(900.0f)), 1.0f); // goes on past the end
}

TEST(Amount_scale, grows_with_every_pixel_or_stays)
{
    for (const float end : {0.0137f, 1.0f, 333.0f}) {
        const Amount_scale scale = make_amount(end);
        float last = 0.0f;
        for (int x = 300; x <= 900; ++x) {
            const float value = scale.get_value(at(static_cast<float>(x)));
            EXPECT_GE(value, last) << "end " << end << " at " << x;
            if (x > 320) {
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
    for (int x = 310; x <= 800; ++x) {
        const double value = scale.get_value(at(static_cast<float>(x)));
        EXPECT_NEAR(value * 1.0e4, std::round(value * 1.0e4), 1e-2);
    }
}

TEST(Amount_scale, signed_and_reversed)
{
    const Amount_scale scale{Amount_scale_parameters{.pointer = at(300.0f), .end = 2.0f, .least = -2.0f, .greatest = 2.0f, .length = 200.0f, .direction = -1.0f}};
    EXPECT_EQ(scale.get_value(at(100.0f)),  2.0f);
    EXPECT_EQ(scale.get_value(at(500.0f)), -2.0f);
    EXPECT_EQ(scale.get_value(at(400.0f)), -scale.get_value(at(200.0f)));
}

TEST(Amount_scale, fraction_is_even)
{
    const Amount_scale scale{Amount_scale_parameters{
        .axis = Amount_scale_axis::vertical, .kind = Amount_scale_kind::fraction, .pointer = {10.0f, 300.0f}, .least = -1.0f, .length = 200.0f
    }};
    EXPECT_NEAR(scale.get_value({0.0f, 350.0f}),  0.25f, 5e-3f);
    EXPECT_NEAR(scale.get_value({0.0f, 100.0f}), -1.0f,  1e-6f);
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

TEST(Amount_scale, room)
{
    EXPECT_EQ(get_amount_scale_room(300.0f, 1200.0f).direction, 1.0f);
    EXPECT_EQ(get_amount_scale_room(300.0f, 1200.0f).length, 480.0f);
    EXPECT_EQ(get_amount_scale_room(1100.0f, 1200.0f).direction, -1.0f); // no room to the right
    EXPECT_LT(get_signed_amount_scale_room(200.0f, 1200.0f).length, 200.0f);
}
