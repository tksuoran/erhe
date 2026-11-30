#include "game/character_input.hpp"
#include "game/character_state.hpp"
#include "game/scripted_driver.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

// Scripted_driver: the input set from outside, with the jump request delivered as one edge.

namespace {

using editor::Character_input;
using editor::Character_state;
using editor::Scripted_driver;

constexpr float c_dt{1.0f / 240.0f};

TEST(Scripted_driver, holds_the_input_and_delivers_one_jump_edge)
{
    Scripted_driver       driver;
    const Character_state state{};
    Character_input       input{};

    driver.update(state, c_dt, input);
    EXPECT_EQ(input.move_direction, glm::vec3{0.0f});
    EXPECT_FALSE(input.jump_pressed);

    Character_input request{};
    request.move_direction = glm::vec3{0.0f, 0.0f, -1.0f};
    request.facing_yaw     = 0.5f;
    request.speed_scale    = 1.5f;
    request.jump_pressed   = true;
    driver.set_input(request);
    EXPECT_FALSE(driver.get_input().jump_pressed);

    driver.update(state, c_dt, input);
    EXPECT_EQ(input.move_direction, request.move_direction);
    ASSERT_TRUE(input.facing_yaw.has_value());
    EXPECT_EQ(input.facing_yaw.value(), 0.5f);
    EXPECT_EQ(input.speed_scale, 1.5f);
    EXPECT_TRUE(input.jump_pressed);

    // The next steps keep the move and deliver no second jump.
    for (int step = 0; step < 3; ++step) {
        driver.update(state, c_dt, input);
        EXPECT_EQ(input.move_direction, request.move_direction);
        EXPECT_FALSE(input.jump_pressed);
    }

    // A set without a jump leaves a pending one pending.
    driver.set_input(request);
    Character_input walk = request;
    walk.jump_pressed = false;
    driver.set_input(walk);
    driver.update(state, c_dt, input);
    EXPECT_TRUE(input.jump_pressed);
    driver.update(state, c_dt, input);
    EXPECT_FALSE(input.jump_pressed);
}

} // anonymous namespace
