// When a client rejoins by itself after its program was in the background (doc/power_deluxe.md "In the background")
#include "resume_rejoin.hpp"

#include <gtest/gtest.h>

#include <chrono>

namespace power_deluxe {

namespace {

using std::chrono::seconds;

class Resume_rejoin_test : public testing::Test
{
protected:
    void advance(const Program_clock::Duration duration)
    {
        clock.advance(duration);
        clock.begin_frame();
    }

    Program_clock clock{Clock_mode::deterministic};
    Resume_rejoin rejoin{clock};
};

TEST_F(Resume_rejoin_test, a_loss_without_a_pause_stays_with_the_player)
{
    rejoin.on_start();
    rejoin.on_lost();
    advance(seconds{1});
    EXPECT_FALSE(rejoin.take_due());
}

TEST_F(Resume_rejoin_test, rejoins_at_once_and_then_every_two_seconds)
{
    rejoin.on_start();
    rejoin.on_resume();
    rejoin.on_lost();
    EXPECT_TRUE (rejoin.take_due());
    EXPECT_FALSE(rejoin.take_due()); // one attempt for each loss
    rejoin.on_lost();                // it did not get a connection
    advance(seconds{1});
    EXPECT_FALSE(rejoin.take_due());
    advance(seconds{1});
    EXPECT_TRUE (rejoin.take_due());
}

TEST_F(Resume_rejoin_test, a_loss_that_is_noticed_late_counts_until_the_window_ends)
{
    rejoin.on_start();
    rejoin.on_resume();
    advance(seconds{35});
    rejoin.on_lost();
    EXPECT_TRUE(rejoin.take_due());
    advance(seconds{24});
    rejoin.on_lost(); // the next attempt would be after it
    advance(seconds{41});
    EXPECT_FALSE(rejoin.take_due());
}

TEST_F(Resume_rejoin_test, frames_alone_do_not_end_the_window)
{
    rejoin.on_start();
    rejoin.on_resume();
    for (int i = 0; i < 6000; ++i) { // 100 s, which a process without a window has behind it before the host has done anything
        clock.begin_frame();
    }
    rejoin.on_lost();
    EXPECT_TRUE(rejoin.take_due());
    rejoin.on_lost();
    for (int i = 0; i < 100; ++i) {
        clock.begin_frame();
    }
    EXPECT_FALSE(rejoin.take_due());
    for (int i = 0; i < 30; ++i) {
        clock.begin_frame();
    }
    EXPECT_TRUE(rejoin.take_due()); // the delay is over
}

TEST_F(Resume_rejoin_test, the_choice_of_the_player_ends_it)
{
    rejoin.on_start();
    rejoin.on_resume();
    rejoin.on_lost();
    rejoin.stop();
    advance(seconds{1});
    EXPECT_FALSE(rejoin.take_due());
    rejoin.on_lost();
    advance(seconds{1});
    EXPECT_FALSE(rejoin.take_due());
}

TEST_F(Resume_rejoin_test, a_game_that_the_player_has_left_stays_left_after_a_later_return)
{
    rejoin.on_start();
    rejoin.on_lost();
    rejoin.stop();
    rejoin.on_resume();
    rejoin.on_lost();
    advance(seconds{1});
    EXPECT_FALSE(rejoin.take_due());
    rejoin.on_start(); // the player is back in it
    rejoin.on_lost();
    EXPECT_TRUE(rejoin.take_due());
}

} // namespace

} // namespace power_deluxe
