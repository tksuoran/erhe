// When a program that draws on demand draws (doc/power_deluxe.md "Drawing on demand")
#include "frame_demand.hpp"
#include "map_animation.hpp"
#include "view_settings_store.hpp"

#include <gtest/gtest.h>

#include <optional>

namespace power_deluxe {

namespace {

constexpr double update_s = 1.0 / 30.0;

// Updates from the time for the seconds; each due frame is drawn and tells nothing to come
[[nodiscard]] auto count_frames(Frame_demand& demand, double& time_s, const double seconds) -> int
{
    int          count = 0;
    const double end_s = time_s + seconds;
    for (; time_s < end_s; time_s += update_s) {
        demand.set_time(time_s);
        if (demand.is_due()) {
            ++count;
            demand.on_drawn({});
        }
    }
    return count;
}

TEST(Frame_demand, draws_after_the_start_and_then_rests)
{
    Frame_demand demand;
    double       time_s = 100.0;
    demand.set_time(time_s);
    EXPECT_TRUE(demand.is_due());
    EXPECT_NEAR(count_frames(demand, time_s, 1.0), Frame_demand::rest_s / update_s, 1.0);
    EXPECT_EQ(count_frames(demand, time_s, 60.0), 0);
    EXPECT_EQ(demand.get_wait(1.0), 1.0);
}

TEST(Frame_demand, a_request_is_due_at_once)
{
    Frame_demand demand;
    double       time_s = 10.0;
    EXPECT_GT(count_frames(demand, time_s, 5.0), 0);
    EXPECT_EQ(count_frames(demand, time_s, 5.0), 0);
    demand.request();
    EXPECT_TRUE(demand.is_due());
    EXPECT_EQ(demand.get_wait(1.0), 0.0);
}

TEST(Frame_demand, an_event_that_ends_a_long_wait_gets_all_of_its_frames)
{
    Frame_demand demand;
    double       time_s = 10.0;
    static_cast<void>(count_frames(demand, time_s, 5.0));
    demand.request();  // at the time of the last update
    time_s += 1.0;     // the wait
    EXPECT_NEAR(count_frames(demand, time_s, 5.0), Frame_demand::rest_s / update_s, 1.0);
}

TEST(Frame_demand, waits_for_a_change_by_itself_and_draws_it_once)
{
    Frame_demand demand;
    demand.set_time(5.0);
    demand.on_drawn({});
    demand.set_time(10.0);
    demand.on_drawn(0.7);
    EXPECT_FALSE(demand.is_due());
    EXPECT_NEAR(demand.get_wait(1.0), 0.7, 1.0e-9);
    EXPECT_DOUBLE_EQ(demand.get_wait(update_s), update_s);
    demand.set_time(10.71);
    EXPECT_TRUE(demand.is_due());
    demand.on_drawn({});
    EXPECT_FALSE(demand.is_due());
}

TEST(Frame_demand, a_frame_that_was_not_shown_stays_due)
{
    Frame_demand demand;
    demand.set_time(5.0);
    demand.on_drawn({});
    demand.set_time(10.0);
    demand.on_drawn(0.1);
    demand.set_time(10.2);
    EXPECT_TRUE(demand.is_due());
    demand.set_time(12.0); // no on_drawn() in between
    EXPECT_TRUE(demand.is_due());
}

// Frames in ten seconds, each at the time that the one before it has told
[[nodiscard]] auto count_opacity_frames(const Selection_style style) -> int
{
    Map_animation animation;
    View_settings settings;
    settings.selection = style;
    animation.set_settings(settings);
    animation.set_time(0.0);
    animation.select(static_cast<unit_id_t>(1));
    int    count  = 0;
    double time_s = 0.0;
    while (time_s < 10.0) {
        animation.set_time(time_s);
        const float  before = animation.get_selection_opacity();
        const double wait_s = animation.get_time_to_opacity_change();
        EXPECT_GT(wait_s, 0.0);
        animation.set_time(time_s + (0.9 * wait_s));
        if (wait_s > Map_animation::frame_time_s) {
            EXPECT_EQ(animation.get_selection_opacity(), before) << "at " << time_s;
        }
        time_s += wait_s + 0.0001;
        ++count;
    }
    return count;
}

TEST(Frame_demand, the_selected_unit_needs_few_frames)
{
    EXPECT_NEAR(count_opacity_frames(Selection_style::blink), 30, 2); // 1.5 times on and off in a second
    EXPECT_NEAR(count_opacity_frames(Selection_style::pulse), 100, 12); // 0.3 s of each second at 30 frames a second
}

} // namespace

} // namespace power_deluxe
