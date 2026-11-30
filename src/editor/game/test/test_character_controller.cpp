#include "game/character_controller.hpp"
#include "game/character_input.hpp"
#include "game/character_settings.hpp"
#include "game/character_state.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

// Character_controller on the build's backend character: the behaviours of doc/plans/simple_game.md R1 at the editor's fixed step.

namespace {

using editor::Character_controller;
using editor::Character_input;
using editor::Character_settings;
using editor::Character_state;
using erhe::physics::Character_ground_state;
using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;
using erhe::physics::Motion_mode;

constexpr float     dt      {1.0f / 240.0f};
constexpr float     g       {9.81f};
constexpr glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};

[[nodiscard]] auto horizontal_speed(const Character_state& state) -> float
{
    return glm::length(glm::vec2{state.velocity.x, state.velocity.z});
}

[[nodiscard]] auto move_input(const glm::vec3 direction, const float speed_scale = 1.0f) -> Character_input
{
    Character_input input;
    input.move_direction = direction;
    input.speed_scale    = speed_scale;
    return input;
}

[[nodiscard]] auto jump_input(const glm::vec3 direction = glm::vec3{0.0f}) -> Character_input
{
    Character_input input = move_input(direction);
    input.jump_pressed = true;
    return input;
}

class Game_scene
{
public:
    explicit Game_scene(const float step_dt = dt)
        : m_world{IWorld::create_unique()}
        , m_dt   {step_dt}
    {
        m_world->set_gravity(glm::vec3{0.0f, -g, 0.0f});
    }

    ~Game_scene()
    {
        m_controllers.clear();
        for (const std::shared_ptr<IRigid_body>& body : m_bodies) {
            m_world->remove_rigid_body(body.get());
        }
        m_bodies.clear();
        m_world.reset();
    }

    auto add_body(
        const std::shared_ptr<ICollision_shape>& shape,
        const glm::vec3                          position,
        const glm::quat                          orientation = identity,
        const Motion_mode                        motion_mode = Motion_mode::e_static,
        const glm::vec3                          linear_velocity = glm::vec3{0.0f}
    ) -> IRigid_body*
    {
        IRigid_body_create_info create_info;
        create_info.collision_shape = shape;
        create_info.motion_mode     = motion_mode;
        create_info.position        = position;
        create_info.orientation     = orientation;
        create_info.debug_label     = "test body";
        if (motion_mode == Motion_mode::e_dynamic) {
            create_info.mass = 5.0f;
        }
        create_info.linear_velocity = linear_velocity;
        const std::shared_ptr<IRigid_body> body = m_world->create_rigid_body_shared(create_info);
        m_world->add_rigid_body(body.get());
        m_bodies.push_back(body);
        return body.get();
    }

    // Static, the given top face height and x range, 8 m deep along z.
    auto add_block(const float min_x, const float max_x, const float top, const float bottom = -1.0f) -> IRigid_body*
    {
        const glm::vec3 half_extents{0.5f * (max_x - min_x), 0.5f * (top - bottom), 4.0f};
        return add_body(ICollision_shape::create_box_shape_shared(half_extents), glm::vec3{min_x + half_extents.x, bottom + half_extents.y, 0.0f});
    }

    // A static box floor with its top face at y = 0.
    auto add_floor(const float half_size = 50.0f) -> IRigid_body*
    {
        return add_body(ICollision_shape::create_box_shape_shared(glm::vec3{half_size, 0.5f, half_size}), glm::vec3{0.0f, -0.5f, 0.0f});
    }

    // A ramp rising along +x from (start_x, 0, 0), angle in radians, its top face 2 * half_length long.
    auto add_ramp(const float start_x, const float angle, const float half_length = 8.0f) -> IRigid_body*
    {
        const glm::quat orientation = glm::angleAxis(angle, glm::vec3{0.0f, 0.0f, 1.0f});
        const glm::vec3 along       = orientation * glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec3 normal      = orientation * glm::vec3{0.0f, 1.0f, 0.0f};
        const glm::vec3 center      = glm::vec3{start_x, 0.0f, 0.0f} + (half_length * along) - (0.5f * normal);
        return add_body(ICollision_shape::create_box_shape_shared(glm::vec3{half_length, 0.5f, 4.0f}), center, orientation);
    }

    auto add_controller(const glm::vec3 position, const float yaw = 0.0f, const Character_settings& settings = Character_settings{}) -> Character_controller&
    {
        m_controllers.push_back(std::make_unique<Character_controller>(*m_world, settings, position, yaw));
        return *m_controllers.back();
    }

    void step(Character_controller& controller, const Character_input& input)
    {
        controller.update_fixed_step(input, m_dt);
        m_world->update_fixed_step(m_dt);
    }

    void run(Character_controller& controller, const Character_input& input, const int step_count)
    {
        for (int i = 0; i < step_count; ++i) {
            step(controller, input);
        }
    }

    std::unique_ptr<IWorld>                            m_world;
    float                                              m_dt;
    std::vector<std::shared_ptr<IRigid_body>>          m_bodies;
    std::vector<std::unique_ptr<Character_controller>> m_controllers;
};

// Steps until the character stands on walkable ground; the step count, or -1.
auto run_until_grounded(Game_scene& scene, Character_controller& controller, const Character_input& input, const int max_step_count) -> int
{
    for (int i = 0; i < max_step_count; ++i) {
        scene.step(controller, input);
        if (controller.get_state().is_grounded()) {
            return i + 1;
        }
    }
    return -1;
}

} // anonymous namespace

TEST(Character_controller, accelerates_to_walk_speed_and_brakes_to_rest)
{
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    ASSERT_TRUE(controller.get_state().is_grounded());

    // 4 m/s at 20 m/s^2 takes 0.2 s, 48 steps.
    const glm::vec3 forward{1.0f, 0.0f, 0.0f};
    scene.run(controller, move_input(forward), 24);
    EXPECT_NEAR(horizontal_speed(controller.get_state()), 2.0f, 0.1f);
    scene.run(controller, move_input(forward), 36);
    EXPECT_NEAR(horizontal_speed(controller.get_state()), 4.0f, 0.02f);
    EXPECT_TRUE(controller.get_state().is_grounded());

    // 4 m/s at 30 m/s^2 takes 0.133 s, 32 steps.
    scene.run(controller, Character_input{}, 16);
    EXPECT_NEAR(horizontal_speed(controller.get_state()), 2.0f, 0.1f);
    scene.run(controller, Character_input{}, 20);
    EXPECT_LT(horizontal_speed(controller.get_state()), 0.01f);
}

TEST(Character_controller, speed_scale_scales_the_walk_speed_up_to_its_maximum)
{
    const std::array<float, 4> scales  {0.5f, 1.0f, 2.0f, 5.0f};
    const std::array<float, 4> expected{2.0f, 4.0f, 8.0f, 8.0f};
    for (std::size_t i = 0; i < scales.size(); ++i) {
        Game_scene scene;
        scene.add_floor();
        Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
        scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}, scales[i]), 120);
        EXPECT_NEAR(horizontal_speed(controller.get_state()), expected[i], 0.02f) << "speed scale " << scales[i];
    }
}

TEST(Character_controller, move_direction_longer_than_one_is_clamped)
{
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{3.0f, 7.0f, 4.0f}), 120);
    EXPECT_NEAR(horizontal_speed(controller.get_state()), 4.0f, 0.02f);
    EXPECT_NEAR(controller.get_state().velocity.x / controller.get_state().velocity.z, 0.75f, 0.01f);
}

TEST(Character_controller, walks_up_a_ramp_under_the_limit_keeping_its_speed)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(30.0f));
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 480);

    const Character_state& state = controller.get_state();
    EXPECT_GT(state.position.x, 6.0f);
    EXPECT_NEAR(state.position.y, (state.position.x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.1f);
    EXPECT_TRUE(state.is_grounded());
    EXPECT_NEAR(glm::length(state.velocity), 4.0f, 0.01f);
}

TEST(Character_controller, walks_down_a_ramp_at_the_walk_speed)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(30.0f));
    const float start_x = 14.0f;
    Character_controller& controller = scene.add_controller(glm::vec3{start_x, (start_x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.0f});
    scene.run(controller, move_input(glm::vec3{-1.0f, 0.0f, 0.0f}), 240);

    const Character_state& state = controller.get_state();
    EXPECT_TRUE(state.is_grounded());
    EXPECT_GT(state.position.x, 6.0f);
    EXPECT_NEAR(glm::length(state.velocity), 4.0f, 0.01f);
    EXPECT_NEAR(state.velocity.y / state.velocity.x, glm::tan(glm::radians(30.0f)), 1.0e-3f);
}

TEST(Character_controller, does_not_walk_up_a_ramp_over_the_limit)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(60.0f));
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 480);

    const Character_state& state = controller.get_state();
    EXPECT_LT(state.position.x, 2.0f);
    EXPECT_LT(state.position.y, 0.05f);
}

TEST(Character_controller, slides_down_steep_ground)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(60.0f));
    Character_controller& controller = scene.add_controller(glm::vec3{3.0f, 2.0f, 0.0f});

    bool was_on_steep_ground = false;
    for (int i = 0; i < 480; ++i) {
        scene.step(controller, Character_input{});
        if (controller.get_state().ground_state == Character_ground_state::on_steep_ground) {
            was_on_steep_ground = true;
        }
    }
    const Character_state& state = controller.get_state();
    EXPECT_TRUE(was_on_steep_ground);
    EXPECT_TRUE(state.is_grounded());
    EXPECT_LT(state.position.x, 2.0f);
    EXPECT_NEAR(state.position.y, 0.0f, 0.05f);
}

TEST(Character_controller, does_not_slide_standing_on_a_ramp_under_the_limit)
{
    Game_scene scene;
    scene.add_floor();
    IRigid_body* ramp = scene.add_ramp(2.0f, glm::radians(30.0f));
    const float  start_x = 6.0f;
    Character_controller& controller = scene.add_controller(glm::vec3{start_x, (start_x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.0f});
    // Placing the feet on the slope leaves the round bottom 0.04 m into it; the first step pushes it out.
    scene.run(controller, Character_input{}, 10);
    const glm::vec3 settled_position = controller.get_state().position;
    EXPECT_NEAR(settled_position.x, start_x, 0.03f);
    scene.run(controller, Character_input{}, 240);

    const Character_state& state = controller.get_state();
    EXPECT_TRUE(state.is_grounded());
    EXPECT_EQ(state.position, settled_position);
    EXPECT_EQ(state.ground_body, ramp);
    EXPECT_NEAR(state.ground_normal.x, -0.5f, 1.0e-3f);
    EXPECT_NEAR(state.ground_normal.y, glm::cos(glm::radians(30.0f)), 1.0e-3f);
    EXPECT_NEAR(state.ground_normal.z, 0.0f, 1.0e-3f);
}

TEST(Character_controller, steps_up_a_ledge)
{
    Game_scene scene;
    IRigid_body* floor = scene.add_floor();
    IRigid_body* ledge = scene.add_block(2.0f, 6.0f, 0.3f);
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    EXPECT_EQ(controller.get_state().ground_body, floor);

    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 240);
    const Character_state& state = controller.get_state();
    EXPECT_GT(state.position.x, 2.5f);
    EXPECT_NEAR(state.position.y, 0.3f, 0.05f);
    EXPECT_TRUE(state.is_grounded());
    EXPECT_EQ(state.ground_body, ledge);
    EXPECT_NEAR(state.ground_normal.y, 1.0f, 1.0e-3f);
}

TEST(Character_controller, stays_grounded_walking_down_a_ramp)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(30.0f));
    const float start_x = 14.0f;
    Character_controller& controller = scene.add_controller(glm::vec3{start_x, (start_x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.0f});
    ASSERT_TRUE(controller.get_state().is_grounded());

    int airborne_step_count = 0;
    for (int i = 0; i < 960; ++i) {
        scene.step(controller, move_input(glm::vec3{-1.0f, 0.0f, 0.0f}));
        if (controller.get_state().is_airborne()) {
            ++airborne_step_count;
        }
    }
    EXPECT_EQ(airborne_step_count, 0);
    EXPECT_LT(controller.get_state().position.x, 2.0f);
    EXPECT_NEAR(controller.get_state().position.y, 0.0f, 0.05f);
}

TEST(Character_controller, stays_grounded_walking_down_stairs)
{
    Game_scene scene;
    scene.add_floor();
    // Six steps of 0.2 m down along +x, each 0.5 m deep; the floor from x = 3.
    for (int i = 0; i < 6; ++i) {
        scene.add_block(-5.0f, 0.5f * static_cast<float>(i + 1), 1.2f - (0.2f * static_cast<float>(i)));
    }
    Character_controller& controller = scene.add_controller(glm::vec3{-1.0f, 1.2f, 0.0f});
    ASSERT_TRUE(controller.get_state().is_grounded());

    int airborne_step_count = 0;
    for (int i = 0; i < 480; ++i) {
        scene.step(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}));
        if (controller.get_state().is_airborne()) {
            ++airborne_step_count;
        }
    }
    EXPECT_EQ(airborne_step_count, 0);
    EXPECT_GT(controller.get_state().position.x, 4.0f);
    EXPECT_NEAR(controller.get_state().position.y, 0.0f, 0.05f);
}

TEST(Character_controller, falls_off_an_edge_with_gravity_and_lands)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_block(-5.0f, 2.0f, 3.0f);
    Character_controller& controller = scene.add_controller(glm::vec3{1.0f, 3.0f, 0.0f});
    ASSERT_TRUE(controller.get_state().is_grounded());

    const Character_input forward = move_input(glm::vec3{1.0f, 0.0f, 0.0f});
    int step_count = 0;
    while (controller.get_state().steps_since_grounded < 10) {
        scene.step(controller, forward);
        ASSERT_LT(++step_count, 1000);
    }
    const float velocity_10 = controller.get_state().velocity.y;
    scene.run(controller, forward, 30);
    ASSERT_TRUE(controller.get_state().is_airborne());
    const float velocity_40 = controller.get_state().velocity.y;
    EXPECT_NEAR((velocity_40 - velocity_10) / (30.0f * dt), -g, 0.01f * g);

    ASSERT_GT(run_until_grounded(scene, controller, forward, 1000), 0);
    scene.step(controller, forward);
    const Character_state& state = controller.get_state();
    EXPECT_TRUE(state.is_grounded());
    EXPECT_NEAR(state.position.y, 0.0f, 0.05f);
    EXPECT_NEAR(state.velocity.y, 0.0f, 0.05f);
}

// The apex of one jump from level ground, pressing jump again at second_press_step (none when negative).
auto jump_apex(const float step_dt, const int second_press_step = -1) -> float
{
    Game_scene scene{step_dt};
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    const float start_y = controller.get_state().position.y;

    scene.step(controller, jump_input());
    float top_y = start_y;
    const int step_count = static_cast<int>(2.0f / step_dt);
    for (int i = 0; i < step_count; ++i) {
        scene.step(controller, (i == second_press_step) ? jump_input() : Character_input{});
        top_y = std::max(top_y, controller.get_state().position.y);
    }
    EXPECT_TRUE(controller.get_state().is_grounded());
    return top_y - start_y;
}

TEST(Character_controller, jump_reaches_the_jump_height_at_any_step_length)
{
    EXPECT_NEAR(jump_apex(1.0f / 240.0f), 1.0f, 0.005f);
    EXPECT_NEAR(jump_apex(1.0f /  60.0f), 1.0f, 0.005f);
    EXPECT_NEAR(jump_apex(1.0f /  30.0f), 1.0f, 0.005f);
}

TEST(Character_controller, jump_pressed_again_in_the_air_does_not_jump)
{
    const float single_apex = jump_apex(dt);
    // Within the coyote window counted from the jump step, and near the apex.
    EXPECT_EQ(jump_apex(dt, 5),   single_apex);
    EXPECT_EQ(jump_apex(dt, 100), single_apex);
}

TEST(Character_controller, jump_request_is_one_jump_per_press)
{
    // A buffer longer than the jump, so the landing falls inside it.
    Character_settings settings;
    settings.jump_buffer_time = 2.0f;
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f}, 0.0f, settings);
    scene.run(controller, Character_input{}, 10);
    scene.step(controller, jump_input());
    ASSERT_TRUE(controller.get_state().is_airborne());
    const int airborne_steps = run_until_grounded(scene, controller, Character_input{}, 1000);
    ASSERT_GT(airborne_steps, 0);
    ASSERT_LT(static_cast<float>(airborne_steps) * dt, settings.jump_buffer_time - 0.5f);

    // Landed with no new press: stays on the ground.
    for (int i = 0; i < 120; ++i) {
        scene.step(controller, Character_input{});
        EXPECT_TRUE(controller.get_state().is_grounded());
    }
}

TEST(Character_controller, coyote_time_allows_a_late_jump)
{
    // coyote_time 0.1 s is 24 steps at 240 Hz.
    const auto jumps_after = [](const int airborne_steps) -> bool {
        Game_scene scene;
        scene.add_block(-5.0f, 2.0f, 0.0f);
        Character_controller& controller = scene.add_controller(glm::vec3{1.0f, 0.0f, 0.0f});
        const Character_input forward = move_input(glm::vec3{1.0f, 0.0f, 0.0f});
        int step_count = 0;
        while (controller.get_state().steps_since_grounded < airborne_steps) {
            scene.step(controller, forward);
            if (++step_count > 1000) {
                return false;
            }
        }
        scene.step(controller, jump_input(glm::vec3{1.0f, 0.0f, 0.0f}));
        return controller.get_state().velocity.y > 0.0f;
    };
    EXPECT_TRUE (jumps_after(1));
    EXPECT_TRUE (jumps_after(24));
    EXPECT_FALSE(jumps_after(25));
    EXPECT_FALSE(jumps_after(60));
}

TEST(Character_controller, jump_buffer_jumps_on_landing)
{
    // jump_buffer_time 0.1 s is 24 steps at 240 Hz.
    const auto rises_after_landing = [](const int press_step) -> bool {
        Game_scene scene;
        scene.add_floor();
        Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 3.0f, 0.0f});
        for (int i = 0; i < 600; ++i) {
            scene.step(controller, (i == press_step) ? jump_input() : Character_input{});
            if (controller.get_state().velocity.y > 0.5f) {
                return true;
            }
        }
        return false;
    };

    int landing_step = 0;
    {
        Game_scene scene;
        scene.add_floor();
        Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 3.0f, 0.0f});
        landing_step = run_until_grounded(scene, controller, Character_input{}, 1000);
        ASSERT_GT(landing_step, 100);
    }
    // A press at step p is live through step p + 24; the jump fires on the step after the landing step.
    EXPECT_TRUE (rises_after_landing(landing_step - 10));
    EXPECT_TRUE (rises_after_landing(landing_step - 24));
    EXPECT_FALSE(rises_after_landing(landing_step - 25));
    EXPECT_FALSE(rises_after_landing(landing_step - 40));
}

TEST(Character_controller, air_control_is_reduced)
{
    Game_scene scene;
    scene.add_block(-2.0f, 2.0f, 0.0f);
    Character_controller& on_ground = scene.add_controller(glm::vec3{0.0f});
    Character_controller& in_air    = scene.add_controller(glm::vec3{20.0f, 50.0f, 0.0f});
    scene.run(on_ground, Character_input{}, 10);
    ASSERT_TRUE(on_ground.get_state().is_grounded());
    ASSERT_TRUE(in_air.get_state().is_airborne());

    const Character_input forward = move_input(glm::vec3{0.0f, 0.0f, 1.0f});
    for (int i = 0; i < 12; ++i) {
        on_ground.update_fixed_step(forward, dt);
        in_air   .update_fixed_step(forward, dt);
        scene.m_world->update_fixed_step(dt);
    }
    const float ground_speed = horizontal_speed(on_ground.get_state());
    const float air_speed    = horizontal_speed(in_air.get_state());
    EXPECT_NEAR(ground_speed, 1.0f, 0.02f);
    EXPECT_NEAR(air_speed / ground_speed, 0.25f, 0.01f);
}

TEST(Character_controller, is_stopped_by_a_wall_and_slides_along_it)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 2.0f, 10.0f}), glm::vec3{2.5f, 2.0f, 0.0f}); // face at x = 2
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 1.0f}), 480);

    const Character_state& state = controller.get_state();
    EXPECT_LT(state.position.x, 2.0f - 0.25f);
    EXPECT_GT(state.position.x, 2.0f - 0.4f);
    EXPECT_GT(state.position.z, 3.0f);
    EXPECT_TRUE(state.is_grounded());
    EXPECT_NEAR(state.velocity.x, 0.0f, 0.01f);
}

TEST(Character_controller, ceiling_stops_a_jump)
{
    Game_scene scene;
    scene.add_floor();
    scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{5.0f, 0.5f, 5.0f}), glm::vec3{0.0f, 2.3f + 0.5f, 0.0f}); // bottom at 2.3
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);

    scene.step(controller, jump_input());
    float top_y          = 0.0f;
    int   airborne_steps = 1;
    while (controller.get_state().is_airborne()) {
        scene.step(controller, Character_input{});
        top_y = std::max(top_y, controller.get_state().position.y);
        ASSERT_LT(++airborne_steps, 1000);
    }
    // 0.5 m of head room; a free 1 m jump stays 0.9 s in the air.
    EXPECT_LT(top_y, 0.55f);
    EXPECT_GT(top_y, 0.4f);
    EXPECT_LT(static_cast<float>(airborne_steps) * dt, 0.6f);
}

TEST(Character_controller, turn_rate_limits_the_facing_change_per_step)
{
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f}, 0.0f);

    // 720 degrees per second is 3 degrees per step at 240 Hz.
    const float max_turn = glm::radians(3.0f);
    Character_input input;
    input.facing_yaw = glm::half_pi<float>();
    float previous_yaw = controller.get_state().yaw;
    for (int i = 0; i < 29; ++i) {
        scene.step(controller, input);
        const float yaw = controller.get_state().yaw;
        EXPECT_NEAR(yaw - previous_yaw, max_turn, 1.0e-5f);
        previous_yaw = yaw;
    }
    scene.run(controller, input, 2);
    EXPECT_NEAR(controller.get_state().yaw, glm::half_pi<float>(), 1.0e-5f);

    // The short way round, through +-pi.
    controller.teleport(controller.get_state().position, 3.0f);
    input.facing_yaw = -3.0f;
    scene.step(controller, input);
    EXPECT_NEAR(controller.get_state().yaw, 3.0f + max_turn, 1.0e-5f);
    scene.run(controller, input, 10);
    EXPECT_NEAR(controller.get_state().yaw, -3.0f, 1.0e-5f);

    // No wanted facing keeps it.
    scene.run(controller, Character_input{}, 10);
    EXPECT_NEAR(controller.get_state().yaw, -3.0f, 1.0e-5f);
}

TEST(Character_controller, pushes_a_dynamic_box)
{
    Game_scene scene;
    scene.add_floor();
    IRigid_body* box = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f}), glm::vec3{2.0f, 0.5f, 0.0f}, identity, Motion_mode::e_dynamic);
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 480);

    EXPECT_GT(glm::vec3{box->get_world_transform()[3]}.x, 2.5f);
    EXPECT_GT(controller.get_state().position.x, 1.0f);
}

TEST(Character_controller, walks_on_a_triangle_mesh_floor)
{
    Game_scene scene;
    const std::array<float, 12> points{
        -20.0f, 0.0f, -20.0f,   20.0f, 0.0f, -20.0f,   20.0f, 0.0f, 20.0f,   -20.0f, 0.0f, 20.0f
    };
    const std::array<uint32_t, 6> indices{0, 2, 1,  0, 3, 2};
    IRigid_body* floor = scene.add_body(
        ICollision_shape::create_mesh_shape_shared(points.data(), 4, 3 * sizeof(float), indices.data(), 2),
        glm::vec3{0.0f}
    );
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 0.5f, 0.0f});
    ASSERT_GT(run_until_grounded(scene, controller, Character_input{}, 240), 0);

    int airborne_step_count = 0;
    for (int i = 0; i < 480; ++i) {
        scene.step(controller, move_input(glm::vec3{1.0f, 0.0f, 1.0f}));
        if (controller.get_state().is_airborne()) {
            ++airborne_step_count;
        }
    }
    const Character_state& state = controller.get_state();
    EXPECT_EQ(airborne_step_count, 0);
    EXPECT_NEAR(horizontal_speed(state), 4.0f, 0.02f);
    EXPECT_NEAR(state.position.y, 0.0f, 0.05f);
    EXPECT_EQ(state.ground_body, floor);
}

TEST(Character_controller, teleport_places_and_stops_the_character)
{
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 60);

    controller.teleport(glm::vec3{-3.0f, 0.0f, 2.0f}, 1.0f);
    EXPECT_EQ(controller.get_state().position, (glm::vec3{-3.0f, 0.0f, 2.0f}));
    EXPECT_EQ(controller.get_state().yaw, 1.0f);
    EXPECT_TRUE(controller.get_state().is_grounded());
    scene.step(controller, Character_input{});
    EXPECT_LT(horizontal_speed(controller.get_state()), 0.01f);

    controller.teleport(glm::vec3{0.0f, 5.0f, 0.0f}, 0.0f);
    EXPECT_EQ(controller.get_state().steps_since_grounded, editor::c_character_never_grounded);
    scene.step(controller, jump_input());
    EXPECT_LT(controller.get_state().velocity.y, 0.0f);
}

TEST(Character_controller, two_runs_of_the_same_inputs_give_bit_equal_states)
{
    const auto run = []() -> Character_state {
        Game_scene scene;
        scene.add_floor();
        scene.add_ramp(4.0f, glm::radians(30.0f));
        scene.add_block(1.0f, 3.0f, 0.3f);
        scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.4f}), glm::vec3{2.0f, 0.4f, -2.0f}, identity, Motion_mode::e_dynamic);
        Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 0.2f, 0.0f}, 0.5f);
        for (int i = 0; i < 1200; ++i) {
            Character_input input;
            input.move_direction = glm::vec3{std::cos(0.01f * static_cast<float>(i)), 0.0f, std::sin(0.013f * static_cast<float>(i))};
            input.speed_scale    = (((i / 200) % 2) == 0) ? 1.0f : 1.7f;
            input.jump_pressed   = (i % 300) == 150;
            if ((i % 100) == 0) {
                input.facing_yaw = 0.002f * static_cast<float>(i);
            }
            scene.step(controller, input);
        }
        return controller.get_state();
    };
    const Character_state first  = run();
    const Character_state second = run();
    EXPECT_EQ(first.position.x, second.position.x);
    EXPECT_EQ(first.position.y, second.position.y);
    EXPECT_EQ(first.position.z, second.position.z);
    EXPECT_EQ(first.velocity.x, second.velocity.x);
    EXPECT_EQ(first.velocity.y, second.velocity.y);
    EXPECT_EQ(first.velocity.z, second.velocity.z);
    EXPECT_EQ(first.yaw, second.yaw);
    EXPECT_EQ(first.ground_state, second.ground_state);
    EXPECT_EQ(first.steps_since_grounded, second.steps_since_grounded);
}

TEST(Character_controller, falls_no_faster_than_the_terminal_fall_speed)
{
    Character_settings settings;
    settings.terminal_fall_speed = 5.0f;
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 20.0f, 0.0f}, 0.0f, settings);
    scene.run(controller, Character_input{}, 240);

    ASSERT_TRUE(controller.get_state().is_airborne());
    EXPECT_NEAR(controller.get_state().velocity.y, -5.0f, 1.0e-3f);
}

TEST(Character_controller, keeps_its_horizontal_velocity_in_the_air_without_input)
{
    Game_scene scene;
    scene.add_floor();
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    const glm::vec3 forward{1.0f, 0.0f, 0.0f};
    scene.run(controller, move_input(forward), 60);
    scene.step(controller, jump_input(forward));
    ASSERT_TRUE(controller.get_state().is_airborne());

    int airborne_steps = 0;
    while (controller.get_state().is_airborne()) {
        EXPECT_NEAR(horizontal_speed(controller.get_state()), 4.0f, 1.0e-3f);
        scene.step(controller, Character_input{});
        ASSERT_LT(++airborne_steps, 1000);
    }
    EXPECT_GT(airborne_steps, 100);
}

TEST(Character_controller, does_not_gain_uphill_velocity_sliding_down_steep_ground)
{
    // A floating 60 degree slab: the character slides off its lower end into the air while asking to walk up it.
    Game_scene scene;
    scene.add_ramp(2.0f, glm::radians(60.0f));
    Character_controller& controller = scene.add_controller(glm::vec3{4.0f, 4.0f, 0.0f});
    const Character_input uphill = move_input(glm::vec3{1.0f, 0.0f, 0.0f});

    bool was_on_steep_ground = false;
    for (int i = 0; i < 1000; ++i) {
        scene.step(controller, uphill);
        if (controller.get_state().ground_state == Character_ground_state::on_steep_ground) {
            was_on_steep_ground = true;
        } else if (was_on_steep_ground && (controller.get_state().ground_state == Character_ground_state::in_air)) {
            break;
        }
    }
    ASSERT_TRUE(was_on_steep_ground);
    ASSERT_EQ(controller.get_state().ground_state, Character_ground_state::in_air);
    // Air control alone adds 0.25 * 20 m/s^2 * dt per step.
    EXPECT_LT(controller.get_state().velocity.x, 0.05f);
}

TEST(Character_controller, a_wall_takes_the_horizontal_velocity_in_the_air)
{
    // A floating wall with its face at x = 1, bottom at y = 2.5; the fall continues below it.
    Character_settings settings;
    settings.air_control = 1.0f;
    Game_scene scene;
    scene.add_block(-50.0f, 50.0f, -10.0f, -11.0f);
    scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 2.75f, 4.0f}), glm::vec3{1.5f, 5.25f, 0.0f});
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f, 4.0f, 0.0f}, 0.0f, settings);
    scene.run(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}), 48);
    ASSERT_GT(run_until_grounded(scene, controller, Character_input{}, 2000), 0);

    EXPECT_LT(controller.get_state().position.x, 1.0f - 0.25f);
    EXPECT_NEAR(controller.get_state().position.y, -10.0f, 0.05f);
}

namespace {

constexpr glm::vec3 platform_velocity{3.0f, 0.0f, 0.0f};

// A kinematic platform 4 m square, its top at y = 0, moving at platform_velocity.
auto add_moving_platform(Game_scene& scene) -> IRigid_body*
{
    return scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{2.0f, 0.25f, 2.0f}),
        glm::vec3{0.0f, -0.25f, 0.0f},
        identity,
        Motion_mode::e_kinematic_physical,
        platform_velocity
    );
}

[[nodiscard]] auto position_of(const IRigid_body* body) -> glm::vec3
{
    return glm::vec3{body->get_world_transform()[3]};
}

} // anonymous namespace

TEST(Character_controller, is_carried_by_a_moving_platform)
{
    Game_scene scene;
    IRigid_body* platform = add_moving_platform(scene);
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    ASSERT_TRUE(controller.get_state().is_grounded());
    ASSERT_EQ(controller.get_state().ground_body, platform);
    const float offset = controller.get_state().position.x - position_of(platform).x;

    scene.run(controller, Character_input{}, 120);
    const Character_state& state = controller.get_state();
    EXPECT_TRUE(state.is_grounded());
    EXPECT_GT(position_of(platform).x, 1.4f);
    EXPECT_NEAR(state.position.x - position_of(platform).x, offset, 0.01f);
    EXPECT_NEAR(state.velocity.x, platform_velocity.x, 0.01f);
}

TEST(Character_controller, jump_from_a_moving_platform_keeps_its_velocity_and_lands_at_rest_on_it)
{
    Game_scene scene;
    IRigid_body* platform = add_moving_platform(scene);
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    const float offset = controller.get_state().position.x - position_of(platform).x;

    scene.step(controller, jump_input());
    ASSERT_TRUE(controller.get_state().is_airborne());
    int airborne_steps = 1;
    while (controller.get_state().is_airborne()) {
        EXPECT_NEAR(controller.get_state().velocity.x, platform_velocity.x, 0.01f);
        scene.step(controller, Character_input{});
        ASSERT_LT(++airborne_steps, 1000);
    }
    EXPECT_GT(airborne_steps, 100);
    EXPECT_EQ(controller.get_state().ground_body, platform);

    scene.run(controller, Character_input{}, 60);
    EXPECT_NEAR(controller.get_state().velocity.x, platform_velocity.x, 0.01f);
    EXPECT_NEAR(controller.get_state().position.x - position_of(platform).x, offset, 0.02f);
}

TEST(Character_controller, walking_off_a_moving_platform_keeps_its_velocity)
{
    Game_scene scene;
    add_moving_platform(scene);
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    const Character_input sideways = move_input(glm::vec3{0.0f, 0.0f, 1.0f});
    int step_count = 0;
    while (controller.get_state().is_grounded()) {
        scene.step(controller, sideways);
        ASSERT_LT(++step_count, 1000);
    }
    // Without input, so air control does not steer the inherited velocity.
    scene.run(controller, Character_input{}, 30);
    ASSERT_EQ(controller.get_state().ground_state, Character_ground_state::in_air);
    EXPECT_NEAR(controller.get_state().velocity.x, platform_velocity.x, 0.01f);
    EXPECT_GT(controller.get_state().velocity.z, 3.0f);
}

TEST(Character_controller, walking_off_an_edge_keeps_the_walk_speed)
{
    // The round bottom rolls over the edge with the walk velocity turned down along it; leaving there is no wall
    // taking horizontal velocity, so the fall starts at the walk speed.
    Game_scene scene;
    scene.add_block(-10.0f, 0.0f, 0.0f);
    Character_controller& controller = scene.add_controller(glm::vec3{-1.0f, 0.0f, 0.0f});
    scene.run(controller, Character_input{}, 10);
    ASSERT_TRUE(controller.get_state().is_grounded());
    const Character_input forward = move_input(glm::vec3{1.0f, 0.0f, 0.0f});
    int step_count = 0;
    while (controller.get_state().is_grounded()) {
        scene.step(controller, forward);
        ASSERT_LT(++step_count, 1000);
    }
    scene.run(controller, Character_input{}, 30);
    ASSERT_EQ(controller.get_state().ground_state, Character_ground_state::in_air);
    EXPECT_NEAR(horizontal_speed(controller.get_state()), 4.0f, 0.01f);
}

TEST(Character_controller, stays_on_a_lifting_platform_that_stops_without_a_hop)
{
    // Ruling G8: a platform that stops moving up does not launch the character.
    Game_scene scene;
    IRigid_body* platform = scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{2.0f, 0.25f, 2.0f}), glm::vec3{0.0f, -0.25f, 0.0f}, identity,
        Motion_mode::e_kinematic_physical, glm::vec3{0.0f, 2.0f, 0.0f}
    );
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    for (int i = 0; i < 120; ++i) {
        scene.step(controller, Character_input{});
        ASSERT_TRUE(controller.get_state().is_grounded()) << "lifting, step " << i;
    }
    platform->set_linear_velocity(glm::vec3{0.0f});
    for (int i = 0; i < 120; ++i) {
        scene.step(controller, Character_input{});
        const Character_state& state = controller.get_state();
        ASSERT_TRUE(state.is_grounded()) << "stopped, step " << i;
        EXPECT_EQ(state.ground_body, platform);
        EXPECT_NEAR(state.position.y, position_of(platform).y + 0.25f, 0.01f) << "stopped, step " << i;
    }
}

TEST(Character_controller, stays_on_a_dropping_platform)
{
    Game_scene scene;
    IRigid_body* platform = scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{2.0f, 0.25f, 2.0f}), glm::vec3{0.0f, -0.25f, 0.0f}, identity,
        Motion_mode::e_kinematic_physical, glm::vec3{0.0f, -2.0f, 0.0f}
    );
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 2);
    for (int i = 0; i < 240; ++i) {
        scene.step(controller, Character_input{});
        const Character_state& state = controller.get_state();
        ASSERT_TRUE(state.is_grounded()) << "step " << i;
        EXPECT_EQ(state.ground_body, platform);
        EXPECT_NEAR(state.position.y, position_of(platform).y + 0.25f, 0.01f) << "step " << i;
    }
}

TEST(Character_controller, walks_over_a_crest_grounded_every_step)
{
    // A ridge of two 22.5 degree flanks, 1 m high: a 45 degree convex kink at the crest, walked at the walk speed.
    Game_scene scene;
    scene.add_floor();
    const float angle       = glm::radians(22.5f);
    const float half_length = 0.5f / glm::sin(angle);
    for (const float sign : {1.0f, -1.0f}) {
        const glm::quat orientation = glm::angleAxis(sign * angle, glm::vec3{0.0f, 0.0f, 1.0f});
        const glm::vec3 along       = orientation * glm::vec3{sign, 0.0f, 0.0f};
        const glm::vec3 normal      = orientation * glm::vec3{0.0f, 1.0f, 0.0f};
        const glm::vec3 crest       = glm::vec3{4.0f, 1.0f, 0.0f};
        // Each flank's top face runs from the crest down and away from it.
        const glm::vec3 center      = crest - (half_length * along) - (0.5f * normal);
        scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{half_length, 0.5f, 4.0f}), center, orientation);
    }
    Character_controller& controller = scene.add_controller(glm::vec3{0.0f});
    scene.run(controller, Character_input{}, 10);
    ASSERT_TRUE(controller.get_state().is_grounded());
    float highest = 0.0f;
    for (int i = 0; i < 600; ++i) {
        scene.step(controller, move_input(glm::vec3{1.0f, 0.0f, 0.0f}));
        ASSERT_TRUE(controller.get_state().is_grounded()) << "step " << i << " at " << controller.get_state().position.x;
        highest = std::max(highest, controller.get_state().position.y);
    }
    EXPECT_GT(controller.get_state().position.x, 8.0f);
    EXPECT_NEAR(highest, 1.0f, 0.05f);
}
