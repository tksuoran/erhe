#include "erhe_frame_pacing/frame_pacing_observer.hpp"
#include "erhe_frame_pacing/frame_time_recorder.hpp"

#include <gtest/gtest.h>

namespace {

using erhe::frame_pacing::Frame_pacing_observer;
using erhe::frame_pacing::Frame_time_recorder;

// The frame rate cap request (behavior doc scenario 9b) reaches the pacer at
// the next tick(), converted with the refresh period the tick passes.
TEST(Frame_pacing_observer, frame_rate_cap_applied_by_tick)
{
    Frame_pacing_observer observer;
    Frame_time_recorder   recorder{8};
    observer.request_frame_rate_cap(30.0);
    EXPECT_EQ(observer.get_frame_rate_cap_vsyncs(), 0) << "no pacer before the refresh period is known";
    observer.tick(recorder, 1.0, 0.0);
    EXPECT_EQ(observer.get_pacer(), nullptr);

    observer.tick(recorder, 1.0, 1.0 / 120.0);
    ASSERT_NE(observer.get_pacer(), nullptr);
    EXPECT_EQ(observer.get_frame_rate_cap_vsyncs(), 4);
    EXPECT_EQ(observer.get_pacer()->get_vsyncs_per_frame(), 4);

    // A refresh period change recreates the pacer; the cap is applied again.
    observer.tick(recorder, 1.1, 1.0 / 60.0);
    EXPECT_EQ(observer.get_frame_rate_cap_vsyncs(), 2);
    EXPECT_EQ(observer.get_pacer()->get_vsyncs_per_frame(), 2);

    observer.request_frame_rate_cap(0.0);
    observer.tick(recorder, 1.2, 1.0 / 60.0);
    EXPECT_EQ(observer.get_frame_rate_cap_vsyncs(), 0);
    EXPECT_EQ(observer.get_pacer()->get_vsyncs_per_frame(), 1) << "the release returns to the cadence before the cap";
}

TEST(Frame_pacing_observer, frame_rate_cap_composes_with_min_vsyncs)
{
    Frame_pacing_observer observer;
    Frame_time_recorder   recorder{8};
    observer.request_min_vsyncs(2);
    observer.request_frame_rate_cap(30.0);
    observer.tick(recorder, 1.0, 1.0 / 120.0);
    EXPECT_EQ(observer.get_pacer()->get_vsyncs_per_frame(), 4);
    observer.request_frame_rate_cap(0.0);
    observer.tick(recorder, 1.1, 1.0 / 120.0);
    EXPECT_EQ(observer.get_pacer()->get_vsyncs_per_frame(), 2) << "N_min stays";
}

} // namespace
