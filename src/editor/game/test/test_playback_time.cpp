#include "animation/playback_time.hpp"

#include <gtest/gtest.h>

#include <cstdint>

// doc/editor/editor.md "Scene playback".

namespace {

using editor::Playback_time;
using editor::get_playback_step_ns;
using editor::make_playback_time;
using editor::to_playback_ns;
using editor::wrap_playback_time;

// Catches: a key at the playhead, or a range that ends on the last key, that misses its key by a bit.
TEST(Playback_time, a_key_time_survives_the_playhead)
{
    const Playback_time start = make_playback_time(-1.0f);
    const Playback_time end   = make_playback_time(0.0012345678f);
    for (const float seconds : {0.0f, 0.1f, 0.25f, 1.0f / 60.0f, 1.0f / 3.0f, 1.7f, 59.94f, 3600.1f, -0.7f, 0.0012345678f}) {
        EXPECT_EQ(make_playback_time(seconds).seconds, seconds);
    }
    EXPECT_EQ(to_playback_ns(1.5f), 1'500'000'000);
    // A playhead that plays to an end of the range is on it, and one between the ends has the seconds of its nanoseconds.
    EXPECT_EQ(make_playback_time(end.ns,     start, end), end);
    EXPECT_EQ(make_playback_time(end.ns + 5, start, end), end);
    EXPECT_EQ(make_playback_time(start.ns,   start, end), start);
    EXPECT_EQ(make_playback_time(1'000'000,  start, end).seconds, 0.001f);
    // Two floats of one nanosecond keep their order.
    EXPECT_LT(make_playback_time(0.0012345678f), make_playback_time(0.0012345679f));
}

// Catches: a sum in seconds, whose error grows with the frames played.
TEST(Playback_time, an_hour_of_frames_does_not_drift)
{
    constexpr int64_t frame_ns = 16'666'667;
    int64_t time_ns = 0;
    for (int frame = 0; frame < 216'000; ++frame) {
        time_ns += get_playback_step_ns(frame_ns, 1.0f);
    }
    EXPECT_EQ(time_ns, 216'000 * frame_ns);
    EXPECT_EQ(get_playback_step_ns(frame_ns, -0.5f), -8'333'334);
}

// Catches: a loop that loses the overshoot, skips the last frame, or takes a step per length for a short range.
TEST(Playback_time, a_loop_keeps_the_overshoot)
{
    EXPECT_EQ(wrap_playback_time(15, 10, 20), 15);
    EXPECT_EQ(wrap_playback_time(20, 10, 20), 20);
    EXPECT_EQ(wrap_playback_time(23, 10, 20), 13);
    EXPECT_EQ(wrap_playback_time(43, 10, 20), 13);
    EXPECT_EQ(wrap_playback_time(40, 10, 20), 20);
    EXPECT_EQ(wrap_playback_time( 7, 10, 20), 17);
    EXPECT_EQ(wrap_playback_time( 0, 10, 20), 10);
    EXPECT_EQ(wrap_playback_time(to_playback_ns(1.0e30f), 0, 1), 1);
}

} // anonymous namespace
