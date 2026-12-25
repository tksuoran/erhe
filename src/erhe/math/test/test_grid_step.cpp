#include "erhe_math/grid_step.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <initializer_list>

namespace {

using erhe::math::get_grid_step;
using erhe::math::get_nice_step;

TEST(Grid_step, a_nice_step_is_one_two_or_five_times_a_power_of_ten)
{
    EXPECT_FLOAT_EQ(get_nice_step(1.2f),   1.0f);
    EXPECT_FLOAT_EQ(get_nice_step(23.0f),  20.0f);
    EXPECT_FLOAT_EQ(get_nice_step(0.004f), 0.005f);
    EXPECT_FLOAT_EQ(get_nice_step(80.0f),  100.0f);
    EXPECT_FLOAT_EQ(get_nice_step(0.0f),   1.0f);
    EXPECT_FLOAT_EQ(get_nice_step(NAN),    1.0f);
}

// Catches: a step below the float resolution at the view, whose loop never ends.
TEST(Grid_step, the_lines_of_a_narrow_view_far_from_zero_are_few_and_end)
{
    constexpr float pixels  = 1800.0f;
    constexpr float spacing = 40.0f;
    for (const float center : {0.0f, 300.0f, 2048.0f, -40000.0f, 1.0e6f, -1.0e9f}) {
        for (const float half_size : {0.0001f, 0.001f, 0.1f, 10.0f, 10000.0f}) {
            const float minimum = center - half_size;
            const float maximum = center + half_size;
            const float step    = get_grid_step(minimum, maximum, pixels, spacing);
            int         count   = 0;
            for (float x = std::ceil(minimum / step) * step; (x <= maximum) && (count < 1000); x += step) {
                ++count;
            }
            EXPECT_LE(count, 100) << "center " << center << " half size " << half_size;
        }
    }
}

TEST(Grid_step, the_lines_are_about_as_far_apart_as_asked)
{
    // 200 units on 1000 pixels: 40 pixels are 8 units
    EXPECT_FLOAT_EQ(get_grid_step(100.0f, 300.0f, 1000.0f, 40.0f), 10.0f);
}

} // anonymous namespace
