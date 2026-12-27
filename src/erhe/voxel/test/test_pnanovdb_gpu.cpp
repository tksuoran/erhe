// erhe_pnanovdb.glsl against Grid::sample (doc/erhe/voxel.md "NanoVDB").

#include "nanovdb_test_points.hpp"
#include "voxel_gpu_test_setup.hpp"

#include "gpu_test_fixture.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_log/log.hpp"
#include "erhe_voxel/voxel.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::voxel::test {

namespace {

using erhe::graphics::test::Compute_program;

constexpr uint32_t c_group_size    = 64;
constexpr int      c_buffer_binding = 2;

constexpr const char* c_main_source = R"glsl(
#include "erhe_pnanovdb.glsl"

layout(local_size_x = GROUP_SIZE) in;
void main()
{
    uint index = gl_GlobalInvocationID.x;
    if (index < Pnanovdb_test.point_count) {
        Output.values[index] = erhe_pnanovdb_sample(
            Pnanovdb_test.grid_byte_offset,
            Input.positions[index].xyz * Pnanovdb_test.inverse_voxel_size
        );
    }
}
)glsl";

auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> logger = []() {
        std::shared_ptr<spdlog::logger> result = erhe::log::make_logger("erhe.voxel.gpu_test");
        result->set_level(spdlog::level::info);
        return result;
    }();
    return *logger;
}

class Value_type_case
{
public:
    Nanovdb_value_type value_type;
    double             quantization_voxels; // the CPU bound of Nanovdb.sample_matches_grid
    const char*        name;
};

class Test_grid
{
public:
    const char*            name;
    const Grid*            grid;
    std::vector<glm::vec3> points;
    std::size_t            word_offset{0};
};

} // anonymous namespace

class Pnanovdb : public erhe::graphics::test::Gpu_test, public ::testing::WithParamInterface<Nanovdb_value_type>
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        initialize_voxel_gpu_test_once();
    }
};

// D17 of doc/plans/geometry_graph/nanovdb_preview.md, first bullet: a sphere and a voxelized
// box of different voxel sizes in one buffer, sampled at the Nanovdb.* point set.
TEST_P(Pnanovdb, sample_matches_grid)
{
    const Grid sphere = Grid::make_sphere(Grid_create_info{.voxel_size = 0.05f}, glm::vec3{0.1f, -0.2f, 0.05f}, 0.5f);
    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 1.0f, 0.6f, 0.4f);
    const Grid box = Grid::from_geometry(Grid_create_info{.voxel_size = 0.03f}, box_geometry);
    ASSERT_FALSE(sphere.is_empty());
    ASSERT_FALSE(box.is_empty());

    std::vector<Test_grid> grids{
        Test_grid{.name = "sphere", .grid = &sphere, .points = make_nanovdb_test_points(sphere)},
        Test_grid{.name = "box",    .grid = &box,    .points = make_nanovdb_test_points(box)}
    };
    std::size_t max_point_count = 0;
    for (const Test_grid& grid : grids) {
        max_point_count = std::max(max_point_count, grid.points.size());
    }

    erhe::graphics::Shader_resource parameter_block{
        device(),
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "Pnanovdb_test",
            .binding_point = 0,
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    };
    parameter_block.add_int  ("grid_byte_offset");
    parameter_block.add_float("inverse_voxel_size");
    parameter_block.add_uint ("point_count");
    parameter_block.add_uint ("padding");
    erhe::graphics::Shader_resource input_block{
        device(),
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "Input",
            .binding_point = 1,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    };
    input_block.add_vec4("positions", erhe::graphics::Shader_resource::unsized_array);
    erhe::graphics::Shader_resource grid_block{
        device(),
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "sdf_buffer",
            .binding_point = c_buffer_binding,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    };
    grid_block.add_uint("words", erhe::graphics::Shader_resource::unsized_array);
    erhe::graphics::Shader_resource output_block{
        device(),
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "Output",
            .binding_point = 3,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .writeonly     = true
        }
    };
    output_block.add_float("values", erhe::graphics::Shader_resource::unsized_array);

    const erhe::graphics::Bind_group_layout layout{
        device(),
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 0u,
                    .type          = erhe::graphics::Binding_type::uniform_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                },
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 1u,
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                },
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = static_cast<uint32_t>(c_buffer_binding),
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                },
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 3u,
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                }
            },
            .debug_label       = erhe::utility::Debug_label{"pnanovdb test layout"},
            .uses_texture_heap = false
        }
    };

    const std::size_t parameter_bytes = 4 * sizeof(uint32_t);
    const std::size_t position_bytes  = max_point_count * sizeof(glm::vec4);
    const std::size_t output_bytes    = max_point_count * sizeof(float);
    const std::shared_ptr<erhe::graphics::Buffer> parameter_buffer =
        make_host_buffer(parameter_bytes, erhe::graphics::Buffer_usage::uniform, "pnanovdb parameters");
    const std::shared_ptr<erhe::graphics::Buffer> position_buffer =
        make_host_buffer(position_bytes, erhe::graphics::Buffer_usage::storage, "pnanovdb positions");
    const std::shared_ptr<erhe::graphics::Buffer> output_buffer = make_readback_buffer(output_bytes, "pnanovdb output");

    const Value_type_case cases[] = {
        {Nanovdb_value_type::float32, 0.0,  "float32"},
        {Nanovdb_value_type::half16,  0.01, "half16" },
        {Nanovdb_value_type::fp8,     0.03, "fp8"    },
        {Nanovdb_value_type::fp16,    1e-3, "fp16"   }
    };
    for (const Value_type_case& value_case : cases) {
        if (value_case.value_type != GetParam()) {
            continue;
        }
        SCOPED_TRACE(value_case.name);

        // 8 words ahead of the first grid, so neither grid starts at byte 0.
        std::vector<uint32_t> words(8, 0u);
        for (Test_grid& grid : grids) {
            const std::vector<uint32_t> grid_words = grid.grid->to_nanovdb(value_case.value_type);
            ASSERT_EQ(grid_words.size() % 8, 0u);
            grid.word_offset = words.size();
            words.insert(words.end(), grid_words.begin(), grid_words.end());
        }
        const std::size_t grid_bytes = words.size() * sizeof(uint32_t);
        const std::shared_ptr<erhe::graphics::Buffer> grid_buffer =
            make_host_buffer(grid_bytes, erhe::graphics::Buffer_usage::storage, "pnanovdb grids");
        {
            const std::span<std::byte> mapped = grid_buffer->map_bytes(0, grid_bytes);
            std::memcpy(mapped.data(), words.data(), grid_bytes);
            grid_buffer->unmap();
        }

        erhe::graphics::Shader_stages_create_info shader_create_info{
            .name                = "pnanovdb_sample",
            .defines             = {
                { "GROUP_SIZE",               std::to_string(c_group_size) + "u" },
                { "ERHE_PNANOVDB_VALUE_TYPE", std::to_string(static_cast<unsigned int>(value_case.value_type)) }
            },
            .interface_blocks    = { &parameter_block, &input_block, &grid_block, &output_block },
            .shaders             = { { erhe::graphics::Shader_type::compute_shader, std::string_view{c_main_source} } },
            .extra_include_paths = { std::filesystem::path{"res"} / "shaders" },
            .bind_group_layout   = &layout
        };
        {
            // D12: final_source() resolves the includes of a string source as of a file.
            std::vector<erhe::graphics::Shader_dependency> dependencies;
            const std::string final_source = shader_create_info.final_source(device(), shader_create_info.shaders.front(), &dependencies);
            EXPECT_NE(final_source.find("float erhe_pnanovdb_sample("), std::string::npos);
            EXPECT_NE(final_source.find("void pnanovdb_readaccessor_init("), std::string::npos);
            EXPECT_EQ(dependencies.size(), 2u);
        }
        erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(device(), shader_create_info);
        ASSERT_TRUE(prototype.is_valid());
        Compute_program compute{};
        compute.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(device(), std::move(prototype));
        compute.pipeline = std::make_unique<erhe::graphics::Compute_pipeline>(
            device(),
            erhe::graphics::Compute_pipeline_data{
                .name              = "pnanovdb_sample",
                .shader_stages     = compute.shader_stages.get(),
                .bind_group_layout = &layout
            }
        );
        ASSERT_TRUE(compute.is_valid());

        for (const Test_grid& grid : grids) {
            SCOPED_TRACE(grid.name);
            const std::size_t point_count = grid.points.size();
            const float       voxel_size  = grid.grid->get_voxel_size();
            {
                const int32_t  grid_byte_offset   = static_cast<int32_t>(grid.word_offset * sizeof(uint32_t));
                const float    inverse_voxel_size = 1.0f / voxel_size;
                const uint32_t count              = static_cast<uint32_t>(point_count);
                const uint32_t padding            = 0;
                const std::span<std::byte> mapped = parameter_buffer->map_bytes(0, parameter_bytes);
                std::memcpy(mapped.data() + 0,  &grid_byte_offset,   4);
                std::memcpy(mapped.data() + 4,  &inverse_voxel_size, 4);
                std::memcpy(mapped.data() + 8,  &count,              4);
                std::memcpy(mapped.data() + 12, &padding,            4);
                parameter_buffer->unmap();
            }
            {
                std::vector<glm::vec4> padded(point_count);
                for (std::size_t i = 0; i < point_count; ++i) {
                    padded[i] = glm::vec4{grid.points[i], 0.0f};
                }
                const std::span<std::byte> mapped = position_buffer->map_bytes(0, point_count * sizeof(glm::vec4));
                std::memcpy(mapped.data(), padded.data(), point_count * sizeof(glm::vec4));
                position_buffer->unmap();
            }

            submit_and_wait(
                [&](erhe::graphics::Command_buffer& command_buffer) {
                    erhe::graphics::Compute_command_encoder encoder = device().make_compute_command_encoder(command_buffer);
                    encoder.set_bind_group_layout(&layout);
                    encoder.set_compute_pipeline(*compute.pipeline);
                    encoder.set_buffer(erhe::graphics::Buffer_target::uniform, parameter_buffer.get(), 0, parameter_bytes, 0);
                    encoder.set_buffer(erhe::graphics::Buffer_target::storage, position_buffer.get(),  0, position_bytes,  1);
                    encoder.set_buffer(erhe::graphics::Buffer_target::storage, grid_buffer.get(),      0, grid_bytes,      c_buffer_binding);
                    encoder.set_buffer(erhe::graphics::Buffer_target::storage, output_buffer.get(),    0, output_bytes,    3);
                    encoder.dispatch_compute(static_cast<std::uintptr_t>((point_count + c_group_size - 1) / c_group_size), 1, 1);
                }
            );
            std::vector<float> gpu_values(point_count);
            {
                const std::vector<std::byte> raw = read_buffer(*output_buffer, point_count * sizeof(float));
                ASSERT_EQ(raw.size(), point_count * sizeof(float));
                std::memcpy(gpu_values.data(), raw.data(), point_count * sizeof(float));
            }

            // D17: 1e-3 voxel for float32 (float index transform), plus the type's quantization.
            const double tolerance_voxels = 1e-3 + value_case.quantization_voxels;
            double      max_error_voxels  = 0.0;
            std::size_t mismatches        = 0;
            std::size_t first_bad         = 0;
            for (std::size_t i = 0; i < point_count; ++i) {
                const double expected = static_cast<double>(grid.grid->sample(grid.points[i]));
                const double error    = std::abs(static_cast<double>(gpu_values[i]) - expected) / static_cast<double>(voxel_size);
                if (!(error <= tolerance_voxels)) { // a NaN fails too
                    if (mismatches == 0) {
                        first_bad = i;
                    }
                    ++mismatches;
                }
                if (!std::isnan(error)) {
                    max_error_voxels = std::max(max_error_voxels, error);
                }
            }
            get_log().info(
                "Pnanovdb.sample_matches_grid {} {}: {} words at word {}, {} points, max |gpu - Grid::sample| {:.3g} voxel",
                value_case.name, grid.name, words.size(), grid.word_offset, point_count, max_error_voxels
            );
            const glm::vec3 p = grid.points[first_bad];
            EXPECT_EQ(mismatches, 0u)
                << mismatches << " of " << point_count << " samples differ by more than " << tolerance_voxels
                << " voxel (largest " << max_error_voxels << "); first at (" << p.x << ", " << p.y << ", " << p.z
                << "): gpu " << gpu_values[first_bad] << ", Grid::sample " << grid.grid->sample(p);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    value_types,
    Pnanovdb,
    ::testing::Values(Nanovdb_value_type::float32, Nanovdb_value_type::half16, Nanovdb_value_type::fp8, Nanovdb_value_type::fp16),
    [](const ::testing::TestParamInfo<Nanovdb_value_type>& info) -> std::string {
        switch (info.param) {
            case Nanovdb_value_type::float32: return "float32";
            case Nanovdb_value_type::half16:  return "half16";
            case Nanovdb_value_type::fp8:     return "fp8";
            default:                          return "fp16";
        }
    }
);

} // namespace erhe::voxel::test
