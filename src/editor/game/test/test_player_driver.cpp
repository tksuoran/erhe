#include "game/character_input.hpp"
#include "game/character_state.hpp"
#include "game/player_driver.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <cmath>

// Player_driver: the player's controls turned into a Character_input, moves relative to the camera's yaw.

namespace {

using editor::Character_input;
using editor::Character_state;
using editor::Player_controls;
using editor::Player_driver;
using editor::direction_of_yaw;

constexpr float c_dt{1.0f / 240.0f};

void expect_vec3_near(const glm::vec3& actual, const glm::vec3& expected, const float tolerance)
{
    EXPECT_NEAR(actual.x, expected.x, tolerance);
    EXPECT_NEAR(actual.y, expected.y, tolerance);
    EXPECT_NEAR(actual.z, expected.z, tolerance);
}

auto drive(Player_driver& driver, const Player_controls& controls) -> Character_input
{
    driver.set_controls(controls);
    Character_input input{};
    driver.update(Character_state{}, c_dt, input);
    return input;
}

// The yaw difference wrapped to [-pi, pi].
auto yaw_difference(const float a, const float b) -> float
{
    return std::remainder(a - b, glm::two_pi<float>());
}

TEST(Player_driver, moves_relative_to_the_camera_yaw)
{
    constexpr float tolerance = 1.0e-6f;
    for (const float camera_yaw : {0.0f, 0.5f * glm::pi<float>(), -0.7f, 2.5f}) {
        SCOPED_TRACE(camera_yaw);
        const glm::vec3 forward = direction_of_yaw(camera_yaw);
        const glm::vec3 right   = direction_of_yaw(camera_yaw - (0.5f * glm::pi<float>()));
        Player_driver   driver;

        Player_controls controls{};
        controls.camera_yaw   = camera_yaw;
        controls.move_forward = true;
        Character_input input = drive(driver, controls);
        expect_vec3_near(input.move_direction, forward, tolerance);
        ASSERT_TRUE(input.facing_yaw.has_value());
        EXPECT_NEAR(yaw_difference(input.facing_yaw.value(), camera_yaw), 0.0f, tolerance);
        EXPECT_EQ(input.speed_scale, 1.0f);

        controls.move_forward = false;
        controls.move_right   = true;
        input = drive(driver, controls);
        expect_vec3_near(input.move_direction, right, tolerance);
        ASSERT_TRUE(input.facing_yaw.has_value());
        EXPECT_NEAR(yaw_difference(input.facing_yaw.value(), camera_yaw - (0.5f * glm::pi<float>())), 0.0f, tolerance);

        controls.move_right = false;
        controls.move_left  = true;
        input = drive(driver, controls);
        expect_vec3_near(input.move_direction, -right, tolerance);

        controls.move_left     = false;
        controls.move_backward = true;
        input = drive(driver, controls);
        expect_vec3_near(input.move_direction, -forward, tolerance);

        // A diagonal walks at the walk speed, not faster.
        controls.move_backward = false;
        controls.move_forward  = true;
        controls.move_right    = true;
        input = drive(driver, controls);
        expect_vec3_near(input.move_direction, glm::normalize(forward + right), tolerance);

        // Opposite keys cancel, and no move keeps the facing.
        controls.move_right    = false;
        controls.move_backward = true;
        input = drive(driver, controls);
        expect_vec3_near(input.move_direction, glm::vec3{0.0f}, 0.0f);
        EXPECT_FALSE(input.facing_yaw.has_value());
    }
}

TEST(Player_driver, delivers_each_jump_press_as_one_edge)
{
    Player_driver   driver;
    Player_controls controls{};
    controls.move_forward = true;
    controls.jump_pressed = true;
    driver.set_controls(controls);
    EXPECT_FALSE(driver.get_controls().jump_pressed);

    Character_input input{};
    driver.update(Character_state{}, c_dt, input);
    EXPECT_TRUE(input.jump_pressed);
    for (int step = 0; step < 3; ++step) {
        driver.update(Character_state{}, c_dt, input);
        EXPECT_FALSE(input.jump_pressed);
        EXPECT_NE(input.move_direction, glm::vec3{0.0f});
    }

    // A controls change without a press (a move key) leaves a pending press pending, and delivers no second one.
    driver.set_controls(controls);
    controls.jump_pressed = false;
    controls.move_right   = true;
    driver.set_controls(controls);
    driver.update(Character_state{}, c_dt, input);
    EXPECT_TRUE(input.jump_pressed);
    driver.update(Character_state{}, c_dt, input);
    EXPECT_FALSE(input.jump_pressed);
}

} // anonymous namespace
