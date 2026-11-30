#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace {

using erhe::terrain::Navigation_triangles;
using erhe::terrain::Region;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;
using erhe::terrain::Walkability;
using erhe::terrain::Walkability_area;
using erhe::terrain::Walkability_dab;
using erhe::terrain::Walkability_parameters;
using erhe::terrain::Walkability_read_result;
using erhe::terrain::Walkability_scratch;

const float c_limit = static_cast<float>(std::numbers::pi / 6.0); // 30 degrees

[[nodiscard]] auto is_positive(const Walkability_area area) -> bool
{
    return (area == Walkability_area::walkable) || (area == Walkability_area::forced_walkable);
}

void paint_disc(Terrain_data& terrain, const glm::vec2 center, const float radius, const Walkability value)
{
    erhe::terrain::Walkability_dab_scratch scratch;
    const Walkability_dab dab{.center = center, .radius = radius, .shape = erhe::terrain::Brush_shape::circle, .center_height = 0.0f, .value = value};
    static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr));
}

// The vertices and edges of the zero line: shared by a triangle of g > 0 and one of g < 0.
class Border
{
public:
    std::vector<std::uint32_t>                                  vertices;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int>      edge_sides; // bit 0 positive, bit 1 negative
    std::vector<std::pair<std::uint32_t, std::uint32_t>>        edges;
};

[[nodiscard]] auto find_border(const Navigation_triangles& triangles) -> Border
{
    Border border;
    std::vector<int> vertex_sides(triangles.positions.size(), 0);
    for (std::size_t t = 0; t < triangles.areas.size(); ++t) {
        const int side = is_positive(triangles.areas[t]) ? 1 : 2;
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = triangles.indices[(3 * t) + k];
            const std::uint32_t b = triangles.indices[(3 * t) + ((k + 1) % 3)];
            vertex_sides[a] |= side;
            border.edge_sides[std::make_pair(std::min(a, b), std::max(a, b))] |= side;
        }
    }
    for (std::size_t v = 0; v < vertex_sides.size(); ++v) {
        if (vertex_sides[v] == 3) {
            border.vertices.push_back(static_cast<std::uint32_t>(v));
        }
    }
    for (const auto& [edge, sides] : border.edge_sides) {
        if (sides == 3) {
            border.edges.push_back(edge);
        }
    }
    return border;
}

[[nodiscard]] auto get_area(const glm::vec3 a, const glm::vec3 b, const glm::vec3 c) -> double
{
    const glm::dvec3 u = glm::dvec3{b} - glm::dvec3{a};
    const glm::dvec3 v = glm::dvec3{c} - glm::dvec3{a};
    return 0.5 * glm::length(glm::cross(u, v));
}

// A flat ring of constant slope 2 tan(limit) from r_in to r_out around an off-grid centre: g is -1 on it, +1 off it.
class Ring_terrain
{
public:
    glm::vec2 center{31.4f, 32.3f};
    float     r_in  {8.0f};
    float     r_out {22.0f};
    float     slope {2.0f * std::tan(c_limit)};

    [[nodiscard]] auto make() const -> std::unique_ptr<Terrain_data>
    {
        std::unique_ptr<Terrain_data> terrain = std::make_unique<Terrain_data>(1.0f, 64);
        Region& region = terrain->add_region(glm::ivec2{0, 0});
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                const float d = glm::distance(glm::vec2{static_cast<float>(i), static_cast<float>(j)}, center);
                region.set_height(i, j, slope * (r_out - std::clamp(d, r_in, r_out)));
            }
        }
        return terrain;
    }
    [[nodiscard]] auto get_distance_to_border(const glm::vec3 position) const -> float
    {
        const float d = glm::distance(glm::vec2{position.x, position.z}, center);
        return std::min(std::abs(d - r_in), std::abs(d - r_out));
    }
};

TEST(Terrain_walkability, new_regions_are_automatic)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{-1, 0});
    EXPECT_EQ(region.get_walkability().size(), 64u * 64u);
    EXPECT_TRUE(region.is_walkability_automatic());
    EXPECT_EQ(*terrain.find_walkability_sample(glm::ivec2{-5, 7}), Walkability::automatic);
    EXPECT_TRUE(terrain.set_walkability_sample(glm::ivec2{-5, 7}, Walkability::blocked));
    EXPECT_FALSE(region.is_walkability_automatic());
    EXPECT_EQ(region.get_walkability_sample(59, 7), Walkability::blocked);
    EXPECT_EQ(terrain.find_walkability_sample(glm::ivec2{5, 7}), nullptr);
    EXPECT_FALSE(terrain.set_walkability_sample(glm::ivec2{5, 7}, Walkability::walkable));

    // The region carries its layer through remove and insert.
    std::unique_ptr<Region> removed = terrain.remove_region(glm::ivec2{-1, 0});
    terrain.insert_region(glm::ivec2{-1, 0}, std::move(removed));
    EXPECT_EQ(*terrain.find_walkability_sample(glm::ivec2{-5, 7}), Walkability::blocked);
}

TEST(Terrain_walkability, dab_writes_the_covered_samples)
{
    Terrain_data terrain{0.5f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{1, 0}));
    const glm::vec2 center{31.9f, 10.2f}; // over the region seam at x = 32 m
    const float     radius = 3.1f;
    paint_disc(terrain, center, radius, Walkability::walkable);
    std::size_t painted = 0;
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 128; ++i) {
            const glm::vec2 position{static_cast<float>(i) * 0.5f, static_cast<float>(j) * 0.5f};
            const bool      inside = glm::distance(position, center) <= radius;
            const Walkability value = *terrain.find_walkability_sample(glm::ivec2{i, j});
            EXPECT_EQ(value, inside ? Walkability::walkable : Walkability::automatic) << i << ", " << j;
            painted += inside ? 1 : 0;
        }
    }
    EXPECT_GT(painted, 100u);

    // A dab of the value already there changes nothing; Blocked over it replaces it, automatic clears it.
    erhe::terrain::Walkability_dab_scratch scratch;
    Walkability_dab dab{.center = center, .radius = radius, .shape = erhe::terrain::Brush_shape::circle, .center_height = 0.0f, .value = Walkability::walkable};
    EXPECT_TRUE(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr).is_empty());
    dab.value = Walkability::blocked;
    const Sample_rectangle changed = erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr);
    EXPECT_TRUE(changed.contains(glm::ivec2{64, 20}));
    EXPECT_EQ(*terrain.find_walkability_sample(glm::ivec2{64, 20}), Walkability::blocked);
    dab.value = Walkability::automatic;
    static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr));
    for (const auto& [coordinate, region] : terrain.get_regions()) {
        EXPECT_TRUE(region->is_walkability_automatic());
    }
}

TEST(Terrain_walkability, sphere_dab_leaves_out_a_cliff)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    for (int j = 0; j < 64; ++j) {
        for (int i = 32; i < 64; ++i) {
            region.set_height(i, j, 10.0f);
        }
    }
    erhe::terrain::Walkability_dab_scratch scratch;
    Walkability_dab dab{.center = glm::vec2{30.0f, 30.0f}, .radius = 5.0f, .shape = erhe::terrain::Brush_shape::sphere, .center_height = 0.0f, .value = Walkability::blocked};
    static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr));
    EXPECT_EQ(region.get_walkability_sample(30, 30), Walkability::blocked);
    EXPECT_EQ(region.get_walkability_sample(31, 30), Walkability::blocked);
    EXPECT_EQ(region.get_walkability_sample(32, 30), Walkability::automatic); // 10 m above the centre
    dab.shape = erhe::terrain::Brush_shape::circle;
    static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, nullptr));
    EXPECT_EQ(region.get_walkability_sample(32, 30), Walkability::blocked);
}

TEST(Terrain_walkability, stroke_record_round_trip)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{0, 1}));
    const erhe::hash::Content_hash before_hash  = terrain.hash_walkability();
    const erhe::hash::Content_hash heights_hash = terrain.hash_heights();
    const erhe::hash::Content_hash surface_hash = terrain.hash_surface();

    erhe::terrain::Walkability_stroke_record record;
    erhe::terrain::Walkability_dab_scratch   scratch;
    for (int k = 0; k < 10; ++k) {
        const Walkability_dab dab{
            .center = glm::vec2{20.0f + static_cast<float>(k), 60.0f + static_cast<float>(k)},
            .radius = 4.0f, .shape = erhe::terrain::Brush_shape::circle, .center_height = 0.0f,
            .value  = ((k % 2) == 0) ? Walkability::walkable : Walkability::blocked
        };
        static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, scratch, &record));
    }
    record.finish(terrain);
    EXPECT_FALSE(record.is_empty());
    const erhe::hash::Content_hash after_hash = terrain.hash_walkability();
    EXPECT_NE(after_hash, before_hash);

    std::vector<Sample_rectangle> rectangles;
    record.apply_before(terrain, rectangles);
    EXPECT_EQ(terrain.hash_walkability(), before_hash);
    record.apply_after(terrain, rectangles);
    EXPECT_EQ(terrain.hash_walkability(), after_hash);
    EXPECT_EQ(terrain.hash_heights(), heights_hash);
    EXPECT_EQ(terrain.hash_surface(), surface_hash);
}

TEST(Terrain_walkability, byte_form_round_trip_and_rejections)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{2, -3});
    region.set_walkability_sample(0, 0, Walkability::walkable);
    region.set_walkability_sample(63, 63, Walkability::blocked);
    region.set_walkability_sample(10, 40, Walkability::blocked);

    std::vector<std::byte> bytes;
    erhe::terrain::write_walkability_bytes(region, bytes);
    ASSERT_EQ(bytes.size(), erhe::terrain::get_walkability_byte_size(64));
    EXPECT_EQ(bytes.size(), 12u + (64u * 64u));
    EXPECT_EQ(static_cast<char>(bytes[0]), 'E');
    EXPECT_EQ(static_cast<char>(bytes[1]), 'R');
    EXPECT_EQ(static_cast<char>(bytes[2]), 'W');
    EXPECT_EQ(static_cast<char>(bytes[3]), 'K');

    Region read{64};
    ASSERT_EQ(erhe::terrain::read_walkability_bytes(bytes, 64, read), Walkability_read_result::ok);
    EXPECT_EQ(std::memcmp(read.get_walkability().data(), region.get_walkability().data(), region.get_walkability().size_bytes()), 0);
    std::vector<std::byte> again;
    erhe::terrain::write_walkability_bytes(read, again);
    EXPECT_EQ(again, bytes);

    Region target{64};
    const std::span<const std::byte> all{bytes};
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(all.first(0), 64, target), Walkability_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(all.first(11), 64, target), Walkability_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(all.first(bytes.size() - 1), 64, target), Walkability_read_result::truncated);
    std::vector<std::byte> longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(longer, 64, target), Walkability_read_result::trailing_bytes);
    std::vector<std::byte> bad_magic = bytes;
    bad_magic[2] = std::byte{'S'}; // the surface block's magic
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(bad_magic, 64, target), Walkability_read_result::bad_magic);
    std::vector<std::byte> bad_version = bytes;
    bad_version[4] = std::byte{2};
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(bad_version, 64, target), Walkability_read_result::unsupported_version);
    Region other_size{128};
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(bytes, 128, other_size), Walkability_read_result::size_mismatch);
    std::vector<std::byte> unknown = bytes;
    unknown[12 + 1000] = std::byte{3};
    EXPECT_EQ(erhe::terrain::read_walkability_bytes(unknown, 64, target), Walkability_read_result::unknown_value);
    // A rejected payload leaves the target as it was.
    EXPECT_TRUE(target.is_walkability_automatic());
}

TEST(Terrain_walkability, hash_follows_the_layer)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    const erhe::hash::Content_hash empty = terrain.hash_walkability();
    EXPECT_TRUE(terrain.set_walkability_sample(glm::ivec2{3, 4}, Walkability::walkable));
    const erhe::hash::Content_hash painted = terrain.hash_walkability();
    EXPECT_NE(painted, empty);
    EXPECT_TRUE(terrain.set_walkability_sample(glm::ivec2{3, 4}, Walkability::blocked));
    EXPECT_NE(terrain.hash_walkability(), painted);
    EXPECT_TRUE(terrain.set_walkability_sample(glm::ivec2{3, 4}, Walkability::automatic));
    EXPECT_EQ(terrain.hash_walkability(), empty);
}

TEST(Terrain_walkability, resample_follows_the_surface_rule)
{
    Terrain_data terrain{1.0f, 128};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        static_cast<void>(terrain.add_region(region));
    }
    paint_disc(terrain, glm::vec2{128.3f, 127.6f}, 9.0f, Walkability::walkable);
    paint_disc(terrain, glm::vec2{40.0f, 200.0f}, 5.0f, Walkability::blocked);
    for (int i = 0; i < 128; i += 3) {
        static_cast<void>(terrain.set_walkability_sample(glm::ivec2{i, (i * 7) % 256}, Walkability::blocked));
    }

    const std::unique_ptr<Terrain_data> up = erhe::terrain::make_resampled_terrain(terrain, erhe::terrain::Resample_direction::upsample);
    const Sample_rectangle bounds = terrain.get_allocated_bounds();
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            const Walkability* const old_value = terrain.find_walkability_sample(glm::ivec2{i, j});
            if (old_value == nullptr) {
                continue;
            }
            for (const glm::ivec2 offset : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}}) {
                EXPECT_EQ(*up->find_walkability_sample((2 * glm::ivec2{i, j}) + offset), *old_value);
            }
        }
    }
    const std::unique_ptr<Terrain_data> back = erhe::terrain::make_resampled_terrain(*up, erhe::terrain::Resample_direction::downsample);
    EXPECT_EQ(back->hash_walkability(), terrain.hash_walkability());

    // A downsample keeps every second sample.
    const std::unique_ptr<Terrain_data> down = erhe::terrain::make_resampled_terrain(terrain, erhe::terrain::Resample_direction::downsample);
    const Sample_rectangle down_bounds = down->get_allocated_bounds();
    std::size_t painted = 0;
    for (int j = down_bounds.min.y; j < down_bounds.max.y; ++j) {
        for (int i = down_bounds.min.x; i < down_bounds.max.x; ++i) {
            const Walkability* const value = down->find_walkability_sample(glm::ivec2{i, j});
            if (value == nullptr) {
                continue;
            }
            EXPECT_EQ(*value, *terrain.find_walkability_sample(2 * glm::ivec2{i, j}));
            painted += (*value != Walkability::automatic) ? 1 : 0;
        }
    }
    EXPECT_GT(painted, 50u);
}

TEST(Terrain_walkability, score_of_painted_and_automatic_samples)
{
    const float t = std::tan(c_limit);
    EXPECT_EQ(erhe::terrain::get_walkability_score(Walkability::walkable, 10.0f, c_limit),  1.0f);
    EXPECT_EQ(erhe::terrain::get_walkability_score(Walkability::blocked,   0.0f, c_limit), -1.0f);
    EXPECT_EQ(erhe::terrain::get_walkability_score(Walkability::automatic, 0.0f, c_limit),  1.0f);
    EXPECT_NEAR(erhe::terrain::get_walkability_score(Walkability::automatic, t, c_limit), 0.0f, 1e-6f);
    EXPECT_NEAR(erhe::terrain::get_walkability_score(Walkability::automatic, 0.5f * t, c_limit), 0.5f, 1e-6f);
    EXPECT_NEAR(erhe::terrain::get_walkability_score(Walkability::automatic, 2.0f * t, c_limit), -1.0f, 1e-6f);
    EXPECT_EQ(erhe::terrain::get_walkability_score(Walkability::automatic, 5.0f * t, c_limit), -1.0f);
}

TEST(Terrain_walkability, field_slope_of_a_plane_with_and_without_smoothing)
{
    Terrain_data terrain{0.5f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    const glm::vec2 gradient{0.3f, -0.4f}; // slope 0.5
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            region.set_height(i, j, (gradient.x * static_cast<float>(i) * 0.5f) + (gradient.y * static_cast<float>(j) * 0.5f));
        }
    }
    Walkability_scratch                scratch;
    erhe::terrain::Walkability_field   field;
    for (const float radius : {0.0f, 0.4f, 1.5f}) {
        erhe::terrain::compute_walkability_field(terrain, Walkability_parameters{.slope_limit = c_limit, .smoothing_radius = radius}, scratch, field);
        ASSERT_EQ(field.samples, terrain.get_allocated_bounds());
        // Interior samples beyond the kernel's reach of the edge (3 radius).
        for (int j = 10; j < 54; ++j) {
            for (int i = 10; i < 54; ++i) {
                EXPECT_NEAR(*field.find_slope(glm::ivec2{i, j}), 0.5f, 1e-4f) << radius;
                EXPECT_NEAR(*field.find_score(glm::ivec2{i, j}), 1.0f - (0.5f / std::tan(c_limit)), 1e-4f);
            }
        }
    }
    EXPECT_EQ(field.find_score(glm::ivec2{64, 0}), nullptr);
}

TEST(Terrain_walkability, smoothing_removes_sample_scale_noise)
{
    Terrain_data terrain{1.0f, 64};
    Region& region = terrain.add_region(glm::ivec2{0, 0});
    // A checkerboard of 0.4 m: central differences of the raw heights see it on alternate rows only.
    for (int j = 0; j < 64; ++j) {
        for (int i = 0; i < 64; ++i) {
            region.set_height(i, j, (((i / 2) + j) % 2 == 0) ? 0.4f : 0.0f);
        }
    }
    Walkability_scratch              scratch;
    erhe::terrain::Walkability_field raw;
    erhe::terrain::Walkability_field smooth;
    erhe::terrain::compute_walkability_field(terrain, Walkability_parameters{.slope_limit = c_limit, .smoothing_radius = 0.0f}, scratch, raw);
    erhe::terrain::compute_walkability_field(terrain, Walkability_parameters{.slope_limit = c_limit, .smoothing_radius = 2.0f}, scratch, smooth);
    float raw_max    = 0.0f;
    float smooth_max = 0.0f;
    for (int j = 10; j < 54; ++j) {
        for (int i = 10; i < 54; ++i) {
            raw_max    = std::max(raw_max,    *raw.find_slope   (glm::ivec2{i, j}));
            smooth_max = std::max(smooth_max, *smooth.find_slope(glm::ivec2{i, j}));
        }
    }
    EXPECT_GT(raw_max, 0.19f);
    EXPECT_LT(smooth_max, 0.01f);
}

TEST(Terrain_walkability, ring_border_lies_on_the_analytic_circles)
{
    const Ring_terrain ring{};
    const std::unique_ptr<Terrain_data> terrain = ring.make();
    Walkability_scratch  scratch;
    Navigation_triangles triangles;
    erhe::terrain::make_navigation_triangles(*terrain, Walkability_parameters{.slope_limit = c_limit, .smoothing_radius = 0.0f}, scratch, triangles);
    const Border border = find_border(triangles);
    ASSERT_GT(border.vertices.size(), 100u);
    float       largest          = 0.0f;
    float       largest_on_edges = 0.0f; // the crossings on the quads' x and z edges
    double      sum_of_squares   = 0.0;
    std::size_t near_inner       = 0;
    std::size_t near_outer       = 0;
    for (const std::uint32_t vertex : border.vertices) {
        const glm::vec3 position = triangles.positions[vertex];
        const float     error    = ring.get_distance_to_border(position);
        const bool      diagonal = std::abs((position.x - std::floor(position.x)) - (position.z - std::floor(position.z))) < 1e-4f;
        largest        = std::max(largest, error);
        sum_of_squares = sum_of_squares + static_cast<double>(error * error);
        if (!diagonal) {
            largest_on_edges = std::max(largest_on_edges, error);
        }
        const float d = glm::distance(glm::vec2{position.x, position.z}, ring.center);
        near_inner += (std::abs(d - ring.r_in) < 0.5f) ? 1 : 0;
        near_outer += (std::abs(d - ring.r_out) < 0.5f) ? 1 : 0;
    }
    // Sample spacing 1 m; the quad diagonal spans more of the slope's linear band (doc/erhe/terrain.md "Border accuracy").
    EXPECT_LT(largest_on_edges, 0.1f);
    EXPECT_LT(largest, 0.16f);
    EXPECT_LT(std::sqrt(sum_of_squares / static_cast<double>(border.vertices.size())), 0.05);
    EXPECT_GT(near_inner, 30u);
    EXPECT_GT(near_outer, 80u);
    for (std::size_t t = 0; t < triangles.areas.size(); ++t) {
        EXPECT_TRUE((triangles.areas[t] == Walkability_area::walkable) || (triangles.areas[t] == Walkability_area::steep));
    }
}

TEST(Terrain_walkability, triangle_areas_sum_to_the_surface)
{
    // An L of three regions (a missing corner quad, edges beside unallocated regions) of noise.
    Terrain_data terrain{0.75f, 64};
    const erhe::terrain::Region_fill fill{
        .kind   = erhe::terrain::Fill_kind::noise,
        .height = 0.0f,
        .noise  = {.amplitude = 6.0f, .feature_size = 8.0f, .octave_count = 4, .seed = 7}
    };
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        static_cast<void>(terrain.add_region(region));
        erhe::terrain::fill_region(terrain, region, fill);
    }
    paint_disc(terrain, glm::vec2{40.0f, 40.0f}, 6.0f, Walkability::walkable);
    paint_disc(terrain, glm::vec2{60.0f, 30.0f}, 4.0f, Walkability::blocked);

    double      surface    = 0.0;
    std::size_t quad_count = 0;
    const Sample_rectangle bounds = terrain.get_allocated_bounds();
    const auto position = [&](const glm::ivec2 sample) -> glm::vec3 {
        return glm::vec3{static_cast<float>(sample.x) * 0.75f, *terrain.find_sample(sample), static_cast<float>(sample.y) * 0.75f};
    };
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            const glm::ivec2 q{i, j};
            if (!terrain.has_quad(q)) {
                continue;
            }
            ++quad_count;
            const glm::vec3 p00 = position(q);
            const glm::vec3 p10 = position(q + glm::ivec2{1, 0});
            const glm::vec3 p01 = position(q + glm::ivec2{0, 1});
            const glm::vec3 p11 = position(q + glm::ivec2{1, 1});
            surface += get_area(p00, p01, p11) + get_area(p00, p11, p10);
        }
    }

    Walkability_scratch  scratch;
    Navigation_triangles triangles;
    const Walkability_parameters parameters{.slope_limit = c_limit, .smoothing_radius = 1.0f};
    erhe::terrain::make_navigation_triangles(terrain, parameters, scratch, triangles);
    ASSERT_EQ(triangles.indices.size(), 3 * triangles.areas.size());
    EXPECT_GT(triangles.areas.size(), 2 * quad_count); // some triangles are split
    double      total = 0.0;
    std::array<std::size_t, 4> per_area{};
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> directed;
    for (std::size_t t = 0; t < triangles.areas.size(); ++t) {
        const std::uint32_t a = triangles.indices[(3 * t) + 0];
        const std::uint32_t b = triangles.indices[(3 * t) + 1];
        const std::uint32_t c = triangles.indices[(3 * t) + 2];
        ASSERT_LT(std::max({a, b, c}), triangles.positions.size());
        const glm::vec3 pa = triangles.positions[a];
        const glm::vec3 pb = triangles.positions[b];
        const glm::vec3 pc = triangles.positions[c];
        total += get_area(pa, pb, pc);
        // Front faces up.
        EXPECT_GE(glm::cross(glm::dvec3{pb} - glm::dvec3{pa}, glm::dvec3{pc} - glm::dvec3{pa}).y, 0.0);
        ++per_area[static_cast<std::size_t>(triangles.areas[t])];
        ++directed[std::make_pair(a, b)];
        ++directed[std::make_pair(b, c)];
        ++directed[std::make_pair(c, a)];
    }
    EXPECT_NEAR(total, surface, 1e-5 * surface);
    for (std::size_t area = 0; area < 4; ++area) {
        EXPECT_GT(per_area[area], 0u) << erhe::terrain::c_str(static_cast<Walkability_area>(area));
    }
    // Welded and consistently wound: each directed edge once, so each edge has at most two triangles.
    for (const auto& [edge, count] : directed) {
        EXPECT_EQ(count, 1);
    }

    // One thread, a fixed order: the same input gives the same output bit for bit.
    Walkability_scratch  other_scratch;
    Navigation_triangles again;
    erhe::terrain::make_navigation_triangles(terrain, parameters, other_scratch, again);
    EXPECT_EQ(again.indices, triangles.indices);
    EXPECT_EQ(again.areas, triangles.areas);
    ASSERT_EQ(again.positions.size(), triangles.positions.size());
    EXPECT_EQ(std::memcmp(again.positions.data(), triangles.positions.data(), triangles.positions.size() * sizeof(glm::vec3)), 0);
}

TEST(Terrain_walkability, painted_disc_gives_a_closed_border)
{
    for (const Walkability value : {Walkability::blocked, Walkability::walkable}) {
        // Blocked on flat ground; Walkable on a plane steeper than the limit.
        Terrain_data terrain{1.0f, 64};
        Region& region = terrain.add_region(glm::ivec2{0, 0});
        const float slope = (value == Walkability::walkable) ? std::tan(1.3f * c_limit) : 0.0f;
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                region.set_height(i, j, slope * static_cast<float>(i));
            }
        }
        const glm::vec2 center{30.6f, 33.2f};
        const float     radius = 7.3f;
        paint_disc(terrain, center, radius, value);

        Walkability_scratch  scratch;
        Navigation_triangles triangles;
        erhe::terrain::make_navigation_triangles(terrain, Walkability_parameters{.slope_limit = c_limit, .smoothing_radius = 0.0f}, scratch, triangles);
        const Border border = find_border(triangles);
        ASSERT_GT(border.edges.size(), 20u);
        // Closed: every vertex of the zero line has two of its edges.
        std::map<std::uint32_t, int> degree;
        for (const std::pair<std::uint32_t, std::uint32_t>& edge : border.edges) {
            ++degree[edge.first];
            ++degree[edge.second];
        }
        for (const auto& [vertex, count] : degree) {
            EXPECT_EQ(count, 2);
            const glm::vec3 position = triangles.positions[vertex];
            const float     d        = glm::distance(glm::vec2{position.x, position.z}, center);
            EXPECT_GT(d, radius - 1.0f);
            EXPECT_LT(d, radius + 1.0f);
        }
        // Inside the line the painted area, outside the automatic one.
        const Walkability_area inside  = (value == Walkability::walkable) ? Walkability_area::forced_walkable : Walkability_area::blocked;
        const Walkability_area outside = (value == Walkability::walkable) ? Walkability_area::steep : Walkability_area::walkable;
        std::size_t inside_count = 0;
        for (std::size_t t = 0; t < triangles.areas.size(); ++t) {
            const glm::vec3 centroid = (
                triangles.positions[triangles.indices[3 * t]] +
                triangles.positions[triangles.indices[(3 * t) + 1]] +
                triangles.positions[triangles.indices[(3 * t) + 2]]
            ) / 3.0f;
            const float d = glm::distance(glm::vec2{centroid.x, centroid.z}, center);
            if (d < (radius - 1.5f)) {
                EXPECT_EQ(triangles.areas[t], inside);
                ++inside_count;
            } else if (d > (radius + 1.5f)) {
                EXPECT_EQ(triangles.areas[t], outside);
            }
        }
        EXPECT_GT(inside_count, 100u);
    }
}

TEST(Terrain_walkability, field_over_a_rectangle_is_that_of_the_whole_terrain)
{
    // Two regions of 64 at 0.25 m: noise-like heights, a painted disc of each value.
    Terrain_data terrain{0.25f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    static_cast<void>(terrain.add_region(glm::ivec2{1, 0}));
    for (const glm::ivec2 coordinate : {glm::ivec2{0, 0}, glm::ivec2{1, 0}}) {
        Region& region = *terrain.find_region(coordinate);
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                const float x = static_cast<float>((64 * coordinate.x) + i);
                region.set_height(i, j, (0.6f * std::sin(0.31f * x)) + (0.4f * std::cos(0.23f * static_cast<float>(j))) + (0.05f * static_cast<float>((i * 7 + j * 13) % 5)));
            }
        }
    }
    paint_disc(terrain, glm::vec2{8.0f, 8.0f}, 2.0f, Walkability::walkable);
    paint_disc(terrain, glm::vec2{20.0f, 6.0f}, 2.0f, Walkability::blocked);
    for (const float radius : {0.0f, 0.3f, 1.0f}) {
        const Walkability_parameters parameters{.slope_limit = c_limit, .smoothing_radius = radius};
        Walkability_scratch              scratch;
        erhe::terrain::Walkability_field whole;
        erhe::terrain::Walkability_field part;
        erhe::terrain::compute_walkability_field(terrain, parameters, scratch, whole);
        // A rectangle across the region border and one reaching past the allocated bounds.
        for (const Sample_rectangle rectangle : {Sample_rectangle{.min = glm::ivec2{50, 10}, .max = glm::ivec2{80, 40}}, Sample_rectangle{.min = glm::ivec2{100, 40}, .max = glm::ivec2{140, 80}}}) {
            erhe::terrain::compute_walkability_field(terrain, parameters, rectangle, scratch, part);
            const Sample_rectangle inside = rectangle.intersect(terrain.get_allocated_bounds());
            ASSERT_FALSE(inside.is_empty());
            for (int j = inside.min.y; j < inside.max.y; ++j) {
                for (int i = inside.min.x; i < inside.max.x; ++i) {
                    const float* const a = whole.find_score(glm::ivec2{i, j});
                    const float* const b = part.find_score(glm::ivec2{i, j});
                    ASSERT_TRUE((a != nullptr) && (b != nullptr));
                    EXPECT_EQ(std::bit_cast<std::uint32_t>(*a), std::bit_cast<std::uint32_t>(*b)) << radius << " " << i << " " << j;
                    EXPECT_EQ(std::bit_cast<std::uint32_t>(*whole.find_slope(glm::ivec2{i, j})), std::bit_cast<std::uint32_t>(*part.find_slope(glm::ivec2{i, j})));
                }
            }
        }
    }
}

TEST(Terrain_walkability, overlay_class_of_painted_and_automatic_samples)
{
    EXPECT_EQ(erhe::terrain::get_walkability_overlay(Walkability::walkable,   -0.5f), (glm::u8vec4{255, 0, 0, 255}));
    EXPECT_EQ(erhe::terrain::get_walkability_overlay(Walkability::blocked,     0.5f), (glm::u8vec4{0, 0, 255, 255}));
    EXPECT_EQ(erhe::terrain::get_walkability_overlay(Walkability::automatic,   0.5f), (glm::u8vec4{255, 0, 0, 0}));
    EXPECT_EQ(erhe::terrain::get_walkability_overlay(Walkability::automatic,   0.0f), (glm::u8vec4{0, 255, 0, 0}));
    EXPECT_EQ(erhe::terrain::get_walkability_overlay(Walkability::automatic,  -0.5f), (glm::u8vec4{0, 255, 0, 0}));
}

TEST(Terrain_walkability, no_regions_give_no_triangles)
{
    Terrain_data         terrain{1.0f, 64};
    Walkability_scratch  scratch;
    Navigation_triangles triangles;
    triangles.positions.push_back(glm::vec3{1.0f});
    erhe::terrain::make_navigation_triangles(terrain, Walkability_parameters{}, scratch, triangles);
    EXPECT_TRUE(triangles.positions.empty());
    EXPECT_TRUE(triangles.indices.empty());
    EXPECT_TRUE(triangles.areas.empty());
}

TEST(Terrain_walkability_death_test, rejects_invalid_input)
{
    Terrain_data terrain{1.0f, 64};
    static_cast<void>(terrain.add_region(glm::ivec2{0, 0}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability(static_cast<Walkability>(3)));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_dab(terrain, Walkability_dab{.radius = -1.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_dab(terrain, Walkability_dab{.radius = 300.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_dab(terrain, Walkability_dab{.value = static_cast<Walkability>(7)}));
    EXPECT_TRUE (erhe::terrain::is_valid_walkability_dab(terrain, Walkability_dab{}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_parameters(terrain, Walkability_parameters{.slope_limit = 0.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_parameters(terrain, Walkability_parameters{.slope_limit = 1.6f}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_parameters(terrain, Walkability_parameters{.smoothing_radius = -1.0f}));
    EXPECT_FALSE(erhe::terrain::is_valid_walkability_parameters(terrain, Walkability_parameters{.smoothing_radius = 65.0f}));
    EXPECT_TRUE (erhe::terrain::is_valid_walkability_parameters(terrain, Walkability_parameters{.smoothing_radius = 64.0f}));
    EXPECT_DEATH(static_cast<void>(terrain.set_walkability_sample(glm::ivec2{0, 0}, static_cast<Walkability>(3))), "");
}

}
