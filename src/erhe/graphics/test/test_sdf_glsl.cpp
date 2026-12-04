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
#include "erhe_log/log.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graphics::test {

namespace {

using erhe::sdf::Sdf_function;
using erhe::sdf::Sdf_function_descriptor;
using erhe::sdf::Sdf_glsl_program;
using erhe::sdf::Sdf_parameter_override;
using erhe::sdf::Sdf_parameter_values;
using erhe::sdf::Sdf_sample_set;

using Function_ptr = std::shared_ptr<const Sdf_function>;

constexpr uint32_t    c_group_size  = 64;
constexpr std::size_t c_point_count = 1u << 18u;
constexpr std::size_t c_batch_size  = 4096;  // the CPU form is timed in batches, as the rasterizer runs it
constexpr float       c_half_extent = 1.0f;  // the point set fills [-1, 1]^3
constexpr float       c_tolerance   = 1.0e-4f * (2.0f * c_half_extent);
// An id differs at a tie when the CPU id itself changes within this offset along an axis.
constexpr float       c_tie_offset  = c_tolerance;
constexpr float       c_max_tie_fraction = 0.01f;
// A distance differs at a discontinuity when get_lipschitz() is infinite within this radius.
constexpr float       c_discontinuity_radius       = c_tolerance;
constexpr float       c_max_discontinuity_fraction = 0.01f;

constexpr const char* c_main_source = R"glsl(
layout(local_size_x = GROUP_SIZE) in;
void main()
{
    uint index = gl_GlobalInvocationID.x;
    if (index < POINT_COUNT) {
        Output.values[index] = sdf_map(Input.positions[index].xyz);
    }
}
)glsl";

auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> logger = []() {
        std::shared_ptr<spdlog::logger> result = erhe::log::make_logger("erhe.sdf.gpu_test");
        result->set_level(spdlog::level::info);
        return result;
    }();
    return *logger;
}

auto get_descriptor_names() -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        names.push_back(descriptor.name);
    }
    return names;
}

class Test_function
{
public:
    std::string  label;
    Function_ptr function;
};

// The defaults, the parameters of each sample set, then each other enum value and bool value
// over the defaults, with the make_sdf_test_input() children.
auto make_test_functions(const Sdf_function_descriptor& descriptor) -> std::vector<Test_function>
{
    std::vector<Function_ptr> inputs;
    for (std::size_t i = 0, end = descriptor.inputs.size(); i < end; ++i) {
        inputs.push_back(erhe::sdf::make_sdf_test_input(i, descriptor.inputs[i].dimension));
    }
    std::vector<Test_function> functions;
    functions.push_back(Test_function{.label = "defaults", .function = descriptor.make(inputs, Sdf_parameter_values{descriptor})});
    for (std::size_t set_index = 0, set_end = descriptor.sample_sets.size(); set_index < set_end; ++set_index) {
        Sdf_parameter_values values{descriptor};
        for (const Sdf_parameter_override& parameter : descriptor.sample_sets[set_index].parameters) {
            values.set_value(parameter.name, parameter.value);
        }
        functions.push_back(Test_function{.label = "sample set " + std::to_string(set_index), .function = descriptor.make(inputs, values)});
    }
    for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor.parameters) {
        int value_count = 0;
        if (parameter.type == erhe::sdf::Sdf_parameter_type::enum_type) {
            value_count = static_cast<int>(parameter.enum_labels.size());
        } else if (parameter.type == erhe::sdf::Sdf_parameter_type::bool_type) {
            value_count = 2;
        }
        for (int value = 0; value < value_count; ++value) {
            if (value == parameter.default_value.int_value) {
                continue;
            }
            Sdf_parameter_values values{descriptor};
            values.set_value(parameter.name, erhe::sdf::Sdf_parameter_value{.int_value = value});
            functions.push_back(Test_function{.label = parameter.name + " = " + std::to_string(value), .function = descriptor.make(inputs, values)});
        }
    }
    return functions;
}

// True when get_lipschitz() reports a discontinuity within c_discontinuity_radius of position.
auto is_near_discontinuity(const Sdf_function& function, const glm::vec3 position, erhe::sdf::Sdf_scratch& scratch) -> bool
{
    const std::array<glm::vec3, 1> center{position};
    const std::array<float, 1>     radius{c_discontinuity_radius};
    std::array<float, 1>           lipschitz{0.0f};
    function.get_lipschitz(center, radius, lipschitz, scratch);
    return std::isinf(lipschitz[0]);
}

auto get_samples_per_second(const std::chrono::steady_clock::duration duration) -> double
{
    const double seconds = std::chrono::duration<double>(duration).count();
    return (seconds > 0.0) ? (static_cast<double>(c_point_count) / seconds) : 0.0;
}

// True when the CPU id at position differs from the id at a point c_tie_offset away along an axis.
auto is_near_id_tie(const Sdf_function& function, const glm::vec3 position, const float id, erhe::sdf::Sdf_scratch& scratch) -> bool
{
    static constexpr std::array<glm::vec3, 6> c_directions{
        glm::vec3{ 1.0f, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f},
        glm::vec3{ 0.0f, 1.0f, 0.0f}, glm::vec3{ 0.0f,-1.0f, 0.0f},
        glm::vec3{ 0.0f, 0.0f, 1.0f}, glm::vec3{ 0.0f, 0.0f,-1.0f}
    };
    for (const glm::vec3 direction : c_directions) {
        if (function.evaluate_point(position + (c_tie_offset * direction), scratch).y != id) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

class Sdf_glsl
    : public Gpu_test
    , public ::testing::WithParamInterface<std::string>
{
};

// D10 of doc/plans/geometry_graph/sdf3d.md: the emitted GLSL of each descriptor, run in a
// compute shader over a seeded point set, against the C++ evaluate().
TEST_P(Sdf_glsl, cross_check)
{
    const Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(GetParam());
    ASSERT_NE(descriptor, nullptr);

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
                    .binding_point = 2u,
                    .type          = erhe::graphics::Binding_type::storage_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::compute
                }
            },
            .debug_label       = erhe::utility::Debug_label{"sdf glsl cross-check layout"},
            .uses_texture_heap = false
        }
    };

    // Seeded point set, the same for every descriptor.
    std::vector<glm::vec3> positions(c_point_count);
    {
        std::mt19937                          random{12345u};
        std::uniform_real_distribution<float> coordinate{-c_half_extent, c_half_extent};
        for (glm::vec3& position : positions) {
            position = glm::vec3{coordinate(random), coordinate(random), coordinate(random)};
        }
    }

    const std::size_t parameter_bytes = erhe::sdf::sdf_glsl_parameter_capacity * sizeof(glm::vec4);
    const std::size_t position_bytes  = c_point_count * sizeof(glm::vec4);
    const std::size_t output_bytes    = c_point_count * sizeof(glm::vec2);

    const std::shared_ptr<erhe::graphics::Buffer> parameter_buffer =
        make_host_buffer(parameter_bytes, erhe::graphics::Buffer_usage::uniform, "sdf glsl parameters");
    const std::shared_ptr<erhe::graphics::Buffer> position_buffer =
        make_host_buffer(position_bytes, erhe::graphics::Buffer_usage::storage, "sdf glsl positions");
    const std::shared_ptr<erhe::graphics::Buffer> output_buffer = make_readback_buffer(output_bytes, "sdf glsl output");
    {
        std::vector<glm::vec4> padded(c_point_count);
        for (std::size_t i = 0; i < c_point_count; ++i) {
            padded[i] = glm::vec4{positions[i], 0.0f};
        }
        const std::span<std::byte> mapped = position_buffer->map_bytes(0, position_bytes);
        std::memcpy(mapped.data(), padded.data(), position_bytes);
        position_buffer->unmap();
    }

    std::vector<float>     cpu_distances(c_point_count);
    std::vector<float>     cpu_ids      (c_point_count);
    std::vector<glm::vec2> gpu_values   (c_point_count);
    erhe::sdf::Sdf_scratch scratch;

    const std::vector<Test_function> functions = make_test_functions(*descriptor);
    for (std::size_t function_index = 0, function_count = functions.size(); function_index < function_count; ++function_index) {
        SCOPED_TRACE(functions[function_index].label);
        const Sdf_function& function = *functions[function_index].function;

        erhe::sdf::Sdf_glsl_emitter emitter;
        const Sdf_glsl_program      program = emitter.emit(function);
        ASSERT_FALSE(program.over_capacity);

        const Compute_program compute = make_compute_program(
            "sdf_glsl_cross_check",
            program.source + c_main_source,
            {
                { "GROUP_SIZE",  std::to_string(c_group_size) + "u" },
                { "POINT_COUNT", std::to_string(c_point_count) + "u" }
            },
            {},
            { &parameter_block, &input_block, &output_block },
            layout
        );
        ASSERT_TRUE(compute.is_valid()) << program.source;

        {
            std::vector<glm::vec4> slots(erhe::sdf::sdf_glsl_parameter_capacity, glm::vec4{0.0f});
            std::copy(program.parameter_slots.begin(), program.parameter_slots.end(), slots.begin());
            const std::span<std::byte> mapped = parameter_buffer->map_bytes(0, parameter_bytes);
            std::memcpy(mapped.data(), slots.data(), parameter_bytes);
            parameter_buffer->unmap();
        }

        // Run twice and time the second run, after pipeline warm-up.
        std::chrono::steady_clock::duration gpu_duration{};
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
                    encoder.dispatch_compute(static_cast<std::uintptr_t>(c_point_count / c_group_size), 1, 1);
                }
            );
            gpu_duration = std::chrono::steady_clock::now() - start;
        }
        {
            const std::vector<std::byte> raw = read_buffer(*output_buffer, output_bytes);
            ASSERT_EQ(raw.size(), output_bytes);
            std::memcpy(gpu_values.data(), raw.data(), output_bytes);
        }

        const std::chrono::steady_clock::time_point cpu_start = std::chrono::steady_clock::now();
        for (std::size_t begin = 0; begin < c_point_count; begin += c_batch_size) {
            const std::size_t count = std::min(c_batch_size, c_point_count - begin);
            function.evaluate(
                std::span<const glm::vec3>{positions}.subspan(begin, count),
                std::span<float>{cpu_distances}.subspan(begin, count),
                std::span<float>{cpu_ids}.subspan(begin, count),
                scratch
            );
        }
        const std::chrono::steady_clock::duration cpu_duration = std::chrono::steady_clock::now() - cpu_start;

        std::size_t distance_mismatches = 0;
        std::size_t discontinuities     = 0;
        std::size_t id_mismatches       = 0;
        std::size_t id_ties             = 0;
        std::size_t first_bad           = 0;
        float       max_difference      = 0.0f;
        for (std::size_t i = 0; i < c_point_count; ++i) {
            const float difference = std::abs(gpu_values[i].x - cpu_distances[i]);
            if (!(difference <= c_tolerance)) { // a NaN fails too
                if (is_near_discontinuity(function, positions[i], scratch)) {
                    ++discontinuities;
                } else {
                    max_difference = std::max(max_difference, difference);
                    if ((distance_mismatches == 0) && (id_mismatches == 0)) {
                        first_bad = i;
                    }
                    ++distance_mismatches;
                }
            } else {
                max_difference = std::max(max_difference, difference);
            }
            if (gpu_values[i].y != cpu_ids[i]) {
                if (is_near_id_tie(function, positions[i], cpu_ids[i], scratch)) {
                    ++id_ties;
                } else {
                    if ((distance_mismatches == 0) && (id_mismatches == 0)) {
                        first_bad = i;
                    }
                    ++id_mismatches;
                }
            }
        }

        get_log().info(
            "Sdf_glsl.cross_check {} {}: max |gpu - cpu| {:.3g} away from discontinuities ({}), CPU {:.3g} samples/s "
            "(one thread, batches of {}), GPU {:.3g} samples/s (dispatch with submit and wait)",
            descriptor->name, functions[function_index].label, max_difference, discontinuities,
            get_samples_per_second(cpu_duration), c_batch_size, get_samples_per_second(gpu_duration)
        );

        const glm::vec3 p = positions[first_bad];
        EXPECT_EQ(distance_mismatches, 0u)
            << distance_mismatches << " of " << c_point_count << " distances differ by more than " << c_tolerance
            << " (largest " << max_difference << "); first at (" << p.x << ", " << p.y << ", " << p.z << "): gpu "
            << gpu_values[first_bad].x << ", cpu " << cpu_distances[first_bad];
        EXPECT_EQ(id_mismatches, 0u)
            << id_mismatches << " ids differ away from ties; first at (" << p.x << ", " << p.y << ", " << p.z << "): gpu "
            << gpu_values[first_bad].y << ", cpu " << cpu_ids[first_bad];
        EXPECT_LE(static_cast<float>(id_ties), c_max_tie_fraction * static_cast<float>(c_point_count))
            << id_ties << " id differences were taken as ties";
        EXPECT_LE(static_cast<float>(discontinuities), c_max_discontinuity_fraction * static_cast<float>(c_point_count))
            << discontinuities << " distance differences were taken as discontinuities";
    }
}

INSTANTIATE_TEST_SUITE_P(
    Descriptors,
    Sdf_glsl,
    ::testing::ValuesIn(get_descriptor_names()),
    [](const ::testing::TestParamInfo<std::string>& info) -> std::string {
        return info.param;
    }
);

} // namespace erhe::graphics::test
