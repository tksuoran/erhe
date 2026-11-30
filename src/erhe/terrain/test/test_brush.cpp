#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace {

using erhe::terrain::Brush_dab;
using erhe::terrain::Brush_operation;
using erhe::terrain::Brush_shape;
using erhe::terrain::Dab_scratch;
using erhe::terrain::Height_smudge_patch;
using erhe::terrain::Smudge_patch_anchor;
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

// A smudge dab of full push (weight 1 inside the radius, push share 1) and no pickup: the patch moves unchanged.
auto carry_dab(const glm::vec2 center, const float radius, const Smudge_patch_anchor anchor) -> Brush_dab
{
    return Brush_dab{
        .operation = Brush_operation::smudge, .center = center, .radius = radius, .strength = 0.0f, .falloff = 0.0f, .time_step = 0.1f,
        .shape = Brush_shape::circle, .patch_anchor = anchor
    };
}

// Heights h(i) along x on every row.
void fill_rows(Terrain_data& terrain, const glm::ivec2 region, const std::function<float(int)>& height_of)
{
    erhe::terrain::Region& target = terrain.add_region(region);
    const int size = terrain.get_region_size();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            target.set_height(i, j, height_of((region.x * size) + i));
        }
    }
}

auto bump(const float peak) -> std::function<float(int)>
{
    return [peak](const int i) -> float {
        const float x = static_cast<float>(i) - peak;
        return 2.0f * std::exp(-(x * x) / 8.0f);
    };
}

auto row_peak(const Terrain_data& terrain, const int first, const int last, const int j) -> int
{
    int best = first;
    for (int i = first; i <= last; ++i) {
        if (height_at(terrain, i, j) > height_at(terrain, best, j)) {
            best = i;
        }
    }
    return best;
}

TEST(Terrain_brush, smudge_with_a_still_brush_changes_nothing)
{
    Terrain_data terrain{1.0f, 64};
    const erhe::terrain::Region_fill fill{
        .kind   = erhe::terrain::Fill_kind::noise,
        .height = 0.0f,
        .noise  = erhe::terrain::Noise_parameters{.amplitude = 6.0f, .feature_size = 20.0f, .octave_count = 5, .seed = 3u}
    };
    terrain.add_region(glm::ivec2{0, 0});
    erhe::terrain::fill_region(terrain, glm::ivec2{0, 0}, fill);
    const std::vector<float> before = copy_heights(terrain);
    Dab_scratch         scratch;
    Height_smudge_patch patch;
    for (const Brush_shape shape : {Brush_shape::sphere, Brush_shape::circle}) {
        for (const glm::vec2 center : {glm::vec2{30.0f, 30.0f}, glm::vec2{30.3f, 29.8f}}) {
            patch.clear();
            Brush_dab dab{
                .operation = Brush_operation::smudge, .center = center, .radius = 7.0f, .strength = 5.0f, .falloff = 0.5f,
                .time_step = 1.0f / 60.0f, .shape = shape, .center_height = *terrain.get_height(center)
            };
            for (int n = 0; n < 20; ++n) {
                EXPECT_TRUE(erhe::terrain::apply_smudge_dab(terrain, dab, patch, scratch, nullptr).is_empty());
            }
        }
    }
    // brush_center with the centre on a sample is a still brush too.
    patch.clear();
    for (int n = 0; n < 20; ++n) {
        EXPECT_TRUE(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{30.0f, 31.0f}, 7.0f, Smudge_patch_anchor::brush_center), patch, scratch, nullptr).is_empty());
    }
    EXPECT_TRUE(same_bits(copy_heights(terrain), before));
    EXPECT_EQ(patch.reach, 7);
    EXPECT_EQ(patch.values.size(), 15u * 15u);
}

TEST(Terrain_brush, smudge_drag_displaces_a_bump)
{
    Terrain_data terrain{1.0f, 64};
    fill_rows(terrain, glm::ivec2{0, 0}, bump(24.0f));
    Dab_scratch         scratch;
    Height_smudge_patch patch;
    // Four dabs of one sample each: the bump is carried four samples, its shape kept (the former single carried
    // height made the brush one level).
    for (int k = 0; k <= 4; ++k) {
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{24.0f + static_cast<float>(k), 32.0f}, 8.0f, Smudge_patch_anchor::sample_grid), patch, scratch, nullptr));
    }
    EXPECT_EQ(row_peak(terrain, 10, 50, 32), 28);
    for (int i = 22; i <= 36; ++i) {
        EXPECT_NEAR(height_at(terrain, i, 32), bump(28.0f)(i), 1.0e-6f) << "sample " << i;
    }
    EXPECT_GT(height_at(terrain, 28, 32) - height_at(terrain, 31, 32), 1.0f);

    // A real pickup rate blurs the carried bump a little; its peak still moves along.
    Terrain_data blurred{1.0f, 64};
    fill_rows(blurred, glm::ivec2{0, 0}, bump(24.0f));
    patch.clear();
    for (int k = 0; k <= 6; ++k) {
        const glm::vec2 center{24.0f + static_cast<float>(k), 32.0f};
        const Brush_dab dab{
            .operation = Brush_operation::smudge, .center = center, .radius = 8.0f, .strength = 2.0f, .falloff = 0.5f,
            .time_step = 1.0f / 60.0f, .center_height = *blurred.get_height(center)
        };
        for (int n = 0; n < 4; ++n) {
            static_cast<void>(erhe::terrain::apply_smudge_dab(blurred, dab, patch, scratch, nullptr));
        }
    }
    EXPECT_GT(row_peak(blurred, 10, 50, 32), 25);
    EXPECT_GT(height_at(blurred, 28, 32) - height_at(blurred, 34, 32), 0.5f);
}

TEST(Terrain_brush, smudge_anchors_agree_on_samples_and_brush_center_follows_sub_sample_motion)
{
    // With every centre on a sample both anchors carry the same bits.
    Terrain_data grid  {1.0f, 64};
    Terrain_data center{1.0f, 64};
    fill_rows(grid,   glm::ivec2{0, 0}, bump(24.0f));
    fill_rows(center, glm::ivec2{0, 0}, bump(24.0f));
    Dab_scratch         scratch;
    Height_smudge_patch grid_patch;
    Height_smudge_patch center_patch;
    for (int k = 0; k <= 5; ++k) {
        const glm::vec2 position{24.0f + static_cast<float>(k), 32.0f - static_cast<float>(k % 2)};
        Brush_dab dab{.operation = Brush_operation::smudge, .center = position, .radius = 6.0f, .strength = 3.0f, .falloff = 0.5f, .time_step = 1.0f / 60.0f, .shape = Brush_shape::circle};
        dab.patch_anchor = Smudge_patch_anchor::sample_grid;
        static_cast<void>(erhe::terrain::apply_smudge_dab(grid, dab, grid_patch, scratch, nullptr));
        dab.patch_anchor = Smudge_patch_anchor::brush_center;
        static_cast<void>(erhe::terrain::apply_smudge_dab(center, dab, center_patch, scratch, nullptr));
    }
    EXPECT_TRUE(same_bits(copy_heights(grid), copy_heights(center)));
    EXPECT_FALSE(same_bits(copy_heights(grid), [&]() { Terrain_data fresh{1.0f, 64}; fill_rows(fresh, glm::ivec2{0, 0}, bump(24.0f)); return copy_heights(fresh); }()));

    // A move of 0.4 samples: sample_grid waits for a sample crossing, brush_center carries the bump 0.4 samples.
    for (const Smudge_patch_anchor anchor : {Smudge_patch_anchor::sample_grid, Smudge_patch_anchor::brush_center}) {
        Terrain_data terrain{1.0f, 64};
        fill_rows(terrain, glm::ivec2{0, 0}, bump(24.0f));
        const std::vector<float> before = copy_heights(terrain);
        Height_smudge_patch patch;
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{24.0f, 32.0f}, 6.0f, anchor), patch, scratch, nullptr));
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{24.4f, 32.0f}, 6.0f, anchor), patch, scratch, nullptr));
        if (anchor == Smudge_patch_anchor::sample_grid) {
            EXPECT_TRUE(same_bits(copy_heights(terrain), before));
        } else {
            EXPECT_GT(height_at(terrain, 25, 32), height_at(terrain, 23, 32));
            // Sample 25 takes the bump at 24.6: 0.4 of the cell over 24 and 0.6 of the cell over 25.
            EXPECT_NEAR(height_at(terrain, 25, 32), (0.4f * bump(24.0f)(24)) + (0.6f * bump(24.0f)(25)), 1.0e-6f);
        }
    }

    // Half a sample per dab with brush_center: the bump moves at every dab, a sample per two dabs.
    Terrain_data half{1.0f, 64};
    fill_rows(half, glm::ivec2{0, 0}, bump(24.0f));
    Height_smudge_patch patch;
    for (int k = 0; k <= 6; ++k) {
        static_cast<void>(erhe::terrain::apply_smudge_dab(half, carry_dab(glm::vec2{24.0f + (0.5f * static_cast<float>(k)), 32.0f}, 6.0f, Smudge_patch_anchor::brush_center), patch, scratch, nullptr));
    }
    EXPECT_EQ(row_peak(half, 10, 50, 32), 27);
}

TEST(Terrain_brush, smudge_cells_over_unallocated_samples)
{
    // Heights h = x on a region of samples 0 .. 63; the patch reaches past sample 63.
    Dab_scratch scratch;
    {
        Terrain_data terrain{1.0f, 64};
        fill_rows(terrain, glm::ivec2{0, 0}, [](const int i) { return static_cast<float>(i); });
        Height_smudge_patch patch;
        // Picked up at 62: the cells over 64 .. 66 are invalid. At 60 the cells over 62 and 63 take the terrain
        // there, so those samples keep their heights; the samples before them take the heights two samples on.
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{62.0f, 10.0f}, 4.0f, Smudge_patch_anchor::sample_grid), patch, scratch, nullptr));
        EXPECT_EQ(patch.valid[(4 * 9) + 4 + 2], 0u);
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{60.0f, 10.0f}, 4.0f, Smudge_patch_anchor::sample_grid), patch, scratch, nullptr));
        EXPECT_EQ(patch.valid[(4 * 9) + 4 + 2], 1u);
        for (int i = 56; i <= 61; ++i) {
            EXPECT_EQ(height_at(terrain, i, 10), static_cast<float>(i + 2)) << "sample " << i;
        }
        EXPECT_EQ(height_at(terrain, 62, 10), 62.0f);
        EXPECT_EQ(height_at(terrain, 63, 10), 63.0f);
        EXPECT_EQ(height_at(terrain, 55, 10), 55.0f);
    }
    {
        // brush_center: a cell reading an unallocated sample is invalid, and a sample whose cells are not all valid
        // is not pushed.
        Terrain_data terrain{1.0f, 64};
        fill_rows(terrain, glm::ivec2{0, 0}, [](const int i) { return static_cast<float>(i); });
        Height_smudge_patch patch;
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{62.0f, 10.0f}, 4.0f, Smudge_patch_anchor::brush_center), patch, scratch, nullptr));
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{61.5f, 10.0f}, 4.0f, Smudge_patch_anchor::brush_center), patch, scratch, nullptr));
        for (int i = 58; i <= 62; ++i) {
            EXPECT_EQ(height_at(terrain, i, 10), static_cast<float>(i) + 0.5f) << "sample " << i;
        }
        EXPECT_EQ(height_at(terrain, 63, 10), 63.0f);
    }
    {
        // A dab whose patch lies beyond every allocated sample changes nothing and keeps the patch.
        Terrain_data terrain{1.0f, 64};
        fill_rows(terrain, glm::ivec2{0, 0}, [](const int i) { return static_cast<float>(i); });
        const std::vector<float> before = copy_heights(terrain);
        Height_smudge_patch patch;
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{10.0f, 10.0f}, 4.0f, Smudge_patch_anchor::sample_grid), patch, scratch, nullptr));
        const std::vector<float> carried = patch.values;
        EXPECT_TRUE(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{1.0e30f, -1.0e30f}, 4.0f, Smudge_patch_anchor::brush_center), patch, scratch, nullptr).is_empty());
        EXPECT_TRUE(same_bits(patch.values, carried));
        EXPECT_TRUE(same_bits(copy_heights(terrain), before));
    }
}

TEST(Terrain_brush, smudge_patch_across_a_region_seam)
{
    Terrain_data terrain{1.0f, 64};
    fill_rows(terrain, glm::ivec2{0, 0}, bump(62.0f));
    fill_rows(terrain, glm::ivec2{1, 0}, bump(62.0f));
    Dab_scratch         scratch;
    Height_smudge_patch patch;
    for (int k = 0; k <= 4; ++k) {
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, carry_dab(glm::vec2{62.0f + static_cast<float>(k), 20.0f}, 8.0f, Smudge_patch_anchor::sample_grid), patch, scratch, nullptr));
    }
    EXPECT_EQ(row_peak(terrain, 50, 80, 20), 66);
    for (int i = 60; i <= 72; ++i) {
        EXPECT_NEAR(height_at(terrain, i, 20), bump(66.0f)(i), 1.0e-6f) << "sample " << i;
    }
}

TEST(Terrain_brush, smudge_stroke_record_round_trip)
{
    Terrain_data terrain{1.0f, 64};
    fill_rows(terrain, glm::ivec2{0, 0}, bump(20.0f));
    fill_rows(terrain, glm::ivec2{1, 0}, bump(20.0f));
    const erhe::hash::Content_hash before_hash = terrain.hash_heights();
    Stroke_record       record;
    Dab_scratch         scratch;
    Height_smudge_patch patch;
    for (int k = 0; k < 40; ++k) {
        const glm::vec2 center{20.0f + (1.5f * static_cast<float>(k)), 30.0f + static_cast<float>(k % 3)};
        const Brush_dab dab{
            .operation = Brush_operation::smudge, .center = center, .radius = 6.0f, .strength = 4.0f, .falloff = 0.5f,
            .time_step = 1.0f / 60.0f, .center_height = *terrain.get_height(center),
            .patch_anchor = ((k % 2) == 0) ? Smudge_patch_anchor::sample_grid : Smudge_patch_anchor::brush_center
        };
        static_cast<void>(erhe::terrain::apply_smudge_dab(terrain, dab, patch, scratch, &record));
    }
    record.finish(terrain);
    ASSERT_FALSE(record.is_empty());
    const erhe::hash::Content_hash after_hash = terrain.hash_heights();
    EXPECT_NE(before_hash, after_hash);
    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_heights(), before_hash);
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_heights(), after_hash);
}

TEST(Terrain_brush, smudge_pickup_share_is_frame_rate_independent)
{
    const float rate = 5.0f;
    for (const float step : {1.0f / 120.0f, 1.0f / 60.0f, 0.05f, 0.5f}) {
        const float one  = erhe::terrain::get_smudge_pickup_share(rate, step);
        const float half = erhe::terrain::get_smudge_pickup_share(rate, 0.5f * step);
        // Two half steps leave (1 - half)^2 of the distance, one step 1 - one.
        EXPECT_NEAR(1.0f - one, (1.0f - half) * (1.0f - half), 1.0e-6f) << "step " << step;
        EXPECT_NEAR(one, 1.0f - std::exp(-rate * step), 1.0e-6f) << "step " << step;
    }
    EXPECT_EQ(erhe::terrain::get_smudge_pickup_share(rate, 0.0f), 0.0f);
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

TEST(Terrain_brush, before_height_reads_the_record_and_the_present_heights)
{
    Terrain_data terrain{1.0f, 64};
    const erhe::terrain::Region_fill fill{
        .kind   = erhe::terrain::Fill_kind::noise,
        .height = 0.0f,
        .noise  = erhe::terrain::Noise_parameters{.amplitude = 6.0f, .feature_size = 40.0f, .octave_count = 5, .seed = 3u}
    };
    for (int rx = 0; rx <= 1; ++rx) {
        terrain.add_region(glm::ivec2{rx, 0});
        erhe::terrain::fill_region(terrain, glm::ivec2{rx, 0}, fill);
    }
    // Positions on and between samples, inside and outside the stroke's tiles.
    const std::vector<glm::vec2> positions{
        {20.0f, 20.0f}, {20.3f, 20.7f}, {21.6f, 19.2f}, {31.5f, 20.5f}, {31.99f, 32.01f}, {100.25f, 40.5f}, {127.0f, 63.0f}, {5.0f, 60.5f}
    };
    std::vector<float> before_heights;
    for (const glm::vec2 position : positions) {
        const std::optional<float> height = terrain.get_height(position);
        ASSERT_TRUE(height.has_value());
        before_heights.push_back(height.value());
    }

    Stroke_record record;
    Dab_scratch   scratch;
    const Brush_dab dab{.operation = Brush_operation::raise, .center = {22.0f, 22.0f}, .radius = 8.0f, .strength = 2.0f, .falloff = 0.5f, .time_step = 1.0f, .shape = Brush_shape::circle};
    erhe::terrain::apply_dab(terrain, dab, scratch, &record);
    record.finish(terrain);
    ASSERT_FALSE(record.is_empty());

    for (std::size_t i = 0; i < positions.size(); ++i) {
        const std::optional<float> before = erhe::terrain::get_before_height(record, terrain, positions[i]);
        ASSERT_TRUE(before.has_value());
        // Bit for bit the height the terrain had: the same triangles and the same sum.
        EXPECT_EQ(std::memcmp(&before.value(), &before_heights[i], sizeof(float)), 0) << "position " << i;
    }
    // The raised samples read their before value; those outside the record read the present one.
    EXPECT_NE(terrain.get_height(positions[0]).value(), before_heights[0]);
    EXPECT_EQ(terrain.get_height(positions[5]).value(), before_heights[5]);
    EXPECT_NE(record.find_before(glm::ivec2{22, 22}), nullptr);
    EXPECT_EQ(record.find_before(glm::ivec2{100, 40}), nullptr);
    EXPECT_FALSE(erhe::terrain::get_before_height(record, terrain, glm::vec2{-3.0f, 10.0f}).has_value());

    // Undone, the present heights are the before heights.
    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        EXPECT_EQ(terrain.get_height(positions[i]).value(), before_heights[i]);
    }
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
        EXPECT_TRUE(erhe::terrain::is_valid_brush_dab(terrain, large));
        large.radius = -1.0f;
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
