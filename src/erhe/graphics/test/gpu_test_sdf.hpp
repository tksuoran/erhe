#pragma once

// The sdf_map cross-check shared by Sdf_glsl.cross_check (erhe_graphics_gpu_tests) and
// Sdf_grid_glsl.cross_check (erhe_voxel_gpu_tests). Header-only, so erhe_gpu_test_support
// does not link erhe::sdf; the including target does.

#include "gpu_test_fixture.hpp"

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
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

namespace erhe::graphics::test {

class Sdf_cross_check_result
{
public:
    float       max_difference        {0.0f}; // away from discontinuities
    std::size_t distance_mismatches   {0};
    std::size_t discontinuities       {0};
    std::size_t id_mismatches         {0};
    std::size_t id_ties               {0};
    double      cpu_samples_per_second{0.0};
    double      gpu_samples_per_second{0.0};
};

class Sdf_gpu_test : public Gpu_test
{
protected:
    static constexpr uint32_t    c_sdf_group_size  = 64;
    static constexpr std::size_t c_sdf_batch_size  = 4096; // the CPU form is timed in batches, as the rasterizer runs it
    static constexpr float       c_max_tie_fraction           = 0.01f;
    static constexpr float       c_max_discontinuity_fraction = 0.01f;

    // sdf_map() of program at each position, timing the second of two dispatches; false on a build failure (reported).
    // A program with buffer entries reads them from sdf_buffer and includes from res/shaders of the working directory.
    auto run_sdf_map(
        const erhe::sdf::Sdf_glsl_program&   program,
        const std::span<const glm::vec3>     positions,
        std::vector<glm::vec2>&              values,
        std::chrono::steady_clock::duration& duration
    ) -> bool
    {
        const bool        has_buffer  = !program.buffer_entries.empty();
        const std::size_t point_count = positions.size();

        erhe::graphics::Shader_resource parameter_block{
            device(),
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = erhe::sdf::c_sdf_glsl_parameter_block,
                .binding_point = 0,
                .type          = erhe::graphics::Shader_resource::Type::uniform_block
            }
        };
        parameter_block.add_vec4(erhe::sdf::c_sdf_glsl_parameter_member, erhe::sdf::sdf_glsl_parameter_capacity);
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
        erhe::graphics::Shader_resource output_block{
            device(),
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = "Output",
                .binding_point = 2,
                .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
                .writeonly     = true
            }
        };
        output_block.add_vec2("values", erhe::graphics::Shader_resource::unsized_array);
        erhe::graphics::Shader_resource buffer_block{
            device(),
            erhe::graphics::Shader_resource::Block_create_info{
                .name          = erhe::sdf::c_sdf_glsl_buffer_block,
                .binding_point = 3,
                .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
                .readonly      = true
            }
        };
        buffer_block.add_uint(erhe::sdf::c_sdf_glsl_buffer_member, erhe::graphics::Shader_resource::unsized_array);

        erhe::graphics::Bind_group_layout_create_info layout_create_info{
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
                    .binding_point = 2u,
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                }
            },
            .debug_label       = erhe::utility::Debug_label{"sdf glsl cross-check layout"},
            .uses_texture_heap = false
        };
        std::vector<const erhe::graphics::Shader_resource*> interface_blocks{&parameter_block, &input_block, &output_block};
        std::vector<std::filesystem::path>                  include_paths{};
        if (has_buffer) {
            layout_create_info.bindings.push_back(
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = 3u,
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                }
            );
            interface_blocks.push_back(&buffer_block);
            include_paths.push_back(std::filesystem::path{"res"} / "shaders");
        }
        const erhe::graphics::Bind_group_layout layout{device(), layout_create_info};

        const std::string source = program.source + c_sdf_main_source;
        erhe::graphics::Shader_stages_create_info shader_create_info{
            .name                = "sdf_glsl_cross_check",
            .defines             = {
                { "GROUP_SIZE",  std::to_string(c_sdf_group_size) + "u" },
                { "POINT_COUNT", std::to_string(point_count) + "u" }
            },
            .interface_blocks    = interface_blocks,
            .shaders             = { { erhe::graphics::Shader_type::compute_shader, std::string_view{source} } },
            .extra_include_paths = include_paths,
            .bind_group_layout   = &layout
        };
        erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(device(), shader_create_info);
        if (!prototype.is_valid()) {
            ADD_FAILURE() << "sdf_glsl_cross_check: compute shader failed to compile/link\n" << program.source;
            return false;
        }
        Compute_program compute{};
        compute.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(device(), std::move(prototype));
        compute.pipeline = std::make_unique<erhe::graphics::Compute_pipeline>(
            device(),
            erhe::graphics::Compute_pipeline_data{
                .name              = "sdf_glsl_cross_check",
                .shader_stages     = compute.shader_stages.get(),
                .bind_group_layout = &layout
            }
        );
        if (!compute.is_valid()) {
            ADD_FAILURE() << "sdf_glsl_cross_check: compute pipeline is not valid";
            return false;
        }

        const std::size_t parameter_bytes = erhe::sdf::sdf_glsl_parameter_capacity * sizeof(glm::vec4);
        const std::size_t position_bytes  = point_count * sizeof(glm::vec4);
        const std::size_t output_bytes    = point_count * sizeof(glm::vec2);
        const std::size_t buffer_bytes    = program.buffer_word_count * sizeof(std::uint32_t);

        const std::shared_ptr<erhe::graphics::Buffer> parameter_buffer =
            make_host_buffer(parameter_bytes, erhe::graphics::Buffer_usage::uniform, "sdf glsl parameters");
        const std::shared_ptr<erhe::graphics::Buffer> position_buffer =
            make_host_buffer(position_bytes, erhe::graphics::Buffer_usage::storage, "sdf glsl positions");
        const std::shared_ptr<erhe::graphics::Buffer> output_buffer = make_readback_buffer(output_bytes, "sdf glsl output");
        std::shared_ptr<erhe::graphics::Buffer> data_buffer{};
        {
            std::vector<glm::vec4> slots(erhe::sdf::sdf_glsl_parameter_capacity, glm::vec4{0.0f});
            std::copy(program.parameter_slots.begin(), program.parameter_slots.end(), slots.begin());
            const std::span<std::byte> mapped = parameter_buffer->map_bytes(0, parameter_bytes);
            std::memcpy(mapped.data(), slots.data(), parameter_bytes);
            parameter_buffer->unmap();
        }
        {
            std::vector<glm::vec4> padded(point_count);
            for (std::size_t i = 0; i < point_count; ++i) {
                padded[i] = glm::vec4{positions[i], 0.0f};
            }
            const std::span<std::byte> mapped = position_buffer->map_bytes(0, position_bytes);
            std::memcpy(mapped.data(), padded.data(), position_bytes);
            position_buffer->unmap();
        }
        if (has_buffer) {
            std::vector<std::uint32_t> words(program.buffer_word_count, 0u);
            for (const erhe::sdf::Sdf_glsl_buffer_entry& entry : program.buffer_entries) {
                std::copy(entry.data->words.begin(), entry.data->words.end(), words.begin() + static_cast<std::ptrdiff_t>(entry.word_offset));
            }
            data_buffer = make_host_buffer(buffer_bytes, erhe::graphics::Buffer_usage::storage, "sdf glsl buffer data");
            const std::span<std::byte> mapped = data_buffer->map_bytes(0, buffer_bytes);
            std::memcpy(mapped.data(), words.data(), buffer_bytes);
            data_buffer->unmap();
        }

        // Run twice and time the second run, after pipeline warm-up.
        for (int run = 0; run < 2; ++run) {
            const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            submit_and_wait(
                [&](erhe::graphics::Command_buffer& command_buffer) {
                    erhe::graphics::Compute_command_encoder encoder = device().make_compute_command_encoder(command_buffer);
                    encoder.set_bind_group_layout(&layout);
                    encoder.set_compute_pipeline(*compute.pipeline);
                    encoder.set_buffer(erhe::graphics::Buffer_target::uniform, parameter_buffer.get(), 0, parameter_bytes, 0);
                    encoder.set_buffer(erhe::graphics::Buffer_target::storage, position_buffer.get(),  0, position_bytes,  1);
                    encoder.set_buffer(erhe::graphics::Buffer_target::storage, output_buffer.get(),    0, output_bytes,    2);
                    if (has_buffer) {
                        encoder.set_buffer(erhe::graphics::Buffer_target::storage, data_buffer.get(), 0, buffer_bytes, 3);
                    }
                    encoder.dispatch_compute(static_cast<std::uintptr_t>((point_count + c_sdf_group_size - 1) / c_sdf_group_size), 1, 1);
                }
            );
            duration = std::chrono::steady_clock::now() - start;
        }
        const std::vector<std::byte> raw = read_buffer(*output_buffer, output_bytes);
        if (raw.size() != output_bytes) {
            ADD_FAILURE() << "sdf_glsl_cross_check: read back " << raw.size() << " bytes of " << output_bytes;
            return false;
        }
        values.resize(point_count);
        std::memcpy(values.data(), raw.data(), output_bytes);
        return true;
    }

    // Emits function, runs sdf_map() at positions on the GPU and compares it with evaluate(): distances within
    // tolerance away from discontinuities (get_lipschitz() infinite within tolerance), ids equal away from ties
    // (the CPU id changes within tolerance along an axis), each exception at most 1 % of the points.
    auto expect_sdf_map_matches(
        const erhe::sdf::Sdf_function&   function,
        const std::span<const glm::vec3> positions,
        const float                      tolerance,
        const std::string_view           label,
        spdlog::logger&                  log
    ) -> Sdf_cross_check_result
    {
        Sdf_cross_check_result result{};

        erhe::sdf::Sdf_glsl_emitter      emitter;
        const erhe::sdf::Sdf_glsl_program program = emitter.emit(function);
        EXPECT_TRUE(program.unsupported.empty()) << program.unsupported;
        EXPECT_FALSE(program.over_capacity);
        EXPECT_FALSE(program.over_buffer_capacity);
        if (!program.unsupported.empty() || program.over_capacity || program.over_buffer_capacity) {
            return result;
        }

        const std::size_t point_count = positions.size();
        std::vector<glm::vec2>              gpu_values;
        std::chrono::steady_clock::duration gpu_duration{};
        if (!run_sdf_map(program, positions, gpu_values, gpu_duration)) {
            return result;
        }

        std::vector<float>     cpu_distances(point_count);
        std::vector<float>     cpu_ids      (point_count);
        erhe::sdf::Sdf_scratch scratch;
        const std::chrono::steady_clock::time_point cpu_start = std::chrono::steady_clock::now();
        for (std::size_t begin = 0; begin < point_count; begin += c_sdf_batch_size) {
            const std::size_t count = std::min(c_sdf_batch_size, point_count - begin);
            function.evaluate(
                positions.subspan(begin, count),
                std::span<float>{cpu_distances}.subspan(begin, count),
                std::span<float>{cpu_ids}.subspan(begin, count),
                scratch
            );
        }
        const std::chrono::steady_clock::duration cpu_duration = std::chrono::steady_clock::now() - cpu_start;

        std::size_t first_bad = 0;
        for (std::size_t i = 0; i < point_count; ++i) {
            const float difference = std::abs(gpu_values[i].x - cpu_distances[i]);
            if (!(difference <= tolerance)) { // a NaN fails too
                if (is_near_discontinuity(function, positions[i], tolerance, scratch)) {
                    ++result.discontinuities;
                } else {
                    result.max_difference = std::max(result.max_difference, difference);
                    if ((result.distance_mismatches == 0) && (result.id_mismatches == 0)) {
                        first_bad = i;
                    }
                    ++result.distance_mismatches;
                }
            } else {
                result.max_difference = std::max(result.max_difference, difference);
            }
            if (gpu_values[i].y != cpu_ids[i]) {
                if (is_near_id_tie(function, positions[i], cpu_ids[i], tolerance, scratch)) {
                    ++result.id_ties;
                } else {
                    if ((result.distance_mismatches == 0) && (result.id_mismatches == 0)) {
                        first_bad = i;
                    }
                    ++result.id_mismatches;
                }
            }
        }
        result.cpu_samples_per_second = get_samples_per_second(point_count, cpu_duration);
        result.gpu_samples_per_second = get_samples_per_second(point_count, gpu_duration);

        log.info(
            "{}: max |gpu - cpu| {:.3g} away from discontinuities ({}), {} points, {} buffer words, CPU {:.3g} samples/s "
            "(one thread, batches of {}), GPU {:.3g} samples/s (dispatch with submit and wait)",
            label, result.max_difference, result.discontinuities, point_count, program.buffer_word_count,
            result.cpu_samples_per_second, c_sdf_batch_size, result.gpu_samples_per_second
        );

        const glm::vec3 p = positions[first_bad];
        EXPECT_EQ(result.distance_mismatches, 0u)
            << result.distance_mismatches << " of " << point_count << " distances differ by more than " << tolerance
            << " (largest " << result.max_difference << "); first at (" << p.x << ", " << p.y << ", " << p.z << "): gpu "
            << gpu_values[first_bad].x << ", cpu " << cpu_distances[first_bad];
        EXPECT_EQ(result.id_mismatches, 0u)
            << result.id_mismatches << " ids differ away from ties; first at (" << p.x << ", " << p.y << ", " << p.z << "): gpu "
            << gpu_values[first_bad].y << ", cpu " << cpu_ids[first_bad];
        EXPECT_LE(static_cast<float>(result.id_ties), c_max_tie_fraction * static_cast<float>(point_count))
            << result.id_ties << " id differences were taken as ties";
        EXPECT_LE(static_cast<float>(result.discontinuities), c_max_discontinuity_fraction * static_cast<float>(point_count))
            << result.discontinuities << " distance differences were taken as discontinuities";
        return result;
    }

private:
    [[nodiscard]] static auto get_samples_per_second(const std::size_t point_count, const std::chrono::steady_clock::duration duration) -> double
    {
        const double seconds = std::chrono::duration<double>(duration).count();
        return (seconds > 0.0) ? (static_cast<double>(point_count) / seconds) : 0.0;
    }

    // True when get_lipschitz() reports a discontinuity within radius of position.
    [[nodiscard]] static auto is_near_discontinuity(
        const erhe::sdf::Sdf_function& function,
        const glm::vec3                position,
        const float                    radius,
        erhe::sdf::Sdf_scratch&        scratch
    ) -> bool
    {
        const std::array<glm::vec3, 1> center{position};
        const std::array<float, 1>     radii{radius};
        std::array<float, 1>           lipschitz{0.0f};
        function.get_lipschitz(center, radii, lipschitz, scratch);
        return std::isinf(lipschitz[0]);
    }

    // True when the CPU id at position differs from the id at a point offset away along an axis.
    [[nodiscard]] static auto is_near_id_tie(
        const erhe::sdf::Sdf_function& function,
        const glm::vec3                position,
        const float                    id,
        const float                    offset,
        erhe::sdf::Sdf_scratch&        scratch
    ) -> bool
    {
        static constexpr std::array<glm::vec3, 6> c_directions{
            glm::vec3{ 1.0f, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f},
            glm::vec3{ 0.0f, 1.0f, 0.0f}, glm::vec3{ 0.0f,-1.0f, 0.0f},
            glm::vec3{ 0.0f, 0.0f, 1.0f}, glm::vec3{ 0.0f, 0.0f,-1.0f}
        };
        for (const glm::vec3 direction : c_directions) {
            if (function.evaluate_point(position + (offset * direction), scratch).y != id) {
                return true;
            }
        }
        return false;
    }

    static constexpr const char* c_sdf_main_source = R"glsl(
layout(local_size_x = GROUP_SIZE) in;
void main()
{
    uint index = gl_GlobalInvocationID.x;
    if (index < POINT_COUNT) {
        Output.values[index] = sdf_map(Input.positions[index].xyz);
    }
}
)glsl";
};

} // namespace erhe::graphics::test
