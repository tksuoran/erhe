// When a client rejoins by itself after its program was in the background (doc/hextiles.md "In the background")
#include "resume_rejoin.hpp"

#include <gtest/gtest.h>

namespace hextiles {

namespace {

TEST(Resume_rejoin, a_loss_without_a_pause_stays_with_the_player)
{
    Resume_rejoin rejoin;
    rejoin.on_start();
    rejoin.on_lost(1000.0);
    EXPECT_FALSE(rejoin.take_due(1001.0));
}

TEST(Resume_rejoin, rejoins_at_once_and_then_every_two_seconds)
{
    Resume_rejoin rejoin;
    rejoin.on_start();
    rejoin.on_resume(1000.0);
    rejoin.on_lost(1000.0);
    EXPECT_TRUE (rejoin.take_due(1000.0));
    EXPECT_FALSE(rejoin.take_due(1000.0)); // one attempt for each loss
    rejoin.on_lost(1000.1);                // it did not get a connection
    EXPECT_FALSE(rejoin.take_due(1001.0));
    EXPECT_TRUE (rejoin.take_due(1002.1));
}

TEST(Resume_rejoin, a_loss_that_is_noticed_late_counts_until_the_window_ends)
{
    Resume_rejoin rejoin;
    rejoin.on_start();
    rejoin.on_resume(1000.0);
    rejoin.on_lost(1035.0);
    EXPECT_TRUE(rejoin.take_due(1035.0));
    rejoin.on_lost(1059.0); // the next attempt would be after it
    EXPECT_FALSE(rejoin.take_due(1100.0));
}

TEST(Resume_rejoin, the_choice_of_the_player_ends_it)
{
    Resume_rejoin rejoin;
    rejoin.on_start();
    rejoin.on_resume(1000.0);
    rejoin.on_lost(1000.0);
    rejoin.stop();
    EXPECT_FALSE(rejoin.take_due(1001.0));
    rejoin.on_lost(1002.0);
    EXPECT_FALSE(rejoin.take_due(1003.0));
}

TEST(Resume_rejoin, a_game_that_the_player_has_left_stays_left_after_a_later_return)
{
    Resume_rejoin rejoin;
    rejoin.on_start();
    rejoin.on_lost(1000.0);
    rejoin.stop();
    rejoin.on_resume(2000.0);
    rejoin.on_lost(2000.0);
    EXPECT_FALSE(rejoin.take_due(2001.0));
    rejoin.on_start(); // the player is back in it
    rejoin.on_lost(2010.0);
    EXPECT_TRUE(rejoin.take_due(2010.0));
}

} // namespace

} // namespace hextiles
