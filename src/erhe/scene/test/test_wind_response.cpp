#include "erhe_math/aabb.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace {

// Mirror of erhe_wind_node_displacement() in res/shaders/erhe_wind.glsl, for a node-space amplitude a.
auto node_displacement(const glm::vec3 p, const glm::vec2 a, const erhe::scene::Wind_response& response) -> glm::vec3
{
    const float length_0 = response.level0_length;
    const float c4       = response.level0_c4_share;
    const float c2       = 1.0f - c4;
    const float x        = std::max(p.y, 0.0f) / length_0;
    float u       = 0.0f;
    float u_slope = 0.0f;
    if (x <= 1.0f) {
        const float x2 = x * x;
        u       = (c2 * x2) + (c4 * x2 * x2);
        u_slope = (2.0f * c2 * x) + (4.0f * c4 * x2 * x);
    } else {
        u_slope = (2.0f * c2) + (4.0f * c4);
        u       = 1.0f + (u_slope * (x - 1.0f));
    }
    const float a2       = glm::dot(a, a);
    const float s        = std::sqrt(1.0f + (a2 * u_slope * u_slope));
    const float s_s1     = s * (s + 1.0f);
    const float qa       = glm::dot(glm::vec2{p.x, p.z}, a);
    const float lateral  = ((length_0 * u) / s) - ((qa * u_slope * u_slope) / s_s1);
    const float vertical = -(((length_0 * a2 * u * u_slope) / s_s1) + ((qa * u_slope) / s));
    return glm::vec3{a.x * lateral, vertical, a.y * lateral};
}

// Every corner of box, displaced by amplitudes up to the tip share in 16 directions, stays inside the padded box.
void expect_padding_holds(const erhe::math::Aabb& box, const erhe::scene::Wind_response& response)
{
    const float     padding  = response.get_node_padding(box);
    const glm::vec3 lo       = box.min - glm::vec3{padding};
    const glm::vec3 hi       = box.max + glm::vec3{padding};
    const float     tip      = response.get_max_tip_share();
    const float     slack    = 1.0e-5f * (1.0f + padding);
    const std::array<float, 4> magnitudes{0.25f, 0.5f, 0.75f, 1.0f};
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 p{
            ((corner & 1) != 0) ? box.max.x : box.min.x,
            ((corner & 2) != 0) ? box.max.y : box.min.y,
            ((corner & 4) != 0) ? box.max.z : box.min.z
        };
        for (int direction = 0; direction < 16; ++direction) {
            const float angle = (6.2831853f * static_cast<float>(direction)) / 16.0f;
            for (const float magnitude : magnitudes) {
                const glm::vec2 a     = (tip * magnitude) * glm::vec2{std::cos(angle), std::sin(angle)};
                const glm::vec3 moved = p + node_displacement(p, a, response);
                for (int axis = 0; axis < 3; ++axis) {
                    EXPECT_GE(moved[axis], lo[axis] - slack) << "corner " << corner << " direction " << direction;
                    EXPECT_LE(moved[axis], hi[axis] + slack) << "corner " << corner << " direction " << direction;
                }
            }
        }
    }
}

TEST(Wind_response, padded_box_holds_the_displaced_corners)
{
    const std::array<float, 3> flexibilities{0.15f, 0.5f, 1.0f};
    const std::array<float, 2> c4_shares{erhe::scene::c_wind_c4_share_taper_0_05, erhe::scene::c_wind_c4_share_taper_0_3};
    for (const float flexibility : flexibilities) {
        for (const float c4_share : c4_shares) {
            const erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = flexibility, .level0_c4_share = c4_share};
            // A box within the plant height, and one that reaches above it (the straight tip extension).
            expect_padding_holds(erhe::math::Aabb{.min = glm::vec3{-0.8f, 0.0f, -0.6f}, .max = glm::vec3{0.7f, 2.0f, 0.9f}}, response);
            expect_padding_holds(erhe::math::Aabb{.min = glm::vec3{-1.5f, -0.2f, -1.5f}, .max = glm::vec3{1.5f, 2.6f, 1.5f}}, response);
        }
    }
}

// The bounds padding: none without flexibility, growing with it, below the saturation limit.
TEST(Wind_response, node_padding_bounds_the_level_0_motion)
{
    const erhe::math::Aabb box{.min = glm::vec3{-0.5f, 0.0f, -0.5f}, .max = glm::vec3{0.5f, 2.0f, 0.5f}};
    erhe::scene::Wind_response response{.level0_length = 2.0f, .level0_flexibility = 0.0f};
    EXPECT_EQ(response.get_node_padding(box), 0.0f);
    response.level0_flexibility = 0.1f;
    const float stiff = response.get_node_padding(box);
    response.level0_flexibility = 1.0f;
    const float flexible = response.get_node_padding(box);
    EXPECT_GT(stiff, 0.0f);
    EXPECT_GT(flexible, stiff);
    EXPECT_LE(response.get_max_tip_share(), erhe::scene::c_wind_max_tip_share);
    // The tip moves at most the tip share of the length along and across the axis.
    EXPECT_GE(flexible, 2.0f * response.get_max_tip_share() * 2.0f);
}

} // anonymous namespace

// Static content for the PVS and lightmap bakes: neither a skin nor a wind response.
TEST(Static_shape, excludes_skinned_and_wind_meshes)
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("mesh");
    EXPECT_TRUE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(erhe::scene::Wind_response{.level0_length = 2.0f, .level0_flexibility = 0.5f});
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(std::nullopt);
    EXPECT_TRUE(erhe::scene::is_static_shape(*mesh));
    mesh->skin = std::make_shared<erhe::scene::Skin>();
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
    mesh->set_wind_response(erhe::scene::Wind_response{.level0_length = 2.0f, .level0_flexibility = 0.5f});
    EXPECT_FALSE(erhe::scene::is_static_shape(*mesh));
}
