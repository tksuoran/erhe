#include "animation/time_axis.hpp"

#include "erhe_math/grid_step.hpp"

#include <gtest/gtest.h>

#include <cmath>

// doc/editor/editor.md "Animation window and playback".

namespace {

using editor::Button_state;
using editor::Time_axis;

[[nodiscard]] auto make_axis(const float time_min, const float time_max) -> Time_axis
{
    Time_axis axis;
    axis.set_screen_x(100.0f, 400.0f);
    axis.set_range(time_min, time_max);
    return axis;
}

// Catches: the two mappings that disagree, which moves a key away from the pointer that dragged it.
TEST(Time_axis, time_to_pixel_and_back)
{
    const Time_axis axis = make_axis(2.0f, 6.0f);
    EXPECT_FLOAT_EQ(axis.time_to_x(2.0f), 100.0f);
    EXPECT_FLOAT_EQ(axis.time_to_x(6.0f), 500.0f);
    EXPECT_FLOAT_EQ(axis.time_to_x(4.0f), 300.0f);
    EXPECT_FLOAT_EQ(axis.x_to_time(300.0f), 4.0f);
    for (const float time : {-3.0f, 2.0f, 2.5f, 5.99f, 9.0f}) {
        EXPECT_NEAR(axis.x_to_time(axis.time_to_x(time)), time, 1.0e-4f);
    }
    EXPECT_FLOAT_EQ(axis.get_time_per_pixel(), 0.01f);
}

// Catches: a zoom that slides the time under the cursor.
TEST(Time_axis, zoom_keeps_the_time_under_the_cursor)
{
    Time_axis axis = make_axis(0.0f, 10.0f);
    const float x      = 180.0f;
    const float before = axis.x_to_time(x);
    axis.zoom_around_x(x, 0.5f);
    EXPECT_NEAR(axis.x_to_time(x), before, 1.0e-5f);
    EXPECT_NEAR(axis.get_time_max() - axis.get_time_min(), 5.0f, 1.0e-5f);
    axis.zoom_around_x(x, 4.0f);
    EXPECT_NEAR(axis.x_to_time(x), before, 1.0e-4f);
    EXPECT_NEAR(axis.get_time_max() - axis.get_time_min(), 20.0f, 1.0e-4f);
}

// Catches: a pan in the wrong direction or by the wrong scale.
TEST(Time_axis, pan_moves_the_range_with_the_pointer)
{
    Time_axis axis = make_axis(0.0f, 4.0f);
    const float time_under_pointer = axis.x_to_time(250.0f);
    axis.pan_pixels(50.0f);
    EXPECT_NEAR(axis.x_to_time(300.0f), time_under_pointer, 1.0e-5f);
    EXPECT_NEAR(axis.get_time_min(), -0.5f, 1.0e-5f);
}

// Catches: a framed range with no margin, or an empty one that divides by zero.
TEST(Time_axis, frame_range_adds_a_margin)
{
    Time_axis axis = make_axis(0.0f, 1.0f);
    axis.frame_range(1.0f, 3.0f);
    EXPECT_NEAR(axis.get_time_min(), 0.9f, 1.0e-6f);
    EXPECT_NEAR(axis.get_time_max(), 3.1f, 1.0e-6f);

    axis.frame_range(2.0f, 2.0f); // a single time
    EXPECT_FLOAT_EQ(axis.get_time_min(), 1.5f);
    EXPECT_FLOAT_EQ(axis.get_time_max(), 2.5f);
    EXPECT_GT(axis.get_time_per_pixel(), 0.0f);

    axis.frame_range(1.0f, 0.0f); // none
    EXPECT_FLOAT_EQ(axis.get_time_min(), 0.0f);
    EXPECT_FLOAT_EQ(axis.get_time_max(), 1.0f);
}

// Catches: a zoom so deep that the tick loop cannot advance, and one that cannot be left.
TEST(Time_axis, zoom_stops_at_its_limits)
{
    Time_axis axis = make_axis(99.0f, 101.0f);
    for (int i = 0; i < 1000; ++i) {
        axis.zoom_around_x(300.0f, 0.9f);
    }
    const float step = axis.get_tick_step();
    EXPECT_GT(axis.get_time_max(), axis.get_time_min());
    EXPECT_GT(axis.get_time_max() + step, axis.get_time_max());
    const float deepest = axis.get_time_max() - axis.get_time_min();
    axis.zoom_around_x(300.0f, 1.5f);
    EXPECT_GT(axis.get_time_max() - axis.get_time_min(), deepest);
    for (int i = 0; i < 1000; ++i) {
        axis.zoom_around_x(300.0f, 1.5f);
    }
    EXPECT_LE(axis.get_time_max() - axis.get_time_min(), 1.0e6f);
}

// Catches: ticks that crowd together or thin out when the view is zoomed.
TEST(Time_axis, tick_steps_follow_the_zoom)
{
    EXPECT_FLOAT_EQ(make_axis(0.0f, 5.0f).get_tick_step(), 1.0f);   // 80 px = 1.0
    EXPECT_FLOAT_EQ(make_axis(0.0f, 10.0f).get_tick_step(), 2.0f);  // 80 px = 2.0
    EXPECT_FLOAT_EQ(make_axis(0.0f, 20.0f).get_tick_step(), 5.0f);  // 80 px = 4.0
    EXPECT_FLOAT_EQ(make_axis(0.0f, 40.0f).get_tick_step(), 10.0f); // 80 px = 8.0
    EXPECT_NEAR(make_axis(0.0f, 0.5f).get_tick_step(), 0.1f, 1.0e-6f);
    EXPECT_FLOAT_EQ(erhe::math::get_nice_step(0.0f), 1.0f);
    EXPECT_FLOAT_EQ(erhe::math::get_nice_step(0.3f), 0.2f);
}

TEST(Time_axis, ticks_advance_across_adjacent_float_times)
{
    for (const float start : {10000.0f, -10000.0f}) {
        Time_axis axis = make_axis(start, std::nextafter(start, start + 1.0f));
        axis.set_screen_x(0.0f, 1000.0f);
        const float step = axis.get_tick_step();
        ASSERT_GT(step, 0.0f);
        EXPECT_GT(axis.get_time_min() + step, axis.get_time_min());
        EXPECT_GT(axis.get_time_max() + step, axis.get_time_max());
    }
}

// Catches: a scrub that goes on after the button is released.
TEST(Time_axis, scrub_returns_the_time_while_the_button_is_down)
{
    Time_axis axis = make_axis(0.0f, 4.0f);
    EXPECT_FALSE(axis.scrub(Button_state::up, 300.0f).has_value());
    EXPECT_FALSE(axis.is_scrubbing());
    const std::optional<float> time = axis.scrub(Button_state::down, 300.0f);
    ASSERT_TRUE(time.has_value());
    EXPECT_FLOAT_EQ(time.value(), 2.0f);
    EXPECT_TRUE(axis.is_scrubbing());
    EXPECT_FALSE(axis.scrub(Button_state::up, 300.0f).has_value());
    EXPECT_FALSE(axis.is_scrubbing());
}

} // namespace
