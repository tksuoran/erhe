#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_surface.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <span>
#include <limits>
#include <random>
#include <utility>
#include <vector>

namespace {

using erhe::terrain::Chunk_build_settings;
using erhe::terrain::Chunk_mesh_buffers;
using erhe::terrain::Chunk_surface_weights;
using erhe::terrain::Region;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Surface_dab;
using erhe::terrain::Surface_entry_mask;
using erhe::terrain::Surface_dab_scratch;
using erhe::terrain::Surface_operation;
using erhe::terrain::Surface_read_result;
using erhe::terrain::Surface_rule;
using erhe::terrain::Surface_sample;
using erhe::terrain::Surface_smudge_patch;
using erhe::terrain::Surface_stroke_record;
using erhe::terrain::Surface_weight_bytes;
using erhe::terrain::Surface_weights;
using erhe::terrain::Terrain_data;
using erhe::terrain::all_surface_entries;
using erhe::terrain::chunk_grid_vertex_count;
using erhe::terrain::chunk_level_count;
using erhe::terrain::chunk_vertex_count;
using erhe::terrain::chunk_vertex_side;
using erhe::terrain::surface_flag_painted;

auto painted(const std::uint8_t base, const std::uint8_t overlay, const std::uint8_t blend) -> Surface_sample
{
    return Surface_sample{.base = base, .overlay = overlay, .blend = blend, .flags = surface_flag_painted};
}

// A painted sample in canonical form: blend 0 exactly when the overlay is the base.
auto canonical(const std::uint8_t base, const std::uint8_t overlay, const std::uint8_t blend) -> Surface_sample
{
    if ((base == overlay) || (blend == 0)) {
        return painted(base, base, 0);
    }
    return painted(base, overlay, blend);
}

auto surface_at(const Terrain_data& terrain, const int i, const int j) -> Surface_sample
{
    const Surface_sample* sample = terrain.find_surface_sample(glm::ivec2{i, j});
    EXPECT_NE(sample, nullptr);
    return (sample != nullptr) ? *sample : Surface_sample{};
}

void fill_noise(Terrain_data& terrain, const glm::ivec2 region, const float height, const float amplitude)
{
    terrain.add_region(region);
    erhe::terrain::fill_region(
        terrain,
        region,
        erhe::terrain::Region_fill{
            .kind   = erhe::terrain::Fill_kind::noise,
            .height = height,
            .noise  = erhe::terrain::Noise_parameters{.amplitude = amplitude, .feature_size = 30.0f, .octave_count = 6, .seed = 3u}
        }
    );
}

auto sum_bytes(const Surface_weight_bytes& bytes) -> int
{
    int sum = 0;
    for (const std::uint8_t b : bytes) {
        sum += b;
    }
    return sum;
}

// The color ramp as built before the surface weights; the builder without weights must keep it bit for bit.
auto reference_terrain_color(const glm::vec3 normal, const float height, const float snow_height) -> glm::vec4
{
    const glm::vec3 grass{0.20f, 0.40f, 0.10f};
    const glm::vec3 rock {0.40f, 0.38f, 0.35f};
    const glm::vec3 snow {0.90f, 0.90f, 0.92f};
    const float     slope_degrees = glm::degrees(std::acos(std::clamp(normal.y, -1.0f, 1.0f)));
    const float     slope_t       = glm::smoothstep(25.0f, 45.0f, slope_degrees);
    const float     snow_t        = glm::smoothstep(snow_height - 10.0f, snow_height, height);
    const glm::vec3 ground        = glm::mix(grass, rock, slope_t);
    return glm::vec4{glm::mix(ground, snow, snow_t), 1.0f};
}

template <typename T>
auto same_bits(const std::vector<T>& a, const std::vector<T>& b) -> bool
{
    return (a.size() == b.size()) && (std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

auto weight_bytes_of(const Chunk_mesh_buffers& buffers, const std::size_t vertex) -> Surface_weight_bytes
{
    const glm::u8vec4 low  = buffers.surface_weights_low [vertex];
    const glm::u8vec4 high = buffers.surface_weights_high[vertex];
    return Surface_weight_bytes{low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
}

TEST(Terrain_surface, new_regions_are_unpainted)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{-1, 0});
    EXPECT_EQ(region.get_surface().size(), 64u * 64u);
    EXPECT_TRUE(region.is_surface_unpainted());
    EXPECT_FALSE(surface_at(terrain, -1, 5).is_painted());
    EXPECT_EQ(terrain.find_surface_sample(glm::ivec2{0, 0}), nullptr);

    region.set_surface_sample(63, 5, painted(2, 2, 0));
    EXPECT_FALSE(region.is_surface_unpainted());
    EXPECT_EQ(surface_at(terrain, -1, 5), painted(2, 2, 0));
    EXPECT_EQ(region.get_surface_sample(63, 5), painted(2, 2, 0));
    EXPECT_TRUE(terrain.set_surface_sample(glm::ivec2{-1, 5}, Surface_sample{}));
    EXPECT_FALSE(terrain.set_surface_sample(glm::ivec2{0, 5}, painted(1, 1, 0)));
    EXPECT_TRUE(region.is_surface_unpainted());
}

TEST(Terrain_surface, paint_and_unpaint_by_the_half_weight)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Surface_dab_scratch scratch;
    // Weight 1 within 2 m, 0.5 at 3 m, 0 at 4 m.
    Surface_dab dab{.operation = Surface_operation::paint, .center = {20.0f, 20.0f}, .radius = 4.0f, .falloff = 0.5f, .entry = 7};
    const Sample_rectangle changed = erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(changed, Sample_rectangle::from_inclusive(glm::ivec2{18, 18}, glm::ivec2{22, 22}));
    EXPECT_EQ(surface_at(terrain, 20, 20), painted(7, 7, 0));
    EXPECT_EQ(surface_at(terrain, 22, 20), painted(7, 7, 0));
    EXPECT_FALSE(surface_at(terrain, 23, 20).is_painted()); // weight exactly 0.5 does not pass
    // Painting the same entry again changes nothing.
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    // Entry 0 over entry 7.
    dab.entry = 0;
    EXPECT_EQ(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), changed);
    EXPECT_EQ(surface_at(terrain, 20, 20), painted(0, 0, 0));
    EXPECT_TRUE(surface_at(terrain, 20, 20).is_painted());

    dab.operation = Surface_operation::unpaint;
    dab.radius    = 2.0f;
    dab.falloff   = 0.0f;
    EXPECT_FALSE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(surface_at(terrain, 20, 20), Surface_sample{});
    EXPECT_EQ(surface_at(terrain, 22, 20), Surface_sample{});
    EXPECT_EQ(surface_at(terrain, 22, 22), painted(0, 0, 0));
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    // Paint and unpaint ignore the strength and time step.
    dab.operation = Surface_operation::paint;
    dab.strength  = 0.0f;
    EXPECT_FALSE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
}

TEST(Terrain_surface, sphere_shape_leaves_out_a_cliff_and_equals_circle_on_flat_ground)
{
    // Ground at 0 up to x = 11, a 10 m cliff from x = 12.
    const auto make = []() -> Terrain_data {
        Terrain_data terrain{1.0f, 64};
        Region& region = terrain.add_region(glm::ivec2{0, 0});
        for (int j = 0; j < 64; ++j) {
            for (int i = 12; i < 64; ++i) {
                region.set_height(i, j, 10.0f);
            }
        }
        return terrain;
    };
    Surface_dab_scratch scratch;
    Terrain_data sphere_terrain = make();
    Terrain_data circle_terrain = make();
    Surface_dab sphere{
        .operation = Surface_operation::paint, .center = {10.0f, 10.0f}, .radius = 4.0f, .falloff = 0.0f, .entry = 5,
        .shape = erhe::terrain::Brush_shape::sphere, .center_height = 0.0f
    };
    Surface_dab circle = sphere;
    circle.shape = erhe::terrain::Brush_shape::circle;
    EXPECT_EQ(erhe::terrain::apply_surface_dab(sphere_terrain, sphere, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{6, 6}, glm::ivec2{11, 14}));
    EXPECT_EQ(erhe::terrain::apply_surface_dab(circle_terrain, circle, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{6, 6}, glm::ivec2{14, 14}));
    EXPECT_EQ(surface_at(sphere_terrain, 13, 10), Surface_sample{});
    EXPECT_EQ(surface_at(circle_terrain, 13, 10), painted(5, 5, 0));
    EXPECT_EQ(surface_at(sphere_terrain, 8, 10), painted(5, 5, 0));

    // On the flat ground away from the cliff, with the centre on it, both shapes paint the same samples.
    sphere.center = glm::vec2{40.0f, 40.0f};
    circle.center = sphere.center;
    Terrain_data flat_sphere{1.0f, 64};
    Terrain_data flat_circle{1.0f, 64};
    flat_sphere.add_region(glm::ivec2{0, 0});
    flat_circle.add_region(glm::ivec2{0, 0});
    sphere.operation = Surface_operation::spray;
    circle.operation = Surface_operation::spray;
    sphere.falloff   = 0.5f;
    circle.falloff   = 0.5f;
    EXPECT_EQ(erhe::terrain::apply_surface_dab(flat_sphere, sphere, scratch, nullptr), erhe::terrain::apply_surface_dab(flat_circle, circle, scratch, nullptr));
    EXPECT_EQ(flat_sphere.hash_surface(), flat_circle.hash_surface());
}

TEST(Terrain_surface, spray_sample_rule)
{
    using erhe::terrain::spray_surface_sample;
    const Surface_sample start = painted(0, 0, 0); // unused for painted samples
    // Overlay rises, saturates and becomes the base.
    EXPECT_EQ(spray_surface_sample(painted(1, 1, 0),   4, 100, start), painted(1, 4, 100));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 4, 100, painted(0, 0, 0)), painted(1, 4, 200));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 200), 4, 54, start), painted(1, 4, 254));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 254), 4, 1, start), painted(4, 4, 0));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 200), 4, 510, painted(0, 0, 0)), painted(4, 4, 0));
    // Spraying the base lowers the blend toward it.
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 200), 1, 50, start), painted(1, 4, 150));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 20),  1, 50, start), painted(1, 1, 0));
    EXPECT_EQ(spray_surface_sample(painted(1, 1, 0),   1, 50, start), painted(1, 1, 0));
    // A third entry: the lesser share fades out first, then the sprayed entry fades in with the rest.
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 6, 40, start), painted(1, 4, 60));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 6, 100, painted(0, 0, 0)), painted(1, 1, 0));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 6, 130, painted(0, 0, 0)), painted(1, 6, 30));
    // Overlay dominant: base and overlay swap (same look), then the old base fades out.
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 200), 6, 40, start), painted(4, 1, 15));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 200), 6, 60, start), painted(4, 6, 5));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 128), 6, 1, start), painted(4, 1, 126));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 127), 6, 1, start), painted(1, 4, 126));
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 6, 400, painted(0, 0, 0)), painted(6, 6, 0));
    // Unpainted: starts from the start sample.
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 7, 30, painted(3, 3, 0)), painted(3, 7, 30));
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 3, 30, painted(3, 3, 0)), painted(3, 3, 0));
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 0, 30, painted(0, 0, 0)), painted(0, 0, 0));
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 2, 30, painted(5, 2, 100)), painted(5, 2, 130));
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 6, 30, painted(5, 2, 100)), painted(5, 2, 70));
    // No amount, no change.
    EXPECT_EQ(spray_surface_sample(Surface_sample{}, 7, 0, painted(3, 3, 0)), Surface_sample{});
    EXPECT_EQ(spray_surface_sample(painted(1, 4, 100), 6, 0, painted(0, 0, 0)), painted(1, 4, 100));
}

TEST(Terrain_surface, spray_dab_amount_and_rule_start)
{
    // A flat region and a region sloped at 63 degrees (slope 2).
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Region& slope = terrain.add_region(glm::ivec2{2, 0});
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            slope.set_height(i, j, 2.0f * static_cast<float>(i));
        }
    }
    Surface_dab_scratch scratch;
    Surface_dab dab{
        .operation = Surface_operation::spray,
        .center    = {10.0f, 10.0f},
        .radius    = 2.0f,
        .strength  = 1.0f,
        .falloff   = 0.0f,
        .time_step = 0.2f, // 51 blend units at weight 1
        .entry     = 6,
        .rule      = Surface_rule{.flat_entry = 2, .steep_entry = 5, .snow_entry = 1},
        .shape     = erhe::terrain::Brush_shape::circle
    };
    EXPECT_EQ(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{8, 8}, glm::ivec2{12, 12}));
    EXPECT_EQ(surface_at(terrain, 10, 10), painted(2, 6, 51));
    erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(surface_at(terrain, 10, 10), painted(2, 6, 102));
    for (int k = 0; k < 3; ++k) {
        erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    }
    EXPECT_EQ(surface_at(terrain, 10, 10), painted(6, 6, 0));

    dab.center = glm::vec2{160.0f, 10.0f};
    erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(surface_at(terrain, 160, 10), painted(5, 6, 51));

    // A rule entry that is not set counts as entry 0; a non-positive rate changes nothing.
    dab.rule   = Surface_rule{};
    dab.center = glm::vec2{40.0f, 40.0f};
    erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(surface_at(terrain, 40, 40), painted(0, 6, 51));
    dab.center    = glm::vec2{50.0f, 50.0f};
    dab.time_step = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.time_step = 0.2f;
    dab.strength  = -1.0f;
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
}

TEST(Terrain_surface, dabs_outside_and_across_a_region_seam)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{1, 0});
    Surface_dab_scratch scratch;
    Surface_dab dab{.operation = Surface_operation::paint, .center = {64.0f, 10.0f}, .radius = 3.0f, .falloff = 0.0f, .entry = 3};
    EXPECT_EQ(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{61, 7}, glm::ivec2{67, 13}));
    EXPECT_EQ(surface_at(terrain, 63, 10), painted(3, 3, 0));
    EXPECT_EQ(surface_at(terrain, 64, 10), painted(3, 3, 0));
    EXPECT_EQ(surface_at(terrain, 67, 10), painted(3, 3, 0));

    // Partly over unallocated samples, then wholly outside.
    dab.center = glm::vec2{127.0f, 0.0f};
    EXPECT_EQ(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), Sample_rectangle::from_inclusive(glm::ivec2{124, 0}, glm::ivec2{127, 3}));
    dab.center = glm::vec2{-10.0f, 100.0f};
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(terrain.get_region_count(), 2u);
}

TEST(Terrain_surface, stroke_record_round_trip_leaves_heights)
{
    Terrain_data terrain{1.0f, 64};
    for (int ry = -1; ry <= 0; ++ry) {
        for (int rx = -1; rx <= 0; ++rx) {
            fill_noise(terrain, glm::ivec2{rx, ry}, 0.0f, 8.0f);
        }
    }
    const erhe::hash::Content_hash heights_hash = terrain.hash_heights();
    const erhe::hash::Content_hash before_hash  = terrain.hash_surface();

    Surface_stroke_record record;
    Surface_dab_scratch   scratch;
    Sample_rectangle      stroke_changed{};
    const Surface_operation operations[] = {Surface_operation::paint, Surface_operation::spray, Surface_operation::spray, Surface_operation::unpaint};
    for (int step = 0; step < 24; ++step) {
        const Surface_dab dab{
            .operation = operations[step % 4],
            .center    = glm::vec2{-20.0f + (2.0f * static_cast<float>(step)), -5.0f + static_cast<float>(step % 3)},
            .radius    = 6.0f,
            .strength  = 3.0f,
            .falloff   = 0.5f,
            .time_step = 1.0f / 60.0f,
            .entry     = static_cast<std::uint8_t>(step % 8)
        };
        stroke_changed.include(erhe::terrain::apply_surface_dab(terrain, dab, scratch, &record));
    }
    record.finish(terrain);
    ASSERT_FALSE(record.is_empty());
    EXPECT_EQ(record.get_bounds().intersect(stroke_changed), stroke_changed);
    const erhe::hash::Content_hash after_hash = terrain.hash_surface();
    EXPECT_NE(after_hash, before_hash);
    EXPECT_EQ(terrain.hash_heights(), heights_hash);

    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(rectangles.size(), record.get_tile_count());
    EXPECT_EQ(terrain.hash_surface(), before_hash);
    for (const erhe::terrain::Region_map::value_type& entry : terrain.get_regions()) {
        EXPECT_TRUE(entry.second->is_surface_unpainted());
    }
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_surface(), after_hash);
    EXPECT_EQ(terrain.hash_heights(), heights_hash);
}

TEST(Terrain_surface, quantized_weights_sum_to_255)
{
    std::mt19937 random{1234u};
    std::uniform_int_distribution<int> byte{0, 255};
    std::uniform_int_distribution<int> entry{0, 7};
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    for (int n = 0; n < 2000; ++n) {
        const Surface_rule rule{
            .flat_entry  = static_cast<std::uint8_t>(entry(random)),
            .steep_entry = static_cast<std::uint8_t>(entry(random)),
            .snow_entry  = static_cast<std::uint8_t>(entry(random))
        };
        const glm::vec3 normal = glm::normalize(glm::vec3{unit(random), 0.2f + std::fabs(unit(random)), unit(random)});
        const float     height = 110.0f + (15.0f * unit(random));
        const Surface_sample sample = ((n % 2) == 0)
            ? Surface_sample{}
            : painted(static_cast<std::uint8_t>(entry(random)), static_cast<std::uint8_t>(entry(random)), static_cast<std::uint8_t>(byte(random)));
        const Surface_weights weights = erhe::terrain::get_surface_weights(sample, rule, normal, height, 120.0f, all_surface_entries);
        float sum = 0.0f;
        for (const float w : weights) {
            EXPECT_GE(w, 0.0f);
            sum += w;
        }
        EXPECT_NEAR(sum, 1.0f, 1.0e-6f);
        const Surface_weight_bytes bytes = erhe::terrain::quantize_surface_weights(weights);
        EXPECT_EQ(sum_bytes(bytes), 255);
        for (std::size_t i = 0; i < weights.size(); ++i) {
            EXPECT_LE(std::fabs((static_cast<float>(bytes[i]) / 255.0f) - weights[i]), 1.0f / 255.0f);
        }
    }
    // A painted blend quantizes to exactly (255 - blend, blend).
    for (int blend = 0; blend < 256; ++blend) {
        const Surface_weights weights = erhe::terrain::get_surface_weights(painted(2, 5, static_cast<std::uint8_t>(blend)), Surface_rule{}, glm::vec3{0.0f, 1.0f, 0.0f}, 0.0f, 120.0f, all_surface_entries);
        const Surface_weight_bytes bytes = erhe::terrain::quantize_surface_weights(weights);
        EXPECT_EQ(bytes[2], 255 - blend);
        EXPECT_EQ(bytes[5], blend);
    }
    EXPECT_EQ(erhe::terrain::quantize_surface_weights(Surface_weights{}), (Surface_weight_bytes{255, 0, 0, 0, 0, 0, 0, 0}));
    // Three equal thirds: 85 each.
    EXPECT_EQ(
        erhe::terrain::quantize_surface_weights(Surface_weights{1.0f / 3.0f, 0.0f, 1.0f / 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f / 3.0f}),
        (Surface_weight_bytes{85, 0, 85, 0, 0, 0, 0, 85})
    );
}

TEST(Terrain_surface, rule_weights_are_the_ramp_factors)
{
    const glm::vec3 grass{0.20f, 0.40f, 0.10f};
    const glm::vec3 rock {0.40f, 0.38f, 0.35f};
    const glm::vec3 snow {0.90f, 0.90f, 0.92f};
    const Surface_rule rule{.flat_entry = 0, .steep_entry = 1, .snow_entry = 2};
    for (int degrees = 0; degrees <= 80; degrees += 5) {
        for (float height = 100.0f; height <= 125.0f; height += 2.5f) {
            const float      radians = glm::radians(static_cast<float>(degrees));
            const glm::vec3  normal{std::sin(radians), std::cos(radians), 0.0f};
            const erhe::terrain::Ramp_factors ramp = erhe::terrain::get_ramp_factors(normal, height, 120.0f);
            const Surface_weights weights = erhe::terrain::get_rule_weights(rule, ramp);
            EXPECT_EQ(weights[0], (1.0f - ramp.slope) * (1.0f - ramp.snow));
            EXPECT_EQ(weights[1], ramp.slope * (1.0f - ramp.snow));
            EXPECT_EQ(weights[2], ramp.snow);
            // The color ramp is the rule's mix of its three colors.
            const glm::vec3 mixed = (weights[0] * grass) + (weights[1] * rock) + (weights[2] * snow);
            const glm::vec4 color = erhe::terrain::get_terrain_color(normal, height, 120.0f);
            EXPECT_NEAR(color.r, mixed.r, 1.0e-5f);
            EXPECT_NEAR(color.g, mixed.g, 1.0e-5f);
            EXPECT_NEAR(color.b, mixed.b, 1.0e-5f);
            EXPECT_EQ(color, reference_terrain_color(normal, height, 120.0f));
        }
    }
    const erhe::terrain::Ramp_factors flat = erhe::terrain::get_ramp_factors(glm::vec3{0.0f, 1.0f, 0.0f}, 0.0f, 120.0f);
    EXPECT_EQ(flat.slope, 0.0f);
    EXPECT_EQ(flat.snow,  0.0f);
    // Shared entries add up; unset entries count as entry 0.
    const Surface_weights same = erhe::terrain::get_rule_weights(Surface_rule{.steep_entry = 4}, erhe::terrain::Ramp_factors{.slope = 0.25f, .snow = 0.5f});
    EXPECT_EQ(same[0], 0.375f + 0.5f);
    EXPECT_EQ(same[4], 0.125f);
    EXPECT_FALSE(erhe::terrain::is_valid_surface_rule(Surface_rule{.snow_entry = 8}));
    EXPECT_TRUE (erhe::terrain::is_valid_surface_rule(Surface_rule{.snow_entry = 7}));
}

TEST(Terrain_surface, weights_option_keeps_geometry_and_colors_follow_the_ramp)
{
    // Snow, rock and grass on a noise terrain with an L of regions (skirts, the missing corner quad).
    Terrain_data terrain{0.5f, 64};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        fill_noise(terrain, region, 100.0f, 40.0f);
    }
    terrain.find_region(glm::ivec2{0, 0})->set_surface_sample(5, 5, painted(3, 4, 100));
    const Surface_rule rule{.flat_entry = 1, .steep_entry = 2, .snow_entry = 3};
    for (const glm::ivec2 chunk : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        Chunk_mesh_buffers plain;
        Chunk_mesh_buffers weighted;
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, chunk, Chunk_build_settings{.snow_height = 120.0f}, plain));
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(
            terrain, chunk, Chunk_build_settings{.snow_height = 120.0f, .surface_weights = Chunk_surface_weights::emit, .surface_rule = rule}, weighted
        ));
        EXPECT_TRUE(plain.surface_weights_low.empty());
        EXPECT_TRUE(plain.surface_weights_high.empty());
        ASSERT_EQ(plain.colors.size(), chunk_vertex_count);
        for (std::size_t v = 0; v < chunk_grid_vertex_count; ++v) {
            EXPECT_EQ(plain.colors[v], reference_terrain_color(plain.normals[v], plain.positions[v].y, 120.0f)) << "vertex " << v;
            EXPECT_EQ(weighted.colors[v], (glm::vec4{1.0f, 1.0f, 1.0f, 0.0f})); // white, dry: wetness 0 in the alpha
        }
        // Everything but the colors and the weights is the same bit for bit.
        EXPECT_TRUE(same_bits(plain.positions, weighted.positions));
        EXPECT_TRUE(same_bits(plain.normals,   weighted.normals));
        EXPECT_TRUE(same_bits(plain.texcoords, weighted.texcoords));
        for (std::size_t k = 0; k < chunk_level_count; ++k) {
            EXPECT_TRUE(same_bits(plain.levels[k].indices, weighted.levels[k].indices));
            EXPECT_EQ(plain.levels[k].surface_index_count, weighted.levels[k].surface_index_count);
            EXPECT_EQ(plain.levels[k].error, weighted.levels[k].error);
        }
        EXPECT_EQ(plain.skirt_depth, weighted.skirt_depth);

        // The weights are the quantized sample weights, summing to 255.
        ASSERT_EQ(weighted.surface_weights_low.size(), chunk_vertex_count);
        ASSERT_EQ(weighted.surface_weights_high.size(), chunk_vertex_count);
        const Sample_rectangle samples = erhe::terrain::get_chunk_sample_rectangle(chunk);
        for (int b = 0; b < chunk_vertex_side; ++b) {
            for (int a = 0; a < chunk_vertex_side; ++a) {
                const std::size_t v = static_cast<std::size_t>((b * chunk_vertex_side) + a);
                const Surface_weight_bytes bytes = weight_bytes_of(weighted, v);
                EXPECT_EQ(sum_bytes(bytes), 255);
                const glm::ivec2 sample = samples.min + glm::ivec2{a, b};
                if (!terrain.is_allocated(sample)) {
                    continue;
                }
                const Surface_weights expected = erhe::terrain::get_surface_weights(
                    *std::as_const(terrain).find_surface_sample(sample), rule, plain.normals[v], plain.positions[v].y, 120.0f, all_surface_entries
                );
                EXPECT_EQ(bytes, erhe::terrain::quantize_surface_weights(expected)) << "vertex " << v;
            }
        }
    }
    // The painted sample: base 3 and overlay 4 by blend 100.
    Chunk_mesh_buffers weighted;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(
        terrain, glm::ivec2{0, 0}, Chunk_build_settings{.snow_height = 120.0f, .surface_weights = Chunk_surface_weights::emit, .surface_rule = rule}, weighted
    ));
    EXPECT_EQ(weight_bytes_of(weighted, (5 * chunk_vertex_side) + 5), (Surface_weight_bytes{0, 0, 0, 155, 100, 0, 0, 0}));
}

TEST(Terrain_surface, painted_shares_of_unset_entries_take_the_rule)
{
    // Flat ground below the snow: the rule gives everything to its flat entry 1.
    const Surface_rule      rule{.flat_entry = 1, .steep_entry = 2, .snow_entry = 3};
    const glm::vec3         up{0.0f, 1.0f, 0.0f};
    const Surface_sample    sample      = painted(2, 5, 100);
    const float             overlay     = 100.0f / 255.0f;
    const Surface_entry_mask without_5  = static_cast<Surface_entry_mask>(all_surface_entries & ~(1u << 5));
    const Surface_entry_mask without_25 = static_cast<Surface_entry_mask>(without_5 & ~(1u << 2));

    const Surface_weights all = erhe::terrain::get_surface_weights(sample, rule, up, 0.0f, 120.0f, all_surface_entries);
    EXPECT_FLOAT_EQ(all[2], 1.0f - overlay);
    EXPECT_FLOAT_EQ(all[5], overlay);
    EXPECT_FLOAT_EQ(all[1], 0.0f);

    // The overlay's share goes to the rule's entry; the base keeps its own.
    const Surface_weights no_overlay = erhe::terrain::get_surface_weights(sample, rule, up, 0.0f, 120.0f, without_5);
    EXPECT_FLOAT_EQ(no_overlay[2], 1.0f - overlay);
    EXPECT_FLOAT_EQ(no_overlay[5], 0.0f);
    EXPECT_FLOAT_EQ(no_overlay[1], overlay);

    // Both unset: the rule's look, the same as an unpainted sample.
    const Surface_weights none     = erhe::terrain::get_surface_weights(sample, rule, up, 0.0f, 120.0f, without_25);
    const Surface_weights unpainted = erhe::terrain::get_surface_weights(Surface_sample{}, rule, up, 0.0f, 120.0f, without_25);
    for (std::size_t i = 0; i < none.size(); ++i) {
        EXPECT_FLOAT_EQ(none[i], unpainted[i]) << "entry " << i;
    }

    // The chunk builder and the position query read the mask too.
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.find_region(glm::ivec2{0, 0})->set_surface_sample(5, 5, sample);
    for (const Surface_entry_mask mask : {all_surface_entries, without_5, without_25}) {
        Chunk_mesh_buffers buffers;
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(
            terrain, glm::ivec2{0, 0},
            Chunk_build_settings{.snow_height = 120.0f, .surface_weights = Chunk_surface_weights::emit, .surface_rule = rule, .set_entries = mask},
            buffers
        ));
        const Surface_weights expected = erhe::terrain::get_surface_weights(sample, rule, up, 0.0f, 120.0f, mask);
        EXPECT_EQ(weight_bytes_of(buffers, (5 * chunk_vertex_side) + 5), erhe::terrain::quantize_surface_weights(expected)) << "mask " << static_cast<int>(mask);
        const std::optional<Surface_weights> at = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, mask, glm::vec2{5.0f, 5.0f});
        ASSERT_TRUE(at.has_value());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            EXPECT_NEAR(at.value()[i], expected[i], 1.0e-6f) << "mask " << static_cast<int>(mask) << " entry " << i;
        }
    }
    Chunk_mesh_buffers unset;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(
        terrain, glm::ivec2{0, 0},
        Chunk_build_settings{.snow_height = 120.0f, .surface_weights = Chunk_surface_weights::emit, .surface_rule = rule, .set_entries = without_25},
        unset
    ));
    EXPECT_EQ(weight_bytes_of(unset, (5 * chunk_vertex_side) + 5), weight_bytes_of(unset, (6 * chunk_vertex_side) + 6));
}

TEST(Terrain_surface, skirt_vertices_copy_their_border_weights)
{
    // An L of three regions: chunk (0, 0) has the notch skirt vertex.
    Terrain_data terrain{1.0f, 64};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        fill_noise(terrain, region, 0.0f, 20.0f);
    }
    std::mt19937 random{99u};
    std::uniform_int_distribution<int> entry{0, 7};
    std::uniform_int_distribution<int> byte{0, 254};
    Region& region = *terrain.find_region(glm::ivec2{0, 0});
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            if (((i + j) % 3) != 0) {
                region.set_surface_sample(i, j, canonical(static_cast<std::uint8_t>(entry(random)), static_cast<std::uint8_t>(entry(random)), static_cast<std::uint8_t>(byte(random))));
            }
        }
    }
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(
        terrain, glm::ivec2{0, 0}, Chunk_build_settings{.surface_weights = Chunk_surface_weights::emit, .surface_rule = Surface_rule{.steep_entry = 6}}, buffers
    ));
    for (std::size_t skirt = chunk_grid_vertex_count; skirt < chunk_vertex_count; ++skirt) {
        const glm::vec3  above = buffers.positions[skirt] + glm::vec3{0.0f, buffers.skirt_depth, 0.0f};
        const glm::ivec2 g{static_cast<int>(std::lround(above.x)), static_cast<int>(std::lround(above.z))};
        const std::size_t source = static_cast<std::size_t>((g.y * chunk_vertex_side) + g.x);
        EXPECT_EQ(weight_bytes_of(buffers, skirt), weight_bytes_of(buffers, source)) << "skirt vertex " << skirt;
        EXPECT_EQ(buffers.colors[skirt], (glm::vec4{1.0f, 1.0f, 1.0f, 0.0f}));
    }
}

TEST(Terrain_surface, dirty_chunk_rule)
{
    using erhe::terrain::get_surface_dirty_chunk_rectangle;
    // Sample 64 is held by chunks 0 and 1, sample 63 and sample 1 by chunk 0 only, sample 0 by chunks -1 and 0.
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{64, 64}, glm::ivec2{64, 64})), Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{1, 1}));
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{63, 63}, glm::ivec2{63, 63})), Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{0, 0}));
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{1, 1},   glm::ivec2{63, 62})), Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{0, 0}));
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{0, 5},   glm::ivec2{0, 5})),   Sample_rectangle::from_inclusive(glm::ivec2{-1, 0}, glm::ivec2{0, 0}));
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{-64, -1}, glm::ivec2{-64, -1})), Sample_rectangle::from_inclusive(glm::ivec2{-2, -1}, glm::ivec2{-1, -1}));
    EXPECT_EQ(get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{2, 66},  glm::ivec2{129, 70})), Sample_rectangle::from_inclusive(glm::ivec2{0, 1}, glm::ivec2{2, 1}));
    EXPECT_TRUE(get_surface_dirty_chunk_rectangle(Sample_rectangle{}).is_empty());

    // A changed sample alters exactly the vertices of the chunks the rule names.
    Terrain_data terrain{1.0f, 64};
    for (int ry = 0; ry < 3; ++ry) {
        for (int rx = 0; rx < 3; ++rx) {
            fill_noise(terrain, glm::ivec2{rx, ry}, 0.0f, 5.0f);
        }
    }
    const Chunk_build_settings settings{.surface_weights = Chunk_surface_weights::emit};
    const glm::ivec2 changed_sample{128, 70};
    std::vector<Chunk_mesh_buffers> before(9);
    for (int cz = 0; cz < 3; ++cz) {
        for (int cx = 0; cx < 3; ++cx) {
            ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{cx, cz}, settings, before[static_cast<std::size_t>((cz * 3) + cx)]));
        }
    }
    EXPECT_TRUE(terrain.set_surface_sample(changed_sample, painted(7, 7, 0)));
    const Sample_rectangle dirty = get_surface_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(changed_sample, changed_sample));
    EXPECT_EQ(dirty, Sample_rectangle::from_inclusive(glm::ivec2{1, 1}, glm::ivec2{2, 1}));
    for (int cz = 0; cz < 3; ++cz) {
        for (int cx = 0; cx < 3; ++cx) {
            Chunk_mesh_buffers after;
            ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{cx, cz}, settings, after));
            const Chunk_mesh_buffers& old = before[static_cast<std::size_t>((cz * 3) + cx)];
            const bool same = same_bits(old.surface_weights_low, after.surface_weights_low) && same_bits(old.surface_weights_high, after.surface_weights_high);
            EXPECT_EQ(!same, dirty.contains(glm::ivec2{cx, cz})) << "chunk " << cx << ", " << cz;
        }
    }
}

TEST(Terrain_surface, byte_form_round_trip)
{
    Region region{64};
    EXPECT_TRUE(region.is_surface_unpainted());
    std::vector<std::byte> bytes;
    erhe::terrain::write_surface_bytes(region, bytes);
    EXPECT_EQ(bytes.size(), erhe::terrain::get_surface_byte_size(64));
    EXPECT_EQ(bytes.size(), 12u + (64u * 64u * 4u));
    EXPECT_EQ(static_cast<char>(bytes[0]), 'E');
    EXPECT_EQ(static_cast<char>(bytes[1]), 'R');
    EXPECT_EQ(static_cast<char>(bytes[2]), 'S');
    EXPECT_EQ(static_cast<char>(bytes[3]), 'F');

    region.set_surface_sample(0,  0,  painted(0, 7, 254));
    region.set_surface_sample(63, 63, painted(7, 0, 1));
    region.set_surface_sample(10, 20, painted(3, 3, 0));
    erhe::terrain::write_surface_bytes(region, bytes);
    // Sample (10, 20): base, overlay, blend, flags.
    const std::size_t offset = 12u + (4u * ((20u * 64u) + 10u));
    EXPECT_EQ(bytes[offset + 0], std::byte{3});
    EXPECT_EQ(bytes[offset + 2], std::byte{0});
    EXPECT_EQ(bytes[offset + 3], std::byte{1});

    Region read{64};
    ASSERT_EQ(erhe::terrain::read_surface_bytes(bytes, 64, read), Surface_read_result::ok);
    EXPECT_EQ(std::memcmp(read.get_surface().data(), region.get_surface().data(), region.get_surface().size_bytes()), 0);
    EXPECT_FALSE(read.is_surface_unpainted());
    std::vector<std::byte> again;
    erhe::terrain::write_surface_bytes(read, again);
    EXPECT_EQ(again, bytes);
    // The height block is untouched by the surface block.
    for (const float height : read.get_heights()) {
        EXPECT_EQ(height, 0.0f);
    }
}

TEST(Terrain_surface, byte_form_rejects_malformed_input)
{
    Region region{64};
    region.set_surface_sample(1, 1, painted(2, 5, 40));
    std::vector<std::byte> bytes;
    erhe::terrain::write_surface_bytes(region, bytes);
    Region read{64};
    const std::span<const std::byte> all{bytes};
    EXPECT_EQ(erhe::terrain::read_surface_bytes(all.first(0), 64, read), Surface_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(all.first(11), 64, read), Surface_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(all.first(bytes.size() - 1), 64, read), Surface_read_result::truncated);
    std::vector<std::byte> longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_EQ(erhe::terrain::read_surface_bytes(longer, 64, read), Surface_read_result::trailing_bytes);
    // A height block is not a surface block.
    std::vector<std::byte> heights;
    erhe::terrain::write_region_bytes(region, heights);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(heights, 64, read), Surface_read_result::bad_magic);
    std::vector<std::byte> bad_version = bytes;
    bad_version[4] = std::byte{2};
    EXPECT_EQ(erhe::terrain::read_surface_bytes(bad_version, 64, read), Surface_read_result::unsupported_version);
    Region other_size{128};
    EXPECT_EQ(erhe::terrain::read_surface_bytes(bytes, 128, other_size), Surface_read_result::size_mismatch);

    const std::size_t sample = 12u + (4u * 100u);
    const auto patched = [&](const std::uint8_t base, const std::uint8_t overlay, const std::uint8_t blend, const std::uint8_t flags) {
        std::vector<std::byte> bad = bytes;
        bad[sample + 0] = std::byte{base};
        bad[sample + 1] = std::byte{overlay};
        bad[sample + 2] = std::byte{blend};
        bad[sample + 3] = std::byte{flags};
        return bad;
    };
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(8, 0, 0, 1),   64, read), Surface_read_result::entry_out_of_range);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(0, 8, 9, 1),   64, read), Surface_read_result::entry_out_of_range);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(0, 0, 0, 2),   64, read), Surface_read_result::unknown_flags);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(0, 0, 0, 0x81), 64, read), Surface_read_result::unknown_flags);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(0, 0, 5, 0),   64, read), Surface_read_result::unpainted_not_zero);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(2, 5, 254, 1), 64, read), Surface_read_result::ok);
    // Samples the dabs never write: blend 255, blend 0 with another overlay, the same overlay with a blend.
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(2, 5, 255, 1), 64, read), Surface_read_result::non_canonical);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(2, 5, 0, 1),   64, read), Surface_read_result::non_canonical);
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(3, 3, 9, 1),   64, read), Surface_read_result::non_canonical);
    // A rejected payload leaves the target as it was: unpainted, since the ok read above was of another region.
    Region untouched{64};
    EXPECT_EQ(erhe::terrain::read_surface_bytes(patched(9, 0, 0, 1), 64, untouched), Surface_read_result::entry_out_of_range);
    EXPECT_TRUE(untouched.is_surface_unpainted());
}

TEST(Terrain_surface, hash_of_surface)
{
    Terrain_data a{1.0f, 64};
    Terrain_data b{1.0f, 64};
    a.add_region(glm::ivec2{0, 0});
    b.add_region(glm::ivec2{0, 0});
    EXPECT_EQ(a.hash_surface(), b.hash_surface());
    const erhe::hash::Content_hash heights = a.hash_heights();
    a.set_surface_sample(glm::ivec2{3, 3}, painted(1, 1, 0));
    EXPECT_NE(a.hash_surface(), b.hash_surface());
    EXPECT_EQ(a.hash_heights(), heights);
    b.set_surface_sample(glm::ivec2{3, 3}, painted(1, 1, 0));
    EXPECT_EQ(a.hash_surface(), b.hash_surface());
    a.find_region(glm::ivec2{0, 0})->set_height(3, 3, 2.0f);
    EXPECT_EQ(a.hash_surface(), b.hash_surface());
    Terrain_data c{1.0f, 64};
    c.add_region(glm::ivec2{1, 0}).set_surface_sample(3, 3, painted(1, 1, 0));
    EXPECT_NE(c.hash_surface(), b.hash_surface());
}

TEST(Terrain_surface, weights_at_a_position_interpolate_as_the_height)
{
    Terrain_data terrain{2.0f, 64};
    fill_noise(terrain, glm::ivec2{0, 0}, 0.0f, 30.0f);
    Region& region = *terrain.find_region(glm::ivec2{0, 0});
    region.set_surface_sample(10, 10, painted(1, 1, 0));
    region.set_surface_sample(11, 10, painted(2, 2, 0));
    region.set_surface_sample(10, 11, painted(3, 3, 0));
    region.set_surface_sample(11, 11, painted(4, 6, 51));
    const Surface_rule rule{.flat_entry = 5, .steep_entry = 7};
    // At a sample: that sample's weights.
    const std::optional<Surface_weights> at_sample = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, glm::vec2{20.0f, 20.0f});
    ASSERT_TRUE(at_sample.has_value());
    EXPECT_EQ(at_sample.value(), (Surface_weights{0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}));
    // Triangle 00, 01, 11 (v >= u) at (u, v) = (0.25, 0.75), and triangle 00, 11, 10 at (0.75, 0.25).
    const std::optional<Surface_weights> upper = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, glm::vec2{20.5f, 21.5f});
    ASSERT_TRUE(upper.has_value());
    EXPECT_NEAR(upper.value()[1], 0.25f, 1.0e-6f);
    EXPECT_NEAR(upper.value()[3], 0.5f,  1.0e-6f);
    EXPECT_NEAR(upper.value()[4], 0.25f * 0.8f, 1.0e-6f);
    EXPECT_NEAR(upper.value()[6], 0.25f * 0.2f, 1.0e-6f);
    EXPECT_EQ  (upper.value()[2], 0.0f);
    const std::optional<Surface_weights> lower = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, glm::vec2{21.5f, 20.5f});
    ASSERT_TRUE(lower.has_value());
    EXPECT_NEAR(lower.value()[1], 0.25f, 1.0e-6f);
    EXPECT_NEAR(lower.value()[2], 0.5f,  1.0e-6f);
    EXPECT_EQ  (lower.value()[3], 0.0f);

    // Over unpainted samples: the barycentric mix of the rule's weights at the corners, which sums to 1.
    const glm::vec2 position{71.3f, 33.9f};
    const std::optional<erhe::terrain::Quad_location> location = terrain.locate_quad(position);
    ASSERT_TRUE(location.has_value());
    const std::optional<Surface_weights> mixed = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, position);
    ASSERT_TRUE(mixed.has_value());
    Surface_weights expected{};
    const glm::ivec2 corners[] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (std::size_t c = 0; c < 4; ++c) {
        const glm::ivec2 sample = location->quad + corners[c];
        const Surface_weights w = erhe::terrain::get_surface_weights(Surface_sample{}, rule, terrain.get_sample_normal(sample), *terrain.find_sample(sample), 120.0f, all_surface_entries);
        for (std::size_t i = 0; i < 8; ++i) {
            expected[i] += location->weights[static_cast<glm::length_t>(c)] * w[i];
        }
    }
    float sum = 0.0f;
    for (std::size_t i = 0; i < 8; ++i) {
        EXPECT_NEAR(mixed.value()[i], expected[i], 1.0e-6f);
        sum += mixed.value()[i];
    }
    EXPECT_NEAR(sum, 1.0f, 1.0e-5f);
    EXPECT_FALSE(erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, glm::vec2{-1.0f, 5.0f}).has_value());
}

TEST(Terrain_surface, repeated_dabs_keep_their_buffers)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Surface_dab_scratch scratch;
    // Smooth first: its weights buffer reaches the largest size too.
    Surface_dab dab{.operation = Surface_operation::smooth, .center = {30.0f, 30.0f}, .radius = 10.0f, .strength = 0.5f, .falloff = 0.5f, .entry = 2};
    erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    const void* const heights = scratch.heights.data();
    const void* const valid   = scratch.valid.data();
    const void* const samples = scratch.samples.data();
    const void* const results = scratch.results.data();
    const void* const weights = scratch.weights.data();
    for (int n = 0; n < 200; ++n) {
        dab.operation = static_cast<Surface_operation>(n % 4); // paint, spray, unpaint, smooth
        dab.center    = glm::vec2{20.0f + static_cast<float>(n % 20), 30.0f};
        dab.radius    = 4.0f + static_cast<float>(n % 7);
        erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    }
    EXPECT_EQ(scratch.heights.data(), heights);
    EXPECT_EQ(scratch.valid.data(),   valid);
    EXPECT_EQ(scratch.samples.data(), samples);
    EXPECT_EQ(scratch.results.data(), results);
    EXPECT_EQ(scratch.weights.data(), weights);
}

namespace {

void paint_region(Terrain_data& terrain, const glm::ivec2 region, const std::function<Surface_sample(int, int)>& sample_of)
{
    Region& target = *terrain.find_region(region);
    for (int j = 0; j < terrain.get_region_size(); ++j) {
        for (int i = 0; i < terrain.get_region_size(); ++i) {
            target.set_surface_sample(i, j, sample_of(i, j));
        }
    }
}

auto copy_surface(const Terrain_data& terrain) -> std::vector<Surface_sample>
{
    std::vector<Surface_sample> result;
    for (const erhe::terrain::Region_map::value_type& entry : terrain.get_regions()) {
        const std::span<const Surface_sample> samples = entry.second->get_surface();
        result.insert(result.end(), samples.begin(), samples.end());
    }
    return result;
}

auto weights_of(const Surface_sample sample) -> Surface_weights
{
    return erhe::terrain::get_surface_weights(sample, Surface_rule{}, glm::vec3{0.0f, 1.0f, 0.0f}, 0.0f, 120.0f, all_surface_entries);
}

// A dab whose share is 1 inside the brush: smooth at strength 1 for 1 s, smudge at the push rate's full share.
auto full_share_dab(const Surface_operation operation, const glm::vec2 center, const float radius) -> Surface_dab
{
    return Surface_dab{.operation = operation, .center = center, .radius = radius, .strength = 1.0f, .falloff = 0.0f, .time_step = 1.0f};
}

}

TEST(Terrain_surface, encode_keeps_the_two_largest_with_a_tie_rule)
{
    using erhe::terrain::encode_surface_weights;
    // The third entry's share comes out of the second: 0.4 : (0.4 - 0.2), 85 units; ties go to the lower entries.
    Surface_weights tied{};
    tied[0] = 0.4f;
    tied[2] = 0.4f;
    tied[5] = 0.2f;
    EXPECT_EQ(encode_surface_weights(tied, Surface_sample{}, 0.0), painted(0, 2, 85));
    EXPECT_EQ(encode_surface_weights(tied, Surface_sample{}, 0.0), painted(0, 2, 85));
    // A previous base among the two keeps its role.
    EXPECT_EQ(encode_surface_weights(tied, painted(2, 7, 10), 0.0), painted(2, 0, 170));
    // 0.5 : (0.3 - 0.2): 42.5 units, floor(42.5 + dither).
    Surface_weights three{};
    three[0] = 0.5f;
    three[2] = 0.3f;
    three[5] = 0.2f;
    EXPECT_EQ(encode_surface_weights(three, Surface_sample{}, 0.0),  painted(0, 2, 42));
    EXPECT_EQ(encode_surface_weights(three, Surface_sample{}, 0.75), painted(0, 2, 43));
    // Equal thirds: the second keeps nothing, the lowest entry is all.
    Surface_weights thirds{};
    thirds[1] = 1.0f / 3.0f;
    thirds[3] = 1.0f / 3.0f;
    thirds[4] = 1.0f / 3.0f;
    EXPECT_EQ(encode_surface_weights(thirds, painted(4, 4, 0), 0.9), painted(1, 1, 0));
    Surface_weights two{};
    two[3] = 0.6f;
    two[6] = 0.4f;
    EXPECT_EQ(encode_surface_weights(two, Surface_sample{}, 0.0),   painted(3, 6, 102));
    EXPECT_EQ(encode_surface_weights(two, painted(6, 3, 100), 0.0), painted(6, 3, 153));
    EXPECT_EQ(encode_surface_weights(two, painted(6, 6, 0), 0.0),   painted(6, 3, 153));
    EXPECT_EQ(encode_surface_weights(two, painted(1, 6, 9), 0.0),   painted(3, 6, 102));
    // A whole number of units is not raised by the dither.
    EXPECT_EQ(encode_surface_weights(two, Surface_sample{}, 0.999), painted(3, 6, 102));
    // One entry, no weight, and a blend that reaches 255.
    Surface_weights one{};
    one[7] = 1.0f;
    EXPECT_EQ(encode_surface_weights(one, painted(1, 2, 3), 0.7), painted(7, 7, 0));
    EXPECT_EQ(encode_surface_weights(Surface_weights{}, Surface_sample{}, 0.0), painted(0, 0, 0));
    Surface_weights nearly{};
    nearly[1] = 0.001f;
    nearly[2] = 0.999f;
    EXPECT_EQ(encode_surface_weights(nearly, painted(1, 1, 0), 0.0), painted(1, 2, 254));
    EXPECT_EQ(encode_surface_weights(nearly, painted(1, 1, 0), 0.5), painted(2, 2, 0));
    EXPECT_EQ(encode_surface_weights(nearly, Surface_sample{}, 0.5), painted(2, 2, 0));
    // The result is canonical for any input.
    std::mt19937 random{11u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (int n = 0; n < 2000; ++n) {
        Surface_weights weights{};
        for (float& weight : weights) {
            weight = ((random() % 3u) == 0u) ? unit(random) : 0.0f;
        }
        const Surface_sample encoded = encode_surface_weights(weights, painted(static_cast<std::uint8_t>(random() % 8u), 0, 0), static_cast<double>(unit(random)) * 0.999);
        EXPECT_TRUE(erhe::terrain::is_canonical_surface_sample(encoded));
    }
}

TEST(Terrain_surface, material_smooth_and_smudge_of_no_effect_leave_samples_bit_for_bit)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{1, 0});
    // Region 0 painted one mix, region 1 unpainted on flat ground (the rule's entry 0 everywhere).
    paint_region(terrain, glm::ivec2{0, 0}, [](int, int) { return painted(2, 5, 100); });
    const std::vector<Surface_sample> before = copy_surface(terrain);
    Surface_dab_scratch scratch;
    for (const glm::vec2 center : {glm::vec2{30.0f, 30.0f}, glm::vec2{100.0f, 30.0f}}) {
        Surface_dab smooth = full_share_dab(Surface_operation::smooth, center, 10.0f);
        smooth.falloff = 0.5f;
        smooth.rule    = Surface_rule{.flat_entry = 0, .steep_entry = 1, .snow_entry = 3};
        EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, smooth, scratch, nullptr).is_empty());
        Surface_dab smudge = smooth;
        smudge.operation = Surface_operation::smudge;
        Surface_smudge_patch patch;
        for (int n = 0; n < 3; ++n) {
            EXPECT_TRUE(erhe::terrain::apply_surface_smudge_dab(terrain, smudge, patch, scratch, nullptr).is_empty());
        }
    }
    EXPECT_TRUE(same_bits(copy_surface(terrain), before));
    // A zero rate on a boundary changes nothing either.
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int) { return (i < 32) ? painted(1, 1, 0) : painted(4, 4, 0); });
    const std::vector<Surface_sample> boundary = copy_surface(terrain);
    Surface_dab dab = full_share_dab(Surface_operation::smooth, glm::vec2{32.0f, 32.0f}, 6.0f);
    dab.time_step = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.time_step = 1.0f;
    dab.strength  = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.operation = Surface_operation::smudge;
    dab.strength  = 1.0f;
    Surface_smudge_patch patch;
    static_cast<void>(erhe::terrain::apply_surface_smudge_dab(terrain, dab, patch, scratch, nullptr));
    dab.center    = glm::vec2{36.0f, 32.0f};
    dab.time_step = 0.0f;
    EXPECT_TRUE(erhe::terrain::apply_surface_smudge_dab(terrain, dab, patch, scratch, nullptr).is_empty());
    EXPECT_TRUE(same_bits(copy_surface(terrain), boundary));
}

TEST(Terrain_surface, material_smooth_widens_a_straight_boundary_symmetrically)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int) { return (i < 32) ? painted(1, 1, 0) : painted(4, 4, 0); });
    const std::vector<Surface_sample> before = copy_surface(terrain);
    Surface_dab_scratch scratch;
    const Surface_dab dab = full_share_dab(Surface_operation::smooth, glm::vec2{32.0f, 32.0f}, 10.0f);
    const Sample_rectangle changed = erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
    EXPECT_EQ(changed.min.x, 31);
    EXPECT_EQ(changed.max.x, 33);
    // Three of nine neighbours across the boundary: a third of the other entry on each side, each keeping its base.
    for (int j = 24; j <= 40; ++j) {
        EXPECT_EQ(surface_at(terrain, 31, j), painted(1, 4, 85)) << "row " << j;
        EXPECT_EQ(surface_at(terrain, 32, j), painted(4, 1, 85)) << "row " << j;
        EXPECT_EQ(surface_at(terrain, 30, j), painted(1, 1, 0)) << "row " << j;
        EXPECT_EQ(surface_at(terrain, 33, j), painted(4, 4, 0)) << "row " << j;
    }
    // Away from the brush edge each row keeps the entries' total weight: within one unit per changed sample.
    int changed_count = 0;
    for (int j = 26; j <= 38; ++j) {
        std::array<int, 8> total_before{};
        std::array<int, 8> total_after{};
        for (int i = 26; i <= 38; ++i) {
            const std::size_t index = static_cast<std::size_t>((j * 64) + i);
            const Surface_weight_bytes b = erhe::terrain::quantize_surface_weights(weights_of(before[index]));
            const Surface_weight_bytes a = erhe::terrain::quantize_surface_weights(weights_of(surface_at(terrain, i, j)));
            for (std::size_t e = 0; e < 8; ++e) {
                total_before[e] += b[e];
                total_after[e]  += a[e];
            }
            changed_count += (before[index] != surface_at(terrain, i, j)) ? 1 : 0;
        }
        for (std::size_t e = 0; e < 8; ++e) {
            EXPECT_LE(std::abs(total_after[e] - total_before[e]), 2) << "row " << j << " entry " << e;
        }
    }
    EXPECT_EQ(changed_count, 2 * 13);
    // A second dab widens it again, still mirrored.
    static_cast<void>(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr));
    for (int k = 0; k < 3; ++k) {
        const Surface_weight_bytes left  = erhe::terrain::quantize_surface_weights(weights_of(surface_at(terrain, 31 - k, 32)));
        const Surface_weight_bytes right = erhe::terrain::quantize_surface_weights(weights_of(surface_at(terrain, 32 + k, 32)));
        EXPECT_LE(std::abs(static_cast<int>(left[1]) - static_cast<int>(right[4])), 1) << "column pair " << k;
        EXPECT_LE(std::abs(static_cast<int>(left[4]) - static_cast<int>(right[1])), 1) << "column pair " << k;
    }
    EXPECT_GT(erhe::terrain::quantize_surface_weights(weights_of(surface_at(terrain, 30, 32)))[4], 0);
}

TEST(Terrain_surface, material_smooth_reads_the_state_before_the_dab)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    std::mt19937 random{5u};
    paint_region(terrain, glm::ivec2{0, 0}, [&random](int, int) {
        const std::uint8_t base  = static_cast<std::uint8_t>(random() % 2u);
        const std::uint8_t blend = static_cast<std::uint8_t>(random() % 255u);
        return canonical(base, static_cast<std::uint8_t>(1u - base), blend);
    });
    const std::vector<Surface_sample> before = copy_surface(terrain);
    Surface_dab_scratch scratch;
    const Surface_dab dab = full_share_dab(Surface_operation::smooth, glm::vec2{30.0f, 30.0f}, 8.0f);
    static_cast<void>(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr));
    // Each sample in the brush is the mean of its neighbours before the dab, within one unit of the dither.
    int checked = 0;
    for (int j = 22; j <= 38; ++j) {
        for (int i = 22; i <= 38; ++i) {
            if (glm::distance(glm::vec2{static_cast<float>(i), static_cast<float>(j)}, dab.center) > dab.radius) {
                continue;
            }
            double mean = 0.0;
            for (int dj = -1; dj <= 1; ++dj) {
                for (int di = -1; di <= 1; ++di) {
                    mean += weights_of(before[static_cast<std::size_t>(((j + dj) * 64) + (i + di))])[1];
                }
            }
            mean /= 9.0;
            EXPECT_NEAR(weights_of(surface_at(terrain, i, j))[1], mean, 1.001 / 255.0) << "sample " << i << ", " << j;
            ++checked;
        }
    }
    EXPECT_GT(checked, 150);
}

// A material smudge dab of full push and no pickup: the patch moves unchanged.
auto carry_surface_dab(const glm::vec2 center, const float radius, const erhe::terrain::Smudge_patch_anchor anchor, const std::uint32_t sequence) -> Surface_dab
{
    return Surface_dab{
        .operation = Surface_operation::smudge, .center = center, .radius = radius, .strength = 0.0f, .falloff = 0.0f, .time_step = 0.1f,
        .sequence = sequence, .shape = erhe::terrain::Brush_shape::circle, .patch_anchor = anchor
    };
}

TEST(Terrain_surface, material_smudge_with_a_still_brush_changes_nothing)
{
    Terrain_data terrain{1.0f, 64};
    fill_noise(terrain, glm::ivec2{0, 0}, 0.0f, 20.0f);
    std::mt19937 random{9u};
    // Unpainted samples (the rule over noise), painted mixes and an entry the palette lacks.
    paint_region(terrain, glm::ivec2{0, 0}, [&random](int i, int) {
        return (i < 24) ? Surface_sample{} : canonical(static_cast<std::uint8_t>(random() % 4u), static_cast<std::uint8_t>(random() % 4u), static_cast<std::uint8_t>(random() % 255u));
    });
    const std::vector<Surface_sample> before = copy_surface(terrain);
    Surface_dab_scratch scratch;
    for (const glm::vec2 center : {glm::vec2{24.0f, 30.0f}, glm::vec2{24.3f, 30.4f}}) {
        Surface_smudge_patch patch;
        Surface_dab dab{
            .operation = Surface_operation::smudge, .center = center, .radius = 8.0f, .strength = 2.0f, .falloff = 0.5f,
            .rule = Surface_rule{.flat_entry = 0, .steep_entry = 1, .snow_entry = 2}, .snow_height = 10.0f,
            .set_entries = static_cast<Surface_entry_mask>(0x07u), .center_height = *terrain.get_height(center)
        };
        for (std::uint32_t n = 0; n < 10; ++n) {
            dab.sequence = n;
            EXPECT_TRUE(erhe::terrain::apply_surface_smudge_dab(terrain, dab, patch, scratch, nullptr).is_empty());
        }
    }
    EXPECT_TRUE(same_bits(copy_surface(terrain), before));
}

TEST(Terrain_surface, material_smudge_drag_carries_a_boundary)
{
    // Entry 1 up to x = 31, entry 4 from x = 32.
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int) { return (i < 32) ? painted(1, 1, 0) : painted(4, 4, 0); });
    Surface_dab_scratch  scratch;
    Surface_smudge_patch patch;
    for (int k = 0; k <= 4; ++k) {
        static_cast<void>(erhe::terrain::apply_surface_smudge_dab(
            terrain, carry_surface_dab(glm::vec2{26.0f + static_cast<float>(k), 32.0f}, 6.0f, erhe::terrain::Smudge_patch_anchor::sample_grid, static_cast<std::uint32_t>(k)), patch, scratch, nullptr
        ));
    }
    // The boundary moved four samples with the brush and stays sharp: 35 is entry 1, 36 (inside the radius) entry 4,
    // where the former single carried mix wrote one mix over the whole brush.
    for (int j = 30; j <= 34; ++j) {
        for (int i = 25; i <= 35; ++i) {
            EXPECT_EQ(surface_at(terrain, i, j), painted(1, 1, 0)) << "sample " << i << ", " << j;
        }
        for (int i = 36; i <= 40; ++i) {
            EXPECT_EQ(surface_at(terrain, i, j), painted(4, 4, 0)) << "sample " << i << ", " << j;
        }
    }

    // brush_center: half a sample per dab moves a boundary at every dab, the samples beside it blended.
    Terrain_data half{1.0f, 64};
    half.add_region(glm::ivec2{0, 0});
    paint_region(half, glm::ivec2{0, 0}, [](int i, int) { return (i < 32) ? painted(1, 1, 0) : painted(4, 4, 0); });
    Surface_smudge_patch half_patch;
    static_cast<void>(erhe::terrain::apply_surface_smudge_dab(half, carry_surface_dab(glm::vec2{26.0f, 32.0f}, 6.0f, erhe::terrain::Smudge_patch_anchor::brush_center, 0), half_patch, scratch, nullptr));
    static_cast<void>(erhe::terrain::apply_surface_smudge_dab(half, carry_surface_dab(glm::vec2{26.5f, 32.0f}, 6.0f, erhe::terrain::Smudge_patch_anchor::brush_center, 1), half_patch, scratch, nullptr));
    // Sample 32 takes half of entry 1 (the cell over 31) and half of entry 4.
    const Surface_weights mixed = weights_of(surface_at(half, 32, 32));
    EXPECT_NEAR(mixed[1], 0.5f, 1.0f / 255.0f);
    EXPECT_NEAR(mixed[4], 0.5f, 1.0f / 255.0f);
    EXPECT_EQ(surface_at(half, 31, 32), painted(1, 1, 0));
    EXPECT_EQ(surface_at(half, 33, 32), painted(4, 4, 0));
}

TEST(Terrain_surface, material_smudge_patch_over_unallocated_samples_and_a_seam)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    terrain.add_region(glm::ivec2{1, 0});
    // Entry 2 up to x = 63, entry 5 from the region seam at 64.
    paint_region(terrain, glm::ivec2{0, 0}, [](int, int) { return painted(2, 2, 0); });
    paint_region(terrain, glm::ivec2{1, 0}, [](int, int) { return painted(5, 5, 0); });
    Surface_dab_scratch  scratch;
    Surface_smudge_patch patch;
    for (int k = 0; k <= 3; ++k) {
        static_cast<void>(erhe::terrain::apply_surface_smudge_dab(
            terrain, carry_surface_dab(glm::vec2{60.0f + static_cast<float>(k), 20.0f}, 6.0f, erhe::terrain::Smudge_patch_anchor::sample_grid, static_cast<std::uint32_t>(k)), patch, scratch, nullptr
        ));
    }
    EXPECT_EQ(surface_at(terrain, 66, 20), painted(2, 2, 0));
    EXPECT_EQ(surface_at(terrain, 67, 20), painted(5, 5, 0));

    // At the allocated edge (x 127) the cells over 128 .. 130 are invalid when picked up at 126. Dragged to 124 the
    // cells over 126 and 127 take those samples' own entries, so they keep them; 124 and 125 take 126 and 127.
    paint_region(terrain, glm::ivec2{1, 0}, [](int i, int) { return (i < 62) ? painted(5, 5, 0) : ((i == 62) ? painted(6, 6, 0) : painted(7, 7, 0)); });
    Surface_smudge_patch edge_patch;
    static_cast<void>(erhe::terrain::apply_surface_smudge_dab(terrain, carry_surface_dab(glm::vec2{126.0f, 40.0f}, 4.0f, erhe::terrain::Smudge_patch_anchor::sample_grid, 0), edge_patch, scratch, nullptr));
    EXPECT_EQ(edge_patch.valid[(4 * 9) + 4 + 2], 0u);
    static_cast<void>(erhe::terrain::apply_surface_smudge_dab(terrain, carry_surface_dab(glm::vec2{124.0f, 40.0f}, 4.0f, erhe::terrain::Smudge_patch_anchor::sample_grid, 1), edge_patch, scratch, nullptr));
    EXPECT_EQ(surface_at(terrain, 123, 40), painted(5, 5, 0));
    EXPECT_EQ(surface_at(terrain, 124, 40), painted(6, 6, 0));
    EXPECT_EQ(surface_at(terrain, 125, 40), painted(7, 7, 0));
    EXPECT_EQ(surface_at(terrain, 126, 40), painted(6, 6, 0));
    EXPECT_EQ(surface_at(terrain, 127, 40), painted(7, 7, 0));
}

TEST(Terrain_surface, material_smudge_stroke_record_round_trip)
{
    Terrain_data terrain{1.0f, 64};
    fill_noise(terrain, glm::ivec2{0, 0}, 0.0f, 10.0f);
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int j) { return ((i + j) < 64) ? painted(1, 1, 0) : painted(3, 3, 0); });
    const erhe::hash::Content_hash before_surface = terrain.hash_surface();
    const erhe::hash::Content_hash heights        = terrain.hash_heights();
    Surface_stroke_record record;
    Surface_dab_scratch   scratch;
    Surface_smudge_patch  patch;
    for (std::uint32_t k = 0; k < 30; ++k) {
        const glm::vec2 center{20.0f + static_cast<float>(k), 20.0f + (0.5f * static_cast<float>(k))};
        const Surface_dab dab{
            .operation = Surface_operation::smudge, .center = center, .radius = 6.0f, .strength = 2.0f, .falloff = 0.5f,
            .time_step = 1.0f / 60.0f, .sequence = k, .center_height = *terrain.get_height(center),
            .patch_anchor = ((k % 2) == 0) ? erhe::terrain::Smudge_patch_anchor::sample_grid : erhe::terrain::Smudge_patch_anchor::brush_center
        };
        static_cast<void>(erhe::terrain::apply_surface_smudge_dab(terrain, dab, patch, scratch, &record));
    }
    record.finish(terrain);
    ASSERT_FALSE(record.is_empty());
    const erhe::hash::Content_hash after_surface = terrain.hash_surface();
    EXPECT_NE(after_surface, before_surface);
    EXPECT_EQ(terrain.hash_heights(), heights);
    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_surface(), before_surface);
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_surface(), after_surface);
}

TEST(Terrain_surface, material_smooth_where_three_entries_meet)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int j) {
        return (j >= 32) ? painted(3, 3, 0) : ((i < 32) ? painted(1, 1, 0) : painted(2, 2, 0));
    });
    Surface_dab_scratch scratch;
    static_cast<void>(erhe::terrain::apply_surface_dab(terrain, full_share_dab(Surface_operation::smooth, glm::vec2{32.0f, 32.0f}, 3.0f), scratch, nullptr));
    // (31, 31): entry 1 4/9, entry 3 3/9, entry 2 2/9: entry 2 is lost and its share comes out of entry 3,
    // 4/9 : 1/9 is 51 units.
    EXPECT_EQ(surface_at(terrain, 31, 31), painted(1, 3, 51));
    // (32, 31): entry 2 4/9, entry 3 3/9, entry 1 2/9: entry 1 is lost.
    EXPECT_EQ(surface_at(terrain, 32, 31), painted(2, 3, 51));
    // (31, 32): entry 3 6/9, entry 1 2/9, entry 2 1/9: base 3 kept, 6/9 : 1/9 is 36.4 units.
    const Surface_sample c = surface_at(terrain, 31, 32);
    EXPECT_EQ(c.base, 3);
    EXPECT_EQ(c.overlay, 1);
    EXPECT_TRUE((c.blend == 36) || (c.blend == 37)) << static_cast<int>(c.blend);
    // Samples with one entry in their neighbourhood are unchanged.
    EXPECT_EQ(surface_at(terrain, 30, 30), painted(1, 1, 0));
    EXPECT_EQ(surface_at(terrain, 32, 34), painted(3, 3, 0));
}

TEST(Terrain_surface, material_smooth_does_not_smear_an_empty_entry)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    // Entry 4 holds no material: its samples draw by the rule (entry 0 on flat ground) as the unpainted ones do.
    paint_region(terrain, glm::ivec2{0, 0}, [](int i, int) { return (i < 32) ? Surface_sample{} : painted(4, 4, 0); });
    const std::vector<Surface_sample> before = copy_surface(terrain);
    Surface_dab_scratch scratch;
    Surface_dab dab = full_share_dab(Surface_operation::smooth, glm::vec2{32.0f, 32.0f}, 8.0f);
    dab.set_entries = static_cast<Surface_entry_mask>(all_surface_entries & ~(1u << 4));
    EXPECT_TRUE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_TRUE(same_bits(copy_surface(terrain), before));
    // With entry 4 set the boundary blends: the unpainted side becomes painted.
    dab.set_entries = all_surface_entries;
    EXPECT_FALSE(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr).is_empty());
    EXPECT_EQ(surface_at(terrain, 31, 32), painted(0, 4, 85));
    EXPECT_EQ(surface_at(terrain, 30, 32), Surface_sample{});
}

TEST(Terrain_surface_death_test, rejects_invalid_dabs)
{
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Surface_dab_scratch scratch;
    const Surface_dab good{.operation = Surface_operation::paint, .center = {10.0f, 10.0f}, .radius = 3.0f, .entry = 7};
    EXPECT_TRUE(erhe::terrain::is_valid_surface_dab(terrain, good));
    Surface_dab dab = good; dab.entry = 8;                                     EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    EXPECT_DEATH(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), "");
    dab = good; dab.rule.flat_entry = 9;                                       EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    dab = good; dab.radius = 300.0f;                                           EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    dab = good; dab.snow_height = std::numeric_limits<float>::infinity();      EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    dab = good; dab.time_step = std::numeric_limits<float>::quiet_NaN();       EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    dab = good; dab.center_height = std::numeric_limits<float>::quiet_NaN();   EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
    EXPECT_DEATH(erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr), "");
    dab = good; dab.shape = static_cast<erhe::terrain::Brush_shape>(2);       EXPECT_FALSE(erhe::terrain::is_valid_surface_dab(terrain, dab));
}

TEST(Terrain_surface, weak_spray_progresses_at_the_expected_rate)
{
    // 0.2125 units per dab at weight 1: the expected blend after n dabs is 0.2125 n, promotion after 1200.
    Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{0, 0});
    Surface_dab_scratch scratch;
    Surface_dab paint{.operation = Surface_operation::paint, .center = {32.0f, 32.0f}, .radius = 12.0f, .falloff = 0.0f, .entry = 1};
    erhe::terrain::apply_surface_dab(terrain, paint, scratch, nullptr);
    Surface_dab spray{.operation = Surface_operation::spray, .center = {32.0f, 32.0f}, .radius = 10.0f, .strength = 0.05f, .falloff = 0.5f, .time_step = 1.0f / 60.0f, .entry = 3};
    const float units = spray.strength * spray.time_step * 255.0f;
    const auto weight_of = [&](const int i, const int j) -> float {
        return erhe::terrain::get_brush_weight(glm::distance(glm::vec2{static_cast<float>(i), static_cast<float>(j)}, spray.center), spray.radius, spray.falloff);
    };
    std::uint32_t sequence = 0;
    const auto run = [&](const int count) {
        for (int n = 0; n < count; ++n) {
            spray.sequence = sequence++;
            erhe::terrain::apply_surface_dab(terrain, spray, scratch, nullptr);
        }
    };
    run(800);
    // Each dab adds 0 or 1 unit: after 800 dabs the blend is 170 +- 11.6 (one standard deviation).
    const float mean_800  = 800.0f * units;
    const float sigma_800 = std::sqrt(800.0f * units * (1.0f - units));
    float sum   = 0.0f;
    int   count = 0;
    for (int j = 20; j <= 44; ++j) {
        for (int i = 20; i <= 44; ++i) {
            if (weight_of(i, j) < 1.0f) {
                continue;
            }
            const Surface_sample sample = surface_at(terrain, i, j);
            ASSERT_EQ(sample.base, 1);
            ASSERT_EQ(sample.overlay, 3);
            EXPECT_NEAR(static_cast<float>(sample.blend), mean_800, 6.0f * sigma_800);
            sum += static_cast<float>(sample.blend);
            ++count;
        }
    }
    ASSERT_GT(count, 50);
    EXPECT_NEAR(sum / static_cast<float>(count), mean_800, 6.0f * sigma_800 / std::sqrt(static_cast<float>(count)));
    // At 1600 dabs the expected blend is 340, five standard deviations past the promotion.
    run(800);
    for (int j = 20; j <= 44; ++j) {
        for (int i = 20; i <= 44; ++i) {
            const float weight = weight_of(i, j);
            if (weight >= 1.0f) {
                EXPECT_EQ(surface_at(terrain, i, j), painted(3, 3, 0)) << i << ", " << j;
            } else if (weight >= 0.05f) {
                // The falloff edge, with at least 0.01 units per dab, has moved.
                EXPECT_NE(surface_at(terrain, i, j), painted(1, 1, 0)) << i << ", " << j;
            }
        }
    }
}

TEST(Terrain_surface, spray_dither_is_deterministic)
{
    EXPECT_EQ(erhe::terrain::get_spray_dither(glm::ivec2{-3, 7}, 11u), erhe::terrain::get_spray_dither(glm::ivec2{-3, 7}, 11u));
    double dither_sum = 0.0;
    for (std::uint32_t n = 0; n < 4096; ++n) {
        const double dither = erhe::terrain::get_spray_dither(glm::ivec2{static_cast<int>(n % 64), 5}, n / 64u);
        EXPECT_GE(dither, 0.0);
        EXPECT_LT(dither, 1.0);
        dither_sum += dither;
    }
    EXPECT_NEAR(dither_sum / 4096.0, 0.5, 0.02);
    // Integral units are exact whatever the dither.
    for (std::uint32_t n = 0; n < 1000; ++n) {
        EXPECT_EQ(erhe::terrain::get_spray_units(51.0f, glm::ivec2{3, 4}, n), 51);
        EXPECT_EQ(erhe::terrain::get_spray_units(0.0f,  glm::ivec2{3, 4}, n), 0);
    }

    const auto make_stroke = [](const std::uint32_t first_sequence) -> erhe::hash::Content_hash {
        Terrain_data terrain{1.0f, 64};
        fill_noise(terrain, glm::ivec2{0, 0}, 0.0f, 10.0f);
        Surface_dab_scratch scratch;
        Surface_dab dab{.operation = Surface_operation::spray, .center = {20.0f, 20.0f}, .radius = 8.0f, .strength = 0.3f, .falloff = 0.5f, .entry = 4};
        for (std::uint32_t n = 0; n < 40; ++n) {
            dab.sequence = first_sequence + n;
            dab.center.x = 20.0f + (0.25f * static_cast<float>(n));
            erhe::terrain::apply_surface_dab(terrain, dab, scratch, nullptr);
        }
        return terrain.hash_surface();
    };
    EXPECT_EQ(make_stroke(0u), make_stroke(0u));
    EXPECT_NE(make_stroke(0u), make_stroke(1000u));
}

// The largest change of one entry's weight between two weight sets.
auto max_weight_change(const Surface_weights& a, const Surface_weights& b) -> float
{
    float change = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i) {
        change = std::max(change, std::fabs(a[i] - b[i]));
    }
    return change;
}

TEST(Terrain_surface, spray_starts_from_the_rule_mix)
{
    const Surface_rule rule{.flat_entry = 2, .steep_entry = 5, .snow_entry = 1};
    // The start sample matches the rule's mix to the third entry's share plus half a unit.
    for (float slope = 0.0f; slope <= 1.0f; slope += 0.05f) {
        for (float snow = 0.0f; snow <= 1.0f; snow += 0.05f) {
            const Surface_weights rule_weights = erhe::terrain::get_rule_weights(rule, erhe::terrain::Ramp_factors{.slope = slope, .snow = snow});
            const Surface_sample  start        = erhe::terrain::get_spray_start_sample(rule_weights);
            ASSERT_TRUE(erhe::terrain::is_canonical_surface_sample(start));
            std::array<float, 3> shares{rule_weights[2], rule_weights[5], rule_weights[1]};
            std::sort(shares.begin(), shares.end());
            const Surface_weights start_weights = erhe::terrain::get_surface_weights(start, rule, glm::vec3{0.0f, 1.0f, 0.0f}, 0.0f, 120.0f, all_surface_entries);
            EXPECT_LE(max_weight_change(start_weights, rule_weights), shares[0] + (0.5f / 255.0f) + 1.0e-6f) << slope << ", " << snow;
        }
    }

    // One unit sprayed on a 50/50 slope mix: no weight moves by more than one unit and a half.
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    const float gradient = std::tan(glm::radians(35.0f));
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            region.set_height(i, j, gradient * static_cast<float>(i));
        }
    }
    const glm::vec2 position{30.0f, 30.0f};
    const std::optional<Surface_weights> before = erhe::terrain::get_surface_weights_at(terrain, rule, 120.0f, all_surface_entries, position);
    ASSERT_TRUE(before.has_value());
    EXPECT_NEAR(before.value()[2], 0.5f, 1.0e-3f);
    EXPECT_NEAR(before.value()[5], 0.5f, 1.0e-3f);
    for (const std::uint8_t entry : {std::uint8_t{2}, std::uint8_t{5}, std::uint8_t{6}}) {
        Terrain_data copy{1.0f, 64};
        copy.insert_region(glm::ivec2{0, 0}, std::make_unique<Region>(region));
        Surface_dab_scratch scratch;
        const Surface_dab dab{
            .operation = Surface_operation::spray, .center = position, .radius = 0.5f, .strength = 1.0f, .falloff = 0.0f,
            .time_step = 1.0f / 255.0f, .entry = entry, .rule = rule, .shape = erhe::terrain::Brush_shape::circle
        };
        ASSERT_FALSE(erhe::terrain::apply_surface_dab(copy, dab, scratch, nullptr).is_empty());
        const std::optional<Surface_weights> after = erhe::terrain::get_surface_weights_at(copy, rule, 120.0f, all_surface_entries, position);
        ASSERT_TRUE(after.has_value());
        EXPECT_LE(max_weight_change(before.value(), after.value()), 1.5f / 255.0f) << "entry " << static_cast<int>(entry);
    }
}

TEST(Terrain_surface_death_test, refuses_non_canonical_samples)
{
    EXPECT_TRUE (erhe::terrain::is_canonical_surface_sample(Surface_sample{}));
    EXPECT_TRUE (erhe::terrain::is_canonical_surface_sample(painted(2, 2, 0)));
    EXPECT_TRUE (erhe::terrain::is_canonical_surface_sample(painted(2, 5, 254)));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(painted(2, 5, 0)));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(painted(2, 2, 9)));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(painted(2, 5, 255)));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(painted(8, 8, 0)));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(Surface_sample{.base = 1}));
    EXPECT_FALSE(erhe::terrain::is_canonical_surface_sample(Surface_sample{.flags = 3}));
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    EXPECT_DEATH(region.set_surface_sample(1, 1, painted(2, 5, 0)), "");
    EXPECT_DEATH(terrain.set_surface_sample(glm::ivec2{1, 1}, painted(2, 2, 9)), "");
    const std::vector<Surface_sample> source(4, painted(1, 4, 255));
    const Sample_rectangle rectangle = Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{1, 1});
    EXPECT_DEATH(terrain.write_surface(rectangle, rectangle, std::span<const Surface_sample>{source}), "");
}

}
