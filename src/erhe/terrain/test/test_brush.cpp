#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using erhe::terrain::Brush_dab;
using erhe::terrain::Brush_operation;
using erhe::terrain::Brush_shape;
using erhe::terrain::Dab_scratch;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Stroke_record;
using erhe::terrain::Terrain_data;

auto height_at(const Terrain_data& terrain, const int i, const int j) -> float
{
    const float* sample = terrain.find_sample(glm::ivec2{i, j});
    EXPECT_NE(sample, nullptr);
    return (sample != nullptr) ? *sample : 0.0f;
}

auto copy_heights(const Terrain_data& terrain) -> std::vector<float>
{
    std::vector<float> result;
    for (const erhe::terrain::Region_map::value_type& entry : terrain.get_regions()) {
        const std::span<const float> heights = entry.second->get_heights();
        result.insert(result.end(), heights.begin(), heights.end());
    }
    return result;
}

auto same_bits(const std::vector<float>& a, const std::vector<float>& b) -> bool
{
    return (a.size() == b.size()) && (std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

TEST(Terrain_brush, weight)
{
    EXPECT_EQ(erhe::terrain::get_brush_weight(0.0f, 4.0f, 0.5f), 1.0f);
    EXPECT_EQ(erhe::terrain::get_brush_weight(2.0f, 4.0f, 0.5f), 1.0f);
    EXPECT_EQ(erhe::terrain::get_brush_weight(3.0f, 4.0f, 0.5f), 0.5f);
    EXPECT_EQ(erhe::terrain::get_brush_weight(4.0f, 4.0f, 0.5f), 0.0f);
    EXPECT_EQ(erhe::terrain::get_brush_weight(4.0f, 4.0f, 0.0f), 1.0f);
    EXPECT_EQ(erhe::terrain::get_brush_weight(4.5f, 4.0f, 0.0f), 0.0f);
}

TEST(Terrain_brush, raise_and_lower)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch scratch;
    Brush_dab   dab{.operation = Brush_operation::raise, .center = {10.0f, 10.0f}, .radius = 3.0f, .strength = 2.0f, .falloff = 0.0f, .time_step = 0.5f, .shape = Brush_shape::circle};
    const Sample_rectangle raised = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(raised, Sample_rectangle::from_inclusive(glm::ivec2{7, 7}, glm::ivec2{13, 13}));
    EXPECT_EQ(height_at(terrain, 10, 10), 1.0f);
    EXPECT_EQ(height_at(terrain, 13, 10), 1.0f); // on the radius, hard edge
    EXPECT_EQ(height_at(terrain, 12, 12), 1.0f);
    EXPECT_EQ(height_at(terrain, 13, 13), 0.0f); // outside the radius
    EXPECT_EQ(height_at(terrain, 14, 10), 0.0f);

    dab.operation = Brush_operation::lower;
    dab.time_step = 1.0f;
    const Sample_rectangle lowered = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(lowered, raised);
    EXPECT_EQ(height_at(terrain, 10, 10), -1.0f);
    EXPECT_EQ(height_at(terrain, 14, 10),  0.0f);
}

TEST(Terrain_brush, falloff)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch     scratch;
    const Brush_dab dab{.operation = Brush_operation::raise, .center = {20.0f, 20.0f}, .radius = 4.0f, .strength = 1.0f, .falloff = 0.5f, .time_step = 1.0f};
    const Sample_rectangle changed = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    // Weight 0 on the radius: the samples at distance 4 are unchanged.
    EXPECT_EQ(changed, Sample_rectangle::from_inclusive(glm::ivec2{17, 17}, glm::ivec2{23, 23}));
    EXPECT_EQ(height_at(terrain, 20, 20), 1.0f);
    EXPECT_EQ(height_at(terrain, 22, 20), 1.0f);
    EXPECT_EQ(height_at(terrain, 23, 20), 0.5f);
    EXPECT_EQ(height_at(terrain, 24, 20), 0.0f);
}

TEST(Terrain_brush, sphere_equals_circle_on_flat_ground)
{
    // Flat at 3 m with the centre on it: the 3D distance of every sample is its horizontal one.
    const auto make = []() -> Terrain_data {
        Terrain_data terrain{1.0f, 64};
        terrain.add_region(glm::ivec2{0, 0});
        erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, erhe::terrain::Region_fill{.kind = erhe::terrain::Fill_kind::flat, .height = 3.0f});
        return terrain;
    };
    for (const Brush_operation operation : {Brush_operation::raise, Brush_operation::lower, Brush_operation::smooth, Brush_operation::flatten}) {
        Terrain_data sphere_terrain = make();
        Terrain_data circle_terrain = make();
        Dab_scratch  scratch;
        Brush_dab sphere{
            .operation = operation, .center = {20.3f, 19.6f}, .radius = 6.5f, .strength = 2.0f, .falloff = 0.5f, .time_step = 0.25f,
            .reference_height = 1.0f, .shape = Brush_shape::sphere, .center_height = 3.0f
        };
        Brush_dab circle = sphere;
        circle.shape = Brush_shape::circle;
        const Sample_rectangle sphere_changed = erhe::terrain::apply_dab(sphere_terrain, sphere, scratch, nullptr);
        const Sample_rectangle circle_changed = erhe::terrain::apply_dab(circle_terrain, circle, scratch, nullptr);
        EXPECT_EQ(sphere_changed, circle_changed);
        EXPECT_TRUE(same_bits(copy_heights(sphere_terrain), copy_heights(circle_terrain)));
        if (operation != Brush_operation::smooth) {
            EXPECT_FALSE(sphere_changed.is_empty());
        }
    }
}

TEST(Terrain_brush, sphere_leaves_out_a_cliff_beyond_the_radius)
{
    // Ground at 0 up to x = 11, a 10 m cliff from x = 12.
    const auto make = []() -> Terrain_data {
        Terrain_data terrain{1.0f, 64};
        erhe::terrain::Region& region = terrain.add_region(glm::ivec2{0, 0});
        for (int j = 0; j < 64; ++j) {
            for (int i = 12; i < 64; ++i) {
                region.set_height(i, j, 10.0f);
            }
        }
        return terrain;
    };
    Terrain_data sphere_terrain = make();
    Terrain_data circle_terrain = make();
    Dab_scratch  scratch;
    Brush_dab    sphere{
        .operation = Brush_operation::raise, .center = {10.0f, 10.0f}, .radius = 4.0f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f,
        .shape = Brush_shape::sphere, .center_height = 0.0f
    };
    Brush_dab circle = sphere;
    circle.shape = Brush_shape::circle;
    EXPECT_EQ(erhe::terrain::apply_dab(sphere_terrain, sphere, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{6, 6}, glm::ivec2{11, 14}));
    EXPECT_EQ(erhe::terrain::apply_dab(circle_terrain, circle, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{6, 6}, glm::ivec2{14, 14}));
    // Inside the horizontal radius, 10 m above the centre: only the circle raises it.
    EXPECT_EQ(height_at(sphere_terrain, 13, 10), 10.0f);
    EXPECT_EQ(height_at(circle_terrain, 13, 10), 11.0f);
    // On the ground both raise.
    EXPECT_EQ(height_at(sphere_terrain, 8, 10), 1.0f);
    EXPECT_EQ(height_at(circle_terrain, 8, 10), 1.0f);

    // From the top of the cliff the ground below is left out instead.
    Terrain_data top_terrain = make();
    Brush_dab    top = sphere;
    top.center        = glm::vec2{14.0f, 10.0f};
    top.center_height = 10.0f;
    static_cast<void>(erhe::terrain::apply_dab(top_terrain, top, scratch, nullptr));
    EXPECT_EQ(height_at(top_terrain, 11, 10), 0.0f);
    EXPECT_EQ(height_at(top_terrain, 12, 10), 11.0f);
}

TEST(Terrain_brush, smooth_and_flatten)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0}).set_height(10, 10, 9.0f);
    Dab_scratch scratch;
    Brush_dab   smooth{.operation = Brush_operation::smooth, .center = {10.0f, 10.0f}, .radius = 0.5f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f, .shape = Brush_shape::circle};
    const Sample_rectangle smoothed = erhe::terrain::apply_dab(terrain, smooth, scratch, nullptr);
    EXPECT_EQ(smoothed, Sample_rectangle::from_inclusive(glm::ivec2{10, 10}, glm::ivec2{10, 10}));
    EXPECT_EQ(height_at(terrain, 10, 10), 1.0f); // the mean of the 3 x 3 neighbourhood

    // Half the way to the reference height.
    Brush_dab flatten{.operation = Brush_operation::flatten, .center = {30.0f, 30.0f}, .radius = 1.0f, .strength = 0.5f, .falloff = 0.0f, .time_step = 1.0f, .reference_height = 2.0f, .shape = Brush_shape::circle};
    const Sample_rectangle flattened = erhe::terrain::apply_dab(terrain, flatten, scratch, nullptr);
    EXPECT_EQ(flattened, Sample_rectangle::from_inclusive(glm::ivec2{29, 29}, glm::ivec2{31, 31}));
    EXPECT_EQ(height_at(terrain, 30, 30), 1.0f);
    EXPECT_EQ(height_at(terrain, 30, 29), 1.0f);
    EXPECT_EQ(height_at(terrain, 29, 29), 0.0f);

    // A sample already at the reference height is not changed.
    flatten.reference_height = 0.0f;
    flatten.center           = glm::vec2{40.0f, 40.0f};
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, flatten, scratch, nullptr).is_empty());
}

TEST(Terrain_brush, smudge_pushes_as_flatten_toward_the_carried_height)
{
    // A noise-like field: every sample of the brush differs from the carried height.
    const auto fill = [](Terrain_data& terrain) {
        erhe::terrain::Region& region = terrain.add_region(glm::ivec2{0, 0});
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                region.set_height(i, j, std::sin(0.37f * static_cast<float>(i)) + std::cos(0.23f * static_cast<float>(j)));
            }
        }
    };
    Terrain_data flattened{1.0f, 64};
    Terrain_data smudged  {1.0f, 64};
    fill(flattened);
    fill(smudged);
    Dab_scratch scratch;
    const float time_step = 1.0f / 60.0f;
    // Flatten at the push rate is smudge's arithmetic: the same heights bit for bit.
    const Brush_dab flatten{
        .operation = Brush_operation::flatten, .center = {20.0f, 20.0f}, .radius = 6.0f,
        .strength = erhe::terrain::smudge_push_rate, .falloff = 0.5f, .time_step = time_step, .reference_height = 3.0f
    };
    Brush_dab smudge = flatten;
    smudge.operation = Brush_operation::smudge;
    smudge.strength  = 0.25f; // the pickup rate: the dab does not read it
    EXPECT_EQ(erhe::terrain::apply_dab(flattened, flatten, scratch, nullptr), erhe::terrain::apply_dab(smudged, smudge, scratch, nullptr));
    EXPECT_TRUE(same_bits(copy_heights(flattened), copy_heights(smudged)));

    // The carried height moves toward the height under the centre: the next dab differs from flatten's.
    const float target = height_at(smudged, 20, 20);
    smudge.reference_height = erhe::terrain::update_smudge_height(smudge.reference_height, target, 5.0f, time_step);
    EXPECT_LT(smudge.reference_height, 3.0f);
    EXPECT_GT(smudge.reference_height, target);
    static_cast<void>(erhe::terrain::apply_dab(flattened, flatten, scratch, nullptr));
    static_cast<void>(erhe::terrain::apply_dab(smudged, smudge, scratch, nullptr));
    EXPECT_FALSE(same_bits(copy_heights(flattened), copy_heights(smudged)));
    EXPECT_LT(height_at(smudged, 20, 20), height_at(flattened, 20, 20));

    // A zero time step pushes nothing.
    smudge.time_step = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_dab(smudged, smudge, scratch, nullptr).is_empty());
}

TEST(Terrain_brush, smudge_pickup_is_frame_rate_independent_and_converges)
{
    const float carried = 10.0f;
    const float target  = -2.0f;
    const float rate    = 5.0f;
    for (const float step : {1.0f / 120.0f, 1.0f / 60.0f, 0.05f, 0.5f}) {
        const float one  = erhe::terrain::update_smudge_height(carried, target, rate, step);
        const float half = erhe::terrain::update_smudge_height(
            erhe::terrain::update_smudge_height(carried, target, rate, 0.5f * step), target, rate, 0.5f * step
        );
        // Float rounding of two updates: within 1e-5 of the 12 m between carried and target.
        EXPECT_NEAR(one, half, 1.0e-5f * 12.0f) << "step " << step;
        EXPECT_NEAR(one, target + ((carried - target) * std::exp(-rate * step)), 1.0e-5f * 12.0f) << "step " << step;
    }
    EXPECT_EQ(erhe::terrain::get_smudge_pickup_share(rate, 0.0f), 0.0f);
    float value = carried;
    for (int i = 0; i < 600; ++i) {
        value = erhe::terrain::update_smudge_height(value, target, rate, 1.0f / 60.0f);
    }
    // Ten seconds at 5 per second: exp(-50) of the distance is below float rounding of the target.
    EXPECT_NEAR(value, target, 1.0e-5f);
}

TEST(Terrain_brush, smooth_at_the_edge_of_the_allocated_area)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0}).set_height(0, 0, 4.0f);
    Dab_scratch     scratch;
    const Brush_dab smooth{.operation = Brush_operation::smooth, .center = {0.0f, 0.0f}, .radius = 0.5f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f, .shape = Brush_shape::circle};
    erhe::terrain::apply_dab(terrain, smooth, scratch, nullptr);
    // The mean of the four allocated samples of the neighbourhood.
    EXPECT_EQ(height_at(terrain, 0, 0), 1.0f);
}

TEST(Terrain_brush, dab_over_region_border)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{1, 0});
    Dab_scratch     scratch;
    const Brush_dab dab{.operation = Brush_operation::raise, .center = {64.0f, 10.0f}, .radius = 3.0f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f};
    const Sample_rectangle changed = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(changed, Sample_rectangle::from_inclusive(glm::ivec2{61, 7}, glm::ivec2{67, 13}));
    EXPECT_EQ(height_at(terrain, 61, 10), 1.0f);
    EXPECT_EQ(height_at(terrain, 63, 10), 1.0f);
    EXPECT_EQ(height_at(terrain, 64, 10), 1.0f);
    EXPECT_EQ(height_at(terrain, 67, 10), 1.0f);
}

TEST(Terrain_brush, dab_over_unallocated_samples)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch     scratch;
    Brush_dab       dab{.operation = Brush_operation::raise, .center = {63.0f, 0.0f}, .radius = 3.0f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f};
    const Sample_rectangle changed = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(changed, Sample_rectangle::from_inclusive(glm::ivec2{60, 0}, glm::ivec2{63, 3}));
    EXPECT_EQ(terrain.get_region_count(), 1u);
    EXPECT_EQ(height_at(terrain, 63, 0), 1.0f);

    dab.center = glm::vec2{-10.0f, 100.0f};
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(terrain.get_region_count(), 1u);
}

TEST(Terrain_brush, stroke_record_round_trip_bit_for_bit)
{
    Terrain_data terrain{1.0f, 64};
    const erhe::terrain::Region_fill fill{
        .kind   = erhe::terrain::Fill_kind::noise,
        .height = 0.0f,
        .noise  = erhe::terrain::Noise_parameters{.amplitude = 6.0f, .feature_size = 40.0f, .octave_count = 5, .seed = 7u}
    };
    for (int ry = -1; ry <= 0; ++ry) {
        for (int rx = -1; rx <= 0; ++rx) {
            terrain.add_region(glm::ivec2{rx, ry});
            erhe::terrain::fill_region(terrain, glm::ivec2{rx, ry}, fill);
        }
    }
    const std::vector<float>             before_heights = copy_heights(terrain);
    const erhe::hash::Content_hash       before_hash    = terrain.hash_heights();

    Stroke_record    record;
    Dab_scratch      scratch;
    Sample_rectangle stroke_changed{};
    const Brush_operation operations[] = {Brush_operation::raise, Brush_operation::smooth, Brush_operation::lower, Brush_operation::flatten};
    for (int step = 0; step < 24; ++step) {
        const Brush_dab dab{
            .operation        = operations[step % 4],
            .center           = glm::vec2{-20.0f + (2.0f * static_cast<float>(step)), -5.0f + static_cast<float>(step % 3)},
            .radius           = 6.0f,
            .strength         = 3.0f,
            .falloff          = 0.5f,
            .time_step        = 1.0f / 60.0f,
            .reference_height = 1.0f
        };
        stroke_changed.include(erhe::terrain::apply_dab(terrain, dab, scratch, &record));
    }
    record.finish(terrain);
    ASSERT_FALSE(record.is_empty());
    const std::vector<float>       after_heights = copy_heights(terrain);
    const erhe::hash::Content_hash after_hash    = terrain.hash_heights();
    EXPECT_NE(before_hash, after_hash);

    // Every changed sample lies in the record's tiles.
    const Sample_rectangle bounds = record.get_bounds();
    EXPECT_EQ(bounds.intersect(stroke_changed), stroke_changed);

    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(rectangles.size(), record.get_tile_count());
    EXPECT_TRUE(same_bits(copy_heights(terrain), before_heights));
    EXPECT_EQ(terrain.hash_heights(), before_hash);

    record.apply_after(terrain, rectangles);
    EXPECT_TRUE(same_bits(copy_heights(terrain), after_heights));
    EXPECT_EQ(terrain.hash_heights(), after_hash);

    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_heights(), before_hash);
}

TEST(Terrain_brush, stroke_without_change_records_nothing)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Stroke_record record;
    Dab_scratch   scratch;
    // Flatten to the height the samples already have.
    const Brush_dab dab{.operation = Brush_operation::flatten, .center = {10.0f, 10.0f}, .radius = 5.0f, .strength = 1.0f, .falloff = 0.5f, .time_step = 1.0f, .reference_height = 0.0f, .shape = Brush_shape::circle};
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, &record).is_empty());
    // A raise followed by an equal lower leaves the tile unchanged.
    const Brush_dab raise{.operation = Brush_operation::raise, .center = {10.0f, 10.0f}, .radius = 5.0f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f, .shape = Brush_shape::circle};
    Brush_dab lower = raise;
    lower.operation = Brush_operation::lower;
    erhe::terrain::apply_dab(terrain, raise, scratch, &record);
    erhe::terrain::apply_dab(terrain, lower, scratch, &record);
    EXPECT_FALSE(record.is_empty());
    record.finish(terrain);
    EXPECT_TRUE(record.is_empty());
}


TEST(Terrain_brush, non_positive_rate_changes_nothing)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch scratch;
    Brush_dab   dab{.operation = Brush_operation::raise, .center = {10.0f, 10.0f}, .radius = 3.0f, .strength = 0.0f, .falloff = 0.0f, .time_step = 1.0f};
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.strength  = 1.0f;
    dab.time_step = -1.0f;
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.operation = Brush_operation::lower;
    dab.strength  = -2.0f;
    dab.time_step = 1.0f;
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(height_at(terrain, 10, 10), 0.0f);
}

TEST(Terrain_brush, flatten_share_is_clamped)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch     scratch;
    // strength * time_step of 50: the sample reaches the reference height and does not overshoot it.
    const Brush_dab dab{.operation = Brush_operation::flatten, .center = {10.0f, 10.0f}, .radius = 1.0f, .strength = 50.0f, .falloff = 0.0f, .time_step = 1.0f, .reference_height = 3.0f, .shape = Brush_shape::circle};
    erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(height_at(terrain, 10, 10), 3.0f);
    Brush_dab smooth = dab;
    smooth.operation = Brush_operation::smooth;
    smooth.radius    = 0.5f;
    erhe::terrain::apply_dab(terrain, smooth, scratch, nullptr);
    // The mean of the cross of five raised samples (3 x 5 / 9) and no further.
    EXPECT_NEAR(height_at(terrain, 10, 10), 15.0f / 9.0f, 1.0e-6f);
}

TEST(Terrain_brush, far_dab_with_the_largest_radius)
{
    // Two regions far apart and a dab at the largest radius: clamped before the conversion to int.
    Terrain_data terrain{0.25f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{40, 40});
    Dab_scratch scratch;
    Brush_dab   dab{.operation = Brush_operation::raise, .center = {1.0e30f, -1.0e30f}, .radius = erhe::terrain::get_max_dab_radius(0.25f), .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f};
    EXPECT_TRUE(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.center = glm::vec2{8.0f, 8.0f};
    const Sample_rectangle changed = erhe::terrain::apply_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(changed, (Sample_rectangle{.min = {0, 0}, .max = {64, 64}}));
    EXPECT_EQ(height_at(terrain, 40 * 64, 40 * 64), 0.0f);
}

TEST(Terrain_brush_death_test, rejects_non_finite_dabs)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Dab_scratch     scratch;
    const Brush_dab good{.operation = Brush_operation::raise, .center = {10.0f, 10.0f}, .radius = 3.0f, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f};
    const float     nan = std::numeric_limits<float>::quiet_NaN();
    const float     inf = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(erhe::terrain::is_valid_brush_dab(terrain, good));
    {
        Brush_dab large = good;
        large.radius = 256.0f;
        EXPECT_TRUE(erhe::terrain::is_valid_brush_dab(terrain, large));
        large.radius = 256.5f;
        EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, large));
        large.radius = 0.0f;
        EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, large));
        large.radius = 1.0f;
        large.falloff = nan;
        EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, large));
    }
    Brush_dab dab = good; dab.center.x         = nan; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.radius           = inf; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.radius           = 300.0f; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.strength         = nan; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.falloff          = nan; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.time_step        = inf; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.reference_height = nan; EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.center_height    = nan; EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, dab));
    EXPECT_DEATH(erhe::terrain::apply_dab(terrain, dab, scratch, nullptr), "");
    dab = good;           dab.center_height    = inf; EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, dab));
    dab = good;           dab.shape            = static_cast<Brush_shape>(2); EXPECT_FALSE(erhe::terrain::is_valid_brush_dab(terrain, dab));
}

TEST(Terrain_brush, capture_over_unallocated_tiles)
{
    // An L of three regions: the tiles around the shared corner, one of them in the missing region.
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{1, 0});
    terrain.add_region(glm::ivec2{0, 1});
    Stroke_record record;
    record.capture_before(terrain, Sample_rectangle::from_inclusive(glm::ivec2{60, 60}, glm::ivec2{67, 67}));
    EXPECT_EQ(record.get_tile_count(), 3u);
    // A rectangle wholly in unallocated samples adds no tile.
    record.capture_before(terrain, Sample_rectangle::from_inclusive(glm::ivec2{70, 70}, glm::ivec2{90, 90}));
    record.capture_before(terrain, Sample_rectangle::from_inclusive(glm::ivec2{-40, 0}, glm::ivec2{-1, 10}));
    EXPECT_EQ(record.get_tile_count(), 3u);

    const erhe::hash::Content_hash before_hash = terrain.hash_heights();
    Dab_scratch     scratch;
    const Brush_dab dab{.operation = Brush_operation::raise, .center = {64.0f, 64.0f}, .radius = 6.0f, .strength = 1.0f, .falloff = 0.5f, .time_step = 1.0f};
    const Sample_rectangle changed = erhe::terrain::apply_dab(terrain, dab, scratch, &record);
    EXPECT_FALSE(changed.is_empty());
    record.finish(terrain);
    EXPECT_EQ(record.get_tile_count(), 3u);
    const erhe::hash::Content_hash after_hash = terrain.hash_heights();
    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_heights(), before_hash);
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_heights(), after_hash);
}

}
