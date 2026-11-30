#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/transform.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <memory>
#include <vector>

// IWorld::cast_ray() and cast_shape() on the Jolt backend.

namespace {

using erhe::physics::Collision_filter;
using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;
using erhe::physics::Motion_mode;
using erhe::physics::Scene_query_filter;
using erhe::physics::Scene_query_hit;
using erhe::physics::Transform;

enum class Body_kind : unsigned int { solid, sensor };

class Scene_query_fixture : public ::testing::Test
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

    // A box with half extent 1 centered at position.
    auto add_box(
        const glm::vec3                          position,
        const Body_kind                          kind   = Body_kind::solid,
        const std::shared_ptr<Collision_filter>& filter = {}
    ) -> IRigid_body*
    {
        const bool is_sensor = (kind == Body_kind::sensor);
        IRigid_body_create_info create_info;
        create_info.collision_shape  = ICollision_shape::create_box_shape_shared(glm::vec3{1.0f});
        create_info.motion_mode      = is_sensor ? Motion_mode::e_kinematic_non_physical : Motion_mode::e_static;
        create_info.is_sensor        = is_sensor;
        create_info.position         = position;
        create_info.collision_filter = filter;
        create_info.debug_label      = "test box";
        const std::shared_ptr<IRigid_body> body = m_world->create_rigid_body_shared(create_info);
        m_world->add_rigid_body(body.get());
        m_bodies.push_back(body);
        return body.get();
    }

    [[nodiscard]] auto sphere_cast(const glm::vec3 translation, const Scene_query_filter& filter, Scene_query_hit& hit) -> bool
    {
        const std::shared_ptr<ICollision_shape> sphere = ICollision_shape::create_sphere_shape_shared(0.5f);
        return m_world->cast_shape(*sphere, Transform{glm::mat3{1.0f}, glm::vec3{0.0f}}, translation, filter, hit);
    }

    std::unique_ptr<IWorld>                   m_world;
    std::vector<std::shared_ptr<IRigid_body>> m_bodies;
};

void expect_vec3_near(const glm::vec3 actual, const glm::vec3 expected, const float tolerance)
{
    EXPECT_NEAR(actual.x, expected.x, tolerance);
    EXPECT_NEAR(actual.y, expected.y, tolerance);
    EXPECT_NEAR(actual.z, expected.z, tolerance);
}

} // anonymous namespace

TEST_F(Scene_query_fixture, ray_hits_a_box_at_its_face)
{
    IRigid_body* box = add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{10.0f, 0.0f, 0.0f}, Scene_query_filter{}, hit));
    EXPECT_TRUE(hit.has_hit);
    EXPECT_NEAR(hit.fraction, 0.4f, 1.0e-4f);
    EXPECT_NEAR(hit.distance, 4.0f, 1.0e-3f);
    expect_vec3_near(hit.position, glm::vec3{4.0f, 0.0f, 0.0f}, 1.0e-3f);
    expect_vec3_near(hit.normal, glm::vec3{-1.0f, 0.0f, 0.0f}, 1.0e-4f);
    EXPECT_EQ(hit.rigid_body, box);
}

TEST_F(Scene_query_fixture, ray_misses_when_aimed_away)
{
    add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_FALSE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{-10.0f, 0.0f, 0.0f}, Scene_query_filter{}, hit));
    EXPECT_FALSE(hit.has_hit);
    EXPECT_EQ(hit.fraction, 1.0f);
    EXPECT_NEAR(hit.distance, 10.0f, 1.0e-5f);
    EXPECT_EQ(hit.rigid_body, nullptr);
}

TEST_F(Scene_query_fixture, ray_honors_the_ignored_body)
{
    IRigid_body* near_box = add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    IRigid_body* far_box  = add_box(glm::vec3{9.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{20.0f, 0.0f, 0.0f}, Scene_query_filter{.ignored_body = near_box}, hit));
    EXPECT_EQ(hit.rigid_body, far_box);
    EXPECT_NEAR(hit.distance, 8.0f, 1.0e-3f);
}

TEST_F(Scene_query_fixture, ray_does_not_hit_a_sensor)
{
    add_box(glm::vec3{3.0f, 0.0f, 0.0f}, Body_kind::sensor);
    IRigid_body* box = add_box(glm::vec3{9.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{20.0f, 0.0f, 0.0f}, Scene_query_filter{}, hit));
    EXPECT_EQ(hit.rigid_body, box);
    EXPECT_NEAR(hit.distance, 8.0f, 1.0e-3f);
}

TEST_F(Scene_query_fixture, ray_follows_the_collision_filter)
{
    const std::shared_ptr<Collision_filter> b_filter = std::make_shared<Collision_filter>();
    b_filter->set_collision_systems({"b"});
    const std::shared_ptr<Collision_filter> query_filter = std::make_shared<Collision_filter>();
    query_filter->set_collision_systems       ({"a"});
    query_filter->set_not_collide_with_systems({"b"});

    add_box(glm::vec3{5.0f, 0.0f, 0.0f}, Body_kind::solid, b_filter);
    IRigid_body* box = add_box(glm::vec3{9.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{20.0f, 0.0f, 0.0f}, Scene_query_filter{.collision_filter = query_filter}, hit));
    EXPECT_EQ(hit.rigid_body, box);

    // Without the filter the query collides with everything a filterless body collides with.
    EXPECT_TRUE(m_world->cast_ray(glm::vec3{0.0f}, glm::vec3{20.0f, 0.0f, 0.0f}, Scene_query_filter{}, hit));
    EXPECT_NEAR(hit.distance, 4.0f, 1.0e-3f);
}

TEST_F(Scene_query_fixture, shape_cast_hits_a_box_at_the_expected_distance)
{
    IRigid_body* box = add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(sphere_cast(glm::vec3{10.0f, 0.0f, 0.0f}, Scene_query_filter{}, hit));
    EXPECT_NEAR(hit.fraction, 0.35f, 1.0e-3f);
    EXPECT_NEAR(hit.distance, 3.5f, 1.0e-2f);
    expect_vec3_near(hit.position, glm::vec3{4.0f, 0.0f, 0.0f}, 1.0e-2f);
    expect_vec3_near(hit.normal, glm::vec3{-1.0f, 0.0f, 0.0f}, 1.0e-3f);
    EXPECT_EQ(hit.rigid_body, box);
}

TEST_F(Scene_query_fixture, shape_cast_misses_when_aimed_away)
{
    add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_FALSE(sphere_cast(glm::vec3{0.0f, 0.0f, 10.0f}, Scene_query_filter{}, hit));
    EXPECT_FALSE(hit.has_hit);
    EXPECT_EQ(hit.rigid_body, nullptr);
}

TEST_F(Scene_query_fixture, shape_cast_honors_the_ignored_body_and_skips_sensors)
{
    IRigid_body* near_box = add_box(glm::vec3{5.0f, 0.0f, 0.0f});
    add_box(glm::vec3{9.0f, 0.0f, 0.0f}, Body_kind::sensor);
    IRigid_body* far_box  = add_box(glm::vec3{13.0f, 0.0f, 0.0f});
    Scene_query_hit hit;
    EXPECT_TRUE(sphere_cast(glm::vec3{20.0f, 0.0f, 0.0f}, Scene_query_filter{.ignored_body = near_box}, hit));
    EXPECT_EQ(hit.rigid_body, far_box);
    EXPECT_NEAR(hit.distance, 11.5f, 1.0e-2f);
}

TEST_F(Scene_query_fixture, each_filter_object_gives_its_own_result)
{
    const std::shared_ptr<Collision_filter> b_member = std::make_shared<Collision_filter>();
    b_member->set_collision_systems({"b"});
    const std::shared_ptr<Collision_filter> c_member = std::make_shared<Collision_filter>();
    c_member->set_collision_systems({"c"});
    IRigid_body* b_box = add_box(glm::vec3{5.0f, 0.0f, 0.0f}, Body_kind::solid, b_member);
    IRigid_body* c_box = add_box(glm::vec3{9.0f, 0.0f, 0.0f}, Body_kind::solid, c_member);

    const glm::vec3 origin{0.0f};
    const glm::vec3 translation{20.0f, 0.0f, 0.0f};
    Scene_query_hit hit;
    for (int i = 0; i < 2; ++i) {
        // A filter made per query: a new object, possibly at the address of the previous one.
        std::shared_ptr<Collision_filter> filter = std::make_shared<Collision_filter>();
        filter->set_not_collide_with_systems({(i == 0) ? "b" : "c"});
        EXPECT_TRUE(m_world->cast_ray(origin, translation, Scene_query_filter{.collision_filter = filter}, hit));
        EXPECT_EQ(hit.rigid_body, (i == 0) ? c_box : b_box);
        filter.reset();
    }

    // An edit of a filter after its first use is seen by the next cast.
    const std::shared_ptr<Collision_filter> edited = std::make_shared<Collision_filter>();
    edited->set_not_collide_with_systems({"b"});
    EXPECT_TRUE(m_world->cast_ray(origin, translation, Scene_query_filter{.collision_filter = edited}, hit));
    EXPECT_EQ(hit.rigid_body, c_box);
    edited->set_not_collide_with_systems({"c"});
    EXPECT_TRUE(m_world->cast_ray(origin, translation, Scene_query_filter{.collision_filter = edited}, hit));
    EXPECT_EQ(hit.rigid_body, b_box);
}
