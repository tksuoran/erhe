#include "animation/frame_time.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <string>

// doc/editor/editor.md "Frames".

namespace {

using editor::format_frame;
using editor::get_frame_range;
using editor::get_frame_time;
using editor::get_nearest_frame;
using editor::is_on_frame;
using editor::snap_to_frame;

// Catches: frames that drift when stepped, which moves a key one frame off after a few thousand steps.
TEST(Frame_time, frame_time_is_computed_from_the_frame_number)
{
    for (const float rate : {24.0f, 30.0f, 60.0f, 23.976f, 29.97f}) {
        for (const int64_t frame : {int64_t{0}, int64_t{1}, int64_t{7}, int64_t{1000}, int64_t{86400}}) {
            const float time = get_frame_time(frame, rate);
            EXPECT_EQ(get_nearest_frame(time, rate), frame) << "rate " << rate << " frame " << frame;
            EXPECT_TRUE(is_on_frame(time, rate)) << "rate " << rate << " frame " << frame;
        }
    }
    EXPECT_FLOAT_EQ(get_frame_time(30, 30.0f), 1.0f);
}

TEST(Frame_time, range_includes_both_round_tripped_endpoints)
{
    for (const float rate : {30.0f, 23.976f}) {
        const float start_time = get_frame_time(128, rate);
        const float end_time   = get_frame_time(145, rate);
        const editor::Frame_range range = get_frame_range(start_time, end_time, rate);
        EXPECT_EQ(range.first, 128);
        EXPECT_EQ(range.last, 145);
        EXPECT_EQ(get_frame_range(0.0f, get_frame_time(126, rate), rate).last, 126);

        const editor::Frame_range inside = get_frame_range(std::nextafter(start_time, end_time), std::nextafter(end_time, start_time), rate);
        EXPECT_EQ(inside.first, 129);
        EXPECT_EQ(inside.last, 144);
    }
}

TEST(Frame_time, stepping_never_drifts)
{
    const float rate = 23.976f;
    for (int64_t frame = 0; frame < 20000; ++frame) {
        const float time = get_frame_time(frame, rate);
        ASSERT_EQ(get_nearest_frame(time, rate), frame);
        ASSERT_TRUE(is_on_frame(time, rate));
        ASSERT_EQ(snap_to_frame(time, rate), time);
    }
}

// Catches: a time between two frames shown as a frame without a mark.
TEST(Frame_time, a_time_between_frames_is_off_frame)
{
    EXPECT_FALSE(is_on_frame(0.5f / 30.0f, 30.0f));
    EXPECT_FALSE(is_on_frame(1.0f / 30.0f + 0.001f, 30.0f));
    EXPECT_TRUE (is_on_frame(0.0f, 30.0f));
    EXPECT_EQ   (get_nearest_frame(0.49f / 30.0f, 30.0f), 0);
    EXPECT_EQ   (get_nearest_frame(0.51f / 30.0f, 30.0f), 1);
}

TEST(Frame_time, snap_rounds_to_the_nearest_frame)
{
    EXPECT_FLOAT_EQ(snap_to_frame(0.04f, 30.0f), 1.0f / 30.0f);
    EXPECT_FLOAT_EQ(snap_to_frame(0.0f,  30.0f), 0.0f);
    EXPECT_FLOAT_EQ(snap_to_frame(-0.04f, 30.0f), -1.0f / 30.0f);
}

TEST(Frame_time, text_marks_a_time_off_frame)
{
    std::array<char, 32> buffer{};
    format_frame(buffer, 1.0f, 30.0f);
    EXPECT_EQ(std::string{buffer.data()}, "f 30");
    format_frame(buffer, 1.0f + 0.2f / 30.0f, 30.0f);
    EXPECT_EQ(std::string{buffer.data()}, "f ~30");
    std::array<char, 4> tiny{};
    format_frame(tiny, 1.0f, 30.0f);
    EXPECT_EQ(std::string{tiny.data()}, "f 3"); // cut to fit, still terminated
}

} // namespace
