#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/transform.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <array>
#include <memory>
#include <optional>
#include <vector>

// ICharacter on the build's backend: the walk limits of doc/plans/simple_game.md R1.

namespace {

using erhe::physics::Character_create_info;
using erhe::physics::Collision_filter;
using erhe::physics::Compound_child;
using erhe::physics::Compound_shape_create_info;
using erhe::physics::Character_ground_state;
using erhe::physics::ICharacter;
using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;
using erhe::physics::Motion_mode;
using erhe::physics::Query_characters;
using erhe::physics::Scene_query_filter;
using erhe::physics::Scene_query_hit;
using erhe::physics::Transform;
using erhe::physics::Trigger_event;

constexpr float     dt     {1.0f / 60.0f};
constexpr glm::vec3 gravity{0.0f, -9.81f, 0.0f};

// The walk velocity turned into the walkable floor's plane with its speed kept, as Character_controller composes it.
auto along_floor(ICharacter& character, const glm::vec3 walk_velocity) -> glm::vec3
{
    const std::optional<glm::vec3> normal = character.find_walkable_floor();
    if (!normal.has_value()) {
        return walk_velocity;
    }
    const glm::vec3 along  = walk_velocity - (glm::dot(walk_velocity, normal.value()) * normal.value());
    const float     length = glm::length(along);
    return (length > 0.0f) ? (along * (glm::length(walk_velocity) / length)) : along;
}

class Character_scene
{
public:
    Character_scene()
        : m_world{IWorld::create_unique()}
    {
        m_world->set_gravity(gravity);
    }

    ~Character_scene()
    {
        m_characters.clear();
        for (const std::shared_ptr<IRigid_body>& body : m_bodies) {
            m_world->remove_rigid_body(body.get());
        }
        m_bodies.clear();
        m_removed_bodies.clear();
        m_world.reset();
    }

    auto add_body(
        const std::shared_ptr<ICollision_shape>& shape,
        const glm::vec3                          position,
        const glm::quat                          orientation = glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
        const Motion_mode                        motion_mode = Motion_mode::e_static,
        const float                              mass        = 5.0f
    ) -> IRigid_body*
    {
        IRigid_body_create_info create_info;
        create_info.collision_shape = shape;
        create_info.motion_mode     = motion_mode;
        create_info.position        = position;
        create_info.orientation     = orientation;
        create_info.debug_label     = "test body";
        if (motion_mode == Motion_mode::e_dynamic) {
            create_info.mass = mass;
        }
        const std::shared_ptr<IRigid_body> body = m_world->create_rigid_body_shared(create_info);
        m_world->add_rigid_body(body.get());
        m_bodies.push_back(body);
        return body.get();
    }

    // Leaves the world and is destroyed.
    void destroy_body(IRigid_body* body)
    {
        remove_body(body);
        m_removed_bodies.pop_back();
    }

    // Leaves the world; the body stays alive until the scene ends.
    void remove_body(IRigid_body* body)
    {
        m_world->remove_rigid_body(body);
        for (std::size_t i = 0; i < m_bodies.size(); ++i) {
            if (m_bodies[i].get() == body) {
                m_removed_bodies.push_back(m_bodies[i]);
                m_bodies.erase(m_bodies.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

    auto add_box(const glm::vec3 half_extents, const glm::vec3 position, const glm::quat orientation = glm::quat{1.0f, 0.0f, 0.0f, 0.0f}) -> IRigid_body*
    {
        return add_body(ICollision_shape::create_box_shape_shared(half_extents), position, orientation);
    }

    // A static box floor with its top face at y = 0.
    auto add_floor(const float half_size = 20.0f) -> IRigid_body*
    {
        return add_box(glm::vec3{half_size, 0.5f, half_size}, glm::vec3{0.0f, -0.5f, 0.0f});
    }

    // A ramp rising along +x from (start_x, 0, 0), angle in radians, its top face 2 * half_length long.
    auto add_ramp(const float start_x, const float angle, const float half_length = 8.0f) -> IRigid_body*
    {
        const glm::quat orientation = glm::angleAxis(angle, glm::vec3{0.0f, 0.0f, 1.0f});
        const glm::vec3 along       = orientation * glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec3 normal      = orientation * glm::vec3{0.0f, 1.0f, 0.0f};
        const glm::vec3 center      = glm::vec3{start_x, 0.0f, 0.0f} + (half_length * along) - (0.5f * normal);
        return add_box(glm::vec3{half_length, 0.5f, 4.0f}, center, orientation);
    }

    auto add_character(
        const glm::vec3                          position,
        const std::shared_ptr<Collision_filter>& filter              = {},
        const std::optional<float>               touch_sensor_margin = {}
    ) -> ICharacter*
    {
        Character_create_info create_info;
        create_info.radius          = 0.3f;
        create_info.height          = 1.8f;
        create_info.max_slope_angle = glm::radians(45.0f);
        create_info.max_climb       = 0.4f;
        create_info.position        = position;
        create_info.collision_filter = filter;
        create_info.touch_sensor_margin = touch_sensor_margin;
        m_characters.push_back(m_world->create_character(create_info));
        return m_characters.back().get();
    }

    // One fixed step: the caller composes the velocity - along the ground on walkable ground, with gravity off it -,
    // the character moves, the world steps.
    void step(ICharacter& character, const glm::vec3 walk_velocity)
    {
        if (character.get_ground_state() == Character_ground_state::on_ground) {
            character.set_linear_velocity(along_floor(character, walk_velocity));
        } else {
            const float vertical = character.get_linear_velocity().y + (gravity.y * dt);
            character.set_linear_velocity(glm::vec3{walk_velocity.x, vertical, walk_velocity.z});
        }
        character.update(dt);
        m_world->update_fixed_step(dt);
    }

    void walk(ICharacter& character, const glm::vec3 walk_velocity, const int step_count)
    {
        for (int i = 0; i < step_count; ++i) {
            step(character, walk_velocity);
        }
    }

    std::unique_ptr<IWorld>                   m_world;
    std::vector<std::shared_ptr<IRigid_body>> m_bodies;
    std::vector<std::shared_ptr<IRigid_body>> m_removed_bodies;
    std::vector<std::unique_ptr<ICharacter>>  m_characters;
};

} // anonymous namespace

TEST(Character, stands_on_a_box_floor)
{
    Character_scene scene;
    IRigid_body* floor     = scene.add_floor();
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.5f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 60);

    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_TRUE(character->is_supported());
    EXPECT_EQ(character->get_ground_body(), floor);
    const glm::vec3 normal = character->get_ground_normal();
    EXPECT_NEAR(normal.x, 0.0f, 1.0e-3f);
    EXPECT_NEAR(normal.y, 1.0f, 1.0e-3f);
    EXPECT_NEAR(normal.z, 0.0f, 1.0e-3f);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.05f);
    EXPECT_NEAR(glm::length(character->get_ground_velocity()), 0.0f, 1.0e-4f);
}

TEST(Character, walks_up_a_slope_under_the_maximum_slope)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(30.0f));
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{3.0f, 0.0f, 0.0f}, 180);

    // The walk velocity is projected onto the slope, so the horizontal speed on it is 3 * cos^2(30 degrees).
    const glm::vec3 position = character->get_position();
    EXPECT_GT(position.x, 6.5f);
    // On the ramp the feet are at (x - 2) * tan(30 degrees).
    EXPECT_NEAR(position.y, (position.x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.1f);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
}

TEST(Character, does_not_climb_a_slope_over_the_maximum_slope)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(60.0f));
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{3.0f, 0.0f, 0.0f}, 180);

    const glm::vec3 position = character->get_position();
    EXPECT_LT(position.y, 0.05f);
    EXPECT_LT(position.x, 2.0f);
}

TEST(Character, steps_up_a_ledge_of_the_maximum_climb)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{1.0f, 0.2f, 4.0f}, glm::vec3{3.0f, 0.2f, 0.0f}); // top at max_climb, 0.4
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 90);

    const glm::vec3 position = character->get_position();
    EXPECT_GT(position.x, 2.5f);
    EXPECT_NEAR(position.y, 0.4f, 1.0e-3f);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
}

TEST(Character, is_stopped_by_a_ledge_just_over_the_maximum_climb)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{1.0f, 0.21f, 4.0f}, glm::vec3{3.0f, 0.21f, 0.0f}); // top at max_climb + 0.02
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 90);

    const glm::vec3 position = character->get_position();
    EXPECT_LT(position.x, 2.0f - 0.25f);
    EXPECT_NEAR(position.y, 0.0f, 0.05f);
}

TEST(Character, is_stopped_by_a_wall_and_slides_along_it)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{0.5f, 2.0f, 10.0f}, glm::vec3{2.5f, 2.0f, 0.0f}); // face at x = 2
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 2.0f}, 120);

    const glm::vec3 position = character->get_position();
    EXPECT_LT(position.x, 2.0f - 0.25f);
    EXPECT_GT(position.x, 2.0f - 0.4f);
    EXPECT_GT(position.z, 3.0f);
}

TEST(Character, does_not_enter_under_a_ceiling_lower_than_its_height)
{
    {
        Character_scene scene;
        scene.add_floor();
        scene.add_box(glm::vec3{2.0f, 0.5f, 4.0f}, glm::vec3{4.0f, 1.7f + 0.5f, 0.0f}); // bottom at 1.7
        ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
        scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 120);
        EXPECT_LT(character->get_position().x, 2.0f);
    }
    {
        Character_scene scene;
        scene.add_floor();
        scene.add_box(glm::vec3{2.0f, 0.5f, 4.0f}, glm::vec3{4.0f, 2.0f + 0.5f, 0.0f}); // bottom at 2.0
        ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
        scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 120);
        EXPECT_GT(character->get_position().x, 3.0f);
    }
}

TEST(Character, pushes_a_dynamic_box)
{
    Character_scene scene;
    scene.add_floor();
    IRigid_body* box = scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{0.5f}),
        glm::vec3{2.0f, 0.5f, 0.0f},
        glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
        Motion_mode::e_dynamic
    );
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 120);

    const glm::vec3 box_position = glm::vec3{box->get_world_transform()[3]};
    EXPECT_GT(box_position.x, 2.5f);
    EXPECT_GT(character->get_position().x, 1.0f);
}

TEST(Character, falls_when_it_walks_off_an_edge)
{
    Character_scene scene;
    scene.add_floor(2.0f); // edge at x = 2
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 120);

    const glm::vec3 position = character->get_position();
    EXPECT_GT(position.x, 2.5f);
    EXPECT_LT(position.y, -1.0f);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::in_air);
    EXPECT_FALSE(character->is_supported());
    EXPECT_EQ(character->get_ground_body(), nullptr);
}

TEST(Character, falls_at_g_walking_off_an_edge_above_steep_ground)
{
    // At the editor's 240 Hz step a walk of 4 m/s moves 0.017 m per step, over which an 83 degree face drops less
    // than max_climb: floor sticking that landed on steep ground would carry the character down the face.
    constexpr float step_dt = 1.0f / 240.0f;
    constexpr float height  = 2.0f;
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{5.0f, 0.5f * height, 4.0f}, glm::vec3{-5.0f, 0.5f * height, 0.0f}); // plateau, edge at x = 0
    const float     face_angle = glm::radians(-83.0f);
    const glm::quat face_orientation = glm::angleAxis(face_angle, glm::vec3{0.0f, 0.0f, 1.0f});
    const glm::vec3 face_along       = face_orientation * glm::vec3{1.0f, 0.0f, 0.0f};
    const glm::vec3 face_normal      = face_orientation * glm::vec3{0.0f, 1.0f, 0.0f};
    const float     face_half_length = 0.5f * height / glm::sin(-face_angle);
    scene.add_box(glm::vec3{face_half_length, 0.5f, 4.0f}, glm::vec3{0.0f, height, 0.0f} + (face_half_length * face_along) - (0.5f * face_normal), face_orientation);
    ICharacter* character = scene.add_character(glm::vec3{-1.0f, height, 0.0f});

    // Rolling over the edge the round bottom follows its walkable part; the fall is from where it leaves support.
    int   left_step    = -1;
    float left_y       = 0.0f;
    float left_speed   = 0.0f; // downward, gathered while it rolled over the edge on steep contacts
    int   landed_step  = -1;
    float fastest_drop = 0.0f;
    for (int i = 0; (i < 480) && (landed_step < 0); ++i) {
        const glm::vec3 velocity = (character->get_ground_state() == Character_ground_state::on_ground)
            ? along_floor(*character, glm::vec3{4.0f, 0.0f, 0.0f})
            : glm::vec3{4.0f, character->get_linear_velocity().y + (gravity.y * step_dt), 0.0f};
        const float y_before = character->get_position().y;
        character->set_linear_velocity(velocity);
        character->update(step_dt);
        scene.m_world->update_fixed_step(step_dt);
        if ((left_step < 0) && !character->is_supported()) {
            left_step  = i;
            left_y     = y_before;
            left_speed = std::max(0.0f, -velocity.y);
        }
        if (left_step >= 0) {
            fastest_drop = std::max(fastest_drop, (y_before - character->get_position().y) / step_dt);
            if ((character->get_ground_state() == Character_ground_state::on_ground) && (character->get_position().y < 0.05f)) {
                landed_step = i;
            }
        }
    }
    ASSERT_GE(landed_step, 0);
    EXPECT_GT(left_y, 1.5f);
    const float g          = -gravity.y;
    const float land_speed = glm::sqrt((left_speed * left_speed) + (2.0f * g * left_y));
    EXPECT_LE(fastest_drop, 1.05f * land_speed);
    // From where it leaves to the floor in the free fall time.
    const float fall_steps = ((land_speed - left_speed) / g) / step_dt;
    EXPECT_NEAR(static_cast<float>(landed_step - left_step), fall_steps, 0.1f * fall_steps);
}

namespace {

// A static triangle mesh of a grid of square cells over x in [min_x, max_x], z in [-2, 2], heights from height_of(x).
template <typename Height_function>
auto add_grid_mesh(Character_scene& scene, const float min_x, const float max_x, const float cell, Height_function height_of) -> IRigid_body*
{
    const int column_count = static_cast<int>(std::lround((max_x - min_x) / cell));
    const int row_count    = static_cast<int>(std::lround(4.0f / cell));
    std::vector<float>    points;
    std::vector<uint32_t> indices;
    for (int i = 0; i <= column_count; ++i) {
        for (int j = 0; j <= row_count; ++j) {
            const float x = min_x + (static_cast<float>(i) * cell);
            points.push_back(x);
            points.push_back(height_of(x));
            points.push_back(-2.0f + (static_cast<float>(j) * cell));
        }
    }
    const uint32_t stride = static_cast<uint32_t>(row_count + 1);
    for (uint32_t i = 0; i < static_cast<uint32_t>(column_count); ++i) {
        for (uint32_t j = 0; j < static_cast<uint32_t>(row_count); ++j) {
            const uint32_t v00 = (i * stride) + j;
            const uint32_t v01 = v00 + 1;
            const uint32_t v10 = v00 + stride;
            const uint32_t v11 = v10 + 1;
            // Wound so the face normals point up.
            for (const uint32_t index : {v00, v01, v11, v00, v11, v10}) {
                indices.push_back(index);
            }
        }
    }
    return scene.add_body(
        ICollision_shape::create_mesh_shape_shared(points.data(), static_cast<int>(points.size() / 3), 3 * sizeof(float), indices.data(), static_cast<int>(indices.size() / 3)),
        glm::vec3{0.0f}
    );
}

} // anonymous namespace

class Walk_record
{
public:
    float min_y              {1.0e9f};
    float max_y              {-1.0e9f};
    int   not_on_ground_steps{0};
};

namespace {

// Steps at the editor's 240 Hz: the walk velocity along the ground while on walkable ground, gravity otherwise.
auto walk_at_240_hz(Character_scene& scene, ICharacter& character, const glm::vec3 walk_velocity, const int step_count) -> Walk_record
{
    constexpr float step_dt = 1.0f / 240.0f;
    Walk_record record;
    for (int i = 0; i < step_count; ++i) {
        glm::vec3 velocity = walk_velocity;
        if (character.get_ground_state() == Character_ground_state::on_ground) {
            velocity = along_floor(character, walk_velocity);
        } else {
            velocity.y = character.get_linear_velocity().y + (gravity.y * step_dt);
        }
        character.set_linear_velocity(velocity);
        character.update(step_dt);
        scene.m_world->update_fixed_step(step_dt);
        record.min_y = std::min(record.min_y, character.get_position().y);
        record.max_y = std::max(record.max_y, character.get_position().y);
        if (character.get_ground_state() != Character_ground_state::on_ground) {
            ++record.not_on_ground_steps;
        }
    }
    return record;
}

} // anonymous namespace

TEST(Character, walks_a_tessellated_mesh_floor_at_a_constant_height)
{
    // Internal edges of a flat triangle mesh are no bumps: the feet stay level and the character on the ground.
    Character_scene scene;
    add_grid_mesh(scene, -2.0f, 8.0f, 0.25f, [](const float) -> float { return 0.0f; });
    ICharacter* character = scene.add_character(glm::vec3{-1.0f, 0.0f, 0.3f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 360);
    EXPECT_GT(character->get_position().x, 4.5f);
    EXPECT_NEAR(record.min_y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(record.max_y, 0.0f, 1.0e-3f);
    EXPECT_EQ(record.not_on_ground_steps, 0);
}

TEST(Character, walks_across_two_abutting_boxes_at_a_constant_height)
{
    // The edges where two pieces meet are no bumps either.
    Character_scene scene;
    scene.add_box(glm::vec3{2.0f, 0.5f, 2.0f}, glm::vec3{-2.0f, -0.5f, 0.0f});
    scene.add_box(glm::vec3{2.0f, 0.5f, 2.0f}, glm::vec3{2.0f, -0.5f, 0.0f});
    ICharacter* character = scene.add_character(glm::vec3{-2.0f, 0.0f, 0.0f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 180);
    EXPECT_GT(character->get_position().x, 0.5f);
    EXPECT_NEAR(record.min_y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(record.max_y, 0.0f, 1.0e-3f);
    EXPECT_EQ(record.not_on_ground_steps, 0);
}

TEST(Character, walks_over_a_box_edge_ending_on_another_box_top_at_a_constant_height)
{
    // A box whose edge ends in the middle of another box's coplanar top face (overlapping pieces): no ghost edge.
    Character_scene scene;
    scene.add_box(glm::vec3{3.0f, 0.5f, 2.0f}, glm::vec3{-3.0f, -0.5f, 0.0f}); // top x -6 .. 0
    scene.add_box(glm::vec3{3.0f, 0.5f, 2.0f}, glm::vec3{1.0f, -0.5f, 0.0f});  // top x -2 .. 4
    ICharacter* character = scene.add_character(glm::vec3{-4.0f, 0.0f, 0.0f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 400); // 6.7 m
    EXPECT_GT(character->get_position().x, 2.0f);
    EXPECT_NEAR(record.min_y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(record.max_y, 0.0f, 1.0e-3f);
    EXPECT_EQ(record.not_on_ground_steps, 0);
}

TEST(Character, walks_across_the_seam_of_a_compound_of_two_abutting_boxes_at_a_constant_height)
{
    // The seam between two sub-shapes of one body is no bump.
    Character_scene scene;
    Compound_shape_create_info compound_create_info;
    for (const float x : {-2.0f, 2.0f}) {
        compound_create_info.children.push_back(Compound_child{
            .shape     = ICollision_shape::create_box_shape_shared(glm::vec3{2.0f, 0.5f, 2.0f}),
            .transform = Transform{glm::mat3{1.0f}, glm::vec3{x, 0.0f, 0.0f}}
        });
    }
    scene.add_body(ICollision_shape::create_compound_shape_shared(compound_create_info), glm::vec3{0.0f, -0.5f, 0.0f});
    ICharacter* character = scene.add_character(glm::vec3{-2.0f, 0.0f, 0.0f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 180);
    EXPECT_GT(character->get_position().x, 0.5f);
    EXPECT_NEAR(record.min_y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(record.max_y, 0.0f, 1.0e-3f);
    EXPECT_EQ(record.not_on_ground_steps, 0);
}

namespace {

// Walks at a ledge of the given height, its face at x = 2, for 1.5 s at 4 m/s; where the feet end and how high they rose.
void try_ledge(const float height, float& end_x, float& end_y, float& highest)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{2.0f, 0.5f * height, 4.0f}, glm::vec3{4.0f, 0.5f * height, 0.0f});
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 360);
    end_x   = character->get_position().x;
    end_y   = character->get_position().y;
    highest = record.max_y;
}

} // anonymous namespace

TEST(Character, climbs_every_ledge_up_to_the_maximum_climb_and_none_above)
{
    // Ruling G9 of doc/plans/simple_game.md, swept: from a low step up to max_climb (0.4) every ledge is climbed;
    // from max_climb + 0.02 up to the capsule's height none is.
    for (int step = 1; step <= 8; ++step) {
        const float height = 0.05f * static_cast<float>(step);
        float end_x = 0.0f;
        float end_y = 0.0f;
        float highest = 0.0f;
        try_ledge(height, end_x, end_y, highest);
        EXPECT_GT(end_x, 2.5f) << "ledge " << height << " m not climbed";
        EXPECT_NEAR(end_y, height, 0.01f) << "ledge " << height << " m";
    }
    for (int step = 0; step <= 69; ++step) {
        const float height = 0.42f + (0.02f * static_cast<float>(step)); // 0.42 .. 1.80
        float end_x = 0.0f;
        float end_y = 0.0f;
        float highest = 0.0f;
        try_ledge(height, end_x, end_y, highest);
        EXPECT_LT(end_x, 2.0f) << "ledge " << height << " m climbed";
        EXPECT_LT(highest, 0.05f) << "ledge " << height << " m: the feet rose to " << highest;
    }
}

TEST(Character, does_not_climb_a_tessellated_mesh_ramp_over_the_maximum_slope)
{
    // A 50 degree ramp of many triangles: its internal edges give no foothold to climb it.
    Character_scene scene;
    const float rise_per_meter = glm::tan(glm::radians(50.0f));
    add_grid_mesh(scene, -2.0f, 6.0f, 0.25f, [rise_per_meter](const float x) -> float { return std::max(0.0f, x - 2.0f) * rise_per_meter; });
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.3f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    const Walk_record record = walk_at_240_hz(scene, *character, glm::vec3{4.0f, 0.0f, 0.0f}, 720);
    EXPECT_LT(record.max_y, 0.05f);
    EXPECT_LT(character->get_position().x, 2.0f);
}

TEST(Character, stands_and_walks_on_a_triangle_mesh_floor)
{
    Character_scene scene;
    const std::array<float, 12> points{
        -10.0f, 0.0f, -10.0f,   10.0f, 0.0f, -10.0f,   10.0f, 0.0f, 10.0f,   -10.0f, 0.0f, 10.0f
    };
    const std::array<uint32_t, 6> indices{0, 2, 1,  0, 3, 2};
    IRigid_body* floor = scene.add_body(
        ICollision_shape::create_mesh_shape_shared(points.data(), 4, 3 * sizeof(float), indices.data(), 2),
        glm::vec3{0.0f}
    );
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.5f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 60);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_EQ(character->get_ground_body(), floor);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.05f);

    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 60);
    EXPECT_NEAR(character->get_position().x, 2.0f, 0.1f);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.05f);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
}

TEST(Character, teleport_places_the_feet_and_refreshes_the_ground_state)
{
    Character_scene scene;
    scene.add_floor();
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});

    character->set_position(glm::vec3{5.0f, 3.0f, -2.0f});
    EXPECT_EQ(character->get_position(), (glm::vec3{5.0f, 3.0f, -2.0f}));
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::in_air);

    character->set_position(glm::vec3{-3.0f, 0.0f, 1.0f});
    EXPECT_EQ(character->get_position(), (glm::vec3{-3.0f, 0.0f, 1.0f}));
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
}

TEST(Character, two_identical_runs_give_bit_equal_positions)
{
    const auto run = []() -> std::array<glm::vec3, 2> {
        Character_scene scene;
        scene.add_floor();
        scene.add_ramp(4.0f, glm::radians(30.0f));
        scene.add_box(glm::vec3{1.0f, 0.15f, 1.0f}, glm::vec3{2.0f, 0.15f, 3.0f});
        IRigid_body* box = scene.add_body(
            ICollision_shape::create_box_shape_shared(glm::vec3{0.4f}),
            glm::vec3{2.0f, 0.4f, -1.0f},
            glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
            Motion_mode::e_dynamic
        );
        ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.2f, 0.0f});
        scene.walk(*character, glm::vec3{1.0f, 0.0f, -0.5f}, 90);
        scene.walk(*character, glm::vec3{0.5f, 0.0f,  2.0f}, 90);
        scene.walk(*character, glm::vec3{3.0f, 0.0f,  0.0f}, 120);
        return {character->get_position(), glm::vec3{box->get_world_transform()[3]}};
    };
    const std::array<glm::vec3, 2> first  = run();
    const std::array<glm::vec3, 2> second = run();
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_EQ(first[i].x, second[i].x);
        EXPECT_EQ(first[i].y, second[i].y);
        EXPECT_EQ(first[i].z, second[i].z);
    }
}

TEST(Character, ground_body_is_null_once_the_body_leaves_the_world)
{
    Character_scene scene;
    IRigid_body* floor     = scene.add_floor();
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 10);
    ASSERT_EQ(character->get_ground_body(), floor);

    scene.remove_body(floor);
    EXPECT_EQ(character->get_ground_body(), nullptr);
}

TEST(Character, sticks_to_the_floor_walking_down_a_slope)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(30.0f));
    const float start_x   = 14.0f;
    ICharacter* character = scene.add_character(glm::vec3{start_x, (start_x - 2.0f) * glm::tan(glm::radians(30.0f)), 0.0f});
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);

    // 4 m/s along the ground: down the 13.9 m of slope in 208 steps, onto the floor.
    int airborne_step_count = 0;
    for (int i = 0; i < 240; ++i) {
        scene.step(*character, glm::vec3{-4.0f, 0.0f, 0.0f});
        if (character->get_ground_state() != Character_ground_state::on_ground) {
            ++airborne_step_count;
        }
    }
    EXPECT_EQ(airborne_step_count, 0);
    EXPECT_LT(character->get_position().x, 2.0f);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.05f);
}

TEST(Character, slides_down_steep_ground)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_ramp(2.0f, glm::radians(60.0f));
    ICharacter* character = scene.add_character(glm::vec3{3.0f, 2.0f, 0.0f});

    bool was_on_steep_ground = false;
    for (int i = 0; i < 180; ++i) {
        scene.step(*character, glm::vec3{0.0f});
        if (character->get_ground_state() == Character_ground_state::on_steep_ground) {
            was_on_steep_ground = true;
        }
    }
    EXPECT_TRUE(was_on_steep_ground);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_LT(character->get_position().x, 2.0f);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.05f);
}

TEST(Character, push_force_is_bounded)
{
    // At most 100 N against the 0.6 * 500 kg * 9.81 m/s^2 friction of the heavy box; the light box moves.
    Character_scene scene;
    scene.add_floor();
    const std::shared_ptr<ICollision_shape> box_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};
    IRigid_body* heavy_box = scene.add_body(box_shape, glm::vec3{2.0f, 0.5f, -3.0f}, identity, Motion_mode::e_dynamic, 500.0f);
    IRigid_body* light_box = scene.add_body(box_shape, glm::vec3{2.0f, 0.5f,  3.0f}, identity, Motion_mode::e_dynamic, 5.0f);
    ICharacter* heavy_pusher = scene.add_character(glm::vec3{0.0f, 0.0f, -3.0f});
    ICharacter* light_pusher = scene.add_character(glm::vec3{0.0f, 0.0f,  3.0f});
    for (int i = 0; i < 120; ++i) {
        for (ICharacter* character : {heavy_pusher, light_pusher}) {
            const glm::vec3 current = character->get_linear_velocity();
            const float vertical = (character->get_ground_state() == Character_ground_state::on_ground) ? 0.0f : (current.y + (gravity.y * dt));
            character->set_linear_velocity(glm::vec3{2.0f, vertical, 0.0f});
            character->update(dt);
        }
        scene.m_world->update_fixed_step(dt);
    }
    EXPECT_NEAR(glm::vec3{heavy_box->get_world_transform()[3]}.x, 2.0f, 0.05f);
    EXPECT_GT  (glm::vec3{light_box->get_world_transform()[3]}.x, 2.5f);
    EXPECT_LT  (heavy_pusher->get_position().x, 1.5f);
}

TEST(Character, collision_filter_lets_it_pass_bodies_it_does_not_collide_with)
{
    Character_scene scene;
    scene.add_floor();
    const std::shared_ptr<Collision_filter> ghost_filter = std::make_shared<Collision_filter>();
    ghost_filter->set_collision_systems({"ghost"});
    IRigid_body_create_info wall_create_info;
    wall_create_info.collision_shape  = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 2.0f, 4.0f});
    wall_create_info.motion_mode      = Motion_mode::e_static;
    wall_create_info.position         = glm::vec3{2.5f, 2.0f, 0.0f};
    wall_create_info.collision_filter = ghost_filter;
    const std::shared_ptr<IRigid_body> wall = scene.m_world->create_rigid_body_shared(wall_create_info);
    scene.m_world->add_rigid_body(wall.get());
    scene.m_bodies.push_back(wall);

    const std::shared_ptr<Collision_filter> player_filter = std::make_shared<Collision_filter>();
    player_filter->set_collision_systems       ({"player"});
    player_filter->set_not_collide_with_systems({"ghost"});
    ICharacter* passing = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f}, player_filter);
    scene.walk(*passing, glm::vec3{2.0f, 0.0f, 0.0f}, 120);
    EXPECT_GT(passing->get_position().x, 3.5f);

    ICharacter* blocked = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*blocked, glm::vec3{2.0f, 0.0f, 0.0f}, 120);
    EXPECT_LT(blocked->get_position().x, 2.0f);
}

TEST(Character, sensor_does_not_block_it)
{
    Character_scene scene;
    scene.add_floor();
    IRigid_body_create_info sensor_create_info;
    sensor_create_info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 2.0f, 4.0f});
    sensor_create_info.motion_mode     = Motion_mode::e_kinematic_non_physical;
    sensor_create_info.is_sensor       = true;
    sensor_create_info.position        = glm::vec3{2.5f, 2.0f, 0.0f};
    const std::shared_ptr<IRigid_body> sensor = scene.m_world->create_rigid_body_shared(sensor_create_info);
    scene.m_world->add_rigid_body(sensor.get());
    scene.m_bodies.push_back(sensor);

    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 120);
    EXPECT_GT(character->get_position().x, 3.5f);
}

TEST(Character, achieved_velocity_is_the_last_displacement_over_dt)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_box(glm::vec3{0.5f, 2.0f, 4.0f}, glm::vec3{2.5f, 2.0f, 0.0f}); // face at x = 2
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    EXPECT_EQ(character->get_achieved_velocity(), glm::vec3{0.0f});

    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 30);
    EXPECT_NEAR(character->get_achieved_velocity().x, 2.0f, 0.01f);
    EXPECT_EQ(character->get_linear_velocity().x, 2.0f);

    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 60);
    EXPECT_NEAR(character->get_achieved_velocity().x, 0.0f, 0.01f);
    EXPECT_EQ(character->get_linear_velocity().x, 2.0f);

    character->set_position(glm::vec3{-5.0f, 0.0f, 0.0f});
    EXPECT_EQ(character->get_achieved_velocity(), glm::vec3{0.0f});
}

TEST(Character, push_force_bound_holds_per_body)
{
    // A 30 kg box and a compound of two boxes with the same size and mass.
    Character_scene scene;
    scene.add_floor();
    const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};
    IRigid_body* box = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f}), glm::vec3{2.0f, 0.5f, -3.0f}, identity, Motion_mode::e_dynamic, 30.0f);
    Compound_shape_create_info compound_create_info;
    for (const float x : {-0.25f, 0.25f}) {
        compound_create_info.children.push_back(Compound_child{
            .shape     = ICollision_shape::create_box_shape_shared(glm::vec3{0.25f, 0.5f, 0.5f}),
            .transform = Transform{glm::mat3{1.0f}, glm::vec3{x, 0.0f, 0.0f}}
        });
    }
    IRigid_body* compound = scene.add_body(ICollision_shape::create_compound_shape_shared(compound_create_info), glm::vec3{2.0f, 0.5f, 3.0f}, identity, Motion_mode::e_dynamic, 30.0f);
    ICharacter* box_pusher      = scene.add_character(glm::vec3{0.0f, 0.0f, -3.0f});
    ICharacter* compound_pusher = scene.add_character(glm::vec3{0.0f, 0.0f,  3.0f});
    for (int i = 0; i < 180; ++i) {
        for (ICharacter* character : {box_pusher, compound_pusher}) {
            const glm::vec3 current  = character->get_linear_velocity();
            const float     vertical = (character->get_ground_state() == Character_ground_state::on_ground) ? 0.0f : (current.y + (gravity.y * dt));
            character->set_linear_velocity(glm::vec3{2.0f, vertical, 0.0f});
            character->update(dt);
        }
        scene.m_world->update_fixed_step(dt);
    }
    const float box_x      = glm::vec3{box->get_world_transform()[3]}.x;
    const float compound_x = glm::vec3{compound->get_world_transform()[3]}.x;
    EXPECT_NEAR(compound_x, box_x, 0.05f);
    EXPECT_NEAR(box_x, 2.0f, 0.05f); // 100 N is below the 0.6 * 30 kg * 9.81 m/s^2 = 177 N of friction
}

TEST(Character, is_not_supported_from_the_first_step_rising_off_the_floor)
{
    Character_scene scene;
    scene.add_floor();
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 10);
    ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground);

    const float rise_dt = 1.0f / 240.0f;
    character->set_linear_velocity(glm::vec3{0.0f, 1.0f, 0.0f});
    character->update(rise_dt);
    scene.m_world->update_fixed_step(rise_dt);
    EXPECT_NE(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_FALSE(character->is_supported());
}

TEST(Character, keeps_its_floor_among_more_contacts_than_its_capacity)
{
    // Two dense triangle mesh walls 0.01 m from the capsule give far more contacts than it keeps; the floor must stay one.
    Character_scene scene;
    constexpr int   cells_y   = 40;
    constexpr int   cells_z   = 6;
    constexpr float cell_size = 0.05f;
    std::vector<float>    points;
    std::vector<uint32_t> indices;
    for (int z = 0; z <= cells_z; ++z) {
        for (int y = 0; y <= cells_y; ++y) {
            points.push_back(0.0f);
            points.push_back(static_cast<float>(y) * cell_size);
            points.push_back((static_cast<float>(z) * cell_size) - 0.15f);
        }
    }
    std::vector<uint32_t> reversed_indices;
    for (int z = 0; z < cells_z; ++z) {
        for (int y = 0; y < cells_y; ++y) {
            const uint32_t i0 = static_cast<uint32_t>((z * (cells_y + 1)) + y);
            const uint32_t i1 = i0 + 1;
            const uint32_t i2 = i0 + static_cast<uint32_t>(cells_y + 1);
            const uint32_t i3 = i2 + 1;
            for (const uint32_t index : {i0, i1, i2, i1, i3, i2}) {
                indices.push_back(index);
            }
            for (const uint32_t index : {i0, i2, i1, i1, i2, i3}) {
                reversed_indices.push_back(index);
            }
        }
    }
    // Both windings, so the walls are double sided.
    indices.insert(indices.end(), reversed_indices.begin(), reversed_indices.end());
    const int point_count    = static_cast<int>(points.size() / 3);
    const int triangle_count = static_cast<int>(indices.size() / 3);
    for (const float x : {-0.31f, 0.31f}) {
        scene.add_body(ICollision_shape::create_mesh_shape_shared(points.data(), point_count, 3 * sizeof(float), indices.data(), triangle_count), glm::vec3{x, 0.0f, 0.0f});
    }
    // Kinematic, so Box3D gathers it after the static walls.
    scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{20.0f, 0.5f, 20.0f}),
        glm::vec3{0.0f, -0.5f, 0.0f},
        glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
        Motion_mode::e_kinematic_non_physical
    );
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 60);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_NEAR(character->get_position().y, 0.0f, 0.01f);
}

TEST(Character, ground_body_is_null_once_the_body_is_destroyed)
{
    Character_scene scene;
    IRigid_body* floor     = scene.add_floor();
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 10);
    ASSERT_EQ(character->get_ground_body(), floor);

    scene.destroy_body(floor);
    EXPECT_EQ(character->get_ground_body(), nullptr);
    scene.walk(*character, glm::vec3{1.0f, 0.0f, 0.0f}, 10);
    EXPECT_EQ(character->get_ground_body(), nullptr);
    EXPECT_EQ(character->get_ground_state(), Character_ground_state::in_air);
}

TEST(Character, gives_a_body_at_most_max_push_force_times_dt_per_update)
{
    Character_scene scene;
    scene.add_floor();
    const float  mass = 5.0f;
    IRigid_body* box  = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f}), glm::vec3{2.0f, 0.5f, 0.0f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic, mass);
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    const float  bound     = 100.0f * dt; // Character_create_info::max_push_force
    float        max_gain  = 0.0f;
    for (int i = 0; i < 120; ++i) {
        const glm::vec3 current  = character->get_linear_velocity();
        const float     vertical = (character->get_ground_state() == Character_ground_state::on_ground) ? 0.0f : (current.y + (gravity.y * dt));
        character->set_linear_velocity(glm::vec3{4.0f, vertical, 0.0f});
        // The momentum the box gains in update() alone is the character's impulse; the world step adds friction.
        const glm::vec3 before = box->get_linear_velocity();
        character->update(dt);
        const float gain = mass * glm::length(box->get_linear_velocity() - before);
        max_gain = std::max(max_gain, gain);
        EXPECT_LE(gain, bound * 1.001f) << "step " << i;
        scene.m_world->update_fixed_step(dt);
    }
    EXPECT_GT(max_gain, 0.9f * bound);
}

TEST(Character, is_blocked_by_and_slides_along_a_dynamic_body_it_cannot_move)
{
    Character_scene scene;
    scene.add_floor();
    IRigid_body* wall = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 1.0f, 6.0f}), glm::vec3{2.5f, 1.0f, 0.0f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic, 2000.0f);
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 2.0f}, 90);

    EXPECT_NEAR(glm::vec3{wall->get_world_transform()[3]}.x, 2.5f, 0.01f);
    EXPECT_LT(character->get_position().x, 2.0f - 0.25f);
    EXPECT_GT(character->get_position().z, 2.0f);
}

TEST(Character, stands_on_a_dynamic_body)
{
    Character_scene scene;
    scene.add_floor();
    IRigid_body* platform = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{1.5f, 0.25f, 1.5f}), glm::vec3{0.0f, 0.25f, 0.0f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic, 200.0f);
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.6f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 120);

    EXPECT_EQ(character->get_ground_state(), Character_ground_state::on_ground);
    EXPECT_EQ(character->get_ground_body(), platform);
    EXPECT_NEAR(character->get_position().y, 0.5f, 0.05f);
    EXPECT_NEAR(glm::vec3{platform->get_world_transform()[3]}.y, 0.25f, 0.02f);
}

TEST(Character, presses_a_dynamic_ground_body_with_its_weight_only)
{
    Character_scene scene;
    scene.add_floor();
    const float  platform_mass = 200.0f;
    IRigid_body* platform = scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{1.5f, 0.25f, 1.5f}), glm::vec3{0.0f, 0.25f, 0.0f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic, platform_mass);
    ICharacter*  character = scene.add_character(glm::vec3{0.0f, 0.5f, 0.0f});
    scene.walk(*character, glm::vec3{0.0f}, 30);
    ASSERT_EQ(character->get_ground_body(), platform);

    // The step presses the character onto its ground with one step of gravity, as the controller does.
    const float weight_impulse = 70.0f * -gravity.y * dt; // Character_create_info::mass
    for (int i = 0; i < 10; ++i) {
        character->set_linear_velocity(glm::vec3{0.0f, gravity.y * dt, 0.0f});
        const glm::vec3 before = platform->get_linear_velocity();
        character->update(dt);
        const float downward_gain = -platform_mass * (platform->get_linear_velocity().y - before.y);
        EXPECT_NEAR(downward_gain, weight_impulse, 0.01f * weight_impulse) << "step " << i;
        scene.m_world->update_fixed_step(dt);
    }
}

namespace {

// One trigger event as the world reported it.
class Trigger_record
{
public:
    bool              enter           {false};
    IRigid_body*      sensor          {nullptr};
    IRigid_body*      other           {nullptr};
    const ICharacter* sensor_character{nullptr};
    const ICharacter* other_character {nullptr};
    float             character_x     {0.0f}; // the walking character's feet x at the event
};

// Records the world's trigger events; x reads the walking character's feet x for each event.
void record_triggers(IWorld& world, std::vector<Trigger_record>& records, const ICharacter* const* walker)
{
    const auto record = [&records, walker](const bool enter, const Trigger_event& event) {
        records.push_back(Trigger_record{
            .enter            = enter,
            .sensor           = event.sensor,
            .other            = event.other,
            .sensor_character = event.sensor_character,
            .other_character  = event.other_character,
            .character_x      = (*walker != nullptr) ? (*walker)->get_position().x : 0.0f
        });
    };
    world.set_on_trigger_enter([record](const Trigger_event& event) { record(true,  event); });
    world.set_on_trigger_exit ([record](const Trigger_event& event) { record(false, event); });
}

} // anonymous namespace

// Catches: a character no sensor sees (the gap of doc/plans/simple_game.md D7), an event without the character, and
// an enter or exit away from where the capsule meets the sensor.
TEST(Character, a_sensor_reports_the_character_entering_and_leaving_with_its_body)
{
    std::vector<Trigger_record> records;
    const ICharacter*           walker{nullptr};
    Character_scene             scene;
    record_triggers(*scene.m_world, records, &walker);
    scene.add_floor();
    IRigid_body_create_info sensor_create_info;
    sensor_create_info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 1.0f, 2.0f});
    sensor_create_info.motion_mode     = Motion_mode::e_kinematic_non_physical;
    sensor_create_info.is_sensor       = true;
    sensor_create_info.position        = glm::vec3{3.0f, 1.2f, 0.0f}; // x 2.5 .. 3.5, above the floor
    const std::shared_ptr<IRigid_body> sensor = scene.m_world->create_rigid_body_shared(sensor_create_info);
    scene.m_world->add_rigid_body(sensor.get());
    scene.m_bodies.push_back(sensor);

    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    walker = character;
    ASSERT_NE(character->get_body(), nullptr);
    EXPECT_EQ(character->get_touch_sensor(), nullptr);
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 180); // to x 6
    walker = nullptr;

    std::vector<Trigger_record> events;
    for (const Trigger_record& record : records) {
        if (record.sensor == sensor.get()) {
            events.push_back(record);
        }
    }
    ASSERT_EQ(events.size(), 2u);
    const float step = 2.0f * dt;
    for (const Trigger_record& event : events) {
        EXPECT_EQ(event.other,           character->get_body());
        EXPECT_EQ(event.other_character, character);
        EXPECT_EQ(event.sensor_character, nullptr);
    }
    // The capsule (radius 0.3) meets the sensor's face at x 2.5 and leaves its far face at x 3.5.
    EXPECT_TRUE(events[0].enter);
    EXPECT_GE(events[0].character_x, 2.2f - 0.01f);
    EXPECT_LE(events[0].character_x, 2.2f + step + 0.01f);
    EXPECT_FALSE(events[1].enter);
    EXPECT_GE(events[1].character_x, 3.8f - 0.01f);
    EXPECT_LE(events[1].character_x, 3.8f + step + 0.01f);
}

// Catches: a body that holds dynamic bodies up or stops other characters, which would change how characters move.
TEST(Character, its_body_holds_up_no_dynamic_body_and_stops_no_character)
{
    Character_scene scene;
    scene.add_floor();
    // Never updated, so the character itself pushes nothing: only its body is in the box's way.
    ICharacter* standing = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    IRigid_body_create_info box_create_info;
    box_create_info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.25f});
    box_create_info.motion_mode     = Motion_mode::e_dynamic;
    box_create_info.mass            = 5.0f;
    box_create_info.position        = glm::vec3{0.0f, 3.0f, 0.0f};
    box_create_info.linear_velocity = glm::vec3{0.0f, -0.1f, 0.0f}; // enters the world awake
    const std::shared_ptr<IRigid_body> box = scene.m_world->create_rigid_body_shared(box_create_info);
    scene.m_world->add_rigid_body(box.get());
    scene.m_bodies.push_back(box);
    for (int i = 0; i < 180; ++i) {
        scene.m_world->update_fixed_step(dt);
    }
    EXPECT_NEAR(glm::vec3{box->get_world_transform()[3]}.y, 0.25f, 0.02f); // on the floor, through the capsule
    EXPECT_EQ(standing->get_position(), glm::vec3(0.0f, 0.0f, 0.0f));

    ICharacter* walking = scene.add_character(glm::vec3{-3.0f, 0.0f, 2.0f});
    scene.walk(*walking, glm::vec3{2.0f, 0.0f, 0.0f}, 180);
    scene.add_character(glm::vec3{0.0f, 0.0f, 2.0f}); // a second body on the way of the next walk
    ICharacter* crossing = scene.add_character(glm::vec3{-3.0f, 0.0f, 2.0f});
    scene.walk(*crossing, glm::vec3{2.0f, 0.0f, 0.0f}, 180);
    EXPECT_NEAR(walking ->get_position().x, 3.0f, 0.05f);
    EXPECT_NEAR(crossing->get_position().x, 3.0f, 0.05f);
    EXPECT_NEAR(crossing->get_position().z, 2.0f, 1.0e-4f);
}

// Catches: a touch sensor that reports its own character, a plain body or nothing.
TEST(Character, a_touch_sensor_reports_the_other_characters_bodies_only)
{
    std::vector<Trigger_record> records;
    const ICharacter*           walker{nullptr};
    Character_scene             scene;
    record_triggers(*scene.m_world, records, &walker);
    scene.add_floor();
    ICharacter* toucher = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f}, {}, 0.1f);
    ASSERT_NE(toucher->get_touch_sensor(), nullptr);
    // A dynamic box and a plain sensor inside the touch sensor's reach.
    scene.add_body(ICollision_shape::create_box_shape_shared(glm::vec3{0.25f}), glm::vec3{0.0f, 0.25f, 0.6f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic);
    IRigid_body_create_info sensor_create_info;
    sensor_create_info.collision_shape = ICollision_shape::create_sphere_shape_shared(0.2f);
    sensor_create_info.motion_mode     = Motion_mode::e_kinematic_non_physical;
    sensor_create_info.is_sensor       = true;
    sensor_create_info.position        = glm::vec3{0.0f, 1.0f, -0.4f};
    const std::shared_ptr<IRigid_body> plain_sensor = scene.m_world->create_rigid_body_shared(sensor_create_info);
    scene.m_world->add_rigid_body(plain_sensor.get());
    scene.m_bodies.push_back(plain_sensor);

    ICharacter* other = scene.add_character(glm::vec3{-3.0f, 0.0f, 0.0f});
    walker = other;
    scene.walk(*other, glm::vec3{2.0f, 0.0f, 0.0f}, 180); // through the toucher to x 3
    walker = nullptr;

    std::vector<Trigger_record> touches;
    bool plain_sensor_saw_the_body{false};
    for (const Trigger_record& record : records) {
        if (record.sensor == toucher->get_touch_sensor()) {
            touches.push_back(record);
        }
        // The plain sensor sees the toucher's body, never its touch sensor.
        if (record.sensor == plain_sensor.get()) {
            EXPECT_NE(record.other, toucher->get_touch_sensor());
            plain_sensor_saw_the_body = plain_sensor_saw_the_body || (record.enter && (record.other == toucher->get_body()));
        }
    }
    EXPECT_TRUE(plain_sensor_saw_the_body);
    ASSERT_EQ(touches.size(), 2u);
    const float step = 2.0f * dt;
    for (const Trigger_record& touch : touches) {
        EXPECT_EQ(touch.sensor_character, toucher);
        EXPECT_EQ(touch.other,            other->get_body());
        EXPECT_EQ(touch.other_character,  other);
    }
    // Radius 0.3 against the sensor's 0.4: the capsules meet 0.7 apart.
    EXPECT_TRUE(touches[0].enter);
    EXPECT_GE(touches[0].character_x, -0.7f - 0.01f);
    EXPECT_LE(touches[0].character_x, -0.7f + step + 0.01f);
    EXPECT_FALSE(touches[1].enter);
    EXPECT_GE(touches[1].character_x, 0.7f - 0.01f);
    EXPECT_LE(touches[1].character_x, 0.7f + step + 0.01f);
}

// Catches: a body the queries do not see, and a query that cannot leave it out (the follow camera's boom).
TEST(Character, scene_queries_hit_its_body_unless_ignored)
{
    Character_scene scene;
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    Scene_query_filter filter{};
    Scene_query_hit    hit{};
    EXPECT_TRUE(scene.m_world->cast_ray(glm::vec3{-3.0f, 1.0f, 0.0f}, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    EXPECT_EQ(hit.rigid_body, character->get_body());
    EXPECT_NEAR(hit.distance, 2.7f, 1.0e-3f);

    const std::shared_ptr<ICollision_shape> probe = ICollision_shape::create_sphere_shape_shared(0.2f);
    const Transform start{glm::mat3{1.0f}, glm::vec3{-3.0f, 1.0f, 0.0f}};
    EXPECT_TRUE(scene.m_world->cast_shape(*probe, start, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    EXPECT_EQ(hit.rigid_body, character->get_body());

    filter.ignored_body = character->get_body();
    EXPECT_FALSE(scene.m_world->cast_ray(glm::vec3{-3.0f, 1.0f, 0.0f}, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    EXPECT_FALSE(scene.m_world->cast_shape(*probe, start, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    filter.ignored_body = nullptr;
    filter.characters   = Query_characters::ignore;
    EXPECT_FALSE(scene.m_world->cast_ray(glm::vec3{-3.0f, 1.0f, 0.0f}, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    EXPECT_FALSE(scene.m_world->cast_shape(*probe, start, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));

    // Its body follows a teleport.
    character->set_position(glm::vec3{0.0f, 0.0f, 5.0f});
    filter.characters = Query_characters::hit;
    EXPECT_TRUE(scene.m_world->cast_ray(glm::vec3{-3.0f, 1.0f, 5.0f}, glm::vec3{6.0f, 0.0f, 0.0f}, filter, hit));
    EXPECT_EQ(hit.rigid_body, character->get_body());
}

namespace {

// A static triangle mesh of square cells over x in [min_x, max_x], z in [min_z, max_z], heights from height_of(x, z),
// split as the terrain's quads are.
template <typename Height_function>
auto add_height_grid_mesh(
    Character_scene& scene, const float min_x, const float max_x, const float min_z, const float max_z, const float cell, Height_function height_of
) -> IRigid_body*
{
    const int column_count = static_cast<int>(std::lround((max_x - min_x) / cell));
    const int row_count    = static_cast<int>(std::lround((max_z - min_z) / cell));
    std::vector<float>    points;
    std::vector<uint32_t> indices;
    for (int i = 0; i <= column_count; ++i) {
        for (int j = 0; j <= row_count; ++j) {
            const float x = min_x + (static_cast<float>(i) * cell);
            const float z = min_z + (static_cast<float>(j) * cell);
            points.push_back(x);
            points.push_back(height_of(x, z));
            points.push_back(z);
        }
    }
    const uint32_t stride = static_cast<uint32_t>(row_count + 1);
    for (uint32_t i = 0; i < static_cast<uint32_t>(column_count); ++i) {
        for (uint32_t j = 0; j < static_cast<uint32_t>(row_count); ++j) {
            const uint32_t v00 = (i * stride) + j;
            const uint32_t v01 = v00 + 1;
            const uint32_t v10 = v00 + stride;
            const uint32_t v11 = v10 + 1;
            for (const uint32_t index : {v00, v01, v11, v00, v11, v10}) {
                indices.push_back(index);
            }
        }
    }
    return scene.add_body(
        ICollision_shape::create_mesh_shape_shared(points.data(), static_cast<int>(points.size() / 3), 3 * sizeof(float), indices.data(), static_cast<int>(indices.size() / 3)),
        glm::vec3{0.0f}
    );
}

} // anonymous namespace

// Catches: a character that stops dead at the foot corner of a ramp too steep to walk, where its walk has a part
// along the ramp's side - the corner a navigation path wraps with no margin against steep ground (ruling W4 of
// doc/plans/navigation_walkable_paint.md). The geometry is that of the character test level's ramp_over lane.
TEST(Character, slides_past_the_foot_corner_of_a_ramp_too_steep_to_walk)
{
    Character_scene scene;
    const float rise_per_meter = glm::tan(glm::radians(50.0f));
    // The ramp covers x <= 1 and rises toward -z from its foot at z = 0.
    add_height_grid_mesh(scene, -3.0f, 4.0f, -3.0f, 2.0f, 0.25f, [rise_per_meter](const float x, const float z) -> float {
        return ((x <= 1.0f) && (z < 0.0f)) ? (-z * rise_per_meter) : 0.0f;
    });
    ICharacter* character = scene.add_character(glm::vec3{1.6f, 0.0f, -0.08f});
    walk_at_240_hz(scene, *character, glm::vec3{0.0f}, 30);
    const glm::vec3 direction = glm::normalize(glm::vec3{-0.986f, 0.0f, 0.167f});
    walk_at_240_hz(scene, *character, 4.0f * direction, 240);
    EXPECT_LT(character->get_position().x, -1.0f);
    EXPECT_LT(character->get_position().y, 0.05f);
}

namespace {

// Jolt's CharacterVirtualSettings::mCharacterPadding and Box3d_character's contact margin.
constexpr float c_character_contact_distance{0.02f};

class Plane_walk_record
{
public:
    float min_gap            {1.0e9f};
    float max_gap            {-1.0e9f};
    int   not_on_ground_steps{0};
};

// Steps of step_dt, composed as walk_at_240_hz(); the gap is the bottom sphere's distance from the plane less its radius.
auto walk_on_plane(
    Character_scene&  scene,
    ICharacter&       character,
    const glm::vec3   walk_velocity,
    const int         step_count,
    const float       step_dt,
    const glm::vec3   plane_point,
    const glm::vec3   plane_normal,
    const float       radius
) -> Plane_walk_record
{
    Plane_walk_record record;
    for (int i = 0; i < step_count; ++i) {
        glm::vec3 velocity = walk_velocity;
        if (character.get_ground_state() == Character_ground_state::on_ground) {
            velocity = along_floor(character, walk_velocity);
        } else {
            velocity.y = character.get_linear_velocity().y + (gravity.y * step_dt);
        }
        character.set_linear_velocity(velocity);
        character.update(step_dt);
        scene.m_world->update_fixed_step(step_dt);
        const glm::vec3 center = character.get_position() + glm::vec3{0.0f, radius, 0.0f};
        const float     gap    = glm::dot(center - plane_point, plane_normal) - radius;
        record.min_gap = std::min(record.min_gap, gap);
        record.max_gap = std::max(record.max_gap, gap);
        if (character.get_ground_state() != Character_ground_state::on_ground) {
            ++record.not_on_ground_steps;
        }
    }
    return record;
}

} // anonymous namespace

// Catches: internal edges of a planar walkable slope felt as bumps or ledges by a walk crossing them at an angle - the
// grid lines and the cells' diagonals - uphill and downhill, at the editor's 240 Hz and at 60 Hz.
TEST(Character, walks_diagonally_across_a_tessellated_walkable_slope_on_the_plane)
{
    const float     angle        = glm::radians(30.0f);
    const float     rise         = glm::tan(angle);
    const glm::vec3 plane_normal = glm::normalize(glm::vec3{-rise, 1.0f, 0.0f});
    const float     radius       = 0.3f;
    const glm::vec3 diagonal     = glm::normalize(glm::vec3{1.0f, 0.0f, -1.0f});
    for (const int rate : {240, 60}) {
        const float step_dt = 1.0f / static_cast<float>(rate);
        Character_scene scene;
        add_height_grid_mesh(scene, -6.0f, 6.0f, -6.0f, 6.0f, 0.25f, [rise](const float x, const float) -> float { return x * rise; });
        ICharacter* character = scene.add_character(glm::vec3{-3.0f, (-3.0f * rise) + (radius * ((1.0f / glm::cos(angle)) - 1.0f)) + 0.005f, 3.0f});
        walk_on_plane(scene, *character, glm::vec3{0.0f}, rate / 4, step_dt, glm::vec3{0.0f}, plane_normal, radius);
        ASSERT_EQ(character->get_ground_state(), Character_ground_state::on_ground) << rate << " Hz";
        const glm::vec3 start = character->get_position();
        // 1.5 s at 4 m/s uphill toward +x -z, then back down.
        const Plane_walk_record up   = walk_on_plane(scene, *character,  4.0f * diagonal, (3 * rate) / 2, step_dt, glm::vec3{0.0f}, plane_normal, radius);
        const glm::vec3         apex = character->get_position();
        const Plane_walk_record down = walk_on_plane(scene, *character, -4.0f * diagonal, (3 * rate) / 2, step_dt, glm::vec3{0.0f}, plane_normal, radius);
        EXPECT_GT(apex.x - start.x, 3.0f) << rate << " Hz";
        EXPECT_LT(character->get_position().x - apex.x, -3.0f) << rate << " Hz";
        for (const Plane_walk_record& record : {up, down}) {
            EXPECT_EQ(record.not_on_ground_steps, 0) << rate << " Hz";
            EXPECT_GE(record.min_gap, -1.0e-3f) << rate << " Hz";
            EXPECT_LE(record.max_gap, c_character_contact_distance) << rate << " Hz";
        }
    }
}

// Catches: trial placement that counts a character's body, its touch sensor or a sensor as an obstacle, though nothing
// collides with them; the floor proves that the test sees an obstacle at all.
TEST(Character, trial_placement_sees_no_character_body_and_no_sensor)
{
    Character_scene scene;
    scene.add_floor();
    scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f}, {}, 0.1f);
    IRigid_body_create_info sensor_create_info;
    sensor_create_info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    sensor_create_info.motion_mode     = Motion_mode::e_kinematic_non_physical;
    sensor_create_info.is_sensor       = true;
    sensor_create_info.position        = glm::vec3{3.0f, 1.0f, 0.0f};
    const std::shared_ptr<IRigid_body> sensor = scene.m_world->create_rigid_body_shared(sensor_create_info);
    scene.m_world->add_rigid_body(sensor.get());
    scene.m_bodies.push_back(sensor);
    IRigid_body* tested = scene.add_body(
        ICollision_shape::create_box_shape_shared(glm::vec3{0.2f}), glm::vec3{-5.0f, 3.0f, 0.0f}, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, Motion_mode::e_dynamic
    );
    const glm::mat3 identity{1.0f};
    EXPECT_FALSE(scene.m_world->would_body_intersect_world(*tested, Transform{identity, glm::vec3{0.0f, 1.0f, 0.0f}}, 0.0f));
    EXPECT_FALSE(scene.m_world->would_body_intersect_world(*tested, Transform{identity, glm::vec3{0.0f, 1.0f, 0.45f}}, 0.0f));
    EXPECT_FALSE(scene.m_world->would_body_intersect_world(*tested, Transform{identity, glm::vec3{3.0f, 1.0f, 0.0f}}, 0.0f));
    EXPECT_TRUE (scene.m_world->would_body_intersect_world(*tested, Transform{identity, glm::vec3{0.0f, 0.0f, 3.0f}}, 0.0f));
}

// Catches: a backend whose static sensors do not see the characters' bodies (the shared rule names no motion type).
TEST(Character, a_static_sensor_reports_the_character)
{
    std::vector<Trigger_record> records;
    const ICharacter*           walker{nullptr};
    Character_scene             scene;
    record_triggers(*scene.m_world, records, &walker);
    scene.add_floor();
    IRigid_body_create_info sensor_create_info;
    sensor_create_info.collision_shape = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f, 1.0f, 2.0f});
    sensor_create_info.motion_mode     = Motion_mode::e_static;
    sensor_create_info.is_sensor       = true;
    sensor_create_info.position        = glm::vec3{3.0f, 1.2f, 0.0f};
    const std::shared_ptr<IRigid_body> sensor = scene.m_world->create_rigid_body_shared(sensor_create_info);
    scene.m_world->add_rigid_body(sensor.get());
    scene.m_bodies.push_back(sensor);
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f});
    walker = character;
    scene.walk(*character, glm::vec3{2.0f, 0.0f, 0.0f}, 180);
    walker = nullptr;
    int enters{0};
    int exits {0};
    for (const Trigger_record& record : records) {
        if ((record.sensor == sensor.get()) && (record.other_character == character)) {
            (record.enter ? enters : exits) += 1;
        }
    }
    EXPECT_EQ(enters, 1);
    EXPECT_EQ(exits,  1);
}

// Catches: a character's body that wakes or moves a sleeping dynamic body it passes through.
TEST(Character, its_body_leaves_a_sleeping_dynamic_box_asleep)
{
    Character_scene scene;
    scene.add_floor();
    // The character itself passes the box: its filter does not collide with the box's system.
    const std::shared_ptr<Collision_filter> ghost_filter = std::make_shared<Collision_filter>();
    ghost_filter->set_collision_systems({"ghost"});
    IRigid_body_create_info box_create_info;
    box_create_info.collision_shape  = ICollision_shape::create_box_shape_shared(glm::vec3{0.25f});
    box_create_info.motion_mode      = Motion_mode::e_dynamic;
    box_create_info.mass             = 5.0f;
    box_create_info.position         = glm::vec3{2.0f, 0.25f, 0.0f};
    box_create_info.collision_filter = ghost_filter;
    const std::shared_ptr<IRigid_body> box = scene.m_world->create_rigid_body_shared(box_create_info);
    scene.m_world->add_rigid_body(box.get());
    scene.m_bodies.push_back(box);
    const glm::mat4 box_before = box->get_world_transform();
    ASSERT_FALSE(box->is_active());

    const std::shared_ptr<Collision_filter> passing_filter = std::make_shared<Collision_filter>();
    passing_filter->set_collision_systems       ({"walker"});
    passing_filter->set_not_collide_with_systems({"ghost"});
    ICharacter* character = scene.add_character(glm::vec3{0.0f, 0.0f, 0.0f}, passing_filter);
    for (int i = 0; i < 120; ++i) {
        scene.step(*character, glm::vec3{2.0f, 0.0f, 0.0f});
        EXPECT_FALSE(box->is_active());
    }
    EXPECT_GT(character->get_position().x, 3.0f);
    EXPECT_EQ(box->get_world_transform(), box_before);
}
