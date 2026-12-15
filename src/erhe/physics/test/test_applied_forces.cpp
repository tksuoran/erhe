#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <memory>

using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;

// clear_forces() takes back what was applied since the last step, and nothing a step has already used.
TEST(Applied_forces, cleared_forces_do_not_act_in_the_next_step)
{
    std::unique_ptr<IWorld> world = IWorld::create_unique();
    world->set_gravity(glm::vec3{0.0f});

    IRigid_body_create_info info;
    info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.25f});
    info.mass            = 1.0f;
    info.debug_label     = "body";
    const std::shared_ptr<IRigid_body> body = world->create_rigid_body_shared(info);
    world->add_rigid_body(body.get());

    const auto apply = [&body]() {
        body->apply_force   (glm::vec3{300.0f, 10.0f, 0.1f});
        body->apply_force_at(glm::vec3{0.0f, 70.0f, 3.3f}, glm::vec3{0.2f, 0.1f, -0.3f});
        body->apply_torque  (glm::vec3{1.7f, 20.0f, 0.0f});
    };
    const auto expect_still = [&world, &body]() {
        world->update_fixed_step(1.0 / 60.0);
        EXPECT_EQ(body->get_linear_velocity (), glm::vec3{0.0f});
        EXPECT_EQ(body->get_angular_velocity(), glm::vec3{0.0f});
    };
    apply();
    body->clear_forces();
    expect_still();

    apply();
    world->update_fixed_step(1.0 / 60.0);
    EXPECT_GT(body->get_linear_velocity().x, 1.0f);
    body->clear_forces(); // the step has used them
    body->set_linear_velocity (glm::vec3{0.0f});
    body->set_angular_velocity(glm::vec3{0.0f});
    expect_still();

    body->clear_forces();
    apply();
    world->update_fixed_step(1.0 / 60.0);
    EXPECT_GT(body->get_linear_velocity().x, 1.0f);

    world->remove_rigid_body(body.get());
}
