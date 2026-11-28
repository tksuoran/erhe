#include "erhe_terrain/terrain_raycast.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace {

using erhe::terrain::Fill_kind;
using erhe::terrain::Ray_face;
using erhe::terrain::Ray_hit;
using erhe::terrain::Region_fill;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;
using erhe::terrain::intersect_ray;

constexpr float c_unlimited = std::numeric_limits<float>::infinity();

void fill_flat(Terrain_data& terrain, const glm::ivec2 region, const float height)
{
    terrain.add_region(region);
    erhe::terrain::fill_region(terrain, region, Region_fill{.kind = Fill_kind::flat, .height = height});
}

// Reference: the nearest hit over every triangle of every quad, two sided.
auto brute_force_distance(const Terrain_data& terrain, const glm::vec3 origin, const glm::vec3 direction) -> std::optional<double>
{
    const glm::dvec3       o{origin};
    const glm::dvec3       d = glm::normalize(glm::dvec3{direction});
    const double           s = terrain.get_sample_spacing();
    const Sample_rectangle bounds = terrain.get_allocated_bounds();
    std::optional<double>  nearest;
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            if (!terrain.has_quad(glm::ivec2{i, j})) {
                continue;
            }
            const auto corner = [&](const int di, const int dj) -> glm::dvec3 {
                return glm::dvec3{(i + di) * s, *terrain.find_sample(glm::ivec2{i + di, j + dj}), (j + dj) * s};
            };
            const std::array<std::array<glm::dvec3, 3>, 2> triangles{{
                {corner(0, 0), corner(0, 1), corner(1, 1)},
                {corner(0, 0), corner(1, 1), corner(1, 0)}
            }};
            for (const std::array<glm::dvec3, 3>& t : triangles) {
                const glm::dvec3 e1  = t[1] - t[0];
                const glm::dvec3 e2  = t[2] - t[0];
                const glm::dvec3 p   = glm::cross(d, e2);
                const double     det = glm::dot(e1, p);
                if (det == 0.0) {
                    continue;
                }
                const glm::dvec3 tv = o - t[0];
                const double     u  = glm::dot(tv, p) / det;
                const glm::dvec3 q  = glm::cross(tv, e1);
                const double     v  = glm::dot(d, q) / det;
                const double     distance = glm::dot(e2, q) / det;
                if ((u < -1.0e-9) || (v < -1.0e-9) || ((u + v) > (1.0 + 1.0e-9)) || (distance < 0.0)) {
                    continue;
                }
                if (!nearest.has_value() || (distance < nearest.value())) {
                    nearest = distance;
                }
            }
        }
    }
    return nearest;
}

// A small deterministic generator, so the ray set is the same on every run.
class Lcg
{
public:
    auto next(const float low, const float high) -> float
    {
        m_state = (m_state * 6364136223846793005ull) + 1442695040888963407ull;
        const float unit = static_cast<float>(m_state >> 40) / static_cast<float>(1ull << 24);
        return low + ((high - low) * unit);
    }

private:
    std::uint64_t m_state{12345u};
};

// The hit lies on the surface get_height() reports and agrees with the brute force reference.
void expect_agreement(const Terrain_data& terrain, const glm::vec3 origin, const glm::vec3 direction, int& hit_count, int& back_count)
{
    const std::optional<Ray_hit> hit       = intersect_ray(terrain, origin, direction, c_unlimited);
    const std::optional<double>  reference = brute_force_distance(terrain, origin, direction);
    ASSERT_EQ(hit.has_value(), reference.has_value()) << "origin " << origin.x << " " << origin.y << " " << origin.z;
    if (!hit.has_value()) {
        return;
    }
    ++hit_count;
    EXPECT_NEAR(hit->distance, reference.value(), 1.0e-3);
    const std::optional<float> height = terrain.get_height(glm::vec2{hit->position.x, hit->position.z});
    ASSERT_TRUE(height.has_value());
    EXPECT_NEAR(hit->position.y, height.value(), 1.0e-3f);
    const glm::vec3 expected_position = origin + (glm::normalize(direction) * hit->distance);
    EXPECT_NEAR(glm::length(hit->position - expected_position), 0.0f, 1.0e-3f);
    EXPECT_GT(hit->normal.y, 0.0f);
    EXPECT_NEAR(glm::length(hit->normal), 1.0f, 1.0e-5f);
    const bool facing = glm::dot(direction, hit->normal) < 0.0f;
    EXPECT_EQ(hit->face, facing ? Ray_face::front : Ray_face::back);
    if (hit->face == Ray_face::back) {
        ++back_count;
    }
}

TEST(Terrain_raycast, flat_terrain_straight_down)
{
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 5.0f);
    // The direction need not be unit length: the distance is in metres.
    const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{10.3f, 20.0f, 7.6f}, glm::vec3{0.0f, -3.0f, 0.0f}, c_unlimited);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, 15.0f, 1.0e-5f);
    EXPECT_NEAR(hit->position.x, 10.3f, 1.0e-5f);
    EXPECT_NEAR(hit->position.y,  5.0f, 1.0e-5f);
    EXPECT_NEAR(hit->position.z,  7.6f, 1.0e-5f);
    EXPECT_NEAR(hit->normal.y, 1.0f, 1.0e-6f);
    EXPECT_EQ(hit->face, Ray_face::front);

    // Pointing away from the surface, a ray misses.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{10.3f, 20.0f, 7.6f}, glm::vec3{0.0f, 1.0f, 0.0f}, c_unlimited).has_value());
    // Beside the terrain and over the far edge's missing quad column, a ray straight down misses.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{-0.5f, 20.0f, 7.6f}, glm::vec3{0.0f, -1.0f, 0.0f}, c_unlimited).has_value());
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{63.5f, 20.0f, 7.6f}, glm::vec3{0.0f, -1.0f, 0.0f}, c_unlimited).has_value());
}

TEST(Terrain_raycast, from_below_hits_the_back_face)
{
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 5.0f);
    const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{30.5f, -2.0f, 40.25f}, glm::vec3{0.0f, 1.0f, 0.0f}, c_unlimited);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, 7.0f, 1.0e-5f);
    EXPECT_NEAR(hit->position.y, 5.0f, 1.0e-5f);
    EXPECT_NEAR(hit->normal.y, 1.0f, 1.0e-6f);
    EXPECT_EQ(hit->face, Ray_face::back);
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{30.5f, -2.0f, 40.25f}, glm::vec3{0.0f, -1.0f, 0.0f}, c_unlimited).has_value());

    // An oblique ray from below.
    const std::optional<Ray_hit> oblique = intersect_ray(terrain, glm::vec3{10.0f, 1.0f, 10.0f}, glm::vec3{1.0f, 1.0f, 0.5f}, c_unlimited);
    ASSERT_TRUE(oblique.has_value());
    EXPECT_NEAR(oblique->position.x, 14.0f, 1.0e-4f);
    EXPECT_NEAR(oblique->position.y,  5.0f, 1.0e-4f);
    EXPECT_NEAR(oblique->position.z, 12.0f, 1.0e-4f);
    EXPECT_EQ(oblique->face, Ray_face::back);
}

TEST(Terrain_raycast, maximum_distance_and_invalid_input)
{
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 0.0f);
    const glm::vec3 origin{20.0f, 10.0f, 20.0f};
    const glm::vec3 down{0.0f, -1.0f, 0.0f};
    EXPECT_FALSE(intersect_ray(terrain, origin, down, 9.5f).has_value());
    EXPECT_TRUE (intersect_ray(terrain, origin, down, 10.5f).has_value());
    EXPECT_TRUE (intersect_ray(terrain, origin, down, c_unlimited).has_value());
    EXPECT_FALSE(intersect_ray(terrain, origin, down, -1.0f).has_value());
    EXPECT_FALSE(intersect_ray(terrain, origin, down, std::numeric_limits<float>::quiet_NaN()).has_value());
    EXPECT_FALSE(intersect_ray(terrain, origin, glm::vec3{0.0f}, c_unlimited).has_value());
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{std::numeric_limits<float>::quiet_NaN(), 10.0f, 20.0f}, down, c_unlimited).has_value());
    EXPECT_FALSE(intersect_ray(terrain, origin, glm::vec3{0.0f, -std::numeric_limits<float>::infinity(), 0.0f}, c_unlimited).has_value());
    // A ray starting on the surface hits at distance 0.
    const std::optional<Ray_hit> on_surface = intersect_ray(terrain, glm::vec3{20.0f, 0.0f, 20.0f}, down, 0.0f);
    ASSERT_TRUE(on_surface.has_value());
    EXPECT_EQ(on_surface->distance, 0.0f);

    // Origins far beyond the int range of grid coordinates.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{1.0e30f, 10.0f, 20.0f}, down, c_unlimited).has_value());
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{20.0f, 10.0f, -1.0e30f}, glm::vec3{0.0f, -1.0f, 1.0f}, c_unlimited).has_value());
    const std::optional<Ray_hit> from_afar = intersect_ray(terrain, glm::vec3{-1.0e30f, 10.0f, 20.5f}, glm::vec3{1.0f, 0.0f, 0.0f}, c_unlimited);
    EXPECT_FALSE(from_afar.has_value());
    const std::optional<Ray_hit> high_above = intersect_ray(terrain, glm::vec3{20.25f, 1.0e30f, 20.5f}, down, c_unlimited);
    ASSERT_TRUE(high_above.has_value());
    EXPECT_NEAR(high_above->position.y, 0.0f, 1.0e-3f);

    Terrain_data empty{1.0f, 64};
    EXPECT_FALSE(intersect_ray(empty, origin, down, c_unlimited).has_value());
}

TEST(Terrain_raycast, rays_on_grid_lines_and_far_edges)
{
    // A lone region of 64 samples draws quads 0 .. 62: the lines x = 63 and z = 63 are its far edges.
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 0.0f);
    const glm::vec3 down{0.0f, -1.0f, 0.0f};
    for (const glm::vec2 point : {glm::vec2{63.0f, 10.0f}, glm::vec2{10.0f, 63.0f}, glm::vec2{63.0f, 63.0f}, glm::vec2{0.0f, 0.0f}, glm::vec2{20.0f, 30.0f}}) {
        const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{point.x, 4.0f, point.y}, down, c_unlimited);
        ASSERT_TRUE(hit.has_value()) << point.x << " " << point.y;
        EXPECT_TRUE(terrain.get_height(point).has_value());
        EXPECT_NEAR(hit->distance, 4.0f, 1.0e-5f);
    }
    // Rays running along the far edge lines, parallel to the grid.
    const std::optional<Ray_hit> along_x = intersect_ray(terrain, glm::vec3{10.0f, 1.0f, 63.0f}, glm::vec3{1.0f, -0.1f, 0.0f}, c_unlimited);
    ASSERT_TRUE(along_x.has_value());
    EXPECT_NEAR(along_x->position.x, 20.0f, 1.0e-4f);
    const std::optional<Ray_hit> along_z = intersect_ray(terrain, glm::vec3{63.0f, 1.0f, 50.0f}, glm::vec3{0.0f, -0.1f, -1.0f}, c_unlimited);
    ASSERT_TRUE(along_z.has_value());
    EXPECT_NEAR(along_z->position.z, 40.0f, 1.0e-4f);
    // Beyond the far edge no quad lies under the line.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{10.0f, 1.0f, 63.5f}, glm::vec3{1.0f, -0.1f, 0.0f}, c_unlimited).has_value());
}

TEST(Terrain_raycast, ray_entering_from_outside)
{
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 0.0f);
    // From 100 m beside the terrain, descending to the surface at x = 11.11.
    const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{-100.0f, 10.0f, 30.5f}, glm::vec3{1.0f, -0.09f, 0.0f}, c_unlimited);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->position.x, (10.0f / 0.09f) - 100.0f, 1.0e-3f);
    EXPECT_NEAR(hit->position.z, 30.5f, 1.0e-5f);
    // Entering from the high corner, moving toward -x and -z.
    const std::optional<Ray_hit> back = intersect_ray(terrain, glm::vec3{200.0f, 10.0f, 180.0f}, glm::vec3{-1.0f, -0.0625f, -1.0f}, c_unlimited);
    ASSERT_TRUE(back.has_value());
    EXPECT_NEAR(back->position.x, 40.0f, 1.0e-3f);
    EXPECT_NEAR(back->position.y,  0.0f, 1.0e-4f);
    EXPECT_NEAR(back->position.z, 20.0f, 1.0e-3f);
}

TEST(Terrain_raycast, unallocated_quads_have_no_hit)
{
    // Regions 0 and 2 of a row, region 1 missing.
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 0.0f);
    fill_flat(terrain, glm::ivec2{2, 0}, 0.0f);
    const glm::vec3 down{0.0f, -1.0f, 0.0f};
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{100.0f, 5.0f, 10.0f}, down, c_unlimited).has_value());
    // The quads from sample 63 to 64 need region 1.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{63.5f, 5.0f, 10.0f}, down, c_unlimited).has_value());
    // A ray that would meet the plane in the gap passes it and meets nothing.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{70.0f, 1.0f, 10.0f}, glm::vec3{1.0f, -0.1f, 0.0f}, c_unlimited).has_value());
    // A ray over the gap meets region 2.
    const std::optional<Ray_hit> far_hit = intersect_ray(terrain, glm::vec3{70.0f, 8.0f, 10.0f}, glm::vec3{1.0f, -0.1f, 0.0f}, c_unlimited);
    ASSERT_TRUE(far_hit.has_value());
    EXPECT_NEAR(far_hit->position.x, 150.0f, 1.0e-3f);

    // The corner quad of four regions exists only with all four.
    Terrain_data corner{1.0f, 64};
    fill_flat(corner, glm::ivec2{0, 0}, 0.0f);
    fill_flat(corner, glm::ivec2{1, 0}, 0.0f);
    fill_flat(corner, glm::ivec2{0, 1}, 0.0f);
    EXPECT_FALSE(intersect_ray(corner, glm::vec3{63.5f, 5.0f, 63.5f}, down, c_unlimited).has_value());
    fill_flat(corner, glm::ivec2{1, 1}, 0.0f);
    EXPECT_TRUE(intersect_ray(corner, glm::vec3{63.5f, 5.0f, 63.5f}, down, c_unlimited).has_value());
}

TEST(Terrain_raycast, sparse_regions)
{
    // Two regions 3000 regions apart: the walk covers the two regions, not the gap.
    Terrain_data terrain{1.0f, 64};
    fill_flat(terrain, glm::ivec2{0, 0}, 0.0f);
    fill_flat(terrain, glm::ivec2{3000, 0}, 0.0f);
    const float target = (3000.0f * 64.0f) + 30.0f;
    const float slope  = 5.0f / (target + 10.0f);
    const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{-10.0f, 5.0f, 10.0f}, glm::vec3{1.0f, -slope, 0.0f}, c_unlimited);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->position.x, target, 0.05f);
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{100000.0f, 5.0f, 10.0f}, glm::vec3{0.0f, -1.0f, 0.0f}, c_unlimited).has_value());
    // A ray along the gap that never descends far enough misses at any distance.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{-10.0f, 5.0f, 10.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, c_unlimited).has_value());
    // The maximum distance stops the ray before the far region.
    EXPECT_FALSE(intersect_ray(terrain, glm::vec3{-10.0f, 5.0f, 10.0f}, glm::vec3{1.0f, -slope, 0.0f}, 1000.0f).has_value());
}

TEST(Terrain_raycast, agrees_at_the_quad_diagonal)
{
    // Corners 00 = 0, 10 = 1, 01 = -1, 11 = 2: the diagonal from 00 to 11 is a crease the two triangles share.
    Terrain_data terrain{1.0f, 64};
    erhe::terrain::Region& region = terrain.add_region(glm::ivec2{0, 0});
    region.set_height(1, 0,  1.0f);
    region.set_height(0, 1, -1.0f);
    region.set_height(1, 1,  2.0f);
    const glm::vec3 down{0.0f, -1.0f, 0.0f};
    for (int k = 1; k < 8; ++k) {
        const float t = static_cast<float>(k) / 8.0f;
        const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{t, 10.0f, t}, down, c_unlimited);
        ASSERT_TRUE(hit.has_value());
        EXPECT_NEAR(hit->position.y, 2.0f * t, 1.0e-5f);
        EXPECT_NEAR(terrain.get_height(glm::vec2{t, t}).value(), 2.0f * t, 1.0e-6f);
    }
    // Each side of the diagonal has its triangle's normal: (00, 11, 10) below it in z, (00, 01, 11) above.
    const std::optional<Ray_hit> low_side  = intersect_ray(terrain, glm::vec3{0.75f, 10.0f, 0.25f}, down, c_unlimited);
    const std::optional<Ray_hit> high_side = intersect_ray(terrain, glm::vec3{0.25f, 10.0f, 0.75f}, down, c_unlimited);
    ASSERT_TRUE(low_side.has_value());
    ASSERT_TRUE(high_side.has_value());
    EXPECT_NEAR(low_side ->position.y, terrain.get_height(glm::vec2{0.75f, 0.25f}).value(), 1.0e-5f);
    EXPECT_NEAR(high_side->position.y, terrain.get_height(glm::vec2{0.25f, 0.75f}).value(), 1.0e-5f);
    const glm::vec3 low_normal  = glm::normalize(glm::vec3{-1.0f, 1.0f, -1.0f});
    const glm::vec3 high_normal = glm::normalize(glm::vec3{-3.0f, 1.0f,  1.0f});
    EXPECT_NEAR(glm::length(low_side ->normal - low_normal),  0.0f, 1.0e-5f);
    EXPECT_NEAR(glm::length(high_side->normal - high_normal), 0.0f, 1.0e-5f);
    // Oblique rays crossing the diagonal.
    int hits  = 0;
    int backs = 0;
    Lcg random;
    for (int n = 0; n < 200; ++n) {
        const glm::vec3 target{random.next(0.0f, 1.0f), 0.0f, random.next(0.0f, 1.0f)};
        const glm::vec3 origin{random.next(-2.0f, 3.0f), random.next(3.0f, 6.0f), random.next(-2.0f, 3.0f)};
        expect_agreement(terrain, origin, target - origin, hits, backs);
    }
    EXPECT_GT(hits, 150);
}

TEST(Terrain_raycast, agrees_with_get_height_on_noise)
{
    // Two noise regions at 0.5 m spacing, at negative and positive x.
    Terrain_data terrain{0.5f, 64};
    const Region_fill fill{
        .kind   = Fill_kind::noise,
        .height = 0.0f,
        .noise  = erhe::terrain::Noise_parameters{.amplitude = 6.0f, .feature_size = 12.0f, .octave_count = 4, .seed = 99u}
    };
    for (const glm::ivec2 region : {glm::ivec2{-1, 0}, glm::ivec2{0, 0}}) {
        terrain.add_region(region);
        erhe::terrain::fill_region(terrain, region, fill);
    }
    Lcg random;
    int hits  = 0;
    int backs = 0;
    for (int n = 0; n < 300; ++n) {
        // Rays from above toward a point near the terrain, and rays from below upward.
        const glm::vec3 target{random.next(-40.0f, 40.0f), random.next(-3.0f, 3.0f), random.next(-5.0f, 37.0f)};
        const bool      below = (n % 3) == 0;
        const glm::vec3 origin{random.next(-60.0f, 60.0f), below ? random.next(-30.0f, -15.0f) : random.next(10.0f, 40.0f), random.next(-20.0f, 50.0f)};
        expect_agreement(terrain, origin, target - origin, hits, backs);
    }
    // Rays parallel to the grid lines, on a line (z = 12) and between lines.
    for (const float z : {12.0f, 12.25f, 0.0f}) {
        for (const float y : {1.0f, 3.0f, 6.0f}) {
            expect_agreement(terrain, glm::vec3{-50.0f, y, z}, glm::vec3{1.0f, -0.05f, 0.0f}, hits, backs);
            expect_agreement(terrain, glm::vec3{50.0f, y, z}, glm::vec3{-1.0f, -0.05f, 0.0f}, hits, backs);
        }
    }
    for (const float x : {-7.5f, 7.0f, 7.3f}) {
        expect_agreement(terrain, glm::vec3{x, 4.0f, -20.0f}, glm::vec3{0.0f, -0.05f, 1.0f}, hits, backs);
        expect_agreement(terrain, glm::vec3{x, 4.0f, 50.0f}, glm::vec3{0.0f, -0.05f, -1.0f}, hits, backs);
    }
    // Vertical rays, on sample points and between them.
    for (const glm::vec2 point : {glm::vec2{-31.5f, 0.0f}, glm::vec2{0.0f, 10.0f}, glm::vec2{13.3f, 20.7f}, glm::vec2{31.5f, 31.5f}}) {
        expect_agreement(terrain, glm::vec3{point.x, 50.0f, point.y}, glm::vec3{0.0f, -1.0f, 0.0f}, hits, backs);
        expect_agreement(terrain, glm::vec3{point.x, -50.0f, point.y}, glm::vec3{0.0f, 1.0f, 0.0f}, hits, backs);
    }
    EXPECT_GT(hits, 200);
    EXPECT_GT(backs, 50);
}

TEST(Terrain_raycast, negative_coordinates_and_spacing)
{
    // h = 0.5 x + 0.25 z on a spacing of 2 m in region (-1, -1).
    Terrain_data terrain{2.0f, 64};
    erhe::terrain::Region& region = terrain.add_region(glm::ivec2{-1, -1});
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            const float x = static_cast<float>(i - 64) * 2.0f;
            const float z = static_cast<float>(j - 64) * 2.0f;
            region.set_height(i, j, (0.5f * x) + (0.25f * z));
        }
    }
    const std::optional<Ray_hit> hit = intersect_ray(terrain, glm::vec3{-30.3f, 100.0f, -50.7f}, glm::vec3{0.0f, -1.0f, 0.0f}, c_unlimited);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->position.y, (0.5f * -30.3f) + (0.25f * -50.7f), 1.0e-4f);
    const glm::vec3 expected_normal = glm::normalize(glm::vec3{-0.5f, 1.0f, -0.25f});
    EXPECT_NEAR(glm::length(hit->normal - expected_normal), 0.0f, 1.0e-5f);
    int hits  = 0;
    int backs = 0;
    Lcg random;
    for (int n = 0; n < 50; ++n) {
        const float     tx = random.next(-120.0f, 0.0f);
        const float     tz = random.next(-120.0f, 0.0f);
        const glm::vec3 target{tx, (0.5f * tx) + (0.25f * tz), tz};
        const glm::vec3 origin{random.next(-150.0f, 20.0f), random.next(20.0f, 60.0f), random.next(-150.0f, 20.0f)};
        expect_agreement(terrain, origin, target - origin, hits, backs);
    }
    EXPECT_GT(hits, 30);
}

}
