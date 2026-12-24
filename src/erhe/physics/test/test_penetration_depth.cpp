#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/transform.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <vector>

namespace {

using erhe::physics::ICollision_shape;
using erhe::physics::Transform;

[[nodiscard]] auto at(const glm::vec3 position) -> Transform
{
    return Transform{glm::mat3{1.0f}, position};
}

// A unit cube (half extents 0.5) as a triangle mesh with its corner at the origin.
[[nodiscard]] auto make_cube_mesh() -> std::shared_ptr<ICollision_shape>
{
    const std::array<float, 24> points{
        0.0f, 0.0f, 0.0f,   1.0f, 0.0f, 0.0f,   1.0f, 1.0f, 0.0f,   0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,   1.0f, 0.0f, 1.0f,   1.0f, 1.0f, 1.0f,   0.0f, 1.0f, 1.0f
    };
    const std::array<uint32_t, 36> indices{
        0, 2, 1,  0, 3, 2,   4, 5, 6,  4, 6, 7,   0, 1, 5,  0, 5, 4,
        3, 6, 2,  3, 7, 6,   0, 4, 7,  0, 7, 3,   1, 2, 6,  1, 6, 5
    };
    return ICollision_shape::create_mesh_shape_shared(points.data(), 8, 3 * sizeof(float), indices.data(), 12);
}

[[nodiscard]] auto make_box_corners(const glm::vec3 half_extents, const Transform& transform) -> std::array<glm::vec3, 8>
{
    std::array<glm::vec3, 8> corners{};
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 sign{((i & 1) != 0) ? 1.0f : -1.0f, ((i & 2) != 0) ? 1.0f : -1.0f, ((i & 4) != 0) ? 1.0f : -1.0f};
        corners[i] = (transform.basis * (sign * half_extents)) + transform.origin;
    }
    return corners;
}

// The penetration depth of two convex point sets by the separating axis theorem; 0 when an axis separates them.
[[nodiscard]] auto get_reference_depth(
    const std::span<const glm::vec3> points_a,
    const std::span<const glm::vec3> points_b,
    const std::span<const glm::vec3> axes
) -> float
{
    float depth = FLT_MAX;
    for (const glm::vec3& unnormalized_axis : axes) {
        if (glm::length(unnormalized_axis) < 1.0e-3f) {
            continue;
        }
        const glm::vec3 axis = glm::normalize(unnormalized_axis);
        float min_a = FLT_MAX;
        float max_a = -FLT_MAX;
        float min_b = FLT_MAX;
        float max_b = -FLT_MAX;
        for (const glm::vec3& point : points_a) {
            min_a = std::min(min_a, glm::dot(point, axis));
            max_a = std::max(max_a, glm::dot(point, axis));
        }
        for (const glm::vec3& point : points_b) {
            min_b = std::min(min_b, glm::dot(point, axis));
            max_b = std::max(max_b, glm::dot(point, axis));
        }
        depth = std::min(depth, std::min(max_a - min_b, max_b - min_a));
    }
    return std::max(depth, 0.0f);
}

[[nodiscard]] auto make_random_pose(std::mt19937& random, const float reach) -> Transform
{
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    const glm::quat rotation = glm::normalize(glm::quat{unit(random), unit(random), unit(random), unit(random)});
    return Transform{glm::mat3_cast(rotation), reach * glm::vec3{unit(random), unit(random), unit(random)}};
}

} // anonymous namespace

TEST(Penetration_depth, boxes_report_their_overlap_depth)
{
    const std::shared_ptr<ICollision_shape> box = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    const std::optional<float> deep  = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.0f}), *box, at(glm::vec3{0.75f, 0.0f, 0.0f}));
    const std::optional<float> touch = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.0f}), *box, at(glm::vec3{1.0f, 0.0f, 0.0f}));
    const std::optional<float> apart = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.0f}), *box, at(glm::vec3{3.0f, 0.0f, 0.0f}));
    ASSERT_TRUE(deep.has_value());
    ASSERT_TRUE(touch.has_value());
    ASSERT_TRUE(apart.has_value());
    EXPECT_NEAR(deep.value(), 0.25f, 1.0e-3f);
    EXPECT_NEAR(touch.value(), 0.0f, 1.0e-3f);
    EXPECT_EQ(apart.value(), 0.0f);
}

TEST(Penetration_depth, rotation_and_center_of_mass_follow_the_transform)
{
    // The hull's center of mass is at (0.5, 0.5, 0.5): the node-space transform places its corner.
    const std::array<float, 24> corners{
        0.0f, 0.0f, 0.0f,   1.0f, 0.0f, 0.0f,   1.0f, 1.0f, 0.0f,   0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,   1.0f, 0.0f, 1.0f,   1.0f, 1.0f, 1.0f,   0.0f, 1.0f, 1.0f
    };
    const std::shared_ptr<ICollision_shape> hull = ICollision_shape::create_convex_hull_shape_shared(corners.data(), 8, 3 * sizeof(float));
    const std::shared_ptr<ICollision_shape> box  = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    // The hull spans x 0..1; the box at x 1.4 spans 0.9..1.9.
    const std::optional<float> side = ICollision_shape::get_penetration_depth(*hull, at(glm::vec3{0.0f}), *box, at(glm::vec3{1.4f, 0.5f, 0.5f}));
    ASSERT_TRUE(side.has_value());
    EXPECT_NEAR(side.value(), 0.1f, 2.0e-3f);
    // Turned half a turn about y around its corner, the hull spans x -1..0 and misses the box.
    const glm::mat3 half_turn = glm::mat3_cast(glm::angleAxis(glm::pi<float>(), glm::vec3{0.0f, 1.0f, 0.0f}));
    const std::optional<float> turned = ICollision_shape::get_penetration_depth(*hull, Transform{half_turn, glm::vec3{0.0f}}, *box, at(glm::vec3{1.4f, 0.5f, 0.5f}));
    ASSERT_TRUE(turned.has_value());
    EXPECT_EQ(turned.value(), 0.0f);
}

TEST(Penetration_depth, convex_against_mesh_is_measured_mesh_against_mesh_is_not)
{
    const std::shared_ptr<ICollision_shape> mesh = make_cube_mesh();
    const std::shared_ptr<ICollision_shape> box  = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    // The box spans y 0.8..1.8 and sinks 0.2 into the mesh cube's top face.
    const std::optional<float> sunk = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.5f, 1.3f, 0.5f}), *mesh, at(glm::vec3{0.0f}));
    ASSERT_TRUE(sunk.has_value());
    EXPECT_NEAR(sunk.value(), 0.2f, 2.0e-3f);
    EXPECT_FALSE(ICollision_shape::get_penetration_depth(*mesh, at(glm::vec3{0.0f}), *mesh, at(glm::vec3{0.5f, 0.0f, 0.0f})).has_value());
}

TEST(Penetration_depth, scale_wrappers_and_compounds_are_measured_as_a_body_holds_them)
{
    const std::shared_ptr<ICollision_shape> box  = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    const std::shared_ptr<ICollision_shape> wide = ICollision_shape::create_scaled_shape_shared(box, glm::vec3{3.0f, 1.0f, 1.0f});
    const std::optional<float> scaled = ICollision_shape::get_penetration_depth(*wide, at(glm::vec3{0.0f}), *box, at(glm::vec3{1.9f, 0.0f, 0.0f}));
    ASSERT_TRUE(scaled.has_value());
    EXPECT_NEAR(scaled.value(), 0.1f, 2.0e-3f);

    const std::shared_ptr<ICollision_shape> wide_mesh = ICollision_shape::create_scaled_shape_shared(make_cube_mesh(), glm::vec3{3.0f, 1.0f, 1.0f});
    const std::optional<float> mesh = ICollision_shape::get_penetration_depth(*wide_mesh, at(glm::vec3{0.0f}), *box, at(glm::vec3{3.4f, 0.5f, 0.5f}));
    ASSERT_TRUE(mesh.has_value());
    EXPECT_NEAR(mesh.value(), 0.1f, 2.0e-3f);

    erhe::physics::Compound_shape_create_info create_info;
    for (const float x : {-3.0f, 3.0f}) {
        erhe::physics::Compound_child child;
        child.shape     = box;
        child.transform = at(glm::vec3{x, 0.0f, 0.0f});
        create_info.children.push_back(child);
    }
    const std::shared_ptr<ICollision_shape> compound = ICollision_shape::create_compound_shape_shared(create_info);
    const std::shared_ptr<ICollision_shape> sphere   = ICollision_shape::create_sphere_shape_shared(0.5f);
    const std::optional<float> gap   = ICollision_shape::get_penetration_depth(*compound, at(glm::vec3{0.0f}), *sphere, at(glm::vec3{0.0f}));
    const std::optional<float> child = ICollision_shape::get_penetration_depth(*compound, at(glm::vec3{0.0f}), *sphere, at(glm::vec3{3.0f, 0.8f, 0.0f}));
    ASSERT_TRUE(gap.has_value());
    ASSERT_TRUE(child.has_value());
    EXPECT_EQ(gap.value(), 0.0f);
    EXPECT_NEAR(child.value(), 0.2f, 2.0e-3f);
}

TEST(Penetration_depth, touching_a_mesh_is_no_penetration)
{
    const std::shared_ptr<ICollision_shape> mesh = make_cube_mesh();
    const std::shared_ptr<ICollision_shape> box  = ICollision_shape::create_box_shape_shared(glm::vec3{0.5f});
    // On top, beside at the same height, and beside half a box higher.
    for (const glm::vec3 position : {glm::vec3{0.5f, 1.5f, 0.5f}, glm::vec3{1.5f, 0.5f, 0.5f}, glm::vec3{1.5f, 1.0f, 0.5f}}) {
        const std::optional<float> depth = ICollision_shape::get_penetration_depth(*box, at(position), *mesh, at(glm::vec3{0.0f}));
        ASSERT_TRUE(depth.has_value());
        EXPECT_NEAR(depth.value(), 0.0f, 1.0e-3f) << position.x << ", " << position.y;
    }
}

TEST(Penetration_depth, random_boxes_match_the_separating_axis_depth)
{
    const glm::vec3 half_a{0.5f, 0.3f, 0.8f};
    const glm::vec3 half_b{0.4f, 0.6f, 0.2f};
    const std::shared_ptr<ICollision_shape> box_a = ICollision_shape::create_box_shape_shared(half_a);
    const std::shared_ptr<ICollision_shape> box_b = ICollision_shape::create_box_shape_shared(half_b);
    std::mt19937 random{1234};
    for (int i = 0; i < 2000; ++i) {
        const Transform pose_a = make_random_pose(random, 0.6f);
        const Transform pose_b = make_random_pose(random, 0.6f);
        std::array<glm::vec3, 15> axes{};
        for (int j = 0; j < 3; ++j) {
            axes[j]     = pose_a.basis[j];
            axes[j + 3] = pose_b.basis[j];
            for (int k = 0; k < 3; ++k) {
                axes[6 + (3 * j) + k] = glm::cross(pose_a.basis[j], pose_b.basis[k]);
            }
        }
        const std::array<glm::vec3, 8> corners_a = make_box_corners(half_a, pose_a);
        const std::array<glm::vec3, 8> corners_b = make_box_corners(half_b, pose_b);
        const float                expected = get_reference_depth(corners_a, corners_b, axes);
        const std::optional<float> depth    = ICollision_shape::get_penetration_depth(*box_a, pose_a, *box_b, pose_b);
        ASSERT_TRUE(depth.has_value());
        EXPECT_NEAR(depth.value(), expected, 0.005f) << "pair " << i;
    }
}

TEST(Penetration_depth, random_boxes_against_a_triangle_match_the_separating_axis_depth)
{
    const std::array<glm::vec3, 3> triangle{glm::vec3{-1.0f, 0.0f, -0.8f}, glm::vec3{0.2f, 0.0f, 1.0f}, glm::vec3{1.0f, 0.0f, -0.6f}};
    const std::array<uint32_t, 3>  indices {0, 1, 2};
    const std::shared_ptr<ICollision_shape> mesh = ICollision_shape::create_mesh_shape_shared(&triangle[0].x, 3, sizeof(glm::vec3), indices.data(), 1);
    const glm::vec3 half_extents{0.5f, 0.3f, 0.8f};
    const std::shared_ptr<ICollision_shape> box = ICollision_shape::create_box_shape_shared(half_extents);
    std::mt19937 random{4321};
    for (int i = 0; i < 2000; ++i) {
        Transform pose = make_random_pose(random, 1.5f);
        pose.origin.y = std::abs(pose.origin.y) + 0.01f; // in front of the triangle: Jolt ignores back faces
        std::array<glm::vec3, 13> axes{glm::vec3{0.0f, 1.0f, 0.0f}, pose.basis[0], pose.basis[1], pose.basis[2]};
        for (int j = 0; j < 3; ++j) {
            for (int k = 0; k < 3; ++k) {
                axes[4 + (3 * j) + k] = glm::cross(triangle[(j + 1) % 3] - triangle[j], pose.basis[k]);
            }
        }
        const float                expected = get_reference_depth(make_box_corners(half_extents, pose), triangle, axes);
        const std::optional<float> depth    = ICollision_shape::get_penetration_depth(*box, pose, *mesh, at(glm::vec3{0.0f}));
        ASSERT_TRUE(depth.has_value());
        EXPECT_NEAR(depth.value(), expected, 0.005f) << "pose " << i;
    }
}

TEST(Penetration_depth, a_capsule_core_inside_a_box_is_measured_to_the_nearest_face)
{
    const std::shared_ptr<ICollision_shape> box     = ICollision_shape::create_box_shape_shared(glm::vec3{1.0f});
    const std::shared_ptr<ICollision_shape> capsule = ICollision_shape::create_capsule_shape_shared(erhe::physics::Axis::X, 0.25f, 1.0f);
    const std::optional<float> inside  = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.0f}), *capsule, at(glm::vec3{0.0f, 0.8f, 0.0f}));
    const std::optional<float> shallow = ICollision_shape::get_penetration_depth(*box, at(glm::vec3{0.0f}), *capsule, at(glm::vec3{0.0f, 1.15f, 0.0f}));
    ASSERT_TRUE(inside.has_value());
    ASSERT_TRUE(shallow.has_value());
    EXPECT_NEAR(inside.value(), 0.45f, 5.0e-3f);
    EXPECT_NEAR(shallow.value(), 0.1f, 5.0e-3f);
}

// Of the hull and not of the points it is made of: one inside, or twice, changes nothing.
TEST(hull_reach, is_the_farthest_point_of_a_hull)
{
    const std::array<glm::vec3, 8> corners = make_box_corners(glm::vec3{1.0f, 2.0f, 3.0f}, at(glm::vec3{10.0f, 0.0f, 0.0f}));
    std::vector<glm::vec3>         points{corners.begin(), corners.end()};
    points.push_back(glm::vec3{10.0f, 0.5f, 0.0f});
    points.push_back(corners[0]);
    const std::shared_ptr<ICollision_shape> hull =
        ICollision_shape::create_convex_hull_shape_shared(&points.front().x, static_cast<int>(points.size()), sizeof(glm::vec3));
    ASSERT_TRUE(hull);
    const auto reach = [&hull](const glm::vec3 direction) { return hull->get_hull_reach(direction).value_or(0.0f); };
    EXPECT_NEAR(reach(glm::vec3{ 1.0f,  0.0f, 0.0f}), 11.0f, 1.0e-5f);
    EXPECT_NEAR(reach(glm::vec3{-1.0f,  0.0f, 0.0f}), -9.0f, 1.0e-5f);
    EXPECT_NEAR(reach(glm::vec3{ 0.0f, -1.0f, 0.0f}),  2.0f, 1.0e-5f);
    EXPECT_NEAR(reach(glm::vec3{ 0.0f,  0.6f, 0.8f}),  3.6f, 1.0e-5f);
    EXPECT_EQ(hull->get_hull_point_count(), 8);
    const std::shared_ptr<ICollision_shape> box = ICollision_shape::create_box_shape_shared(glm::vec3{1.0f});
    EXPECT_FALSE(box->get_hull_reach(glm::vec3{1.0f, 0.0f, 0.0f}).has_value());
    EXPECT_FALSE(box->get_hull_point_count().has_value());
}
