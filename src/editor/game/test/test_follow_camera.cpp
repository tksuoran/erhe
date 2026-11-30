#include "game/follow_camera.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <cmath>
#include <memory>
#include <vector>

// Follow_camera: the orbit and the boom a sphere cast shortens, against the backend's world.

namespace {

using editor::Follow_camera;
using editor::Follow_camera_pose;
using editor::Follow_camera_settings;
using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;
using erhe::physics::Motion_mode;

// Float rounding of the cast and of the pose at the test's coordinates (a few units), not a cast tolerance.
constexpr float c_float_slack = 1.0e-6f;
constexpr float c_height         = 1.8f;

class Follow_camera_fixture : public ::testing::Test
{
public:
    void SetUp() override
    {
        m_world = IWorld::create_unique();
    }

    void TearDown() override
    {
        for (const std::shared_ptr<IRigid_body>& body : m_bodies) {
            m_world->remove_rigid_body(body.get());
        }
        m_bodies.clear();
        m_world.reset();
    }

    auto add_box(const glm::vec3 half_extents, const glm::vec3 center) -> IRigid_body*
    {
        IRigid_body_create_info create_info;
        create_info.collision_shape = ICollision_shape::create_box_shape_shared(half_extents);
        create_info.motion_mode     = Motion_mode::e_static;
        create_info.position        = center;
        create_info.debug_label     = "follow camera test box";
        const std::shared_ptr<IRigid_body> body = m_world->create_rigid_body_shared(create_info);
        m_world->add_rigid_body(body.get());
        m_bodies.push_back(body);
        return body.get();
    }

    std::unique_ptr<IWorld>                   m_world;
    std::vector<std::shared_ptr<IRigid_body>> m_bodies;
};

void expect_vec3_near(const glm::vec3& actual, const glm::vec3& expected, const float tolerance)
{
    EXPECT_NEAR(actual.x, expected.x, tolerance);
    EXPECT_NEAR(actual.y, expected.y, tolerance);
    EXPECT_NEAR(actual.z, expected.z, tolerance);
}

// The pose looks at the pivot from the boom's end.
void expect_looks_at_pivot(const Follow_camera_pose& pose)
{
    const glm::vec3 view_direction = pose.rotation * glm::vec3{0.0f, 0.0f, -1.0f};
    expect_vec3_near(view_direction, glm::normalize(pose.pivot - pose.position), 1.0e-5f);
    EXPECT_NEAR(glm::distance(pose.pivot, pose.position), pose.boom_length, 1.0e-4f);
}

} // anonymous namespace

TEST_F(Follow_camera_fixture, boom_is_full_length_in_the_open)
{
    add_box(glm::vec3{20.0f, 0.5f, 20.0f}, glm::vec3{0.0f, -0.5f, 0.0f}); // floor, top at y = 0
    Follow_camera camera;
    camera.reset(0.3f);
    Follow_camera_pose pose;
    camera.compute_pose(*m_world, glm::vec3{1.0f, 0.0f, 2.0f}, c_height, pose);

    const Follow_camera_settings& settings = camera.get_settings();
    EXPECT_FALSE(pose.shortened);
    EXPECT_EQ(pose.boom_length, settings.boom_length);
    expect_vec3_near(pose.pivot, glm::vec3{1.0f, settings.pivot_height_fraction * c_height, 2.0f}, 1.0e-6f);
    expect_looks_at_pivot(pose);
    // Behind the character facing yaw 0.3 and above its pivot at the initial pitch below the horizon.
    const glm::vec3 behind = pose.position - pose.pivot;
    EXPECT_GT(behind.y, 0.0f);
    EXPECT_NEAR(std::atan2(behind.x, behind.z), 0.3f, 1.0e-5f);
    EXPECT_NEAR(std::asin(behind.y / pose.boom_length), -settings.initial_pitch, 1.0e-5f);
}

TEST_F(Follow_camera_fixture, boom_shortens_against_a_wall_and_returns_in_the_open)
{
    // A wall whose face is 1.5 m behind (-X of) a character facing +X.
    constexpr float wall_face_x = -1.5f;
    add_box(glm::vec3{0.5f, 3.0f, 10.0f}, glm::vec3{wall_face_x - 0.5f, 3.0f, 0.0f});
    Follow_camera camera;
    camera.reset(-0.5f * glm::pi<float>());
    Follow_camera_pose pose;
    camera.compute_pose(*m_world, glm::vec3{0.0f}, c_height, pose);

    // The probe sphere touches the face: its center stops a radius in front of it (separation along the face normal).
    const Follow_camera_settings& settings = camera.get_settings();
    const float separation = pose.position.x - wall_face_x;
    EXPECT_TRUE(pose.shortened);
#if defined(ERHE_PHYSICS_LIBRARY_BOX3D)
    // b3ShapeCast() advances to radius - B3_LINEAR_SLOP (5 mm) between cores and stops within a quarter slop above
    // it (doc/erhe/physics.md "Box3D backend"): the sphere ends 3.75 to 5 mm into the face.
    EXPECT_GE(separation, settings.probe_radius - 0.005f - c_float_slack);
    EXPECT_LE(separation, settings.probe_radius - 0.00375f + c_float_slack);
#else
    EXPECT_NEAR(separation, settings.probe_radius, c_float_slack);
#endif
    EXPECT_LT(pose.boom_length, settings.boom_length);
    expect_looks_at_pivot(pose);

    // Turning the camera half way round puts the boom over the open side.
    camera.look(-glm::pi<float>() / settings.look_radians_per_pixel, 0.0f);
    EXPECT_NEAR(std::remainder(camera.get_yaw() - (0.5f * glm::pi<float>()), glm::two_pi<float>()), 0.0f, 1.0e-4f);
    camera.compute_pose(*m_world, glm::vec3{0.0f}, c_height, pose);
    EXPECT_FALSE(pose.shortened);
    EXPECT_EQ(pose.boom_length, settings.boom_length);
}

// Catches: a boom shortened by the player's own body or by another character passing behind it (D5: level geometry).
TEST_F(Follow_camera_fixture, characters_do_not_shorten_the_boom)
{
    // A character standing behind the player, on the boom: a scene query that hits characters hits its body there.
    erhe::physics::Character_create_info create_info;
    create_info.position = glm::vec3{0.0f, 0.0f, 1.0f};
    std::unique_ptr<erhe::physics::ICharacter> behind = m_world->create_character(create_info);
    erhe::physics::Scene_query_filter hit_characters{};
    erhe::physics::Scene_query_hit    hit{};
    ASSERT_TRUE(m_world->cast_ray(glm::vec3{0.0f, 1.62f, 0.0f}, glm::vec3{0.0f, 0.0f, 4.0f}, hit_characters, hit));
    ASSERT_EQ(hit.rigid_body, behind->get_body());

    Follow_camera camera;
    camera.reset(0.0f); // facing -Z, the boom goes toward +Z
    Follow_camera_pose pose;
    camera.compute_pose(*m_world, glm::vec3{0.0f}, c_height, pose);
    EXPECT_FALSE(pose.shortened);
    EXPECT_EQ(pose.boom_length, camera.get_settings().boom_length);
    behind.reset();
}

TEST_F(Follow_camera_fixture, look_turns_and_clamps_the_pitch)
{
    Follow_camera camera;
    camera.reset(1.0f);
    const Follow_camera_settings& settings = camera.get_settings();
    camera.look(100.0f, 0.0f); // right turns right: the yaw decreases
    EXPECT_NEAR(camera.get_yaw(), 1.0f - (100.0f * settings.look_radians_per_pixel), 1.0e-6f);
    EXPECT_EQ(camera.get_pitch(), settings.initial_pitch);
    camera.look(0.0f, 20.0f); // down looks down
    EXPECT_NEAR(camera.get_pitch(), settings.initial_pitch - (20.0f * settings.look_radians_per_pixel), 1.0e-6f);
    camera.look(0.0f, 1.0e6f);
    EXPECT_EQ(camera.get_pitch(), settings.min_pitch);
    camera.look(0.0f, -1.0e6f);
    EXPECT_EQ(camera.get_pitch(), settings.max_pitch);
}
