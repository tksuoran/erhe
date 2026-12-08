#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <numeric>
#include <string>
#include <vector>

namespace {

using erhe::terrain::Chunk_build_settings;
using erhe::terrain::Chunk_level;
using erhe::terrain::Chunk_mesh_buffers;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;
using erhe::terrain::chunk_grid_vertex_count;
using erhe::terrain::chunk_level_count;
using erhe::terrain::chunk_vertex_count;

void fill_plane(Terrain_data& terrain, const glm::ivec2 region_coordinate, const float slope_x, const float slope_z)
{
    erhe::terrain::Region& region = terrain.add_region(region_coordinate);
    const int   size    = region.get_size();
    const float spacing = terrain.get_sample_spacing();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const float x = static_cast<float>((region_coordinate.x * size) + i) * spacing;
            const float z = static_cast<float>((region_coordinate.y * size) + j) * spacing;
            region.set_height(i, j, (slope_x * x) + (slope_z * z));
        }
    }
}

void fill_noise(Terrain_data& terrain, const glm::ivec2 region_coordinate)
{
    terrain.add_region(region_coordinate);
    erhe::terrain::fill_region(
        terrain,
        region_coordinate,
        erhe::terrain::Region_fill{
            .kind   = erhe::terrain::Fill_kind::noise,
            .height = 0.0f,
            .noise  = erhe::terrain::Noise_parameters{.amplitude = 10.0f, .feature_size = 100.0f, .octave_count = 6, .seed = 1u}
        }
    );
}

auto triangle_normal(const Chunk_mesh_buffers& buffers, const std::vector<std::uint32_t>& indices, const std::size_t first) -> glm::vec3
{
    const glm::vec3 a = buffers.positions[indices[first + 0]];
    const glm::vec3 b = buffers.positions[indices[first + 1]];
    const glm::vec3 c = buffers.positions[indices[first + 2]];
    return glm::cross(b - a, c - a);
}

// The summed area in the xz plane of a level's surface triangles.
auto surface_area(const Chunk_mesh_buffers& buffers, const Chunk_level& level) -> float
{
    float area = 0.0f;
    for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
        area += 0.5f * triangle_normal(buffers, level.indices, t).y;
    }
    return area;
}

auto grid_of(const std::uint32_t index) -> glm::ivec2
{
    return glm::ivec2{static_cast<int>(index % 65u), static_cast<int>(index / 65u)};
}

// No vertex a level's surface uses lies strictly inside the edge of one of its surface triangles.
auto count_t_junctions(const Chunk_level& level) -> int
{
    std::vector<std::uint8_t> used(chunk_grid_vertex_count, 0);
    for (std::size_t i = 0; i < level.surface_index_count; ++i) {
        used[level.indices[i]] = 1;
    }
    int count = 0;
    for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
        for (std::size_t e = 0; e < 3; ++e) {
            const glm::ivec2 p    = grid_of(level.indices[t + e]);
            const glm::ivec2 q    = grid_of(level.indices[t + ((e + 1) % 3)]);
            const glm::ivec2 d    = q - p;
            const int        g    = std::gcd(std::abs(d.x), std::abs(d.y));
            const glm::ivec2 step = d / g;
            for (int k = 1; k < g; ++k) {
                const glm::ivec2 r = p + (k * step);
                if (used[static_cast<std::size_t>((r.y * 65) + r.x)] != 0) {
                    ++count;
                }
            }
        }
    }
    return count;
}

// The level error bounds the vertical distance to level 0 at points inside every triangle.
void check_error_bound(const Terrain_data& terrain, const Chunk_mesh_buffers& buffers, const Chunk_level& level)
{
    const int n = 8;
    for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
        const glm::vec3 a = buffers.positions[level.indices[t + 0]];
        const glm::vec3 b = buffers.positions[level.indices[t + 1]];
        const glm::vec3 c = buffers.positions[level.indices[t + 2]];
        for (int i = 1; i < n; ++i) {
            for (int j = 1; (i + j) < n; ++j) {
                const float     li = static_cast<float>(i) / static_cast<float>(n);
                const float     lj = static_cast<float>(j) / static_cast<float>(n);
                const glm::vec3 p  = ((1.0f - li - lj) * a) + (li * b) + (lj * c);
                const std::optional<float> fine = terrain.get_height(glm::vec2{buffers.origin.x + p.x, buffers.origin.z + p.z});
                ASSERT_TRUE(fine.has_value());
                EXPECT_LE(std::fabs(p.y - fine.value()), level.error + 1.0e-4f);
            }
        }
    }
}

void check_levels(const Terrain_data& terrain, const Chunk_mesh_buffers& buffers, const float expected_area)
{
    float previous_error = 0.0f;
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const Chunk_level& level = buffers.levels[k];
        ASSERT_FALSE(level.indices.empty());
        EXPECT_EQ(level.indices.size() % 3, 0u);
        EXPECT_EQ(level.indices.size(), level.surface_index_count + level.skirt_index_count);
        for (const std::uint32_t index : level.indices) {
            ASSERT_LT(index, chunk_vertex_count);
        }
        for (std::size_t i = 0; i < level.surface_index_count; ++i) {
            ASSERT_LT(level.indices[i], chunk_grid_vertex_count);
        }
        // Every surface triangle faces up, and the level covers the same area as level 0.
        for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
            EXPECT_GT(triangle_normal(buffers, level.indices, t).y, 0.0f);
        }
        const float spacing = terrain.get_sample_spacing();
        EXPECT_NEAR(surface_area(buffers, level), expected_area * spacing * spacing, 1.0e-3f * expected_area * spacing * spacing);
        EXPECT_EQ(count_t_junctions(level), 0) << "level " << k;
        if (k == 0) {
            EXPECT_EQ(level.error, 0.0f);
        } else {
            EXPECT_TRUE(std::isfinite(level.error));
            EXPECT_GT(level.error, previous_error);
            check_error_bound(terrain, buffers, level);
        }
        previous_error = level.error;
    }
}

// Skirt triangles are vertical and face away from the chunk's middle.
void check_skirts(const Chunk_mesh_buffers& buffers, const float spacing)
{
    const glm::vec2 middle{32.0f * spacing, 32.0f * spacing};
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const Chunk_level& level = buffers.levels[k];
        ASSERT_GT(level.skirt_index_count, 0u);
        for (std::size_t t = level.surface_index_count; t < level.indices.size(); t += 3) {
            const glm::vec3 normal = triangle_normal(buffers, level.indices, t);
            EXPECT_NEAR(normal.y, 0.0f, 1.0e-4f);
            const glm::vec3 a       = buffers.positions[level.indices[t]];
            const glm::vec2 outward = glm::vec2{a.x, a.z} - middle;
            EXPECT_GT(glm::dot(glm::vec2{normal.x, normal.z}, outward), 0.0f);
        }
    }
}

// The border edges of a level's surface on the line a = value (axis 0) or b = value (axis 1), as global sample
// coordinate pairs along the line with their heights.
class Border_segment
{
public:
    int   first{0};
    int   last {0};
    float first_height{0.0f};
    float last_height {0.0f};
    auto operator<=>(const Border_segment&) const = default;
};

auto get_border_segments(const Chunk_mesh_buffers& buffers, const Chunk_level& level, const int axis, const int value) -> std::vector<Border_segment>
{
    std::vector<Border_segment> result;
    const int along = 1 - axis;
    for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t i0 = level.indices[t + e];
            const std::uint32_t i1 = level.indices[t + ((e + 1) % 3)];
            const glm::ivec2    p  = grid_of(i0);
            const glm::ivec2    q  = grid_of(i1);
            if ((p[axis] != value) || (q[axis] != value)) {
                continue;
            }
            const int base = (buffers.chunk[along] * 64);
            Border_segment segment{
                .first        = base + p[along],
                .last         = base + q[along],
                .first_height = buffers.positions[i0].y,
                .last_height  = buffers.positions[i1].y
            };
            if (segment.first > segment.last) {
                std::swap(segment.first, segment.last);
                std::swap(segment.first_height, segment.last_height);
            }
            result.push_back(segment);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

TEST(Terrain_chunk, sloped_plane)
{
    Terrain_data terrain{1.0f, 64};
    for (int ry = 0; ry < 2; ++ry) {
        for (int rx = 0; rx < 2; ++rx) {
            fill_plane(terrain, glm::ivec2{rx, ry}, 0.5f, 0.0f);
        }
    }
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    EXPECT_EQ(buffers.positions.size(), chunk_vertex_count);
    EXPECT_EQ(buffers.normals.size(),   chunk_vertex_count);
    EXPECT_EQ(buffers.colors.size(),    chunk_vertex_count);

    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const std::size_t cells_per_side = 64u >> k;
        EXPECT_EQ(buffers.levels[k].surface_index_count, cells_per_side * cells_per_side * 6u) << "level " << k;
        EXPECT_EQ(buffers.levels[k].skirt_index_count,   4u * cells_per_side * 6u)             << "level " << k;
    }
    check_levels(terrain, buffers, 64.0f * 64.0f);
    check_skirts(buffers, 1.0f);

    // A plane is exact at every level: the errors are the increasing floor.
    const float step = 1.0e-3f;
    for (std::size_t k = 1; k < chunk_level_count; ++k) {
        EXPECT_NEAR(buffers.levels[k].error, step * static_cast<float>(k), 1.0e-6f);
    }

    const glm::vec3 expected_normal = glm::normalize(glm::vec3{-0.5f, 1.0f, 0.0f});
    for (std::size_t v = 0; v < chunk_grid_vertex_count; ++v) {
        EXPECT_NEAR(buffers.normals[v].x, expected_normal.x, 1.0e-5f);
        EXPECT_NEAR(buffers.normals[v].y, expected_normal.y, 1.0e-5f);
        EXPECT_NEAR(buffers.normals[v].z, expected_normal.z, 1.0e-5f);
    }
    EXPECT_EQ(buffers.positions[(10 * 65) + 20], glm::vec3(20.0f, 10.0f, 10.0f));
    EXPECT_EQ(buffers.origin, glm::vec3(0.0f));
    EXPECT_EQ(buffers.surface_min_height, 0.0f);
    EXPECT_EQ(buffers.surface_max_height, 32.0f);

    // The chunk beside it: positions relative to its origin.
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{1, 0}, Chunk_build_settings{}, buffers));
    EXPECT_EQ(buffers.origin, glm::vec3(64.0f, 0.0f, 0.0f));
    EXPECT_EQ(buffers.positions[0], glm::vec3(0.0f, 32.0f, 0.0f));
}

TEST(Terrain_chunk, skirts_hang_outward_below_the_border)
{
    Terrain_data terrain{2.0f, 64};
    for (int ry = 0; ry < 2; ++ry) {
        for (int rx = 0; rx < 2; ++rx) {
            fill_plane(terrain, glm::ivec2{rx, ry}, 0.0f, 0.0f);
        }
    }
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    EXPECT_NEAR(buffers.skirt_depth, (2.0f * buffers.levels[chunk_level_count - 1].error) + 2.0f, 1.0e-6f);
    check_skirts(buffers, 2.0f);
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const Chunk_level& level = buffers.levels[k];
        for (std::size_t i = level.surface_index_count; i < level.indices.size(); ++i) {
            const std::uint32_t index = level.indices[i];
            if (index >= chunk_grid_vertex_count) {
                EXPECT_NEAR(buffers.positions[index].y, -buffers.skirt_depth, 1.0e-6f);
            }
        }
    }
}

TEST(Terrain_chunk, texcoords_are_terrain_uv)
{
    // Two chunks per region side; the texcoord is the local (x, z) in region sizes, the same on both sides of a border.
    Terrain_data terrain{0.5f, 128};
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{-1, -1}}) {
        fill_plane(terrain, region, 0.0f, 0.0f);
    }
    const auto grid_uv = [](const Chunk_mesh_buffers& buffers, const int a, const int b) -> glm::vec2 {
        return buffers.texcoords[static_cast<std::size_t>(b * erhe::terrain::chunk_vertex_side + a)];
    };
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{1, 0}, Chunk_build_settings{}, buffers));
    ASSERT_EQ(buffers.texcoords.size(), chunk_vertex_count);
    EXPECT_EQ(grid_uv(buffers, 0,  0),  (glm::vec2{0.5f, 0.0f}));
    EXPECT_EQ(grid_uv(buffers, 64, 0),  (glm::vec2{1.0f, 0.0f}));
    EXPECT_EQ(grid_uv(buffers, 32, 64), (glm::vec2{0.75f, 0.5f}));
    // A skirt vertex has its edge vertex's UV.
    for (std::size_t skirt = chunk_grid_vertex_count; skirt < chunk_vertex_count; ++skirt) {
        const glm::vec3 above = buffers.positions[skirt] + glm::vec3{0.0f, buffers.skirt_depth, 0.0f};
        const glm::ivec2 g{static_cast<int>(std::lround(above.x / 0.5f)), static_cast<int>(std::lround(above.z / 0.5f))};
        EXPECT_EQ(buffers.texcoords[skirt], grid_uv(buffers, g.x, g.y)) << "skirt vertex " << skirt;
    }

    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{2, 0}, Chunk_build_settings{}, buffers));
    EXPECT_EQ(grid_uv(buffers, 0,  0), (glm::vec2{1.0f, 0.0f}));
    EXPECT_EQ(grid_uv(buffers, 64, 64), (glm::vec2{1.5f, 0.5f}));

    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{-1, -1}, Chunk_build_settings{}, buffers));
    EXPECT_EQ(grid_uv(buffers, 0,  0),  (glm::vec2{-0.5f, -0.5f}));
    EXPECT_EQ(grid_uv(buffers, 64, 64), (glm::vec2{0.0f, 0.0f}));
}

TEST(Terrain_chunk, walkability_overlay_is_the_class_of_each_sample)
{
    // Two regions of 64 at 1 m: x slope 0.5 in region 0 (27 degrees), 2 in region 1 (63 degrees); a painted disc of each value.
    Terrain_data terrain{1.0f, 64};
    fill_plane(terrain, glm::ivec2{0, 0}, 0.5f, 0.0f);
    fill_plane(terrain, glm::ivec2{1, 0}, 2.0f, 0.0f);
    erhe::terrain::Walkability_dab_scratch dab_scratch;
    for (const std::pair<glm::vec2, erhe::terrain::Walkability>& disc : {
        std::pair{glm::vec2{20.0f, 20.0f}, erhe::terrain::Walkability::blocked},
        std::pair{glm::vec2{90.0f, 20.0f}, erhe::terrain::Walkability::walkable}
    }) {
        const erhe::terrain::Walkability_dab dab{.center = disc.first, .radius = 3.0f, .shape = erhe::terrain::Brush_shape::circle, .center_height = 0.0f, .value = disc.second};
        static_cast<void>(erhe::terrain::apply_walkability_dab(terrain, dab, dab_scratch, nullptr));
    }
    const erhe::terrain::Walkability_parameters parameters{.slope_limit = 0.785398163f, .smoothing_radius = 0.0f};
    erhe::terrain::Walkability_scratch field_scratch;
    erhe::terrain::Walkability_field   field;
    erhe::terrain::compute_walkability_field(terrain, parameters, field_scratch, field);

    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    EXPECT_TRUE(buffers.walkability.empty());
    const Chunk_build_settings settings{.walkability = erhe::terrain::Chunk_walkability::emit, .walkability_parameters = parameters};
    for (const glm::ivec2 chunk : {glm::ivec2{0, 0}, glm::ivec2{1, 0}}) {
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, chunk, settings, buffers));
        ASSERT_EQ(buffers.walkability.size(), chunk_vertex_count);
        int painted = 0;
        for (int b = 0; b < erhe::terrain::chunk_vertex_side; ++b) {
            for (int a = 0; a < erhe::terrain::chunk_vertex_side; ++a) {
                const glm::ivec2 sample{(64 * chunk.x) + a, (64 * chunk.y) + b};
                const glm::u8vec4 overlay = buffers.walkability[static_cast<std::size_t>((b * erhe::terrain::chunk_vertex_side) + a)];
                const float* const score = field.find_score(sample);
                const erhe::terrain::Walkability* const value = terrain.find_walkability_sample(sample);
                if (score == nullptr) {
                    EXPECT_EQ(overlay, (glm::u8vec4{0, 0, 0, 0})) << a << " " << b;
                    continue;
                }
                ASSERT_NE(value, nullptr);
                EXPECT_EQ(overlay, erhe::terrain::get_walkability_overlay(*value, *score)) << a << " " << b;
                painted += (overlay.w != 0) ? 1 : 0;
            }
        }
        // Region 0 is walkable but for its blocked disc; region 1 is steep but for its walkable disc.
        const glm::u8vec4 automatic = buffers.walkability[static_cast<std::size_t>((50 * erhe::terrain::chunk_vertex_side) + 50)];
        EXPECT_EQ(automatic, (chunk.x == 0) ? (glm::u8vec4{255, 0, 0, 0}) : (glm::u8vec4{0, 255, 0, 0}));
        EXPECT_EQ(painted, 29); // the samples within 3 m of an integer centre
        for (std::size_t skirt = chunk_grid_vertex_count; skirt < chunk_vertex_count; ++skirt) {
            const glm::vec3  above = buffers.positions[skirt] + glm::vec3{0.0f, buffers.skirt_depth, 0.0f};
            const glm::ivec2 g{static_cast<int>(std::lround(above.x)), static_cast<int>(std::lround(above.z))};
            EXPECT_EQ(buffers.walkability[skirt], buffers.walkability[static_cast<std::size_t>((g.y * erhe::terrain::chunk_vertex_side) + g.x)]) << "skirt vertex " << skirt;
        }
    }
}

TEST(Terrain_chunk, chunk_at_the_edge_of_the_allocated_area)
{
    // A lone region of 64 samples: chunk (0, 0) has 63 x 63 quads; the last cell of a row or column is clamped.
    Terrain_data terrain{1.0f, 64};
    fill_plane(terrain, glm::ivec2{0, 0}, 0.25f, -0.125f);
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    check_levels(terrain, buffers, 63.0f * 63.0f);
    check_skirts(buffers, 1.0f);
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const std::size_t cells = (k == 0) ? 63u : (64u >> k);
        EXPECT_EQ(buffers.levels[k].surface_index_count, cells * cells * 6u) << "level " << k;
        // Skirts on all four edges of the drawn area, the +x and +z ones at sample 63.
        EXPECT_EQ(buffers.levels[k].skirt_index_count, 4u * cells * 6u) << "level " << k;
    }
    // The column and row of unallocated samples stay out of every index list.
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        for (const std::uint32_t index : buffers.levels[k].indices) {
            if (index < chunk_grid_vertex_count) {
                const glm::ivec2 g = grid_of(index);
                EXPECT_LT(g.x, 64);
                EXPECT_LT(g.y, 64);
            }
        }
    }
    EXPECT_EQ(buffers.surface_min_height, 0.25f * 0.0f - (0.125f * 63.0f));
    EXPECT_EQ(buffers.surface_max_height, 0.25f * 63.0f);

    EXPECT_FALSE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{1, 0}, Chunk_build_settings{}, buffers));
    EXPECT_TRUE(buffers.positions.empty());
    EXPECT_TRUE(buffers.levels[0].indices.empty());
}

TEST(Terrain_chunk, noise_chunks_are_crack_free_with_bounded_errors)
{
    // Lone region (clamped cells), and chunk (0, 0) of an L of three regions (the missing corner quad).
    Terrain_data lone{1.0f, 64};
    fill_noise(lone, glm::ivec2{0, 0});
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(lone, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    check_levels(lone, buffers, 63.0f * 63.0f);

    Terrain_data corner{0.5f, 64};
    fill_noise(corner, glm::ivec2{0, 0});
    fill_noise(corner, glm::ivec2{1, 0});
    fill_noise(corner, glm::ivec2{0, 1});
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(corner, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    check_levels(corner, buffers, (64.0f * 64.0f) - 1.0f);
    check_skirts(buffers, 0.5f);
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const std::size_t cells = 64u >> k;
        // Level 0 leaves out the corner quad; coarser levels draw the corner cell less the notch as four triangles.
        const std::size_t surface = (k == 0) ? (((cells * cells) - 1u) * 6u) : ((cells * cells * 6u) + 6u);
        EXPECT_EQ(buffers.levels[k].surface_index_count, surface) << "level " << k;
        // Edges 1 and 2 stop at sample 63, then the two notch segments.
        const std::size_t segments = (k == 0) ? (64u + 64u + 63u + 63u + 2u) : ((4u * cells) + 2u);
        EXPECT_EQ(buffers.levels[k].skirt_index_count, segments * 6u) << "level " << k;
    }

    // Chunk (1, 0) of the L: its row 63 and the corner are missing, so it is clamped along z.
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(corner, glm::ivec2{1, 0}, Chunk_build_settings{}, buffers));
    check_levels(corner, buffers, 63.0f * 63.0f);
}

TEST(Terrain_chunk, shared_borders_match_in_l_layouts)
{
    // Regions (0, 0), (0, 1), (1, 1): chunk (0, 0) ends its b = 64 border at a = 63, chunk (0, 1) has column 63.
    Terrain_data z_layout{1.0f, 64};
    fill_noise(z_layout, glm::ivec2{0, 0});
    fill_noise(z_layout, glm::ivec2{0, 1});
    fill_noise(z_layout, glm::ivec2{1, 1});
    z_layout.find_region(glm::ivec2{1, 1})->set_height(0, 0, -20.0f); // sample (64, 64)
    // Regions (0, 0), (1, 0), (1, 1): the mirror case across the a = 64 border.
    Terrain_data x_layout{1.0f, 64};
    fill_noise(x_layout, glm::ivec2{0, 0});
    fill_noise(x_layout, glm::ivec2{1, 0});
    fill_noise(x_layout, glm::ivec2{1, 1});
    x_layout.find_region(glm::ivec2{1, 1})->set_height(0, 0, -20.0f);

    class Layout_case
    {
    public:
        const Terrain_data* terrain;
        glm::ivec2          low_chunk;
        glm::ivec2          high_chunk;
        int                 axis;
        float               low_area;
        float               high_area;
    };
    const Layout_case cases[] = {
        Layout_case{&z_layout, glm::ivec2{0, 0}, glm::ivec2{0, 1}, 1, 63.0f * 64.0f, 64.0f * 63.0f},
        Layout_case{&x_layout, glm::ivec2{0, 0}, glm::ivec2{1, 0}, 0, 64.0f * 63.0f, 63.0f * 64.0f}
    };
    for (const Layout_case& layout : cases) {
        Chunk_mesh_buffers low;
        Chunk_mesh_buffers high;
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*layout.terrain, layout.low_chunk,  Chunk_build_settings{}, low));
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*layout.terrain, layout.high_chunk, Chunk_build_settings{}, high));
        check_levels(*layout.terrain, low,  layout.low_area);
        check_levels(*layout.terrain, high, layout.high_area);
        check_skirts(low,  1.0f);
        check_skirts(high, 1.0f);
        for (std::size_t k = 0; k < chunk_level_count; ++k) {
            const std::vector<Border_segment> low_border  = get_border_segments(low,  low.levels[k],  layout.axis, 64);
            const std::vector<Border_segment> high_border = get_border_segments(high, high.levels[k], layout.axis, 0);
            ASSERT_FALSE(low_border.empty());
            // The high chunk's border runs one segment further, beside the missing region.
            ASSERT_EQ(high_border.size(), low_border.size() + 1u) << "level " << k;
            for (std::size_t i = 0; i < low_border.size(); ++i) {
                EXPECT_EQ(low_border[i], high_border[i]) << "level " << k << " segment " << i;
            }
            EXPECT_EQ(high_border.back().first, 63);
            EXPECT_EQ(high_border.back().last,  64);
        }
    }
}

TEST(Terrain_chunk, chunk_at_negative_coordinates)
{
    Terrain_data terrain{1.0f, 64};
    fill_plane(terrain, glm::ivec2{-1, -1}, 0.0f, 0.5f);
    fill_plane(terrain, glm::ivec2{ 0, -1}, 0.0f, 0.5f);
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{-1, -1}, Chunk_build_settings{}, buffers));
    EXPECT_EQ(buffers.chunk, glm::ivec2(-1, -1));
    EXPECT_EQ(buffers.origin, glm::vec3(-64.0f, 0.0f, -64.0f));
    // Sample (-54, -59) is grid vertex (10, 5) with height 0.5 * -59.
    EXPECT_EQ(buffers.positions[(5 * 65) + 10], glm::vec3(10.0f, -29.5f, 5.0f));
    // Column 63 joins region (0, -1); row 63 has no region below it.
    EXPECT_EQ(buffers.levels[0].surface_index_count, 64u * 63u * 6u);
    check_levels(terrain, buffers, 64.0f * 63.0f);
    check_skirts(buffers, 1.0f);
    EXPECT_FALSE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{-1, 0}, Chunk_build_settings{}, buffers));
}

TEST(Terrain_chunk, level_errors_of_a_known_bump)
{
    Terrain_data terrain{1.0f, 64};
    for (int ry = 0; ry < 2; ++ry) {
        for (int rx = 0; rx < 2; ++rx) {
            terrain.add_region(glm::ivec2{rx, ry});
        }
    }
    // A bump of 1 m at sample (2, 2): a vertex of level 1, inside a cell of levels 2 to 4.
    terrain.find_region(glm::ivec2{0, 0})->set_height(2, 2, 1.0f);
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    const float step = 1.0e-3f;
    EXPECT_EQ  (buffers.levels[0].error, 0.0f);
    EXPECT_EQ  (buffers.levels[1].error, 0.5f);
    EXPECT_EQ  (buffers.levels[2].error, 1.0f);
    EXPECT_NEAR(buffers.levels[3].error, 1.0f + step,          1.0e-6f);
    EXPECT_NEAR(buffers.levels[4].error, 1.0f + (2.0f * step), 1.0e-6f);
    EXPECT_NEAR(buffers.skirt_depth, (2.0f * (1.0f + (2.0f * step))) + 1.0f, 1.0e-6f);
    EXPECT_EQ(buffers.surface_min_height, 0.0f);
    EXPECT_EQ(buffers.surface_max_height, 1.0f);
}

TEST(Terrain_chunk, error_floor_increases_at_large_errors)
{
    // At 1e6 m the floor step of 1 mm is below one float step: the floor takes the next float.
    Terrain_data terrain{1.0f, 64};
    for (int ry = 0; ry < 2; ++ry) {
        for (int rx = 0; rx < 2; ++rx) {
            terrain.add_region(glm::ivec2{rx, ry});
        }
    }
    terrain.find_region(glm::ivec2{0, 0})->set_height(1, 1, 1.0e6f);
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    for (std::size_t k = 2; k < chunk_level_count; ++k) {
        EXPECT_GT(buffers.levels[k].error, buffers.levels[k - 1].error);
    }
}

TEST(Terrain_chunk, normals_and_colors_read_across_the_chunk_border)
{
    Terrain_data terrain{1.0f, 128};
    terrain.add_region(glm::ivec2{0, 0});
    // A step at sample 65 changes the normal of sample 64, which chunk 0 and chunk 1 both hold.
    terrain.find_region(glm::ivec2{0, 0})->set_height(65, 10, 2.0f);
    Chunk_mesh_buffers left;
    Chunk_mesh_buffers right;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, left));
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{1, 0}, Chunk_build_settings{}, right));
    const glm::vec3 left_normal  = left .normals[(10 * 65) + 64];
    const glm::vec3 right_normal = right.normals[(10 * 65) + 0];
    EXPECT_EQ(left_normal, right_normal);
    EXPECT_EQ(left_normal, terrain.get_sample_normal(glm::ivec2{64, 10}));
    EXPECT_LT(left_normal.x, 0.0f);
    EXPECT_EQ(left.colors[(10 * 65) + 64], right.colors[(10 * 65) + 0]);
}

TEST(Terrain_chunk, color_ramp)
{
    const glm::vec4 flat  = erhe::terrain::get_terrain_color(glm::vec3{0.0f, 1.0f, 0.0f}, 0.0f, 120.0f);
    const glm::vec4 steep = erhe::terrain::get_terrain_color(glm::normalize(glm::vec3{1.0f, 1.0f, 0.0f}), 0.0f, 120.0f);
    const glm::vec4 snow  = erhe::terrain::get_terrain_color(glm::vec3{0.0f, 1.0f, 0.0f}, 130.0f, 120.0f);
    EXPECT_GT(flat.g, flat.r);  // grass
    EXPECT_NEAR(steep.r, 0.40f, 1.0e-6f); // rock at 45 degrees
    EXPECT_GT(snow.r, 0.85f);
    EXPECT_EQ(flat.a, 1.0f);
}

TEST(Terrain_chunk, dirty_chunk_rule_at_chunk_corners)
{
    // Sample (64, 64) is the corner shared by four chunks; its neighbours reach no further chunk.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{64, 64}, glm::ivec2{64, 64})),
        Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{1, 1})
    );
    // Sample (63, 63): its neighbour (64, 64) is held by chunks 0 and 1.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{63, 63}, glm::ivec2{63, 63})),
        Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{1, 1})
    );
    // Sample (62, 62) and its neighbours lie inside chunk 0.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{62, 62}, glm::ivec2{62, 62})),
        Sample_rectangle::from_inclusive(glm::ivec2{0, 0}, glm::ivec2{0, 0})
    );
    // Sample (65, 1): its neighbour (64, 0) is held by chunks -1 .. 0 along z and 0 .. 1 along x.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{65, 1}, glm::ivec2{65, 1})),
        Sample_rectangle::from_inclusive(glm::ivec2{0, -1}, glm::ivec2{1, 0})
    );
    // Negative coordinates: sample (-64, -64) is the corner of chunks -2 .. -1.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{-64, -64}, glm::ivec2{-64, -64})),
        Sample_rectangle::from_inclusive(glm::ivec2{-2, -2}, glm::ivec2{-1, -1})
    );
    // A rectangle wider than one sample: x 2 .. 129 reaches chunks 0 .. 2 (sample 129's neighbour 130 is in chunk 2),
    // z 66 .. 70 lies in chunk 1 with its neighbours.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{2, 66}, glm::ivec2{129, 70})),
        Sample_rectangle::from_inclusive(glm::ivec2{0, 1}, glm::ivec2{2, 1})
    );
    // x 1 .. 127: sample 1's neighbour 0 is in chunk -1, sample 127's neighbour 128 is in chunks 1 and 2.
    EXPECT_EQ(
        erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle::from_inclusive(glm::ivec2{1, 1}, glm::ivec2{127, 62})),
        Sample_rectangle::from_inclusive(glm::ivec2{-1, -1}, glm::ivec2{2, 0})
    );
    EXPECT_TRUE(erhe::terrain::get_dirty_chunk_rectangle(Sample_rectangle{}).is_empty());
}

TEST(Terrain_chunk, chunk_existence_follows_regions)
{
    Terrain_data terrain{1.0f, 128};
    terrain.add_region(glm::ivec2{-1, 0});
    EXPECT_EQ(erhe::terrain::get_region_chunk_rectangle(terrain, glm::ivec2{-1, 0}), (Sample_rectangle{.min = {-2, 0}, .max = {0, 2}}));
    EXPECT_TRUE (erhe::terrain::chunk_has_quads(terrain, glm::ivec2{-2, 0}));
    EXPECT_TRUE (erhe::terrain::chunk_has_quads(terrain, glm::ivec2{-1, 1}));
    EXPECT_FALSE(erhe::terrain::chunk_has_quads(terrain, glm::ivec2{ 0, 0}));
    EXPECT_FALSE(erhe::terrain::chunk_has_quads(terrain, glm::ivec2{-1, 2}));
    EXPECT_EQ(erhe::terrain::get_chunk_of_quad(glm::ivec2{-1, 127}), glm::ivec2(-1, 1));
}

TEST(Terrain_chunk, surface_indices_end_where_the_skirt_begins)
{
    // The collision bodies take each level's first surface_index_count indices: no skirt triangle is among them.
    Terrain_data terrain{1.0f, 64};
    fill_noise(terrain, glm::ivec2{0, 0});
    Chunk_mesh_buffers buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
    for (std::size_t k = 0; k < chunk_level_count; ++k) {
        const Chunk_level& level = buffers.levels[k];
        EXPECT_EQ(level.surface_index_count % 3, 0u);
        ASSERT_GT(level.skirt_index_count, 0u);
        for (std::size_t i = 0; i < level.surface_index_count; ++i) {
            EXPECT_LT(level.indices[i], chunk_grid_vertex_count);
        }
        for (std::size_t t = level.surface_index_count; t < level.indices.size(); t += 3) {
            const bool uses_skirt_vertex =
                (level.indices[t + 0] >= chunk_grid_vertex_count) ||
                (level.indices[t + 1] >= chunk_grid_vertex_count) ||
                (level.indices[t + 2] >= chunk_grid_vertex_count);
            EXPECT_TRUE(uses_skirt_vertex) << "level " << k << " triangle " << (t / 3);
        }
    }
}

// Chunk (0, 0) of 64 sample regions arranged to give `shape`: each flag is set by one neighbour region alone.
auto make_terrain_of_shape(const erhe::terrain::Chunk_shape& shape) -> Terrain_data
{
    Terrain_data terrain{1.0f, 64};
    fill_plane(terrain, glm::ivec2{0, 0}, 0.1f, 0.05f);
    const bool x_full = (shape.x_end == 64);
    const bool z_full = (shape.z_end == 64);
    if (x_full) {
        fill_plane(terrain, glm::ivec2{1, 0}, 0.1f, 0.05f);
    }
    if (z_full) {
        fill_plane(terrain, glm::ivec2{0, 1}, 0.1f, 0.05f);
    }
    if (x_full && z_full && !shape.corner_missing) {
        fill_plane(terrain, glm::ivec2{1, 1}, 0.1f, 0.05f);
    }
    // The low z neighbour without region (1, -1) lacks column 63; likewise the low x neighbour without (-1, 1).
    if (shape.split_low_z) {
        fill_plane(terrain, glm::ivec2{0, -1}, 0.1f, 0.05f);
    }
    if (shape.split_low_x) {
        fill_plane(terrain, glm::ivec2{-1, 0}, 0.1f, 0.05f);
    }
    return terrain;
}

class Edge_use
{
public:
    std::uint32_t from;
    std::uint32_t to;
    std::uint32_t third;
};

TEST(Terrain_chunk, edge_lists_hold_each_surface_edge_once)
{
    using erhe::terrain::Chunk_edge;
    using erhe::terrain::Chunk_edge_list;
    using erhe::terrain::Chunk_edge_range;
    using erhe::terrain::Chunk_shape;
    using erhe::terrain::chunk_edge_no_vertex;

    // Reachable: x_end and z_end each 63 or 64; a missing corner needs both at 64; split_low_z needs x_end 64
    // (the split vertex is at a = 63 of a border reaching 64) and split_low_x needs z_end 64. That is 13 shapes.
    std::vector<Chunk_shape> shapes;
    for (int x_end = 63; x_end <= 64; ++x_end) {
        for (int z_end = 63; z_end <= 64; ++z_end) {
            for (int flags = 0; flags < 8; ++flags) {
                const Chunk_shape shape{
                    .x_end          = x_end,
                    .z_end          = z_end,
                    .corner_missing = ((flags & 1) != 0),
                    .split_low_z    = ((flags & 2) != 0),
                    .split_low_x    = ((flags & 4) != 0)
                };
                if (erhe::terrain::is_valid_chunk_shape(shape)) {
                    shapes.push_back(shape);
                }
            }
        }
    }
    ASSERT_EQ(shapes.size(), 13u);

    Chunk_mesh_buffers buffers;
    Chunk_edge_list    edge_list;
    for (const Chunk_shape& shape : shapes) {
        const Terrain_data terrain = make_terrain_of_shape(shape);
        ASSERT_TRUE(erhe::terrain::build_chunk_mesh(terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, buffers));
        ASSERT_EQ(buffers.shape, shape);
        erhe::terrain::make_chunk_edge_list(shape, edge_list);
        ASSERT_EQ(edge_list.shape, shape);
        std::size_t next_first = 0;
        for (std::size_t k = 0; k < chunk_level_count; ++k) {
            const std::string where = "shape " + std::to_string(shape.x_end) + " " + std::to_string(shape.z_end) + " " +
                std::to_string(static_cast<int>(shape.corner_missing)) + std::to_string(static_cast<int>(shape.split_low_z)) +
                std::to_string(static_cast<int>(shape.split_low_x)) + " level " + std::to_string(k);

            // The edges of the built mesh's surface triangles, by unordered vertex pair.
            const Chunk_level& level = buffers.levels[k];
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<Edge_use>> mesh_edges;
            for (std::size_t t = 0; t < level.surface_index_count; t += 3) {
                for (std::size_t c = 0; c < 3; ++c) {
                    const std::uint32_t from  = level.indices[t + c];
                    const std::uint32_t to    = level.indices[t + ((c + 1) % 3)];
                    const std::uint32_t third = level.indices[t + ((c + 2) % 3)];
                    mesh_edges[std::minmax(from, to)].push_back(Edge_use{from, to, third});
                }
            }
            ASSERT_FALSE(mesh_edges.empty()) << where;

            const Chunk_edge_range range = edge_list.levels[k];
            EXPECT_EQ(range.first, next_first) << where;
            next_first = range.first + range.count;
            ASSERT_LE(next_first, edge_list.edges.size()) << where;
            ASSERT_EQ(range.count, mesh_edges.size()) << where;
            if ((k == 0) && (shape == Chunk_shape{})) {
                EXPECT_EQ(range.count, static_cast<std::size_t>((64 * 65 * 2) + (64 * 64))) << where;
            }

            std::map<std::pair<std::uint32_t, std::uint32_t>, int> listed;
            for (std::size_t i = range.first; i < (range.first + range.count); ++i) {
                const Chunk_edge& edge = edge_list.edges[i];
                EXPECT_LT(edge.a,       chunk_grid_vertex_count) << where;
                EXPECT_LT(edge.b,       chunk_grid_vertex_count) << where;
                EXPECT_LT(edge.third_a, chunk_grid_vertex_count) << where;
                EXPECT_TRUE((edge.third_b == chunk_edge_no_vertex) || (edge.third_b < chunk_grid_vertex_count)) << where;
                // Both triangles face up (+Y) with the stated winding.
                const glm::vec3 pa = buffers.positions[edge.a];
                const glm::vec3 pb = buffers.positions[edge.b];
                EXPECT_GT(glm::cross(pb - pa, buffers.positions[edge.third_a] - pa).y, 0.0f) << where;
                if (edge.third_b != chunk_edge_no_vertex) {
                    EXPECT_GT(glm::cross(pa - pb, buffers.positions[edge.third_b] - pb).y, 0.0f) << where;
                }
                const std::pair<std::uint32_t, std::uint32_t> pair = std::minmax(edge.a, edge.b);
                ++listed[pair];
                const std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<Edge_use>>::const_iterator found = mesh_edges.find(pair);
                ASSERT_NE(found, mesh_edges.end()) << where << " edge " << edge.a << " " << edge.b;
                const std::vector<Edge_use>& uses = found->second;
                ASSERT_TRUE((uses.size() == 1u) || (uses.size() == 2u)) << where;
                // Triangle A walks a -> b; triangle B, when present, walks b -> a.
                const bool has_a = std::any_of(uses.begin(), uses.end(), [&](const Edge_use& use) {
                    return (use.from == edge.a) && (use.to == edge.b) && (use.third == edge.third_a);
                });
                EXPECT_TRUE(has_a) << where << " edge " << edge.a << " " << edge.b;
                if (uses.size() == 1u) {
                    EXPECT_EQ(edge.third_b, chunk_edge_no_vertex) << where;
                } else {
                    const bool has_b = std::any_of(uses.begin(), uses.end(), [&](const Edge_use& use) {
                        return (use.from == edge.b) && (use.to == edge.a) && (use.third == edge.third_b);
                    });
                    EXPECT_TRUE(has_b) << where << " edge " << edge.a << " " << edge.b;
                }
            }
            ASSERT_EQ(listed.size(), mesh_edges.size()) << where;
            for (const std::pair<const std::pair<std::uint32_t, std::uint32_t>, int>& entry : listed) {
                EXPECT_EQ(entry.second, 1) << where;
            }
        }
        EXPECT_EQ(next_first, edge_list.edges.size());
    }
}

}
