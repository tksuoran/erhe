#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_math/aabb.hpp"

#include <glm/glm.hpp>

#include <gtest/gtest.h>

#include <memory>

// IWorld::get_gravity() reports the gravity the steps use, from a fresh world on.

namespace {

constexpr float c_fixed_step = 1.0f / 60.0f;

} // anonymous namespace

TEST(World_gravity, a_fresh_world_reports_the_default_gravity)
{
    const std::unique_ptr<erhe::physics::IWorld> world = erhe::physics::IWorld::create_unique();
    EXPECT_EQ(world->get_gravity(), (glm::vec3{0.0f, -9.81f, 0.0f}));
}

TEST(World_gravity, a_dynamic_body_falls_by_the_fresh_world_gravity)
{
    const std::unique_ptr<erhe::physics::IWorld> world = erhe::physics::IWorld::create_unique();
    erhe::physics::IRigid_body_create_info create_info{};
    create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 0.5f, 0.5f});
    create_info.debug_label     = "falling";
    create_info.motion_mode     = erhe::physics::Motion_mode::e_dynamic;
    create_info.mass            = 1.0f;
    const std::shared_ptr<erhe::physics::IRigid_body> body = world->create_rigid_body_shared(create_info);
    ASSERT_TRUE(body.operator bool());
    world->add_rigid_body(body.get());
    world->activate_bodies_in_box(erhe::math::Aabb{.min = glm::vec3{-1.0f}, .max = glm::vec3{1.0f}}); // a new body enters asleep

    world->update_fixed_step(c_fixed_step);

    const glm::vec3 velocity = body->get_linear_velocity();
    EXPECT_NEAR(velocity.y, world->get_gravity().y * c_fixed_step, 0.05f * 9.81f * c_fixed_step);
    world->remove_rigid_body(body.get());
}

TEST(World_gravity, set_gravity_is_reported_and_accelerates_a_dynamic_body)
{
    const std::unique_ptr<erhe::physics::IWorld> world = erhe::physics::IWorld::create_unique();
    const glm::vec3 gravity{2.0f, -3.0f, 1.0f};
    world->set_gravity(gravity);
    EXPECT_EQ(world->get_gravity(), gravity);

    erhe::physics::IRigid_body_create_info create_info{};
    create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 0.5f, 0.5f});
    create_info.debug_label     = "accelerated";
    create_info.motion_mode     = erhe::physics::Motion_mode::e_dynamic;
    create_info.mass            = 1.0f;
    const std::shared_ptr<erhe::physics::IRigid_body> body = world->create_rigid_body_shared(create_info);
    ASSERT_TRUE(body.operator bool());
    world->add_rigid_body(body.get());
    world->activate_bodies_in_box(erhe::math::Aabb{.min = glm::vec3{-1.0f}, .max = glm::vec3{1.0f}}); // a new body enters asleep

    constexpr int step_count = 10;
    for (int i = 0; i < step_count; ++i) {
        world->update_fixed_step(c_fixed_step);
    }

    // Each backend damps a little; within 5 % of v = g * t on every axis.
    const glm::vec3 expected = gravity * (static_cast<float>(step_count) * c_fixed_step);
    const glm::vec3 velocity = body->get_linear_velocity();
    for (int axis = 0; axis < 3; ++axis) {
        EXPECT_NEAR(velocity[axis], expected[axis], 0.05f * glm::length(expected)) << "axis " << axis;
    }
    world->remove_rigid_body(body.get());
}
