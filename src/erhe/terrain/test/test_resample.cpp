#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using erhe::terrain::Fill_kind;
using erhe::terrain::Region_fill;
using erhe::terrain::Resample_direction;
using erhe::terrain::Resample_problem;
using erhe::terrain::Surface_sample;
using erhe::terrain::Terrain_data;

constexpr float c_spacing = 0.75f;

// An L of three regions (a corner where three of four exist), a region touching it only at a corner, negative
// coordinates, a noise fill of short features and a painted patch over a region border.
[[nodiscard]] auto make_test_terrain(const int region_size) -> std::unique_ptr<Terrain_data>
{
    std::unique_ptr<Terrain_data> terrain = std::make_unique<Terrain_data>(c_spacing, region_size);
    const Region_fill fill{
        .kind   = Fill_kind::noise,
        .height = 100.0f,
        .noise  = {.amplitude = 20.0f, .feature_size = 6.0f, .octave_count = 4, .seed = 3}
    };
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{-1, -1}}) {
        static_cast<void>(terrain->add_region(region));
        erhe::terrain::fill_region(*terrain, region, fill);
    }
    for (int j = region_size - 5; j < region_size + 5; ++j) {
        for (int i = region_size - 7; i < region_size + 3; ++i) {
            const std::uint8_t entry = static_cast<std::uint8_t>((i + j) & 7);
            static_cast<void>(terrain->set_surface_sample(glm::ivec2{i, j}, Surface_sample{.base = entry, .overlay = entry, .blend = 0, .flags = erhe::terrain::surface_flag_painted}));
        }
    }
    return terrain;
}

TEST(Terrain_resample, downsample_of_upsample_is_the_original)
{
    const std::unique_ptr<Terrain_data> original = make_test_terrain(64);
    const std::unique_ptr<Terrain_data> up       = erhe::terrain::make_resampled_terrain(*original, Resample_direction::upsample);
    EXPECT_EQ(up->get_sample_spacing(), 0.5f * c_spacing);
    EXPECT_EQ(up->get_region_size(), 128);
    ASSERT_EQ(up->get_region_count(), original->get_region_count());
    for (const auto& [coordinate, region] : original->get_regions()) {
        EXPECT_NE(up->find_region(coordinate), nullptr);
    }
    EXPECT_EQ(up->get_sample_count(), erhe::terrain::get_resampled_sample_count(*original, Resample_direction::upsample));

    const std::unique_ptr<Terrain_data> back = erhe::terrain::make_resampled_terrain(*up, Resample_direction::downsample);
    EXPECT_EQ(back->get_sample_spacing(), c_spacing);
    EXPECT_EQ(back->get_region_size(), 64);
    EXPECT_EQ(back->hash_heights(), original->hash_heights());
    EXPECT_EQ(back->hash_surface(), original->hash_surface());
    EXPECT_NE(up->hash_heights(), original->hash_heights());
}

TEST(Terrain_resample, downsample_keeps_every_second_sample)
{
    const std::unique_ptr<Terrain_data> original = make_test_terrain(128);
    const std::unique_ptr<Terrain_data> down     = erhe::terrain::make_resampled_terrain(*original, Resample_direction::downsample);
    EXPECT_EQ(down->get_sample_spacing(), 2.0f * c_spacing);
    EXPECT_EQ(down->get_region_size(), 64);
    const erhe::terrain::Sample_rectangle bounds = down->get_allocated_bounds();
    std::size_t compared = 0;
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            const float* const height = down->find_sample(glm::ivec2{i, j});
            if (height == nullptr) {
                continue;
            }
            const float* const source = original->find_sample(glm::ivec2{2 * i, 2 * j});
            ASSERT_NE(source, nullptr);
            ASSERT_EQ(*height, *source);
            ASSERT_EQ(*down->find_surface_sample(glm::ivec2{i, j}), *original->find_surface_sample(glm::ivec2{2 * i, 2 * j}));
            ++compared;
        }
    }
    EXPECT_EQ(compared, down->get_sample_count());
}

// Every new triangle lies in an old triangle where an old quad exists: get_height() agrees inside the triangles, on
// their edges and diagonals, on region borders and on the edge beside unallocated regions. The two queries interpolate
// with differently rounded weights over correctly rounded means, so they agree to a few units of rounding of the
// quad's largest height (doc/erhe/terrain.md "Resampling").
TEST(Terrain_resample, upsample_keeps_the_drawn_surface)
{
    const std::unique_ptr<Terrain_data> original = make_test_terrain(64);
    const std::unique_ptr<Terrain_data> up       = erhe::terrain::make_resampled_terrain(*original, Resample_direction::upsample);
    const std::array<float, 8> offsets{0.0f, 0.1f, 0.25f, 0.4f, 0.5f, 0.6f, 0.9f, 1.0f};
    const erhe::terrain::Sample_rectangle bounds = original->get_allocated_bounds();
    std::size_t compared     = 0;
    std::size_t border_quads = 0;
    double      worst_ratio  = 0.0;
    for (int j = bounds.min.y - 1; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x - 1; i < bounds.max.x; ++i) {
            const glm::ivec2 quad{i, j};
            if (!original->has_quad(quad)) {
                continue;
            }
            if ((original->get_region_of_sample(quad) != original->get_region_of_sample(quad + glm::ivec2{1, 1})) ||
                !original->has_quad(quad + glm::ivec2{1, 0}) || !original->has_quad(quad + glm::ivec2{0, 1})) {
                ++border_quads;
            }
            float largest = 0.0f;
            for (const glm::ivec2 corner : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}}) {
                largest = std::max(largest, std::fabs(*original->find_sample(quad + corner)));
            }
            const float tolerance = 8.0f * std::numeric_limits<float>::epsilon() * largest;
            for (const float u : offsets) {
                for (const float v : offsets) {
                    const glm::vec2 position{(static_cast<float>(i) + u) * c_spacing, (static_cast<float>(j) + v) * c_spacing};
                    const std::optional<float> before = original->get_height(position);
                    const std::optional<float> after  = up->get_height(position);
                    ASSERT_TRUE(before.has_value());
                    ASSERT_TRUE(after.has_value()) << "quad " << i << " " << j << " at " << u << " " << v;
                    const float difference = std::fabs(after.value() - before.value());
                    ASSERT_LE(difference, tolerance) << "quad " << i << " " << j << " at " << u << " " << v;
                    worst_ratio = std::max(worst_ratio, static_cast<double>(difference) / (std::numeric_limits<float>::epsilon() * largest));
                    ++compared;
                }
            }
        }
    }
    EXPECT_GT(border_quads, std::size_t{500});
    EXPECT_GT(compared, std::size_t{700000});
    RecordProperty("worst_difference_in_epsilon", std::to_string(worst_ratio));
}

TEST(Terrain_resample, upsample_without_a_partner_takes_the_old_sample)
{
    const std::unique_ptr<Terrain_data> original = make_test_terrain(64);
    const std::unique_ptr<Terrain_data> up       = erhe::terrain::make_resampled_terrain(*original, Resample_direction::upsample);
    const auto old_at = [&](const int i, const int j) -> float { return *original->find_sample(glm::ivec2{i, j}); };
    const auto new_at = [&](const int i, const int j) -> float { return *up->find_sample(glm::ivec2{i, j}); };
    const auto mean   = [](const float a, const float b) -> float { return (a + b) * 0.5f; };
    // Region (1, 0), old samples 64 .. 127: no region beside it on +x, so the samples past its last column are its own.
    for (int j = 0; j < 64; ++j) {
        EXPECT_EQ(new_at(255, 2 * j), old_at(127, j));
        EXPECT_EQ(new_at(255, (2 * j) + 1), old_at(127, j));
    }
    // The corner where three of four regions exist: old (63, 63) has partners on +x and +z, none on the diagonal.
    EXPECT_EQ(new_at(127, 126), mean(old_at(63, 63), old_at(64, 63)));
    EXPECT_EQ(new_at(126, 127), mean(old_at(63, 63), old_at(63, 64)));
    EXPECT_EQ(new_at(127, 127), old_at(63, 63));
    // Region (-1, -1) meets region (0, 0) at a corner only: its last sample's diagonal partner is allocated, the others not.
    EXPECT_EQ(new_at(-1, -1), mean(old_at(-1, -1), old_at(0, 0)));
    EXPECT_EQ(new_at(-1, -2), old_at(-1, -1));
    EXPECT_EQ(new_at(-2, -1), old_at(-1, -1));
    // Deterministic: the same input gives the same bits.
    const std::unique_ptr<Terrain_data> again = erhe::terrain::make_resampled_terrain(*original, Resample_direction::upsample);
    EXPECT_EQ(again->hash_heights(), up->hash_heights());
    EXPECT_EQ(again->hash_surface(), up->hash_surface());
}

TEST(Terrain_resample, upsample_surface_map_follows_the_heights)
{
    const std::unique_ptr<Terrain_data> original = make_test_terrain(64);
    const std::unique_ptr<Terrain_data> up       = erhe::terrain::make_resampled_terrain(*original, Resample_direction::upsample);
    std::size_t painted = 0;
    for (int j = 50; j < 80; ++j) {
        for (int i = 50; i < 80; ++i) {
            const Surface_sample* const source = original->find_surface_sample(glm::ivec2{i, j});
            if (source == nullptr) {
                continue;
            }
            painted += source->is_painted() ? 1 : 0;
            for (const glm::ivec2 offset : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}}) {
                ASSERT_EQ(*up->find_surface_sample((2 * glm::ivec2{i, j}) + offset), *source);
            }
        }
    }
    EXPECT_GT(painted, std::size_t{50});
}

TEST(Terrain_resample, refusal_limits)
{
    const auto problem = [](const float spacing, const int region_size, const Resample_direction direction) -> Resample_problem {
        Terrain_data terrain{spacing, region_size};
        static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
        return erhe::terrain::get_resample_problem(terrain, direction);
    };
    EXPECT_EQ(problem(0.5f,  256,  Resample_direction::upsample),   Resample_problem::none);
    EXPECT_EQ(problem(0.25f, 256,  Resample_direction::upsample),   Resample_problem::sample_spacing);
    EXPECT_EQ(problem(1.0f,  512,  Resample_direction::upsample),   Resample_problem::none);
    EXPECT_EQ(problem(1.0f,  1024, Resample_direction::upsample),   Resample_problem::region_size);
    EXPECT_EQ(problem(8.0f,  128,  Resample_direction::downsample), Resample_problem::none);
    EXPECT_EQ(problem(16.0f, 128,  Resample_direction::downsample), Resample_problem::sample_spacing);
    EXPECT_EQ(problem(12.0f, 128,  Resample_direction::downsample), Resample_problem::sample_spacing);
    EXPECT_EQ(problem(1.0f,  64,   Resample_direction::downsample), Resample_problem::region_size);

    Terrain_data terrain{1.0f, 256};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{3, -2}));
    EXPECT_EQ(erhe::terrain::get_resampled_sample_count(terrain, Resample_direction::upsample),   std::size_t{2 * 512 * 512});
    EXPECT_EQ(erhe::terrain::get_resampled_sample_count(terrain, Resample_direction::downsample), std::size_t{2 * 128 * 128});
}

} // anonymous namespace
