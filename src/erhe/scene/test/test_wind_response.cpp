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

// Mirror of erhe_wind_beam_displacement() in res/shaders/erhe_wind.glsl: (deflection 1, axis, deflection 2).
auto beam_displacement(const float beam_length, const float x, const glm::vec3 q, const glm::vec2 a, const float c4) -> glm::vec3
{
    const float c2 = 1.0f - c4;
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
    const float a2      = glm::dot(a, a);
    const float s       = std::sqrt(1.0f + (a2 * u_slope * u_slope));
    const float s_s1    = s * (s + 1.0f);
    const float qa      = glm::dot(glm::vec2{q.x, q.z}, a);
    const float slope2  = u_slope * u_slope;
    const float lateral = ((beam_length * u) / s) - ((qa * slope2) / s_s1) + ((q.y * u_slope) / s);
    const float axial   = -(((beam_length * a2 * u * u_slope) / s_s1) + ((qa * u_slope) / s) + ((q.y * a2 * slope2) / s_s1));
    return glm::vec3{a.x * lateral, axial, a.y * lateral};
}

// Mirror of erhe_wind_node_displacement(), for a node-space amplitude a.
auto node_displacement(const glm::vec3 p, const glm::vec2 a, const erhe::scene::Wind_response& response) -> glm::vec3
{
    const float x = std::max(p.y, 0.0f) / response.level0_length;
    return beam_displacement(response.level0_length, x, glm::vec3{p.x, 0.0f, p.z}, a, response.level0_c4_share);
}

// Mirror of erhe_wind_branch_displacement() past the spectrum, for a branch amplitude a.
auto branch_displacement(const glm::vec3 p, const glm::vec3 root, const glm::vec3 tip, const float w1, const glm::vec2 a, const float c4) -> glm::vec3
{
    const float     beam_length = glm::length(tip - root);
    const glm::vec3 t           = (tip - root) / beam_length;
    const glm::vec3 reference   = (std::abs(t.y) < 0.99f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
    const glm::vec3 e1          = glm::normalize(glm::cross(reference, t));
    const glm::vec3 e2          = glm::cross(t, e1);
    const glm::vec3 offset      = p - (root + (t * (beam_length * w1)));
    const glm::vec3 d           = beam_displacement(beam_length, w1, glm::vec3{glm::dot(offset, e1), glm::dot(offset, t), glm::dot(offset, e2)}, a, c4);
    return (e1 * d.x) + (t * d.y) + (e2 * d.z);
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

// Level 1 then level 0 (W1): branches with roots and tips inside the box, every w1 and amplitude up to the
// level 1 tip share, then level 0 up to its tip share, move every sampled point of the box inside the padded box.
TEST(Wind_response, node_padding_bounds_the_level_1_motion)
{
    const erhe::math::Aabb box{.min = glm::vec3{-1.2f, 0.0f, -1.0f}, .max = glm::vec3{1.1f, 3.0f, 1.3f}};
    const std::array<glm::vec3, 3> roots{glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.1f, 1.8f, -0.1f}, glm::vec3{0.0f, 2.2f, 0.0f}};
    const std::array<glm::vec3, 3> tips {glm::vec3{1.1f, 1.6f, 0.2f}, glm::vec3{-1.2f, 2.4f, 1.3f}, glm::vec3{0.0f, 3.0f, 0.05f}};
    for (const float level1_flexibility : {0.3f, 1.0f}) {
        erhe::scene::Wind_response response{
            .level0_length      = 3.0f,
            .level0_flexibility = 0.5f,
            .level0_c4_share    = erhe::scene::c_wind_c4_share_taper_0_1,
            .level1_flexibility = level1_flexibility,
            .level1_c4_share    = erhe::scene::c_wind_c4_share_taper_0_05
        };
        for (std::size_t i = 0; i < roots.size(); ++i) {
            response.level1_length = std::max(response.level1_length, glm::length(tips[i] - roots[i]));
        }
        const float     padding = response.get_node_padding(box);
        const glm::vec3 lo      = box.min - glm::vec3{padding};
        const glm::vec3 hi      = box.max + glm::vec3{padding};
        const float     slack   = 1.0e-5f * (1.0f + padding);
        const float     tip0    = response.get_max_tip_share();
        const float     tip1    = response.get_max_level1_tip_share();
        EXPECT_GT(tip1, 0.0f);
        EXPECT_LE(tip1, erhe::scene::c_wind_level1_max_tip_share);
        erhe::scene::Wind_response level0_only = response;
        level0_only.level1_length = 0.0f;
        EXPECT_GT(padding, level0_only.get_node_padding(box));
        for (std::size_t branch = 0; branch < roots.size(); ++branch) {
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 p{
                    ((corner & 1) != 0) ? box.max.x : box.min.x,
                    ((corner & 2) != 0) ? box.max.y : box.min.y,
                    ((corner & 4) != 0) ? box.max.z : box.min.z
                };
                for (const float w1 : {0.0f, 0.3f, 0.7f, 1.0f}) {
                    for (int direction = 0; direction < 8; ++direction) {
                        const float     angle = (6.2831853f * static_cast<float>(direction)) / 8.0f;
                        const glm::vec2 a1    = tip1 * glm::vec2{std::cos(angle), std::sin(angle)};
                        const glm::vec3 p1    = p + branch_displacement(p, roots[branch], tips[branch], w1, a1, response.level1_c4_share);
                        for (int direction0 = 0; direction0 < 8; ++direction0) {
                            const float     angle0 = (6.2831853f * static_cast<float>(direction0)) / 8.0f;
                            const glm::vec2 a0     = tip0 * glm::vec2{std::cos(angle0), std::sin(angle0)};
                            const glm::vec3 moved  = p1 + node_displacement(p1, a0, response);
                            for (int axis = 0; axis < 3; ++axis) {
                                EXPECT_GE(moved[axis], lo[axis] - slack) << "branch " << branch << " corner " << corner;
                                EXPECT_LE(moved[axis], hi[axis] + slack) << "branch " << branch << " corner " << corner;
                            }
                        }
                    }
                }
            }
        }
    }
}

// w1 = 0 moves nothing at level 1, and a zero amplitude leaves the point where it is.
TEST(Wind_response, level_1_is_zero_at_the_root_and_for_zero_amplitude)
{
    const glm::vec3 root{0.1f, 1.0f, 0.0f};
    const glm::vec3 tip {1.0f, 1.5f, 0.3f};
    const glm::vec3 p   {0.2f, 1.1f, 0.15f};
    EXPECT_EQ(branch_displacement(p, root, tip, 0.0f, glm::vec2{0.3f, -0.2f}, erhe::scene::c_wind_c4_share_taper_0_1), glm::vec3{0.0f});
    const glm::vec3 still = p + branch_displacement(p, root, tip, 0.6f, glm::vec2{0.0f}, erhe::scene::c_wind_c4_share_taper_0_1);
    EXPECT_EQ(still, p);
    EXPECT_GT(glm::length(branch_displacement(p, root, tip, 0.6f, glm::vec2{0.3f, -0.2f}, erhe::scene::c_wind_c4_share_taper_0_1)), 0.0f);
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
