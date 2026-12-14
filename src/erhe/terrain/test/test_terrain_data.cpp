#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <glm/gtc/noise.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

using erhe::terrain::Fill_kind;
using erhe::terrain::Region_fill;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;

TEST(Terrain_data, floor_div_of_negative_coordinates)
{
    EXPECT_EQ(erhe::terrain::floor_div(  0, 64),  0);
    EXPECT_EQ(erhe::terrain::floor_div( 63, 64),  0);
    EXPECT_EQ(erhe::terrain::floor_div( 64, 64),  1);
    EXPECT_EQ(erhe::terrain::floor_div( -1, 64), -1);
    EXPECT_EQ(erhe::terrain::floor_div(-64, 64), -1);
    EXPECT_EQ(erhe::terrain::floor_div(-65, 64), -2);
}

TEST(Terrain_data, region_lookup_with_negative_coordinates)
{
    Terrain_data terrain{1.0f, 64};
    EXPECT_EQ(terrain.get_region_of_sample(glm::ivec2{  0,   0}), glm::ivec2( 0,  0));
    EXPECT_EQ(terrain.get_region_of_sample(glm::ivec2{ -1,   0}), glm::ivec2(-1,  0));
    EXPECT_EQ(terrain.get_region_of_sample(glm::ivec2{-64, -65}), glm::ivec2(-1, -2));
    EXPECT_EQ(terrain.get_region_of_sample(glm::ivec2{ 63, -64}), glm::ivec2( 0, -1));

    erhe::terrain::Region& region = terrain.add_region(glm::ivec2{-1, -1});
    region.set_height(63, 63, 7.0f);
    region.set_height( 0,  0, 3.0f);
    const float* corner = terrain.find_sample(glm::ivec2{-1, -1});
    ASSERT_NE(corner, nullptr);
    EXPECT_EQ(*corner, 7.0f);
    const float* first = terrain.find_sample(glm::ivec2{-64, -64});
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(*first, 3.0f);
    EXPECT_EQ(terrain.find_sample(glm::ivec2{0, 0}), nullptr);
    EXPECT_EQ(terrain.find_sample(glm::ivec2{-65, -1}), nullptr);
    EXPECT_EQ(terrain.get_region_sample_rectangle(glm::ivec2{-1, -1}), (Sample_rectangle{.min = {-64, -64}, .max = {0, 0}}));
}

TEST(Terrain_data, quad_existence_at_region_borders)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    // A lone region of 64 samples per side draws 63 quads per side.
    EXPECT_TRUE (terrain.has_quad(glm::ivec2{ 0,  0}));
    EXPECT_TRUE (terrain.has_quad(glm::ivec2{62, 62}));
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{63,  0}));
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{ 0, 63}));
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{-1,  0}));

    // A neighbour region joins without a seam.
    terrain.add_region(glm::ivec2{1, 0});
    EXPECT_TRUE (terrain.has_quad(glm::ivec2{63,  0}));
    EXPECT_TRUE (terrain.has_quad(glm::ivec2{63, 62}));
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{63, 63}));
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{127, 0}));

    // The quad at a four region corner needs all four.
    terrain.add_region(glm::ivec2{0, 1});
    EXPECT_FALSE(terrain.has_quad(glm::ivec2{63, 63}));
    terrain.add_region(glm::ivec2{1, 1});
    EXPECT_TRUE (terrain.has_quad(glm::ivec2{63, 63}));
}

TEST(Terrain_data, add_insert_remove_region)
{
    Terrain_data terrain{0.5f, 128};
    terrain.add_region(glm::ivec2{2, -3});
    EXPECT_EQ(terrain.get_region_count(), 1u);
    EXPECT_EQ(terrain.get_sample_count(), 128u * 128u);
    std::unique_ptr<erhe::terrain::Region> removed = terrain.remove_region(glm::ivec2{2, -3});
    ASSERT_TRUE(removed);
    EXPECT_EQ(terrain.get_region_count(), 0u);
    EXPECT_FALSE(terrain.remove_region(glm::ivec2{2, -3}));
    terrain.insert_region(glm::ivec2{5, 5}, std::move(removed));
    EXPECT_NE(terrain.find_region(glm::ivec2{5, 5}), nullptr);
    EXPECT_EQ(terrain.get_allocated_bounds(), (Sample_rectangle{.min = {640, 640}, .max = {768, 768}}));
}

TEST(Terrain_data, flat_fill)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, Region_fill{.kind = Fill_kind::flat, .height = 12.5f});
    float lowest  = 0.0f;
    float highest = 0.0f;
    ASSERT_TRUE(terrain.get_height_range(lowest, highest));
    EXPECT_EQ(lowest,  12.5f);
    EXPECT_EQ(highest, 12.5f);
}

TEST(Terrain_data, noise_fill_continuous_across_region_border)
{
    Terrain_data terrain{1.0f, 64};
    const Region_fill fill{
        .kind   = Fill_kind::noise,
        .height = 5.0f,
        .noise  = erhe::terrain::Noise_parameters{.amplitude = 8.0f, .feature_size = 50.0f, .octave_count = 4, .seed = 1234u}
    };
    terrain.add_region(glm::ivec2{-1, 0});
    terrain.add_region(glm::ivec2{ 0, 0});
    erhe::terrain::fill_region(terrain, glm::ivec2{-1, 0}, fill);
    erhe::terrain::fill_region(terrain, glm::ivec2{ 0, 0}, fill);

    // The fill is the noise of the local position, whichever region holds the sample.
    for (int j = 0; j < 64; j += 7) {
        for (int i = -64; i < 64; i += 5) {
            const float expected = fill.height + erhe::terrain::sample_noise(fill.noise, glm::vec2{static_cast<float>(i), static_cast<float>(j)});
            EXPECT_EQ(*terrain.find_sample(glm::ivec2{i, j}), expected);
        }
    }
    // Neighbours across the border differ no more than neighbours inside a region can.
    float interior_step = 0.0f;
    for (int j = 0; j < 64; ++j) {
        for (int i = -64; i < 63; ++i) {
            if (i == -1) {
                continue;
            }
            interior_step = std::max(interior_step, std::fabs(*terrain.find_sample(glm::ivec2{i + 1, j}) - *terrain.find_sample(glm::ivec2{i, j})));
        }
    }
    const float slope_bound = 1.5f * interior_step;
    for (int j = 0; j < 64; ++j) {
        const float left  = *terrain.find_sample(glm::ivec2{-1, j});
        const float right = *terrain.find_sample(glm::ivec2{ 0, j});
        EXPECT_LT(std::fabs(right - left), slope_bound);
    }
    float lowest  = 0.0f;
    float highest = 0.0f;
    ASSERT_TRUE(terrain.get_height_range(lowest, highest));
    EXPECT_LT(lowest, highest);

    // Another seed gives other heights.
    Region_fill other = fill;
    other.noise.seed = 4321u;
    EXPECT_NE(erhe::terrain::sample_noise(fill.noise, glm::vec2{10.0f, 10.0f}), erhe::terrain::sample_noise(other.noise, glm::vec2{10.0f, 10.0f}));
}

TEST(Terrain_data, simplex_noise_is_glm_simplex_with_the_same_bits_on_every_compiler)
{
    // Steps that meet cell edges (0.25), both triangles of a cell, the wrap at 289 and coarse floats far out.
    std::uint64_t hash = 1469598103934665603u;
    for (const glm::vec2 origin : {glm::vec2{0.0f, 0.0f}, glm::vec2{-300.0f, 280.0f}, glm::vec2{12345.6f, -98765.4f}, glm::vec2{-1.0e7f, 3.0e6f}}) {
        for (const float step : {0.25f, 0.37f, 7.3f}) {
            for (int j = -40; j < 40; ++j) {
                for (int i = -40; i < 40; ++i) {
                    const glm::vec2 offset   = step * glm::vec2{static_cast<float>(i), static_cast<float>(j)};
                    const glm::vec2 position = origin + offset;
                    const float     value    = erhe::terrain::simplex_noise(position);
                    // glm's own last bits depend on whether the compiler fuses its products.
                    ASSERT_NEAR(value, glm::simplex(position), 1.0e-6f) << "at " << position.x << ", " << position.y;
                    hash = (hash ^ std::bit_cast<std::uint32_t>(value)) * 1099511628211u;
                }
            }
        }
    }
    EXPECT_EQ(hash, 0xbebc0b8446fa01e3u);
}

TEST(Terrain_data, height_and_normal_on_a_plane)
{
    // h = 0.5 x + 0.25 z on a spacing of 2 m, over two regions.
    Terrain_data terrain{2.0f, 64};
    for (int ry = 0; ry < 1; ++ry) {
        for (int rx = 0; rx < 2; ++rx) {
            erhe::terrain::Region& region = terrain.add_region(glm::ivec2{rx, ry});
            for (int j = 0; j < 64; ++j) {
                for (int i = 0; i < 64; ++i) {
                    const float x = static_cast<float>((rx * 64) + i) * 2.0f;
                    const float z = static_cast<float>(j) * 2.0f;
                    region.set_height(i, j, (0.5f * x) + (0.25f * z));
                }
            }
        }
    }
    const glm::vec3 expected_normal = glm::normalize(glm::vec3{-0.5f, 1.0f, -0.25f});
    const glm::vec2 positions[] = {
        glm::vec2{  3.3f,  7.9f},
        glm::vec2{126.0f, 50.5f}, // on the region border
        glm::vec2{127.1f, 10.0f},
        glm::vec2{  0.0f,  0.0f},
        glm::vec2{254.0f, 126.0f} // the far corner of the allocated area
    };
    for (const glm::vec2 position : positions) {
        const std::optional<float> height = terrain.get_height(position);
        ASSERT_TRUE(height.has_value());
        EXPECT_NEAR(height.value(), (0.5f * position.x) + (0.25f * position.y), 1.0e-4f);
        const std::optional<glm::vec3> normal = terrain.get_normal(position);
        ASSERT_TRUE(normal.has_value());
        EXPECT_NEAR(normal->x, expected_normal.x, 1.0e-5f);
        EXPECT_NEAR(normal->y, expected_normal.y, 1.0e-5f);
        EXPECT_NEAR(normal->z, expected_normal.z, 1.0e-5f);
    }
    EXPECT_FALSE(terrain.get_height(glm::vec2{-0.1f, 5.0f}).has_value());
    EXPECT_FALSE(terrain.get_height(glm::vec2{255.0f, 5.0f}).has_value());
    EXPECT_FALSE(terrain.get_height(glm::vec2{10.0f, 126.5f}).has_value());
    EXPECT_FALSE(terrain.get_normal(glm::vec2{10.0f, -3.0f}).has_value());
}

TEST(Terrain_data, height_follows_the_mesh_triangles)
{
    // One raised corner: the diagonal from (0, 0) to (1, 1) splits the quad.
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0}).set_height(1, 0, 1.0f);
    EXPECT_NEAR(terrain.get_height(glm::vec2{0.5f, 0.5f}).value(), 0.0f, 1.0e-6f);
    EXPECT_NEAR(terrain.get_height(glm::vec2{0.75f, 0.25f}).value(), 0.5f, 1.0e-6f);
    EXPECT_NEAR(terrain.get_height(glm::vec2{0.25f, 0.75f}).value(), 0.0f, 1.0e-6f);
}

TEST(Terrain_data, hash_of_heights)
{
    Terrain_data a{1.0f, 64};
    Terrain_data b{1.0f, 64};
    a.add_region(glm::ivec2{0, 0});
    b.add_region(glm::ivec2{0, 0});
    EXPECT_EQ(a.hash_heights(), b.hash_heights());
    a.find_region(glm::ivec2{0, 0})->set_height(5, 5, 1.0f);
    EXPECT_NE(a.hash_heights(), b.hash_heights());
    b.find_region(glm::ivec2{0, 0})->set_height(5, 5, 1.0f);
    EXPECT_EQ(a.hash_heights(), b.hash_heights());

    // The region's coordinate is part of the hash.
    Terrain_data c{1.0f, 64};
    c.insert_region(glm::ivec2{1, 0}, b.remove_region(glm::ivec2{0, 0}));
    b.insert_region(glm::ivec2{0, 0}, c.remove_region(glm::ivec2{1, 0}));
    Terrain_data d{1.0f, 64};
    d.add_region(glm::ivec2{1, 0}).set_height(5, 5, 1.0f);
    EXPECT_NE(a.hash_heights(), d.hash_heights());
    EXPECT_EQ(a.hash_heights(), b.hash_heights());
}


TEST(Terrain_data, overlapping_regions)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{-1, 0});
    terrain.add_region(glm::ivec2{ 1, 0});
    terrain.add_region(glm::ivec2{ 0, 1});
    std::vector<glm::ivec2> regions{glm::ivec2{9, 9}};
    terrain.get_overlapping_regions(Sample_rectangle::from_inclusive(glm::ivec2{-1, 10}, glm::ivec2{64, 64}), regions);
    ASSERT_EQ(regions.size(), 3u);
    EXPECT_EQ(regions[0], glm::ivec2(-1, 0));
    EXPECT_EQ(regions[1], glm::ivec2( 1, 0));
    EXPECT_EQ(regions[2], glm::ivec2( 0, 1));
    terrain.get_overlapping_regions(Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{63, 63}), regions);
    EXPECT_TRUE(regions.empty());
}

TEST(Terrain_data, hash_of_heights_golden_value)
{
    // Pins the byte definition of hash_heights(): coordinates as two u64, then little endian floats.
    Terrain_data terrain{1.0f, 64};
    erhe::terrain::Region& a = terrain.add_region(glm::ivec2{0, 0});
    erhe::terrain::Region& b = terrain.add_region(glm::ivec2{-1, 0});
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            a.set_height(i, j, static_cast<float>(i) + (0.5f * static_cast<float>(j)));
            b.set_height(i, j, -0.25f * static_cast<float>(i * j));
        }
    }
    // Cross-checked with `xxhsum -H2` over the same bytes.
    EXPECT_EQ(terrain.hash_heights().to_hex(), "ab65032bfce39eaee79541cda4168027");
}

TEST(Terrain_data, noise_parameter_limits)
{
    erhe::terrain::Noise_parameters noise{.amplitude = 5.0f, .feature_size = 20.0f, .octave_count = 6, .seed = 3u};
    EXPECT_TRUE(erhe::terrain::is_valid_noise_parameters(noise));
    erhe::terrain::Noise_parameters bad = noise;
    bad.amplitude = std::numeric_limits<float>::infinity();
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));
    bad = noise;
    bad.amplitude = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));
    bad = noise;
    bad.feature_size = 0.0f;
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));
    bad = noise;
    bad.feature_size = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));

    // The octave count is 1 .. 16.
    bad = noise;
    bad.octave_count = 0;
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));
    bad.octave_count = 17;
    EXPECT_FALSE(erhe::terrain::is_valid_noise_parameters(bad));
    bad.octave_count = 16;
    EXPECT_TRUE(erhe::terrain::is_valid_noise_parameters(bad));
    EXPECT_TRUE(std::isfinite(erhe::terrain::sample_noise(bad, glm::vec2{13.0f, -7.0f})));
}

TEST(Terrain_data_death_test, fill_rejects_invalid_parameters)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Region_fill fill{.kind = Fill_kind::noise, .height = 0.0f, .noise = {.amplitude = 1.0f, .feature_size = -1.0f, .octave_count = 4, .seed = 0u}};
    EXPECT_DEATH(erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, fill), "");
    Region_fill flat{.kind = Fill_kind::flat, .height = std::numeric_limits<float>::infinity()};
    EXPECT_DEATH(erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, flat), "");
    Region_fill octaves{.kind = Fill_kind::noise, .height = 0.0f, .noise = {.amplitude = 1.0f, .feature_size = 10.0f, .octave_count = 0, .seed = 0u}};
    EXPECT_DEATH(erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, octaves), "");
}

}
