// What the times of the deterministic clock are (doc/power_deluxe.md "Clock")
#include "program_clock.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace power_deluxe::test {

namespace {

using std::chrono::seconds;

}

TEST(Program_clock, is_the_wall_clock_unless_the_variable_says_otherwise)
{
    EXPECT_EQ(make_clock_mode(nullptr), Clock_mode::wall_clock);
    EXPECT_EQ(make_clock_mode("0"),     Clock_mode::wall_clock);
    EXPECT_EQ(make_clock_mode("1"),     Clock_mode::deterministic);
}

TEST(Program_clock, has_the_time_of_the_system_on_the_wall_clock)
{
    Program_clock                   clock{Clock_mode::wall_clock};
    const Program_clock::Time_point before = std::chrono::steady_clock::now();
    clock.begin_frame();
    const Program_clock::Time_point times[] = {clock.get_time(), clock.get_limit_time(), clock.get_arrival_time(), clock.get_time_of_others()};
    const Program_clock::Time_point after  = std::chrono::steady_clock::now();
    for (const Program_clock::Time_point time : times) {
        EXPECT_GE(time, before);
        EXPECT_LE(time, after);
    }
}

TEST(Program_clock, frames_move_only_the_time_of_the_program)
{
    Program_clock                   clock{Clock_mode::deterministic};
    const Program_clock::Time_point time  = clock.get_time();
    const Program_clock::Time_point limit = clock.get_limit_time();
    EXPECT_GT(time, Program_clock::Time_point{});
    for (int i = 0; i < 1000; ++i) {
        clock.begin_frame();
    }
    EXPECT_EQ(clock.get_time() - time, 1000 * Program_clock::frame_duration);
    EXPECT_EQ(clock.get_limit_time(),   limit);
    EXPECT_EQ(clock.get_arrival_time(), limit);
}

TEST(Program_clock, an_advance_moves_both_in_the_next_frame_and_what_arrives_then_was_sent_before)
{
    Program_clock                   clock{Clock_mode::deterministic};
    const Program_clock::Time_point time  = clock.get_time();
    const Program_clock::Time_point limit = clock.get_limit_time();
    clock.advance(seconds{34});
    EXPECT_EQ(clock.get_time(),       time);
    EXPECT_EQ(clock.get_limit_time(), limit);
    clock.begin_frame();
    EXPECT_EQ(clock.get_time() - time,  seconds{34} + Program_clock::frame_duration);
    EXPECT_EQ(clock.get_limit_time(),   limit + seconds{34});
    EXPECT_EQ(clock.get_arrival_time(), limit);
    clock.begin_frame();
    EXPECT_EQ(clock.get_limit_time(),   limit + seconds{34});
    EXPECT_EQ(clock.get_arrival_time(), limit + seconds{34});
}

TEST(Program_clock, the_clock_of_the_limits_wakes_who_waits_for_it_and_goes_on_with_the_system_after_the_frames)
{
    for (const bool ends : {false, true}) { // the frames end, else the time is advanced
        Program_clock                   clock{Clock_mode::deterministic};
        const erhe::time::Clock&        limits   = clock.get_limit_clock();
        const Program_clock::Time_point deadline = limits.now() + std::chrono::milliseconds{1};
        std::mutex                      mutex;
        std::condition_variable         condition;
        std::thread waiting{
            [&limits, &mutex, &condition, deadline]() -> void {
                std::unique_lock<std::mutex> lock{mutex};
                while (limits.now() < deadline) {
                    limits.wait_until(condition, lock, deadline);
                }
            }
        };
        EXPECT_LT(limits.now(), deadline);
        if (ends) {
            clock.end_frames();
        } else {
            clock.advance(std::chrono::milliseconds{1});
            clock.begin_frame();
        }
        waiting.join();
        EXPECT_GE(limits.now(), deadline);
    }
}

} // namespace power_deluxe::test
