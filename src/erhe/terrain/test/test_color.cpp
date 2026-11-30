#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_color.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

using erhe::terrain::Brush_shape;
using erhe::terrain::Color_dab;
using erhe::terrain::Color_dab_scratch;
using erhe::terrain::Color_operation;
using erhe::terrain::Color_read_result;
using erhe::terrain::Color_sample;
using erhe::terrain::Region;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;

const glm::u8vec3 c_white{255, 255, 255};

// Applies `count` dabs numbered from `first_sequence`; returns the union of their changed rectangles.
auto run_stroke(Terrain_data& terrain, Color_dab dab, const int count, Color_dab_scratch& scratch, erhe::terrain::Color_stroke_record* record = nullptr, const std::uint32_t first_sequence = 0) -> Sample_rectangle
{
    Sample_rectangle changed{};
    for (int k = 0; k < count; ++k) {
        dab.sequence = first_sequence + static_cast<std::uint32_t>(k);
        changed.include(erhe::terrain::apply_color_dab(terrain, dab, scratch, record));
    }
    return changed;
}

auto make_tint_dab(const glm::vec2 center, const float radius, const glm::u8vec3 color, const float strength) -> Color_dab
{
    return Color_dab{
        .operation = Color_operation::tint, .center = center, .radius = radius, .strength = strength, .falloff = 0.0f,
        .time_step = 1.0f / 60.0f, .color = color, .sequence = 0, .shape = Brush_shape::circle, .center_height = 0.0f
    };
}

auto get_tint(const Terrain_data& terrain, const glm::ivec2 sample) -> glm::u8vec3
{
    return terrain.find_color_sample(sample)->tint;
}

TEST(Terrain_color, new_regions_are_neutral)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{-1, 0});
    EXPECT_EQ(region.get_color().size(), 64u * 64u);
    EXPECT_TRUE(region.is_color_neutral());
    const Color_sample neutral = *terrain.find_color_sample(glm::ivec2{-5, 7});
    EXPECT_TRUE(neutral.is_neutral());
    EXPECT_EQ(neutral.tint, c_white);
    EXPECT_EQ(neutral.wetness, 0);

    const Color_sample painted{.tint = glm::u8vec3{10, 20, 30}, .wetness = 40};
    EXPECT_TRUE(terrain.set_color_sample(glm::ivec2{-5, 7}, painted));
    EXPECT_FALSE(region.is_color_neutral());
    EXPECT_EQ(region.get_color_sample(59, 7), painted);
    EXPECT_FALSE((Color_sample{.tint = c_white, .wetness = 1}).is_neutral());
    EXPECT_EQ(terrain.find_color_sample(glm::ivec2{5, 7}), nullptr);
    EXPECT_FALSE(terrain.set_color_sample(glm::ivec2{5, 7}, painted));

    // gather_color() gives an unallocated sample the neutral sample.
    std::vector<Color_sample> gathered;
    terrain.gather_color(Sample_rectangle{.min = glm::ivec2{-5, 7}, .max = glm::ivec2{5, 8}}, gathered);
    ASSERT_EQ(gathered.size(), 10u);
    EXPECT_EQ(gathered[0], painted);
    EXPECT_TRUE(gathered[9].is_neutral());

    // The region carries its layer through remove and insert.
    std::unique_ptr<Region> removed = terrain.remove_region(glm::ivec2{-1, 0});
    terrain.insert_region(glm::ivec2{-1, 0}, std::move(removed));
    EXPECT_EQ(*terrain.find_color_sample(glm::ivec2{-5, 7}), painted);
}

TEST(Terrain_color, move_tint_arithmetic)
{
    // Whole units move the largest channel by exactly that many, the others along the line.
    EXPECT_EQ(erhe::terrain::move_tint(c_white, glm::u8vec3{255, 0, 0}, 5.0, 0.0), (glm::u8vec3{255, 250, 250}));
    EXPECT_EQ(erhe::terrain::move_tint(c_white, glm::u8vec3{255, 155, 55}, 10.0, 0.0), (glm::u8vec3{255, 250, 245}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{0, 0, 0}, glm::u8vec3{200, 100, 0}, 10.0, 0.0), (glm::u8vec3{10, 5, 0}));
    // At or beyond the distance the target, exactly.
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{3, 4, 5}, glm::u8vec3{6, 4, 5}, 3.0, 0.99), (glm::u8vec3{6, 4, 5}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{3, 4, 5}, glm::u8vec3{6, 4, 5}, 700.0, 0.0), (glm::u8vec3{6, 4, 5}));
    // A fraction of a unit steps by the dither; the other channels round to the line, never past the target.
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{110, 100, 90}, 0.3, 0.69), (glm::u8vec3{100, 100, 100}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{110, 100, 90}, 0.3, 0.71), (glm::u8vec3{101, 100, 99}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{110, 105, 100}, 1.5, 0.4), (glm::u8vec3{101, 101, 100}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{110, 105, 100}, 1.5, 0.6), (glm::u8vec3{102, 101, 100}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{101, 100, 99}, 0.999, 0.9999), (glm::u8vec3{101, 100, 99}));
    EXPECT_EQ(erhe::terrain::move_tint(glm::u8vec3{100, 100, 100}, glm::u8vec3{100, 100, 100}, 1.0, 0.5), (glm::u8vec3{100, 100, 100}));
}

TEST(Terrain_color, tint_moves_at_the_spray_rate)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    Color_dab_scratch scratch;
    // 255 units per second at 60 dabs per second: 4.25 units per dab, a full range in 60 dabs.
    const Color_dab   dab = make_tint_dab(glm::vec2{20.0f, 20.0f}, 3.0f, glm::u8vec3{255, 0, 0}, 1.0f);
    const glm::ivec2  center{20, 20};
    static_cast<void>(run_stroke(terrain, dab, 30, scratch));
    const glm::u8vec3 half = get_tint(terrain, center);
    EXPECT_EQ(half.r, 255);
    EXPECT_NEAR(static_cast<double>(half.g), 255.0 - 127.5, 8.0);
    EXPECT_EQ(half.g, half.b); // equal distances move equally
    static_cast<void>(run_stroke(terrain, dab, 40, scratch, nullptr, 30));
    EXPECT_EQ(get_tint(terrain, center), (glm::u8vec3{255, 0, 0}));
    // Samples beyond the radius are untouched, and the wetness too.
    EXPECT_EQ(get_tint(terrain, glm::ivec2{24, 20}), c_white);
    EXPECT_EQ(terrain.find_color_sample(center)->wetness, 0);
    // A dab at the target changes nothing.
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty());
}

TEST(Terrain_color, weak_tint_converges)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    const glm::u8vec3 start {100, 100, 100};
    const glm::u8vec3 target{ 80,  90, 100};
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            region.set_color_sample(i, j, Color_sample{.tint = start, .wetness = 0});
        }
    }
    Color_dab_scratch scratch;
    // 0.085 units per dab: one unit per 12 dabs on average, by the dither.
    const Color_dab dab = make_tint_dab(glm::vec2{30.0f, 30.0f}, 4.0f, target, 0.02f);
    std::vector<glm::ivec2> inside;
    for (int j = 26; j <= 34; ++j) {
        for (int i = 26; i <= 34; ++i) {
            if (glm::distance(glm::vec2{static_cast<float>(i), static_cast<float>(j)}, dab.center) <= dab.radius) {
                inside.push_back(glm::ivec2{i, j});
            }
        }
    }
    ASSERT_GT(inside.size(), 40u);
    std::vector<glm::u8vec3> previous(inside.size(), start);
    double moved_at_half = 0.0;
    for (int k = 0; k < 1000; ++k) {
        Color_dab step = dab;
        step.sequence = static_cast<std::uint32_t>(k);
        static_cast<void>(erhe::terrain::apply_color_dab(terrain, step, scratch, nullptr));
        for (std::size_t s = 0; s < inside.size(); ++s) {
            const glm::u8vec3 tint = get_tint(terrain, inside[s]);
            for (glm::length_t c = 0; c < 3; ++c) {
                // Monotone toward the target, never past it.
                EXPECT_LE(std::abs(static_cast<int>(target[c]) - static_cast<int>(tint[c])), std::abs(static_cast<int>(target[c]) - static_cast<int>(previous[s][c])));
                EXPECT_LE(std::abs(static_cast<int>(start[c]) - static_cast<int>(tint[c])), std::abs(static_cast<int>(start[c]) - static_cast<int>(target[c])));
            }
            previous[s] = tint;
            if (k == 99) {
                moved_at_half += static_cast<double>(start.r - tint.r);
            }
        }
    }
    // The mean rate is exact: 100 dabs move the largest channel by 8.5 units on average.
    EXPECT_NEAR(moved_at_half / static_cast<double>(inside.size()), 8.5, 1.5);
    for (const glm::ivec2 sample : inside) {
        EXPECT_EQ(get_tint(terrain, sample), target) << sample.x << ", " << sample.y;
    }
}

TEST(Terrain_color, tint_follows_the_line_to_its_target)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    Color_dab_scratch scratch;
    const Color_dab dab = make_tint_dab(glm::vec2{20.0f, 20.0f}, 3.0f, glm::u8vec3{255, 128, 0}, 0.25f);
    for (int k = 0; k < 230; ++k) {
        static_cast<void>(run_stroke(terrain, dab, 1, scratch, nullptr, static_cast<std::uint32_t>(k)));
        for (int j = 18; j <= 22; ++j) {
            for (int i = 18; i <= 22; ++i) {
                const glm::u8vec3 tint  = get_tint(terrain, glm::ivec2{i, j});
                const double      blue  = 255.0 - static_cast<double>(tint.b);
                const double      green = 255.0 - static_cast<double>(tint.g);
                EXPECT_EQ(tint.r, 255);
                EXPECT_NEAR(green, blue * (127.0 / 255.0), 0.5) << k;
            }
        }
    }
}

TEST(Terrain_color, falloff_and_zero_rate)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    Color_dab_scratch scratch;
    Color_dab dab = make_tint_dab(glm::vec2{20.0f, 20.0f}, 4.0f, glm::u8vec3{0, 0, 0}, 1.0f);
    dab.falloff = 0.5f;
    static_cast<void>(run_stroke(terrain, dab, 20, scratch));
    const int at_center = 255 - get_tint(terrain, glm::ivec2{20, 20}).r;
    const int at_edge   = 255 - get_tint(terrain, glm::ivec2{23, 20}).r; // weight smoothstep of 0.5 between 2 and 4 m
    EXPECT_NEAR(static_cast<double>(at_center), 85.0, 6.0);
    EXPECT_NEAR(static_cast<double>(at_edge), 42.5, 6.0);
    EXPECT_EQ(get_tint(terrain, glm::ivec2{24, 20}), c_white);

    // A non-positive strength * time_step changes nothing.
    const erhe::hash::Content_hash hash = terrain.hash_color();
    dab.strength = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.strength  = 1.0f;
    dab.time_step = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.operation = Color_operation::wet;
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(terrain.hash_color(), hash);
}

TEST(Terrain_color, wet_and_dry)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    Color_dab_scratch scratch;
    const glm::ivec2 center{20, 20};
    const glm::u8vec3 tint{40, 50, 60};
    EXPECT_TRUE(terrain.set_color_sample(center, Color_sample{.tint = tint, .wetness = 0}));
    Color_dab dab = make_tint_dab(glm::vec2{20.0f, 20.0f}, 3.0f, c_white, 1.0f);
    dab.operation = Color_operation::wet;
    static_cast<void>(run_stroke(terrain, dab, 30, scratch));
    EXPECT_NEAR(static_cast<double>(terrain.find_color_sample(center)->wetness), 127.5, 8.0);
    EXPECT_EQ(get_tint(terrain, center), tint); // wet leaves the tint
    static_cast<void>(run_stroke(terrain, dab, 40, scratch, nullptr, 30));
    EXPECT_EQ(terrain.find_color_sample(center)->wetness, 255);
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty()); // saturated

    // Tint leaves the wetness.
    Color_dab tint_dab = dab;
    tint_dab.operation = Color_operation::tint;
    tint_dab.color     = glm::u8vec3{0, 0, 0};
    static_cast<void>(run_stroke(terrain, tint_dab, 5, scratch));
    EXPECT_EQ(terrain.find_color_sample(center)->wetness, 255);
    EXPECT_NE(get_tint(terrain, center), tint);

    dab.operation = Color_operation::dry;
    static_cast<void>(run_stroke(terrain, dab, 30, scratch));
    EXPECT_NEAR(static_cast<double>(terrain.find_color_sample(center)->wetness), 127.5, 8.0);
    static_cast<void>(run_stroke(terrain, dab, 40, scratch, nullptr, 30));
    EXPECT_EQ(terrain.find_color_sample(center)->wetness, 0);
    EXPECT_TRUE(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr).is_empty());

    // A weak wet raises by the dither's mean rate: 0.0425 units per dab.
    dab.operation = Color_operation::wet;
    dab.strength  = 0.01f;
    static_cast<void>(run_stroke(terrain, dab, 2000, scratch));
    EXPECT_NEAR(static_cast<double>(terrain.find_color_sample(center)->wetness), 85.0, 25.0);
}

TEST(Terrain_color, sphere_dab_leaves_out_a_cliff)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    for (int j = 0; j < 64; ++j) {
        for (int i = 32; i < 64; ++i) {
            region.set_height(i, j, 10.0f);
        }
    }
    Color_dab_scratch scratch;
    Color_dab dab = make_tint_dab(glm::vec2{30.0f, 30.0f}, 5.0f, glm::u8vec3{0, 0, 0}, 100.0f);
    dab.shape = Brush_shape::sphere;
    static_cast<void>(run_stroke(terrain, dab, 1, scratch));
    EXPECT_EQ(region.get_color_sample(31, 30).tint, (glm::u8vec3{0, 0, 0}));
    EXPECT_EQ(region.get_color_sample(32, 30).tint, c_white); // 10 m above the centre
    dab.shape = Brush_shape::circle;
    static_cast<void>(run_stroke(terrain, dab, 1, scratch));
    EXPECT_EQ(region.get_color_sample(32, 30).tint, (glm::u8vec3{0, 0, 0}));
}

TEST(Terrain_color, dab_across_a_region_seam_and_unallocated_samples)
{
    Terrain_data terrain{0.5f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{1, 0}));
    Color_dab_scratch scratch;
    // Over the seam at x = 32 m and over the unallocated row j < 0.
    const Color_dab dab = make_tint_dab(glm::vec2{31.9f, 0.6f}, 3.1f, glm::u8vec3{0, 128, 255}, 100.0f);
    const Sample_rectangle changed = run_stroke(terrain, dab, 1, scratch);
    Sample_rectangle expected{};
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 128; ++i) {
            const glm::vec2   position{static_cast<float>(i) * 0.5f, static_cast<float>(j) * 0.5f};
            const bool        inside = glm::distance(position, dab.center) <= dab.radius;
            const glm::u8vec3 tint   = get_tint(terrain, glm::ivec2{i, j});
            EXPECT_EQ(tint, inside ? dab.color : c_white) << i << ", " << j;
            if (inside) {
                expected.include(glm::ivec2{i, j});
            }
        }
    }
    EXPECT_LT(expected.min.x, 64);
    EXPECT_GE(expected.max.x, 66);
    EXPECT_EQ(expected.min.y, 0);
    EXPECT_EQ(changed, expected);

    // A dab beyond the allocated samples changes nothing.
    const Color_dab outside = make_tint_dab(glm::vec2{-20.0f, -20.0f}, 3.0f, glm::u8vec3{0, 0, 0}, 100.0f);
    EXPECT_TRUE(run_stroke(terrain, outside, 1, scratch).is_empty());
}

TEST(Terrain_color, same_stroke_gives_the_same_result)
{
    const auto paint = []() -> erhe::hash::Content_hash {
        Terrain_data terrain{1.0f, 64};
        static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
        Color_dab_scratch scratch;
        Color_dab dab = make_tint_dab(glm::vec2{20.0f, 20.0f}, 6.0f, glm::u8vec3{30, 160, 90}, 0.3f);
        dab.falloff = 0.7f;
        for (int k = 0; k < 50; ++k) {
            dab.center   = glm::vec2{20.0f + (0.3f * static_cast<float>(k)), 20.0f};
            dab.sequence = static_cast<std::uint32_t>(k);
            dab.operation = ((k % 3) == 0) ? Color_operation::wet : Color_operation::tint;
            static_cast<void>(erhe::terrain::apply_color_dab(terrain, dab, scratch, nullptr));
        }
        return terrain.hash_color();
    };
    EXPECT_EQ(paint(), paint());
}

TEST(Terrain_color, stroke_record_round_trip)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{0, 1}));
    const erhe::hash::Content_hash before_hash      = terrain.hash_color();
    const erhe::hash::Content_hash heights_hash     = terrain.hash_heights();
    const erhe::hash::Content_hash surface_hash     = terrain.hash_surface();
    const erhe::hash::Content_hash walkability_hash = terrain.hash_walkability();

    erhe::terrain::Color_stroke_record record;
    Color_dab_scratch                  scratch;
    for (int k = 0; k < 10; ++k) {
        Color_dab dab = make_tint_dab(glm::vec2{20.0f + static_cast<float>(k), 60.0f + static_cast<float>(k)}, 4.0f, glm::u8vec3{200, 10, 10}, 2.0f);
        dab.operation = ((k % 2) == 0) ? Color_operation::tint : Color_operation::wet;
        dab.sequence  = static_cast<std::uint32_t>(k);
        static_cast<void>(erhe::terrain::apply_color_dab(terrain, dab, scratch, &record));
    }
    record.finish(terrain);
    EXPECT_FALSE(record.is_empty());
    const erhe::hash::Content_hash after_hash = terrain.hash_color();
    EXPECT_NE(after_hash, before_hash);

    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_color(), before_hash);
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_color(), after_hash);
    EXPECT_EQ(terrain.hash_heights(), heights_hash);
    EXPECT_EQ(terrain.hash_surface(), surface_hash);
    EXPECT_EQ(terrain.hash_walkability(), walkability_hash);
}

TEST(Terrain_color, byte_form_round_trip_and_rejections)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{2, -3});
    region.set_color_sample(0, 0, Color_sample{.tint = glm::u8vec3{1, 2, 3}, .wetness = 4});
    region.set_color_sample(63, 63, Color_sample{.tint = glm::u8vec3{0, 0, 0}, .wetness = 255});
    region.set_color_sample(10, 40, Color_sample{.tint = glm::u8vec3{255, 255, 255}, .wetness = 9});

    std::vector<std::byte> bytes;
    erhe::terrain::write_color_bytes(region, bytes);
    ASSERT_EQ(bytes.size(), erhe::terrain::get_color_byte_size(64));
    EXPECT_EQ(bytes.size(), 12u + (4u * 64u * 64u));
    EXPECT_EQ(static_cast<char>(bytes[0]), 'E');
    EXPECT_EQ(static_cast<char>(bytes[1]), 'R');
    EXPECT_EQ(static_cast<char>(bytes[2]), 'C');
    EXPECT_EQ(static_cast<char>(bytes[3]), 'L');
    // Sample (0, 0) as red, green, blue, wetness; then sample (1, 0) neutral.
    EXPECT_EQ(static_cast<int>(bytes[12]), 1);
    EXPECT_EQ(static_cast<int>(bytes[13]), 2);
    EXPECT_EQ(static_cast<int>(bytes[14]), 3);
    EXPECT_EQ(static_cast<int>(bytes[15]), 4);
    EXPECT_EQ(static_cast<int>(bytes[16]), 255);
    EXPECT_EQ(static_cast<int>(bytes[19]), 0);

    Region read{64};
    ASSERT_EQ(erhe::terrain::read_color_bytes(bytes, 64, read), Color_read_result::ok);
    EXPECT_EQ(std::memcmp(read.get_color().data(), region.get_color().data(), region.get_color().size_bytes()), 0);
    std::vector<std::byte> again;
    erhe::terrain::write_color_bytes(read, again);
    EXPECT_EQ(again, bytes);

    Region target{64};
    const std::span<const std::byte> all{bytes};
    EXPECT_EQ(erhe::terrain::read_color_bytes(all.first(0), 64, target), Color_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_color_bytes(all.first(11), 64, target), Color_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_color_bytes(all.first(bytes.size() - 1), 64, target), Color_read_result::truncated);
    std::vector<std::byte> longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_EQ(erhe::terrain::read_color_bytes(longer, 64, target), Color_read_result::trailing_bytes);
    std::vector<std::byte> bad_magic = bytes;
    bad_magic[2] = std::byte{'W'}; // the walkability block's magic
    EXPECT_EQ(erhe::terrain::read_color_bytes(bad_magic, 64, target), Color_read_result::bad_magic);
    std::vector<std::byte> bad_version = bytes;
    bad_version[4] = std::byte{2};
    EXPECT_EQ(erhe::terrain::read_color_bytes(bad_version, 64, target), Color_read_result::unsupported_version);
    Region other_size{128};
    EXPECT_EQ(erhe::terrain::read_color_bytes(bytes, 128, other_size), Color_read_result::size_mismatch);
    // A rejected payload leaves the target as it was.
    EXPECT_TRUE(target.is_color_neutral());
    EXPECT_TRUE(other_size.is_color_neutral());
}

TEST(Terrain_color, hash_follows_the_layer)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    const erhe::hash::Content_hash neutral = terrain.hash_color();
    EXPECT_TRUE(terrain.set_color_sample(glm::ivec2{3, 4}, Color_sample{.tint = glm::u8vec3{255, 254, 255}, .wetness = 0}));
    const erhe::hash::Content_hash tinted = terrain.hash_color();
    EXPECT_NE(tinted, neutral);
    EXPECT_TRUE(terrain.set_color_sample(glm::ivec2{3, 4}, Color_sample{.tint = c_white, .wetness = 1}));
    EXPECT_NE(terrain.hash_color(), tinted);
    EXPECT_NE(terrain.hash_color(), neutral);
    EXPECT_TRUE(terrain.set_color_sample(glm::ivec2{3, 4}, Color_sample{}));
    EXPECT_EQ(terrain.hash_color(), neutral);
    // The layer's hash is its own: the other layers' hashes do not see it.
    const erhe::hash::Content_hash surface = terrain.hash_surface();
    EXPECT_TRUE(terrain.set_color_sample(glm::ivec2{3, 4}, Color_sample{.tint = glm::u8vec3{1, 2, 3}, .wetness = 4}));
    EXPECT_EQ(terrain.hash_surface(), surface);
}

TEST(Terrain_color, resample_follows_the_surface_rule)
{
    Terrain_data terrain{1.0f, 128};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        static_cast<void>(terrain.add_region(region));
    }
    for (int i = 0; i < 256; i += 3) {
        const glm::ivec2 sample{i, (i * 7) % 256};
        if (terrain.is_allocated(sample)) {
            const std::uint8_t value = static_cast<std::uint8_t>(i);
            EXPECT_TRUE(terrain.set_color_sample(sample, Color_sample{.tint = glm::u8vec3{value, 255 - value, 7}, .wetness = value}));
        }
    }

    const std::unique_ptr<Terrain_data> up = erhe::terrain::make_resampled_terrain(terrain, erhe::terrain::Resample_direction::upsample);
    const Sample_rectangle bounds = terrain.get_allocated_bounds();
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            const Color_sample* const old_value = terrain.find_color_sample(glm::ivec2{i, j});
            if (old_value == nullptr) {
                continue;
            }
            for (const glm::ivec2 offset : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}}) {
                EXPECT_EQ(*up->find_color_sample((2 * glm::ivec2{i, j}) + offset), *old_value);
            }
        }
    }
    const std::unique_ptr<Terrain_data> back = erhe::terrain::make_resampled_terrain(*up, erhe::terrain::Resample_direction::downsample);
    EXPECT_EQ(back->hash_color(), terrain.hash_color());

    // A downsample keeps every second sample.
    const std::unique_ptr<Terrain_data> down = erhe::terrain::make_resampled_terrain(terrain, erhe::terrain::Resample_direction::downsample);
    const Sample_rectangle down_bounds = down->get_allocated_bounds();
    std::size_t painted = 0;
    for (int j = down_bounds.min.y; j < down_bounds.max.y; ++j) {
        for (int i = down_bounds.min.x; i < down_bounds.max.x; ++i) {
            const Color_sample* const value = down->find_color_sample(glm::ivec2{i, j});
            if (value == nullptr) {
                continue;
            }
            EXPECT_EQ(*value, *terrain.find_color_sample(2 * glm::ivec2{i, j}));
            painted += value->is_neutral() ? 0 : 1;
        }
    }
    EXPECT_GT(painted, 5u);
}

TEST(Terrain_color, chunk_vertex_color_multiplies_the_tint)
{
    // Two noise regions: chunk (0, 0) holds sample column 64 of region (1, 0).
    Terrain_data terrain{1.0f, 64};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}}) {
        static_cast<void>(terrain.add_region(region));
        erhe::terrain::fill_region(terrain, region, erhe::terrain::Region_fill{
            .kind = erhe::terrain::Fill_kind::noise, .height = 0.0f,
            .noise = erhe::terrain::Noise_parameters{.amplitude = 20.0f, .feature_size = 30.0f, .octave_count = 4, .seed = 7u}
        });
    }
    const erhe::terrain::Chunk_build_settings plain_settings{.snow_height = 120.0f};
    const erhe::terrain::Chunk_build_settings weight_settings{
        .snow_height = 120.0f, .surface_weights = erhe::terrain::Chunk_surface_weights::emit,
        .surface_rule = erhe::terrain::Surface_rule{.flat_entry = 0, .steep_entry = 1, .snow_entry = 2}
    };
    for (const erhe::terrain::Chunk_build_settings& settings : {plain_settings, weight_settings}) {
        erhe::terrain::Chunk_mesh_buffers neutral;
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, settings, neutral));
        const glm::u8vec3 red_tint{200, 100, 50};
        const glm::u8vec3 blue_tint{0, 128, 255};
        ASSERT_TRUE(terrain.set_color_sample(glm::ivec2{5, 5}, Color_sample{.tint = red_tint, .wetness = 90}));
        ASSERT_TRUE(terrain.set_color_sample(glm::ivec2{64, 10}, Color_sample{.tint = blue_tint, .wetness = 0}));
        erhe::terrain::Chunk_mesh_buffers built;
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, settings, built));
        ASSERT_TRUE(terrain.set_color_sample(glm::ivec2{5, 5}, Color_sample{}));
        ASSERT_TRUE(terrain.set_color_sample(glm::ivec2{64, 10}, Color_sample{}));
        ASSERT_EQ(built.colors.size(), neutral.colors.size());
        const std::size_t red_vertex  = (5 * 65) + 5;
        const std::size_t blue_vertex = (10 * 65) + 64;
        const std::size_t blue_skirt  = erhe::terrain::chunk_grid_vertex_count + 65 + 10; // edge 1, under a = 64
        const bool weights = (settings.surface_weights == erhe::terrain::Chunk_surface_weights::emit);
        for (std::size_t v = 0; v < built.colors.size(); ++v) {
            glm::vec4 expected = neutral.colors[v];
            if (v == red_vertex) {
                expected *= glm::vec4{glm::vec3{red_tint} / 255.0f, 1.0f};
                expected.a = weights ? (90.0f / 255.0f) : 1.0f;
            } else if ((v == blue_vertex) || (v == blue_skirt)) {
                expected *= glm::vec4{glm::vec3{blue_tint} / 255.0f, 1.0f};
            }
            EXPECT_EQ(built.colors[v], expected) << "vertex " << v;
        }
        // Under surface weights the alpha is the wetness (0 dry), without them 1.
        EXPECT_EQ(neutral.colors[red_vertex].a, weights ? 0.0f : 1.0f);
        EXPECT_NE(built.colors[red_vertex], neutral.colors[red_vertex]);
        EXPECT_EQ(built.positions, neutral.positions);
        EXPECT_EQ(built.surface_weights_low, neutral.surface_weights_low);
    }
}

TEST(Terrain_color_death_test, rejects_invalid_input)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    EXPECT_TRUE (erhe::terrain::is_valid_color_dab(terrain, Color_dab{}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.radius = -1.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.radius = 300.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.strength = std::nanf("")}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.operation = static_cast<Color_operation>(3)}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.shape = static_cast<Brush_shape>(2)}));
    EXPECT_FALSE(erhe::terrain::is_valid_color_dab(terrain, Color_dab{.center_height = std::numeric_limits<float>::infinity()}));
    Color_dab_scratch scratch;
    EXPECT_DEATH(static_cast<void>(erhe::terrain::apply_color_dab(terrain, Color_dab{.operation = static_cast<Color_operation>(3)}, scratch, nullptr)), "");
}

}
