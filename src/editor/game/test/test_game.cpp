#include "game/bot_driver.hpp"
#include "game/character_input.hpp"
#include "game/character_settings.hpp"
#include "game/character_state.hpp"
#include "game/game.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <array>
#include <cmath>

// The rules of a round of the collection game (doc/editor/game.md "Rules"), without a scene.

using editor::Bot_driver;
using editor::Bot_path_source;
using editor::Bot_settings;
using editor::Character_input;
using editor::Character_settings;
using editor::Character_state;
using editor::Game;
using editor::Navigation_path_result;
using editor::Retarget_event;
using editor::Round_event;
using editor::Round_event_kind;
using editor::Round_state;
using editor::Round_step_result;

// Catches: a win before the last pickup or never, a pickup counted twice, a count that goes on after the win.
TEST(Game, collecting_every_pickup_wins_and_each_counts_once)
{
    Game game;
    EXPECT_EQ(game.get_state(), Round_state::none);
    EXPECT_FALSE(game.collect_pickup());
    game.start(3, glm::vec3{1.0f, 0.0f, -8.0f}, 0.5f);
    EXPECT_EQ(game.get_state(), Round_state::playing);
    EXPECT_EQ(game.get_pickups_left(), 3u);
    EXPECT_TRUE(game.collect_pickup());
    EXPECT_TRUE(game.collect_pickup());
    EXPECT_EQ(game.get_state(), Round_state::playing);
    EXPECT_EQ(game.get_score(), 2u);
    EXPECT_EQ(game.get_pickups_left(), 1u);
    EXPECT_TRUE(game.collect_pickup());
    EXPECT_EQ(game.get_state(), Round_state::won);
    EXPECT_EQ(game.get_pickups_left(), 0u);
    EXPECT_FALSE(game.collect_pickup());
    EXPECT_EQ(game.get_score(), 3u);
    EXPECT_EQ(game.get_start_position(), glm::vec3(1.0f, 0.0f, -8.0f));
    EXPECT_EQ(game.get_start_yaw(), 0.5f);
}

// Catches: a round without pickups won at its start.
TEST(Game, a_round_without_pickups_is_never_won)
{
    Game game;
    game.start(0, glm::vec3{0.0f}, 0.0f);
    EXPECT_FALSE(game.collect_pickup());
    EXPECT_EQ(game.get_state(), Round_state::playing);
    EXPECT_TRUE(game.catch_player());
}

// Catches: a catch counted outside a playing round (after the win, after the stop), and a stop that leaves the counts
// for the next round.
TEST(Game, a_catch_counts_while_playing_and_a_new_round_starts_clean)
{
    Game game;
    EXPECT_FALSE(game.catch_player());
    game.start(1, glm::vec3{0.0f}, 0.0f);
    EXPECT_TRUE(game.catch_player());
    EXPECT_TRUE(game.catch_player());
    EXPECT_EQ(game.get_caught_count(), 2u);
    EXPECT_TRUE(game.collect_pickup());
    EXPECT_EQ(game.get_state(), Round_state::won);
    EXPECT_FALSE(game.catch_player());
    EXPECT_EQ(game.get_caught_count(), 2u);
    game.stop();
    EXPECT_EQ(game.get_state(), Round_state::none);
    EXPECT_EQ(game.get_score(), 0u);
    EXPECT_EQ(game.get_caught_count(), 0u);
    game.start(2, glm::vec3{0.0f}, 0.0f);
    EXPECT_EQ(game.get_state(), Round_state::playing);
    EXPECT_EQ(game.get_score(), 0u);
    EXPECT_EQ(game.get_pickups_left(), 2u);
    EXPECT_EQ(game.get_caught_count(), 0u);
}

// Catches: a deleted pickup that keeps the round from being won, or one that lowers the score.
TEST(Game, a_dropped_pickup_leaves_the_count)
{
    Game game;
    game.start(2, glm::vec3{0.0f}, 0.0f);
    EXPECT_TRUE(game.collect_pickup());
    game.drop_pickup();
    EXPECT_EQ(game.get_pickup_count(), 1u);
    EXPECT_EQ(game.get_score(), 1u);
    EXPECT_EQ(game.get_state(), Round_state::won);
}

// Catches: a step's outcome that depends on the order Jolt's worker threads report the enters in - the last pickup and
// a touch in one step won or caught by arrival order, a catch counted twice in one step.
TEST(Game, a_steps_outcome_does_not_depend_on_the_order_of_its_enters)
{
    const Round_event pickup{.kind = Round_event_kind::pickup, .pickup = 1};
    const Round_event touch {.kind = Round_event_kind::touch};
    // The last pickup and a touch: the win, and no catch after it.
    for (const std::array<Round_event, 2>& events : {std::array<Round_event, 2>{pickup, touch}, std::array<Round_event, 2>{touch, pickup}}) {
        Game game;
        game.start(2, glm::vec3{0.0f}, 0.0f);
        ASSERT_TRUE(game.collect_pickup());
        Round_step_result result{};
        game.apply_step(events, result);
        EXPECT_EQ(result.collected_count, 1u);
        EXPECT_FALSE(result.caught);
        EXPECT_EQ(game.get_state(), Round_state::won);
        EXPECT_EQ(game.get_caught_count(), 0u);
    }
    // A pickup that is not the last, and two touches: the pickup and one catch.
    for (const std::array<Round_event, 3>& events : {std::array<Round_event, 3>{touch, pickup, touch}, std::array<Round_event, 3>{pickup, touch, touch}}) {
        Game game;
        game.start(2, glm::vec3{0.0f}, 0.0f);
        Round_step_result result{};
        game.apply_step(events, result);
        EXPECT_EQ(result.collected_count, 1u);
        EXPECT_TRUE(result.caught);
        EXPECT_EQ(game.get_state(), Round_state::playing);
        EXPECT_EQ(game.get_caught_count(), 1u);
    }
}

namespace {

// A straight path from the start to the goal.
class Straight_path_source : public Bot_path_source
{
public:
    auto find_path(const glm::vec3& start, const glm::vec3& goal, Navigation_path_result& out_path) -> bool override
    {
        ++plan_count;
        out_path.found    = true;
        out_path.complete = true;
        out_path.corners.clear();
        out_path.corners.push_back(start);
        out_path.corners.push_back(goal);
        out_path.length   = glm::distance(start, goal);
        return true;
    }
    auto get_cell_height() const -> float override
    {
        return 0.1f;
    }
    int plan_count{0};
};

} // anonymous namespace

// Catches, through the function Scene_characters asks: a goal that follows the player within the arrival radius, a
// goal moved for a shift small against the bot's remaining path (a plan per arrival radius the player walks), a stuck
// bot that never retries, and a goal that falls behind a player it should follow.
TEST(Game, a_bot_goal_follows_the_player_by_its_shift_against_the_remaining_path)
{
    const float radius = Character_settings{}.radius;
    EXPECT_TRUE (Game::should_retarget(Retarget_event::bot_stuck, 0.0f, 10.0f, radius));
    for (const Retarget_event event : {Retarget_event::player_moved, Retarget_event::bot_arrived, Retarget_event::bot_no_path}) {
        EXPECT_FALSE(Game::should_retarget(event, radius, 0.0f, radius));
        EXPECT_TRUE (Game::should_retarget(event, std::nextafter(radius, 1.0f), 0.0f, radius));
        EXPECT_FALSE(Game::should_retarget(event, 2.0f, 8.0f, radius));
        EXPECT_TRUE (Game::should_retarget(event, std::nextafter(2.0f, 3.0f), 8.0f, radius));
    }

    // A bot standing at the origin and a player walking straight away from 2 m to 22 m in 1 cm moves.
    Straight_path_source source;
    Bot_driver           driver{source, Character_settings{}, Bot_settings{}};
    Character_state      bot_state{};
    bot_state.steps_since_grounded = 0;
    Character_input      input{};
    const glm::vec3      bot_position{0.0f};
    int                  set_count{0};
    for (int i = 200; i <= 2200; ++i) {
        const glm::vec3 player{0.0f, 0.0f, -0.01f * static_cast<float>(i)};
        if (Game::should_retarget_bot(Retarget_event::player_moved, player, bot_position, &driver)) {
            driver.set_goal(player);
            ++set_count;
            driver.update(bot_state, 1.0f / 240.0f, input); // the plan, at the bot's next step
        }
        const float remaining = driver.get_remaining_length(bot_position);
        EXPECT_LE(glm::distance(player, driver.get_goal().value()), std::max(radius, editor::c_retarget_remaining_fraction * remaining));
    }
    // Each set moves the goal by more than a quarter of its distance: at most 1 + log(22 / 2) / log(1.25) sets, where
    // one per arrival radius would be 67.
    const int bound = 1 + static_cast<int>(std::ceil(std::log(22.0f / 2.0f) / std::log(1.0f + editor::c_retarget_remaining_fraction)));
    EXPECT_GE(set_count, 2);
    EXPECT_LE(set_count, bound);
    EXPECT_EQ(source.plan_count, set_count);
}
