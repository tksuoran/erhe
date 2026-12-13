#include "erhe_graphics/compute_block_compressor.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/block_compression_validation.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/scoped_transient_object_pool.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/align.hpp"
#include "erhe_verify/verify.hpp"

#include <mango/image/astc_kernels.hpp>
#include <mango/image/block_kernels.hpp>

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <optional>
#include <string_view>
#include <utility>

namespace erhe::graphics {

// A parameter of a kernel after width, height and blocksX, which every kernel starts with.
class Block_kernel_parameter
{
public:
    const char*   name      {nullptr};
    std::uint32_t fast_value{0};
    std::uint32_t high_value{0};
};

enum class Block_kernel_type : unsigned int {
    one_dispatch, // mango/image/block_kernels.hpp
    astc_high     // the passes of mango/image/astc_kernels.hpp
};

// One mango encoder; the headers named above state the contracts.
class Block_kernel
{
public:
    const char*                             name;
    Block_kernel_type                       type;
    erhe::dataformat::Format                unorm_format;
    erhe::dataformat::Format                srgb_format; // format_undefined where the family has none
    std::optional<Block_compression_effort> effort;      // the one it serves; empty: every effort
    int                                     band_rows;   // of one pixel upload and submit; a multiple of the block extent

    // one_dispatch only
    mango::image::BlockKernel             (*get_source)() {nullptr};
    const char*                           parameters_name {nullptr}; // instance name of the parameter block
    std::array<Block_kernel_parameter, 2> parameters      {};        // unused ones have no name
};

namespace {

constexpr int c_one_dispatch_band_rows = 1024;
constexpr int c_astc_high_band_rows    = 256;

constexpr std::array<Block_kernel, 5> c_kernels{
    Block_kernel{
        .name            = "block_compress_bc7",
        .type            = Block_kernel_type::one_dispatch,
        .unorm_format    = erhe::dataformat::Format::format_bc7_unorm,
        .srgb_format     = erhe::dataformat::Format::format_bc7_srgb,
        .effort          = {},
        .band_rows       = c_one_dispatch_band_rows,
        .get_source      = &mango::image::getBc7Kernel,
        .parameters_name = "u",
        .parameters      = {Block_kernel_parameter{.name = "_pad"}, Block_kernel_parameter{}}
    },
    // channel and refinements are those of mango's Vulkan codec (texture_compressor.cpp, refinePasses()).
    Block_kernel{
        .name            = "block_compress_bc5",
        .type            = Block_kernel_type::one_dispatch,
        .unorm_format    = erhe::dataformat::Format::format_bc5_unorm,
        .srgb_format     = erhe::dataformat::Format::format_undefined,
        .effort          = {},
        .band_rows       = c_one_dispatch_band_rows,
        .get_source      = &mango::image::getBc5Kernel,
        .parameters_name = "pc",
        .parameters      = {Block_kernel_parameter{.name = "channel"}, Block_kernel_parameter{.name = "refinements", .fast_value = 0, .high_value = 1}}
    },
    Block_kernel{
        .name            = "block_compress_bc4",
        .type            = Block_kernel_type::one_dispatch,
        .unorm_format    = erhe::dataformat::Format::format_bc4_unorm,
        .srgb_format     = erhe::dataformat::Format::format_undefined,
        .effort          = {},
        .band_rows       = c_one_dispatch_band_rows,
        .get_source      = &mango::image::getBc4Kernel,
        .parameters_name = "pc",
        .parameters      = {Block_kernel_parameter{.name = "channel"}, Block_kernel_parameter{.name = "refinements", .fast_value = 0, .high_value = 1}}
    },
    Block_kernel{
        .name            = "block_compress_astc_4x4_fast",
        .type            = Block_kernel_type::one_dispatch,
        .unorm_format    = erhe::dataformat::Format::format_astc_4x4_unorm,
        .srgb_format     = erhe::dataformat::Format::format_astc_4x4_srgb,
        .effort          = Block_compression_effort::fast,
        .band_rows       = c_one_dispatch_band_rows,
        .get_source      = &mango::image::getAstcFastKernel,
        .parameters_name = "u",
        .parameters      = {Block_kernel_parameter{.name = "_pad"}, Block_kernel_parameter{}}
    },
    Block_kernel{
        .name            = "block_compress_astc_4x4_high",
        .type            = Block_kernel_type::astc_high,
        .unorm_format    = erhe::dataformat::Format::format_astc_4x4_unorm,
        .srgb_format     = erhe::dataformat::Format::format_astc_4x4_srgb,
        .effort          = Block_compression_effort::high,
        .band_rows       = c_astc_high_band_rows
    }
};

constexpr std::array<const char*, mango::image::AstcHighPlan::PassCount> c_astc_high_pass_names{
    "block_compress_astc_4x4_high_setup",
    "block_compress_astc_4x4_high_sweep",
    "block_compress_astc_4x4_high_rank",
    "block_compress_astc_4x4_high_scan",
    "block_compress_astc_4x4_high_scatter",
    "block_compress_astc_4x4_high_refine",
    "block_compress_astc_4x4_high_select"
};

constexpr std::array<const char*, 9> c_astc_high_parameter_names{
    "width", "height", "blocksX", "effort", "ntop", "blockBase", "blockCount", "groups", "slots"
};
static_assert(sizeof(mango::image::AstcHighParameters) == (c_astc_high_parameter_names.size() * sizeof(std::uint32_t)));

constexpr const char*   c_gpu_failure                    = "the GPU did not complete the encode; the device logged the error";
constexpr std::uint32_t c_block_binding                  = 1;
constexpr std::uint32_t c_source_binding                 = 0; // samplers count from the layout's sampler binding offset
constexpr std::uint32_t c_one_dispatch_parameter_binding = 0;
constexpr std::uint32_t c_astc_high_parameter_binding    = 8; // the buffer binding mango leaves free
constexpr std::uint32_t c_astc_high_table_binding        = 2;
constexpr std::size_t   c_parameter_byte_count           = 48; // a std140 block of up to 12 uints, which are consecutive
constexpr std::size_t   c_buffer_offset_alignment        = 256;
constexpr std::size_t   c_large_buffer_byte_count        = 1024 * 1024; // scratch grows in powers of two below, in steps of it above
constexpr int           c_block_extent                   = 4;
constexpr int           c_kernel_group_extent            = 8; // blocks per workgroup and axis of a one_dispatch kernel

constexpr std::array<std::uint32_t, 7> c_astc_high_search_bindings{3, 4, 5, 6, 7, 9, 10}; // the passes alone write and read these

// CompressEffort::High of mango's Vulkan codec: ASTC 4x4, effort 0.
[[nodiscard]] auto get_astc_high_config() -> mango::image::AstcHighConfig
{
    return mango::image::AstcHighConfig{};
}

[[nodiscard]] auto get_block_count(const int extent) -> int
{
    return (extent + c_block_extent - 1) / c_block_extent;
}

// effort empty: the first kernel of the format.
[[nodiscard]] auto find_kernel(const erhe::dataformat::Format format, const std::optional<Block_compression_effort> effort) -> std::optional<std::size_t>
{
    if (format == erhe::dataformat::Format::format_undefined) {
        return {};
    }
    for (std::size_t i = 0; i < c_kernels.size(); ++i) {
        const Block_kernel& kernel = c_kernels[i];
        if ((kernel.unorm_format != format) && (kernel.srgb_format != format)) {
            continue;
        }
        if (!effort.has_value() || !kernel.effort.has_value() || (kernel.effort == effort)) {
            return i;
        }
    }
    return {};
}

[[nodiscard]] auto get_value(const Block_kernel_parameter& parameter, const Block_compression_effort effort) -> std::uint32_t
{
    return (effort == Block_compression_effort::fast) ? parameter.fast_value : parameter.high_value;
}

void reserve_host_buffer(Device& device, std::unique_ptr<Buffer>& buffer, const std::size_t byte_count, const Buffer_usage usage, const char* const debug_label)
{
    if (buffer && (buffer->get_capacity_byte_count() >= byte_count)) {
        return;
    }
    const std::size_t capacity_byte_count = (byte_count < c_large_buffer_byte_count)
        ? std::bit_ceil(byte_count)
        : erhe::utility::align_offset_power_of_two(byte_count, c_large_buffer_byte_count);
    buffer.reset();
    buffer = std::make_unique<Buffer>(
        device,
        Buffer_create_info{
            .capacity_byte_count                    = capacity_byte_count,
            .memory_allocation_create_flag_bit_mask = Memory_allocation_create_flag_bit_mask::mapped,
            .usage                                  = usage,
            .required_memory_property_bit_mask      = Memory_property_flag_bit_mask::host_read | Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     = Memory_property_flag_bit_mask::host_coherent | Memory_property_flag_bit_mask::host_persistent,
            .debug_label                            = erhe::utility::Debug_label{debug_label}
        }
    );
}

void write_buffer(Buffer& buffer, const std::size_t byte_offset, const void* const data, const std::size_t byte_count)
{
    const std::span<std::byte> mapped = buffer.map_bytes(byte_offset, byte_count);
    std::memcpy(mapped.data(), data, byte_count);
    buffer.unmap();
}

} // anonymous namespace

Block_compressor_impl::Pass::Pass() = default;
Block_compressor_impl::Pass::~Pass() noexcept = default;
Block_compressor_impl::Program::Program() = default;
Block_compressor_impl::Program::~Program() noexcept = default;

Block_compressor_impl::Block_compressor_impl(const Block_compressor_create_info& create_info)
    : m_device{create_info.device}
{
    static_assert(s_kernel_count == c_kernels.size());
    static_assert(s_max_pass_count == mango::image::AstcHighPlan::PassCount);
}

Block_compressor_impl::~Block_compressor_impl() noexcept = default;

auto Block_compressor_impl::is_available() const -> bool
{
    return true;
}

auto Block_compressor_impl::can_encode(const erhe::dataformat::Format format) const -> bool
{
    return find_kernel(format, {}).has_value();
}

auto Block_compressor_impl::compress(const Block_compression_request& request) -> Block_compression_result
{
    ERHE_PROFILE_FUNCTION();

    const std::optional<std::size_t> kernel_index = find_kernel(request.format, request.effort);
    const Block_compression_target   target       = kernel_index.has_value() ? Block_compression_target::encodable : Block_compression_target::not_encodable;
    if (std::optional<Block_compression_result> refusal = find_block_compression_error(request, target); refusal.has_value()) {
        return std::move(refusal.value());
    }

    const std::lock_guard<std::mutex> lock{m_mutex};
    Scoped_transient_object_pool      object_pool{}; // a worker thread has no pool of its own
    const Program&                    program = get_program(kernel_index.value());
    if (!program.error.empty()) {
        return make_block_compression_failure(request, Block_compression_status::failed, program.error);
    }
    const Block_kernel& kernel = c_kernels[kernel_index.value()];
    return (request.texture != nullptr)
        ? compress_texture(request, kernel, program)
        : compress_pixels (request, kernel, program);
}

auto Block_compressor_impl::get_program(const std::size_t kernel_index) -> const Program&
{
    ERHE_PROFILE_FUNCTION();

    Program& program = m_programs[kernel_index];
    if (program.bind_group_layout) {
        return program;
    }
    if (!m_sampler) {
        m_sampler = std::make_unique<Sampler>(
            m_device,
            Sampler_create_info{
                .min_filter   = Filter::nearest,
                .mag_filter   = Filter::nearest,
                .mipmap_mode  = Sampler_mipmap_mode::not_mipmapped,
                .address_mode = {Sampler_address_mode::clamp_to_edge, Sampler_address_mode::clamp_to_edge, Sampler_address_mode::clamp_to_edge},
                .debug_label  = erhe::utility::Debug_label{"block compressor source sampler"}
            }
        );
    }
    const Block_kernel& kernel = c_kernels[kernel_index];
    // A failed build is this encode's result, not a fatal error: the caller has the CPU encoders.
    const Shader_error_capture error_capture{m_device};
    const bool ok = (kernel.type == Block_kernel_type::astc_high) ? build_astc_high(program) : build_one_dispatch(kernel, program);
    if (!ok) {
        for (Pass& pass : program.passes) {
            pass.pipeline.reset();
            pass.shader_stages.reset();
        }
        if (kernel.type == Block_kernel_type::astc_high) {
            m_astc_table_buffer.reset();
        }
        program.error = fmt::format("the kernel {} was not built: {}", kernel.name, error_capture.get_errors());
    }
    return program;
}

void Block_compressor_impl::create_bind_group_layout(Program& program, const std::uint32_t parameter_binding, const std::span<const std::uint32_t> storage_bindings)
{
    std::vector<Bind_group_layout_binding> bindings{
        Bind_group_layout_binding{
            .binding_point = parameter_binding,
            .type          = Binding_type::uniform_buffer,
            .stage_flags   = Shader_stage_flags::compute
        },
        Bind_group_layout_binding{
            .binding_point = c_source_binding,
            .type          = Binding_type::combined_image_sampler,
            .name          = "uSrc",
            .glsl_type     = Glsl_type::sampler_2d,
            .stage_flags   = Shader_stage_flags::compute
        }
    };
    for (const std::uint32_t storage_binding : storage_bindings) {
        bindings.push_back(
            Bind_group_layout_binding{
                .binding_point = storage_binding,
                .type          = Binding_type::storage_buffer,
                .stage_flags   = Shader_stage_flags::compute
            }
        );
    }
    program.bind_group_layout = std::make_unique<Bind_group_layout>(
        m_device,
        Bind_group_layout_create_info{
            .bindings          = std::move(bindings),
            .debug_label       = erhe::utility::Debug_label{"block compressor layout"},
            .uses_texture_heap = false
        }
    );
}

auto Block_compressor_impl::build_one_dispatch(const Block_kernel& kernel, Program& program) -> bool
{
    create_bind_group_layout(program, c_one_dispatch_parameter_binding, std::array<std::uint32_t, 1>{c_block_binding});

    Shader_resource parameter_block{
        m_device,
        Shader_resource::Block_create_info{
            .name          = kernel.parameters_name,
            .binding_point = static_cast<int>(c_one_dispatch_parameter_binding),
            .type          = Shader_resource::Type::uniform_block
        }
    };
    parameter_block.add_uint("width");
    parameter_block.add_uint("height");
    parameter_block.add_uint("blocksX");
    for (const Block_kernel_parameter& parameter : kernel.parameters) {
        if (parameter.name != nullptr) {
            parameter_block.add_uint(parameter.name);
        }
    }

    Shader_resource output_block{
        m_device,
        Shader_resource::Block_create_info{
            .name          = "Blocks",
            .binding_point = static_cast<int>(c_block_binding),
            .type          = Shader_resource::Type::shader_storage_block,
            .writeonly     = true
        }
    };
    if (erhe::dataformat::get_block_size_bytes(kernel.unorm_format) == 8) {
        output_block.add_uvec2("data", Shader_resource::unsized_array);
    } else {
        output_block.add_uvec4("data", Shader_resource::unsized_array);
    }

    const std::string source = fmt::format(
        "layout(local_size_x = {0}, local_size_y = {0}, local_size_z = 1) in;\n{1}",
        c_kernel_group_extent, kernel.get_source().body_glsl
    );
    return build_pass(
        Shader_stages_create_info{
            .name              = kernel.name,
            .defines           = {{"blocks", "Blocks.data"}}, // an erhe block has an instance name, the body names the array alone
            .interface_blocks  = {&parameter_block, &output_block},
            .shaders           = {{Shader_type::compute_shader, std::string_view{source}}},
            .bind_group_layout = program.bind_group_layout.get()
        },
        program.passes[0]
    );
}

auto Block_compressor_impl::build_astc_high(Program& program) -> bool
{
    using mango::image::AstcHighPlan;

    const mango::image::AstcHighConfig config = get_astc_high_config();
    const AstcHighPlan                 plan   = mango::image::getAstcHighPlan(config, c_block_extent, c_block_extent);
    std::vector<std::uint32_t>         storage_bindings{c_block_binding, c_astc_high_table_binding};
    storage_bindings.insert(storage_bindings.end(), c_astc_high_search_bindings.begin(), c_astc_high_search_bindings.end());
    create_bind_group_layout(program, c_astc_high_parameter_binding, storage_bindings);

    const std::vector<std::uint32_t> tables = mango::image::getAstcHighTables();
    ERHE_VERIFY((tables.size() * sizeof(std::uint32_t)) == plan.buffer_bytes[c_astc_high_table_binding]);
    reserve_host_buffer(m_device, m_astc_table_buffer, tables.size() * sizeof(std::uint32_t), Buffer_usage::storage, "block compressor ASTC tables");
    write_buffer(*m_astc_table_buffer, 0, tables.data(), tables.size() * sizeof(std::uint32_t));

    Shader_resource parameter_block{
        m_device,
        Shader_resource::Block_create_info{
            .name          = "u",
            .binding_point = static_cast<int>(c_astc_high_parameter_binding),
            .type          = Shader_resource::Type::uniform_block
        }
    };
    for (const char* const name : c_astc_high_parameter_names) {
        parameter_block.add_uint(name);
    }

    const mango::image::AstcHighKernel kernel_source = mango::image::getAstcHighKernel();
    for (std::uint32_t pass = 0; pass < AstcHighPlan::PassCount; ++pass) {
        if (plan.getDispatch(0, pass).x == 0) {
            continue;
        }
        const std::string source = fmt::format(
            "{}{}{}{}",
            mango::image::getAstcHighPreamble(config, pass), kernel_source.defines_glsl, kernel_source.buffers_glsl, kernel_source.body_glsl
        );
        const bool ok = build_pass(
            Shader_stages_create_info{
                .name              = c_astc_high_pass_names[pass],
                .extensions        = {{Shader_type::compute_shader, "GL_EXT_control_flow_attributes"}},
                .interface_blocks  = {&parameter_block},
                .shaders           = {{Shader_type::compute_shader, std::string_view{source}}},
                .bind_group_layout = program.bind_group_layout.get()
            },
            program.passes[pass]
        );
        if (!ok) {
            return false;
        }
    }
    return true;
}

auto Block_compressor_impl::build_pass(const Shader_stages_create_info& create_info, Pass& pass) -> bool
{
    Shader_stages_prototype prototype = build_shader_stages(m_device, create_info);
    if (!prototype.is_valid()) {
        return false;
    }
    pass.shader_stages = std::make_unique<Shader_stages>(m_device, std::move(prototype));
    pass.pipeline      = std::make_unique<Compute_pipeline>(
        m_device,
        Compute_pipeline_data{
            .name              = pass.shader_stages->name().c_str(),
            .shader_stages     = pass.shader_stages.get(),
            .bind_group_layout = create_info.bind_group_layout
        }
    );
    return pass.pipeline->is_valid();
}

void Block_compressor_impl::reserve_pixel_texture(const int width, const int height)
{
    const int old_width  = m_pixel_texture ? m_pixel_texture->get_width()  : 0;
    const int old_height = m_pixel_texture ? m_pixel_texture->get_height() : 0;
    if ((old_width >= width) && (old_height >= height)) {
        return;
    }
    m_pixel_texture.reset();
    m_pixel_texture = std::make_unique<Texture>(
        m_device,
        Texture_create_info{
            .device      = m_device,
            .usage_mask  = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst,
            .type        = Texture_type::texture_2d,
            .pixelformat = erhe::dataformat::Format::format_8_vec4_unorm, // the kernel reads stored codes, sRGB ones too
            .width       = std::max(old_width,  static_cast<int>(std::bit_ceil(static_cast<unsigned int>(width)))),
            .height      = std::max(old_height, static_cast<int>(std::bit_ceil(static_cast<unsigned int>(height)))),
            .debug_label = erhe::utility::Debug_label{"block compressor pixels"}
        }
    );
}

auto Block_compressor_impl::compress_pixels(
    const Block_compression_request& request,
    const Block_kernel&              kernel,
    const Program&                   program
) -> Block_compression_result
{
    const int max_width = m_device.get_info().max_texture_size;
    if (request.width > max_width) {
        return make_block_compression_failure(
            request, Block_compression_status::failed,
            fmt::format("the width {} exceeds the device's {}", request.width, max_width)
        );
    }

    Block_compression_result result{
        .status = Block_compression_status::ready,
        .format = request.format,
        .width  = request.width,
        .height = request.height,
        .blocks = {},
        .error  = {}
    };
    const std::size_t row_bytes = static_cast<std::size_t>(request.width) * 4;
    result.blocks.reserve(
        erhe::dataformat::get_image_level_size_bytes(request.format, static_cast<std::size_t>(request.width), static_cast<std::size_t>(request.height))
    );
    // Bands of whole block rows encode alone: a block reads no texel outside itself.
    static_assert(((c_one_dispatch_band_rows % c_block_extent) == 0) && ((c_astc_high_band_rows % c_block_extent) == 0));
    reserve_pixel_texture(request.width, std::min(request.height, kernel.band_rows));
    for (int y = 0; y < request.height; y += kernel.band_rows) {
        const int rows = std::min(request.height - y, kernel.band_rows);
        const Submit_status status = run(
            Encode{
                .kernel     = kernel,
                .program    = program,
                .effort     = request.effort,
                .texture    = *m_pixel_texture,
                .upload     = request.pixels.subspan(static_cast<std::size_t>(y) * row_bytes, static_cast<std::size_t>(rows) * row_bytes),
                .width      = request.width,
                .height     = rows,
                .out_blocks = result.blocks
            }
        );
        if (status != Submit_status::completed) {
            return make_block_compression_failure(request, Block_compression_status::failed, c_gpu_failure);
        }
    }
    return result;
}

auto Block_compressor_impl::compress_texture(
    const Block_compression_request& request,
    const Block_kernel&              kernel,
    const Program&                   program
) -> Block_compression_result
{
    const Texture& texture = *request.texture;
    Block_compression_result result{
        .status = Block_compression_status::ready,
        .format = request.format,
        .width  = texture.get_width (request.texture_level),
        .height = texture.get_height(request.texture_level),
        .blocks = {},
        .error  = {}
    };

    // The kernel fetches level 0, so another level is read through a view that starts at it.
    std::unique_ptr<Texture> level_view;
    if (request.texture_level > 0) {
        // Not owned: the view lives inside this call, and the request keeps the texture for it.
        const std::shared_ptr<Texture> source{std::shared_ptr<Texture>{}, const_cast<Texture*>(&texture)};
        Texture_create_info view_create_info = Texture_create_info::make_view(m_device, source, static_cast<int>(request.texture_level));
        view_create_info.usage_mask  = Image_usage_flag_bit_mask::sampled;
        view_create_info.level_count = 1;
        view_create_info.use_mipmaps = false;
        level_view = std::make_unique<Texture>(m_device, view_create_info);
    }
    const Submit_status status = run(
        Encode{
            .kernel     = kernel,
            .program    = program,
            .effort     = request.effort,
            .texture    = level_view ? *level_view : texture,
            .upload     = {},
            .width      = result.width,
            .height     = result.height,
            .out_blocks = result.blocks
        }
    );
    if (status != Submit_status::completed) {
        return make_block_compression_failure(request, Block_compression_status::failed, c_gpu_failure);
    }
    return result;
}

auto Block_compressor_impl::prepare_one_dispatch(const Encode& encode, const std::size_t block_byte_count) -> Dispatch_list
{
    const int blocks_x = get_block_count(encode.width);
    const int blocks_y = get_block_count(encode.height);
    const std::array<std::uint32_t, 5> parameters{
        static_cast<std::uint32_t>(encode.width),
        static_cast<std::uint32_t>(encode.height),
        static_cast<std::uint32_t>(blocks_x),
        get_value(encode.kernel.parameters[0], encode.effort),
        get_value(encode.kernel.parameters[1], encode.effort)
    };
    static_assert(sizeof(parameters) <= c_parameter_byte_count);
    reserve_host_buffer(m_device, m_parameter_buffer, c_parameter_byte_count, Buffer_usage::uniform, "block compressor parameters");
    write_buffer(*m_parameter_buffer, 0, parameters.data(), sizeof(parameters));
    return Dispatch_list{
        .parameter_binding = c_one_dispatch_parameter_binding,
        .storage_bindings  = {Storage_binding{.buffer = m_block_buffer.get(), .offset = 0, .byte_count = block_byte_count, .binding = c_block_binding}},
        .dispatches        = {
            Dispatch{
                .pipeline         = encode.program.passes[0].pipeline.get(),
                .parameter_offset = 0,
                .group_counts     = {
                    static_cast<std::uint32_t>((blocks_x + c_kernel_group_extent - 1) / c_kernel_group_extent),
                    static_cast<std::uint32_t>((blocks_y + c_kernel_group_extent - 1) / c_kernel_group_extent),
                    1
                }
            }
        }
    };
}

auto Block_compressor_impl::prepare_astc_high(const Encode& encode, const std::size_t block_byte_count) -> Dispatch_list
{
    using mango::image::AstcHighPlan;

    const AstcHighPlan plan = mango::image::getAstcHighPlan(
        get_astc_high_config(), static_cast<std::uint32_t>(encode.width), static_cast<std::uint32_t>(encode.height)
    );
    ERHE_VERIFY(plan.chunk_count > 0);
    ERHE_VERIFY(!plan.clear_bins); // one candidate: no pass reads the bins
    ERHE_VERIFY(plan.buffer_bytes[c_block_binding] == block_byte_count);

    std::size_t search_byte_count = 0;
    for (const std::uint32_t binding : c_astc_high_search_bindings) {
        search_byte_count += erhe::utility::align_offset_power_of_two(static_cast<std::size_t>(plan.buffer_bytes[binding]), c_buffer_offset_alignment);
    }
    reserve_host_buffer(m_device, m_search_buffer, search_byte_count, Buffer_usage::storage, "block compressor ASTC search");

    Dispatch_list list{
        .parameter_binding = c_astc_high_parameter_binding,
        .storage_bindings  = {
            Storage_binding{.buffer = m_block_buffer     .get(), .offset = 0, .byte_count = block_byte_count, .binding = c_block_binding},
            Storage_binding{.buffer = m_astc_table_buffer.get(), .offset = 0, .byte_count = static_cast<std::size_t>(plan.buffer_bytes[c_astc_high_table_binding]), .binding = c_astc_high_table_binding}
        },
        .dispatches        = {}
    };
    std::size_t search_offset = 0;
    for (const std::uint32_t binding : c_astc_high_search_bindings) {
        const std::size_t byte_count = static_cast<std::size_t>(plan.buffer_bytes[binding]);
        list.storage_bindings.push_back(Storage_binding{.buffer = m_search_buffer.get(), .offset = search_offset, .byte_count = byte_count, .binding = binding});
        search_offset += erhe::utility::align_offset_power_of_two(byte_count, c_buffer_offset_alignment);
    }

    static_assert((c_parameter_byte_count <= c_buffer_offset_alignment) && (sizeof(mango::image::AstcHighParameters) <= c_parameter_byte_count));
    reserve_host_buffer(m_device, m_parameter_buffer, plan.chunk_count * c_buffer_offset_alignment, Buffer_usage::uniform, "block compressor parameters");
    for (std::uint32_t chunk = 0; chunk < plan.chunk_count; ++chunk) {
        const std::size_t                      parameter_offset = chunk * c_buffer_offset_alignment;
        const mango::image::AstcHighParameters parameters       = plan.getParameters(chunk);
        write_buffer(*m_parameter_buffer, parameter_offset, &parameters, sizeof(parameters));
        for (std::uint32_t pass = 0; pass < AstcHighPlan::PassCount; ++pass) {
            const mango::image::AstcHighDispatch groups = plan.getDispatch(chunk, pass);
            if (groups.x == 0) {
                continue;
            }
            list.dispatches.push_back(
                Dispatch{
                    .pipeline         = encode.program.passes[pass].pipeline.get(),
                    .parameter_offset = parameter_offset,
                    .group_counts     = {groups.x, groups.y, groups.z}
                }
            );
        }
    }
    return list;
}

auto Block_compressor_impl::run(const Encode& encode) -> Submit_status
{
    const int         blocks_x         = get_block_count(encode.width);
    const int         blocks_y         = get_block_count(encode.height);
    const std::size_t block_byte_count =
        static_cast<std::size_t>(blocks_x) * static_cast<std::size_t>(blocks_y) *
        erhe::dataformat::get_block_size_bytes(encode.kernel.unorm_format);
    reserve_host_buffer(m_device, m_block_buffer, block_byte_count, Buffer_usage::storage, "block compressor blocks");
    const Dispatch_list list = (encode.kernel.type == Block_kernel_type::astc_high)
        ? prepare_astc_high   (encode, block_byte_count)
        : prepare_one_dispatch(encode, block_byte_count);

    if (!encode.upload.empty()) {
        reserve_host_buffer(m_device, m_upload_buffer, encode.upload.size(), Buffer_usage::transfer_src, "block compressor upload");
        write_buffer(*m_upload_buffer, 0, encode.upload.data(), encode.upload.size());
    }

    // Owned here, not by a device frame, which may end and retire while a worker still records.
    Command_buffer command_buffer{m_device, erhe::utility::Debug_label{"block compressor"}};
    command_buffer.begin();
    if (encode.upload.empty()) {
        // The caller's writer was submitted earlier, and its own barrier need not name compute reads.
        command_buffer.texture_barrier(
            encode.texture,
            Texture_subresource_range{.base_level = 0, .level_count = 1, .base_layer = 0, .layer_count = 1},
            Image_usage_flag_bit_mask::color_attachment | Image_usage_flag_bit_mask::storage | Image_usage_flag_bit_mask::transfer_dst,
            Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::compute_shader,
            Barrier_scope::earlier_submissions
        );
    } else {
        Blit_command_encoder blit = m_device.make_blit_command_encoder(command_buffer);
        blit.copy_from_buffer(
            Buffer_texel_location{
                .buffer          = m_upload_buffer.get(),
                .offset          = 0,
                .bytes_per_row   = static_cast<std::uintptr_t>(encode.width) * 4,
                .bytes_per_image = static_cast<std::uintptr_t>(encode.upload.size())
            },
            glm::ivec3{encode.width, encode.height, 1},
            Texture_location{.texture = &encode.texture, .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
        );
    }
    {
        Compute_command_encoder encoder = m_device.make_compute_command_encoder(command_buffer);
        encoder.set_bind_group_layout(encode.program.bind_group_layout.get());
        encoder.set_sampled_image    (c_source_binding, encode.texture, *m_sampler);
        for (const Storage_binding& storage : list.storage_bindings) {
            encoder.set_buffer(Buffer_target::storage, storage.buffer, storage.offset, storage.byte_count, storage.binding);
        }
        for (std::size_t i = 0; i < list.dispatches.size(); ++i) {
            if (i > 0) {
                // A pass reads what the one before it wrote, and the next chunk reuses the search buffer.
                command_buffer.memory_barrier(Memory_barrier_mask::shader_storage_barrier_bit);
            }
            const Dispatch& dispatch = list.dispatches[i];
            encoder.set_compute_pipeline(*dispatch.pipeline);
            encoder.set_buffer          (Buffer_target::uniform, m_parameter_buffer.get(), dispatch.parameter_offset, c_parameter_byte_count, list.parameter_binding);
            encoder.dispatch_compute    (dispatch.group_counts[0], dispatch.group_counts[1], dispatch.group_counts[2]);
        }
    }
    command_buffer.buffer_barrier(*m_block_buffer, Buffer_usage_flag_bit_mask::storage_write | Buffer_usage_flag_bit_mask::compute_shader, Buffer_usage_flag_bit_mask::host_read);
    command_buffer.end();
    if (m_device.submit_command_buffer_and_wait(command_buffer) != Submit_status::completed) {
        return Submit_status::failed;
    }

    const std::span<std::byte>      mapped = m_block_buffer->map_bytes(0, block_byte_count);
    const std::uint8_t* const       blocks = reinterpret_cast<const std::uint8_t*>(mapped.data());
    encode.out_blocks.insert(encode.out_blocks.end(), blocks, blocks + block_byte_count);
    m_block_buffer->unmap();
    return Submit_status::completed;
}

} // namespace erhe::graphics
