#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_curvature.hpp"
#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"
#include "erhe_terrain/terrain_texture_map.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

using erhe::terrain::Chunk_build_settings;
using erhe::terrain::Chunk_mesh_buffers;
using erhe::terrain::Fill_kind;
using erhe::terrain::Region;
using erhe::terrain::Region_displacements;
using erhe::terrain::Region_fill;
using erhe::terrain::Resample_direction;
using erhe::terrain::Sample_rectangle;
using erhe::terrain::Terrain_data;
using erhe::terrain::Texture_displacements;
using erhe::terrain::Texture_map_freshness;
using erhe::terrain::Texture_map_record;

constexpr int c_region_size = 64;

// Regions (0, 0), (1, 0) and (0, 1) of noise: an L, so the bounding rectangle has an unallocated region.
[[nodiscard]] auto make_l_terrain() -> std::unique_ptr<Terrain_data>
{
    std::unique_ptr<Terrain_data> terrain = std::make_unique<Terrain_data>(1.0f, c_region_size);
    const Region_fill fill{
        .kind   = Fill_kind::noise,
        .height = 10.0f,
        .noise  = {.amplitude = 8.0f, .feature_size = 20.0f, .octave_count = 3, .seed = 5}
    };
    for (const glm::ivec2 region : {glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}}) {
        static_cast<void>(terrain->add_region(region));
        erhe::terrain::fill_region(*terrain, region, fill);
    }
    return terrain;
}

// A smooth field in sample spacings over the bounding rectangle, distinct at every sample.
[[nodiscard]] auto make_grid_field(const Terrain_data& terrain) -> std::vector<glm::dvec2>
{
    const Sample_rectangle  bounds = terrain.get_allocated_bounds();
    std::vector<glm::dvec2> field;
    for (int j = bounds.min.y; j < bounds.max.y; ++j) {
        for (int i = bounds.min.x; i < bounds.max.x; ++i) {
            field.push_back(glm::dvec2{3.0 * std::sin(0.1 * i + 0.05 * j), 2.0 * std::cos(0.07 * j) + (0.001 * i)});
        }
    }
    return field;
}

[[nodiscard]] auto make_record() -> Texture_map_record
{
    return Texture_map_record{
        .freshness   = Texture_map_freshness::current,
        .method      = erhe::terrain::Texture_map_method::isotropic,
        .max_abs_log = 0.25,
        .rms_log     = 0.0625,
        .anisotropy  = erhe::terrain::Texture_map_anisotropy{.max_log = 0.5, .rms_log = 0.125, .flat_max_log = 0.375, .flat_rms_log = 0.0625},
        .planar      = erhe::terrain::Texture_map_figures{
            .max_abs_log = 0.75,
            .rms_log     = 0.25,
            .anisotropy  = {.max_log = 1.0, .rms_log = 0.5, .flat_max_log = 0.875, .flat_rms_log = 0.4375}
        }
    };
}

void apply_field(Terrain_data& terrain)
{
    Texture_displacements displacements = erhe::terrain::make_texture_displacements(terrain, make_grid_field(terrain), make_record());
    terrain.swap_texture_displacements(displacements);
}

// Zero where no region is allocated, as the chunk build reads it.
[[nodiscard]] auto displacement_at(const Terrain_data& terrain, const glm::ivec2 sample) -> glm::vec2
{
    const glm::vec2* const displacement = terrain.find_texture_displacement(sample);
    return (displacement != nullptr) ? *displacement : glm::vec2{0.0f, 0.0f};
}

[[nodiscard]] auto grid_uv(const Chunk_mesh_buffers& buffers, const int a, const int b) -> glm::vec2
{
    return buffers.texcoords[static_cast<std::size_t>((b * erhe::terrain::chunk_vertex_side) + a)];
}

TEST(Terrain_texture_map, record_of_a_measured_map)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    erhe::terrain::Height_grid grid;
    erhe::terrain::make_height_grid(*terrain, grid);
    // The density of the height grid snapshot is that of the terrain, bit for bit.
    erhe::terrain::Terrain_density density;
    erhe::terrain::make_terrain_density(grid, density);
    erhe::terrain::Terrain_density terrain_density;
    erhe::terrain::make_terrain_density(*terrain, terrain_density);
    EXPECT_EQ(density.densities, terrain_density.densities);
    EXPECT_EQ(density.cells_x, grid.cells_x);
    EXPECT_EQ(density.cells_z, grid.cells_z);
    const erhe::terrain::Transport_result transport = erhe::terrain::solve_area_transport(
        density.densities, density.cells_x, density.cells_z, erhe::terrain::Transport_parameters{}
    );
    ASSERT_FALSE(transport.cancelled);
    erhe::terrain::Curvature_field curvature;
    erhe::terrain::compute_curvature(grid, erhe::terrain::Curvature_parameters{}, curvature);
    const erhe::terrain::Texture_map_quality quality = erhe::terrain::measure_texture_map(grid, curvature.flatness, transport.displacements);
    const std::vector<glm::dvec2> zero(transport.displacements.size(), glm::dvec2{0.0, 0.0});
    const erhe::terrain::Texture_map_quality planar = erhe::terrain::measure_texture_map(grid, curvature.flatness, zero);
    const Texture_map_record record = erhe::terrain::make_texture_map_record(erhe::terrain::Texture_map_method::area_transport, quality, planar);
    EXPECT_EQ(record.freshness, Texture_map_freshness::current);
    EXPECT_EQ(record.method, erhe::terrain::Texture_map_method::area_transport);
    EXPECT_EQ(record.max_abs_log, quality.max_abs_log_area);
    EXPECT_EQ(record.rms_log, quality.rms_log_area);
    ASSERT_TRUE(record.anisotropy.has_value());
    ASSERT_TRUE(record.planar.has_value());
    EXPECT_EQ(record.anisotropy->max_log, quality.max_log_anisotropy);
    EXPECT_EQ(record.anisotropy->flat_rms_log, quality.flat_rms_log_anisotropy);
    EXPECT_EQ(record.planar->max_abs_log, planar.max_abs_log_area);
    EXPECT_EQ(record.planar->anisotropy.flat_max_log, planar.flat_max_log_anisotropy);
    // Both maps are measured against the true shapes: the transport map lowers the area error of the planar one.
    EXPECT_TRUE(std::isfinite(record.max_abs_log) && std::isfinite(record.anisotropy->max_log));
    EXPECT_LT(record.rms_log, record.planar->rms_log);
    EXPECT_EQ(quality.folded_triangle_count, 0);
}

TEST(Terrain_texture_map, method_identifiers)
{
    for (const erhe::terrain::Texture_map_method method : {erhe::terrain::Texture_map_method::area_transport, erhe::terrain::Texture_map_method::isotropic}) {
        EXPECT_EQ(erhe::terrain::parse_texture_map_method(erhe::terrain::c_str(method)), method);
    }
    EXPECT_FALSE(erhe::terrain::parse_texture_map_method("planar").has_value());
}

} // anonymous namespace

TEST(Terrain_texture_map, written_in_region_units_and_cleared)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    EXPECT_FALSE(terrain->has_texture_displacements());
    const erhe::hash::Content_hash planar_hash = terrain->hash_texture_displacements();
    const std::vector<glm::dvec2> field = make_grid_field(*terrain);
    const Sample_rectangle        bounds = terrain->get_allocated_bounds();
    apply_field(*terrain);
    ASSERT_TRUE(terrain->has_texture_displacements());
    EXPECT_EQ(terrain->get_texture_map_record().value(), make_record());
    for (const glm::ivec2 sample : {glm::ivec2{0, 0}, glm::ivec2{63, 5}, glm::ivec2{64, 5}, glm::ivec2{127, 63}, glm::ivec2{10, 127}}) {
        const std::size_t index = (static_cast<std::size_t>(sample.y - bounds.min.y) * static_cast<std::size_t>(bounds.width())) + static_cast<std::size_t>(sample.x - bounds.min.x);
        const glm::vec2 expected{field[index] * (1.0 / c_region_size)};
        const glm::vec2* const stored = terrain->find_texture_displacement(sample);
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(*stored, expected) << sample.x << ", " << sample.y;
    }
    EXPECT_EQ(terrain->find_texture_displacement(glm::ivec2{100, 100}), nullptr); // region (1, 1) is not allocated
    const erhe::hash::Content_hash displaced_hash = terrain->hash_texture_displacements();
    EXPECT_NE(displaced_hash, planar_hash);

    // Clearing hands the displacements out; swapping them back restores them bit for bit.
    Texture_displacements taken{};
    terrain->swap_texture_displacements(taken);
    EXPECT_FALSE(terrain->has_texture_displacements());
    EXPECT_FALSE(terrain->find_region(glm::ivec2{0, 0})->has_texture_displacements());
    EXPECT_EQ(terrain->hash_texture_displacements(), planar_hash);
    ASSERT_TRUE(taken.record.has_value());
    EXPECT_EQ(taken.regions.size(), 3u);
    terrain->swap_texture_displacements(taken);
    EXPECT_EQ(terrain->hash_texture_displacements(), displaced_hash);
    EXPECT_FALSE(taken.record.has_value());
    EXPECT_TRUE(taken.regions.empty());

    terrain->set_texture_map_freshness(Texture_map_freshness::out_of_date);
    EXPECT_EQ(terrain->get_texture_map_record()->freshness, Texture_map_freshness::out_of_date);
}

TEST(Terrain_texture_map, a_new_region_gets_zero_displacements)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    apply_field(*terrain);
    Region& region = terrain->add_region(glm::ivec2{1, 1});
    ASSERT_TRUE(region.has_texture_displacements());
    for (const glm::vec2 displacement : std::as_const(region).get_texture_displacements()) {
        ASSERT_EQ(displacement, (glm::vec2{0.0f, 0.0f}));
    }
    // A region taken out keeps its displacements and goes back in.
    std::unique_ptr<Region> removed = terrain->remove_region(glm::ivec2{1, 0});
    ASSERT_TRUE(removed->has_texture_displacements());
    const glm::vec2 kept = removed->get_texture_displacement(3, 4);
    static_cast<void>(terrain->insert_region(glm::ivec2{1, 0}, std::move(removed)));
    EXPECT_EQ(*terrain->find_texture_displacement(glm::ivec2{67, 4}), kept);
}

TEST(Terrain_texture_map, chunk_texcoords_add_the_displacement)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    Chunk_mesh_buffers planar_buffers;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, planar_buffers));
    const std::vector<glm::vec2> planar = planar_buffers.texcoords;
    const std::vector<glm::vec3> positions = planar_buffers.positions;

    apply_field(*terrain);
    Chunk_mesh_buffers low;
    Chunk_mesh_buffers high;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, low));
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*terrain, glm::ivec2{1, 0}, Chunk_build_settings{}, high));
    EXPECT_EQ(low.positions, positions);
    for (int b = 0; b < erhe::terrain::chunk_vertex_side; ++b) {
        for (int a = 0; a < erhe::terrain::chunk_vertex_side; ++a) {
            const glm::vec2 displacement = displacement_at(*terrain, glm::ivec2{a, b});
            const glm::vec2 expected     = planar[static_cast<std::size_t>((b * erhe::terrain::chunk_vertex_side) + a)] + displacement;
            ASSERT_EQ(grid_uv(low, a, b), expected) << a << ", " << b;
        }
        // Column 64 of chunk 0 is column 0 of chunk 1: the same coordinate on both sides of the region border.
        const glm::vec2 border = grid_uv(low, 64, b);
        const glm::vec2 inner  = grid_uv(high, 0, b);
        const glm::vec2 displacement = displacement_at(*terrain, glm::ivec2{64, b});
        EXPECT_EQ(border.x, 1.0f + displacement.x);
        EXPECT_EQ(border, inner);
    }
    // Column 64 of chunk 1 lies in unallocated region (2, 0): placeholder vertices keep the planar UV.
    EXPECT_EQ(grid_uv(high, 64, 10), (glm::vec2{2.0f, 10.0f / c_region_size}));
    // A skirt vertex has its edge vertex's UV.
    for (std::size_t skirt = erhe::terrain::chunk_grid_vertex_count; skirt < erhe::terrain::chunk_vertex_count; ++skirt) {
        const glm::vec3  above = low.positions[skirt] + glm::vec3{0.0f, low.skirt_depth, 0.0f};
        const glm::ivec2 g{static_cast<int>(std::lround(above.x)), static_cast<int>(std::lround(above.z))};
        ASSERT_EQ(low.texcoords[skirt], grid_uv(low, g.x, g.y)) << "skirt vertex " << skirt;
    }
}

TEST(Terrain_texture_map, zero_displacements_draw_as_planar)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    Chunk_mesh_buffers planar;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, planar));
    const std::vector<glm::dvec2> zero(make_grid_field(*terrain).size(), glm::dvec2{0.0, 0.0});
    Texture_displacements displacements = erhe::terrain::make_texture_displacements(*terrain, zero, make_record());
    terrain->swap_texture_displacements(displacements);
    Chunk_mesh_buffers displaced;
    ASSERT_TRUE(erhe::terrain::build_chunk_mesh(*terrain, glm::ivec2{0, 0}, Chunk_build_settings{}, displaced));
    EXPECT_EQ(displaced.texcoords, planar.texcoords);
}

TEST(Terrain_texture_map, solver_result_keeps_the_corners)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    erhe::terrain::Terrain_density density;
    erhe::terrain::make_terrain_density(*terrain, density);
    const erhe::terrain::Transport_result result = erhe::terrain::solve_area_transport(
        density.densities, density.cells_x, density.cells_z, erhe::terrain::Transport_parameters{}
    );
    ASSERT_FALSE(result.cancelled);
    Texture_displacements displacements = erhe::terrain::make_texture_displacements(
        *terrain,
        result.displacements,
        Texture_map_record{
            .freshness   = Texture_map_freshness::current,
            .method      = erhe::terrain::Texture_map_method::area_transport,
            .max_abs_log = result.error.max_abs_log,
            .rms_log     = result.error.rms_log,
            .anisotropy  = {},
            .planar      = {}
        }
    );
    EXPECT_EQ(displacements.record->method, erhe::terrain::Texture_map_method::area_transport);
    EXPECT_FALSE(displacements.record->anisotropy.has_value());
    terrain->swap_texture_displacements(displacements);
    // The map keeps the corners of the bounding rectangle and slides the sides along themselves.
    EXPECT_EQ(*terrain->find_texture_displacement(glm::ivec2{0, 0}), (glm::vec2{0.0f, 0.0f}));
    EXPECT_EQ(*terrain->find_texture_displacement(glm::ivec2{127, 0}), (glm::vec2{0.0f, 0.0f}));
    EXPECT_EQ(*terrain->find_texture_displacement(glm::ivec2{0, 127}), (glm::vec2{0.0f, 0.0f}));
    EXPECT_EQ(terrain->find_texture_displacement(glm::ivec2{40, 0})->y, 0.0f);
    EXPECT_EQ(terrain->find_texture_displacement(glm::ivec2{0, 40})->x, 0.0f);
    EXPECT_LT(result.error.max_abs_log, result.planar_error.max_abs_log);
}

TEST(Terrain_texture_map, resample_carries_the_displacements)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    apply_field(*terrain);
    const std::unique_ptr<Terrain_data> upsampled = erhe::terrain::make_resampled_terrain(*terrain, Resample_direction::upsample);
    ASSERT_TRUE(upsampled->has_texture_displacements());
    const Texture_map_record& record = upsampled->get_texture_map_record().value();
    EXPECT_EQ(record.freshness, Texture_map_freshness::out_of_date);
    Texture_map_record current = record;
    current.freshness = Texture_map_freshness::current;
    EXPECT_EQ(current, make_record()); // the method and the figures carried
    // The mean rule of the heights per component, in region units (which a resample keeps).
    const glm::vec2 d00 = *terrain->find_texture_displacement(glm::ivec2{10, 20});
    const glm::vec2 d10 = *terrain->find_texture_displacement(glm::ivec2{11, 20});
    const glm::vec2 d11 = *terrain->find_texture_displacement(glm::ivec2{11, 21});
    EXPECT_EQ(*upsampled->find_texture_displacement(glm::ivec2{20, 40}), d00);
    EXPECT_EQ(*upsampled->find_texture_displacement(glm::ivec2{21, 40}), (glm::vec2{(d00.x + d10.x) * 0.5f, (d00.y + d10.y) * 0.5f}));
    EXPECT_EQ(*upsampled->find_texture_displacement(glm::ivec2{21, 41}), (glm::vec2{(d00.x + d11.x) * 0.5f, (d00.y + d11.y) * 0.5f}));
    // Beside unallocated region (1, 1) a new sample without a partner takes the old one.
    const glm::vec2 edge = *terrain->find_texture_displacement(glm::ivec2{127, 63});
    EXPECT_EQ(*upsampled->find_texture_displacement(glm::ivec2{255, 127}), edge);

    const std::unique_ptr<Terrain_data> back = erhe::terrain::make_resampled_terrain(*upsampled, Resample_direction::downsample);
    EXPECT_EQ(back->hash_texture_displacements(), terrain->hash_texture_displacements());
    EXPECT_EQ(back->hash_heights(), terrain->hash_heights());

    // Every second sample: of the upsample's odd samples none remains.
    EXPECT_EQ(*back->find_texture_displacement(glm::ivec2{5, 7}), *upsampled->find_texture_displacement(glm::ivec2{10, 14}));

    // A terrain without displacements resamples into one without.
    const std::unique_ptr<Terrain_data> plain = make_l_terrain();
    EXPECT_FALSE(erhe::terrain::make_resampled_terrain(*plain, Resample_direction::upsample)->has_texture_displacements());
}

TEST(Terrain_texture_map, displacement_byte_form)
{
    std::unique_ptr<Terrain_data> terrain = make_l_terrain();
    apply_field(*terrain);
    const Region& region = *terrain->find_region(glm::ivec2{1, 0});
    std::vector<std::byte> bytes;
    erhe::terrain::write_displacement_bytes(region, bytes);
    ASSERT_EQ(bytes.size(), erhe::terrain::get_displacement_byte_size(c_region_size));
    Region copy{c_region_size, Region_displacements::present};
    ASSERT_EQ(erhe::terrain::read_displacement_bytes(bytes, c_region_size, copy), erhe::terrain::Displacement_read_result::ok);
    for (std::size_t i = 0; i < copy.get_texture_displacements().size(); ++i) {
        ASSERT_EQ(std::as_const(copy).get_texture_displacements()[i], region.get_texture_displacements()[i]);
    }

    using erhe::terrain::Displacement_read_result;
    Region target{c_region_size, Region_displacements::present};
    std::vector<std::byte> bad = bytes;
    bad.pop_back();
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bad, c_region_size, target), Displacement_read_result::truncated);
    bad = bytes;
    bad.push_back(std::byte{0});
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bad, c_region_size, target), Displacement_read_result::trailing_bytes);
    bad = bytes;
    bad[0] = std::byte{0};
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bad, c_region_size, target), Displacement_read_result::bad_magic);
    bad = bytes;
    bad[4] = std::byte{2};
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bad, c_region_size, target), Displacement_read_result::unsupported_version);
    Region larger{2 * c_region_size, Region_displacements::present};
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bytes, 2 * c_region_size, larger), Displacement_read_result::size_mismatch);
    bad = bytes;
    const std::uint32_t nan_bits = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN());
    for (std::size_t b = 0; b < 4; ++b) {
        bad[erhe::terrain::displacement_bytes_header_size + 100 + b] = static_cast<std::byte>((nan_bits >> (8 * b)) & 0xffu);
    }
    EXPECT_EQ(erhe::terrain::read_displacement_bytes(bad, c_region_size, target), Displacement_read_result::non_finite_displacement);
    for (const glm::vec2 displacement : std::as_const(target).get_texture_displacements()) {
        ASSERT_EQ(displacement, (glm::vec2{0.0f, 0.0f})); // nothing written by a rejected payload
    }
}
