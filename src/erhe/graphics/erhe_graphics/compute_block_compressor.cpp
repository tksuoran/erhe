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
    const char*   name {nullptr};
    std::uint32_t value{0};
};

// One mango kernel that encodes an image in one dispatch (mango/image/block_kernels.hpp states its contract).
class Block_kernel
{
public:
    const char*                           name;
    erhe::dataformat::Format              unorm_format;
    erhe::dataformat::Format              srgb_format;     // format_undefined where the family has none
    mango::image::BlockKernel             (*get_source)();
    const char*                           parameters_name; // instance name of the parameter block
    std::array<Block_kernel_parameter, 2> parameters;      // unused ones have no name
};

namespace {

constexpr std::array<Block_kernel, 1> c_kernels{
    Block_kernel{
        .name            = "block_compress_bc7",
        .unorm_format    = erhe::dataformat::Format::format_bc7_unorm,
        .srgb_format     = erhe::dataformat::Format::format_bc7_srgb,
        .get_source      = &mango::image::getBc7Kernel,
        .parameters_name = "u",
        .parameters      = {Block_kernel_parameter{.name = "_pad"}, Block_kernel_parameter{}}
    }
};

constexpr const char*   c_gpu_failure          = "the GPU did not complete the encode; the device logged the error";
constexpr std::uint32_t c_parameter_binding    = 0;
constexpr std::uint32_t c_block_binding        = 1;
constexpr std::uint32_t c_source_binding       = 0; // samplers count from the layout's sampler binding offset
constexpr std::size_t   c_parameter_count      = 8; // capacity; std140 uints are consecutive
constexpr int           c_block_extent         = 4;
constexpr int           c_kernel_group_extent  = 8; // blocks per workgroup and axis
constexpr int           c_max_upload_rows      = 1024; // bounds the scratch; a multiple of the block extent

[[nodiscard]] auto get_block_count(const int extent) -> int
{
    return (extent + c_block_extent - 1) / c_block_extent;
}

[[nodiscard]] auto find_kernel(const erhe::dataformat::Format format) -> std::optional<std::size_t>
{
    if (format == erhe::dataformat::Format::format_undefined) {
        return {};
    }
    for (std::size_t i = 0; i < c_kernels.size(); ++i) {
        if ((c_kernels[i].unorm_format == format) || (c_kernels[i].srgb_format == format)) {
            return i;
        }
    }
    return {};
}

void reserve_host_buffer(Device& device, std::unique_ptr<Buffer>& buffer, const std::size_t byte_count, const Buffer_usage usage, const char* const debug_label)
{
    if (buffer && (buffer->get_capacity_byte_count() >= byte_count)) {
        return;
    }
    buffer.reset();
    buffer = std::make_unique<Buffer>(
        device,
        Buffer_create_info{
            .capacity_byte_count                    = std::bit_ceil(byte_count),
            .memory_allocation_create_flag_bit_mask = Memory_allocation_create_flag_bit_mask::mapped,
            .usage                                  = usage,
            .required_memory_property_bit_mask      = Memory_property_flag_bit_mask::host_read | Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     = Memory_property_flag_bit_mask::host_coherent | Memory_property_flag_bit_mask::host_persistent,
            .debug_label                            = erhe::utility::Debug_label{debug_label}
        }
    );
}

void write_buffer(Buffer& buffer, const void* const data, const std::size_t byte_count)
{
    const std::span<std::byte> mapped = buffer.map_bytes(0, byte_count);
    std::memcpy(mapped.data(), data, byte_count);
    buffer.unmap();
}

} // anonymous namespace

Block_compressor_impl::Program::Program() = default;
Block_compressor_impl::Program::~Program() noexcept = default;

Block_compressor_impl::Block_compressor_impl(const Block_compressor_create_info& create_info)
    : m_device{create_info.device}
{
    static_assert(s_kernel_count == c_kernels.size());
}

Block_compressor_impl::~Block_compressor_impl() noexcept = default;

auto Block_compressor_impl::is_available() const -> bool
{
    return true;
}

auto Block_compressor_impl::can_encode(const erhe::dataformat::Format format) const -> bool
{
    return find_kernel(format).has_value();
}

auto Block_compressor_impl::compress(const Block_compression_request& request) -> Block_compression_result
{
    ERHE_PROFILE_FUNCTION();

    const std::optional<std::size_t> kernel_index = find_kernel(request.format);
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
        ? compress_texture(request, kernel, *program.pipeline)
        : compress_pixels (request, kernel, *program.pipeline);
}

auto Block_compressor_impl::get_program(const std::size_t kernel_index) -> const Program&
{
    Program& program = m_programs[kernel_index];
    if (!program.pipeline && program.error.empty()) {
        create_bindings();
        // A failed build is this encode's result, not a fatal error: the caller has the CPU encoders.
        const Shader_error_capture error_capture{m_device};
        if (!compile(c_kernels[kernel_index], program)) {
            program.pipeline.reset();
            program.shader_stages.reset();
            program.error = fmt::format("the kernel {} was not built: {}", c_kernels[kernel_index].name, error_capture.get_errors());
        }
    }
    return program;
}

void Block_compressor_impl::create_bindings()
{
    if (m_bind_group_layout) {
        return;
    }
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
    m_bind_group_layout = std::make_unique<Bind_group_layout>(
        m_device,
        Bind_group_layout_create_info{
            .bindings = {
                Bind_group_layout_binding{
                    .binding_point = c_parameter_binding,
                    .type          = Binding_type::uniform_buffer,
                    .stage_flags   = Shader_stage_flags::compute
                },
                Bind_group_layout_binding{
                    .binding_point = c_block_binding,
                    .type          = Binding_type::storage_buffer,
                    .stage_flags   = Shader_stage_flags::compute
                },
                Bind_group_layout_binding{
                    .binding_point = c_source_binding,
                    .type          = Binding_type::combined_image_sampler,
                    .name          = "uSrc",
                    .glsl_type     = Glsl_type::sampler_2d,
                    .stage_flags   = Shader_stage_flags::compute
                }
            },
            .debug_label       = erhe::utility::Debug_label{"block compressor layout"},
            .uses_texture_heap = false
        }
    );
    reserve_host_buffer(m_device, m_parameter_buffer, c_parameter_count * sizeof(std::uint32_t), Buffer_usage::uniform, "block compressor parameters");
}

auto Block_compressor_impl::compile(const Block_kernel& kernel, Program& program) -> bool
{
    ERHE_PROFILE_FUNCTION();

    Shader_resource parameter_block{
        m_device,
        Shader_resource::Block_create_info{
            .name          = kernel.parameters_name,
            .binding_point = static_cast<int>(c_parameter_binding),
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
    Shader_stages_prototype prototype = build_shader_stages(
        m_device,
        Shader_stages_create_info{
            .name              = kernel.name,
            .defines           = {{"blocks", "Blocks.data"}}, // an erhe block has an instance name, the body names the array alone
            .interface_blocks  = {&parameter_block, &output_block},
            .shaders           = {{Shader_type::compute_shader, std::string_view{source}}},
            .bind_group_layout = m_bind_group_layout.get()
        }
    );
    if (!prototype.is_valid()) {
        return false;
    }
    program.shader_stages = std::make_unique<Shader_stages>(m_device, std::move(prototype));
    program.pipeline      = std::make_unique<Compute_pipeline>(
        m_device,
        Compute_pipeline_data{
            .name              = kernel.name,
            .shader_stages     = program.shader_stages.get(),
            .bind_group_layout = m_bind_group_layout.get()
        }
    );
    return program.pipeline->is_valid();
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
    const Compute_pipeline&          pipeline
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
    static_assert((c_max_upload_rows % c_block_extent) == 0);
    reserve_pixel_texture(request.width, std::min(request.height, c_max_upload_rows));
    for (int y = 0; y < request.height; y += c_max_upload_rows) {
        const int rows = std::min(request.height - y, c_max_upload_rows);
        const Submit_status status = run(
            Dispatch{
                .kernel     = kernel,
                .pipeline   = pipeline,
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
    const Compute_pipeline&          pipeline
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
        Dispatch{
            .kernel     = kernel,
            .pipeline   = pipeline,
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

auto Block_compressor_impl::run(const Dispatch& dispatch) -> Submit_status
{
    const int         blocks_x         = get_block_count(dispatch.width);
    const int         blocks_y         = get_block_count(dispatch.height);
    const std::size_t block_byte_count =
        static_cast<std::size_t>(blocks_x) * static_cast<std::size_t>(blocks_y) *
        erhe::dataformat::get_block_size_bytes(dispatch.kernel.unorm_format);
    reserve_host_buffer(m_device, m_block_buffer, block_byte_count, Buffer_usage::storage, "block compressor blocks");

    std::array<std::uint32_t, c_parameter_count> parameters{
        static_cast<std::uint32_t>(dispatch.width),
        static_cast<std::uint32_t>(dispatch.height),
        static_cast<std::uint32_t>(blocks_x),
        dispatch.kernel.parameters[0].value,
        dispatch.kernel.parameters[1].value
    };
    write_buffer(*m_parameter_buffer, parameters.data(), sizeof(parameters));

    if (!dispatch.upload.empty()) {
        reserve_host_buffer(m_device, m_upload_buffer, dispatch.upload.size(), Buffer_usage::transfer_src, "block compressor upload");
        write_buffer(*m_upload_buffer, dispatch.upload.data(), dispatch.upload.size());
    }

    // Owned here, not by a device frame, which may end and retire while a worker still records.
    Command_buffer command_buffer{m_device, erhe::utility::Debug_label{"block compressor"}};
    command_buffer.begin();
    if (dispatch.upload.empty()) {
        // The caller's writer was submitted earlier, and its own barrier need not name compute reads.
        command_buffer.texture_barrier(
            dispatch.texture,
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
                .bytes_per_row   = static_cast<std::uintptr_t>(dispatch.width) * 4,
                .bytes_per_image = static_cast<std::uintptr_t>(dispatch.upload.size())
            },
            glm::ivec3{dispatch.width, dispatch.height, 1},
            Texture_location{.texture = &dispatch.texture, .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
        );
    }
    {
        Compute_command_encoder encoder = m_device.make_compute_command_encoder(command_buffer);
        encoder.set_bind_group_layout(m_bind_group_layout.get());
        encoder.set_compute_pipeline (dispatch.pipeline);
        encoder.set_sampled_image    (c_source_binding, dispatch.texture, *m_sampler);
        encoder.set_buffer           (Buffer_target::uniform, m_parameter_buffer.get(), 0, sizeof(parameters), c_parameter_binding);
        encoder.set_buffer           (Buffer_target::storage, m_block_buffer.get(),     0, block_byte_count,   c_block_binding);
        encoder.dispatch_compute(
            static_cast<std::uintptr_t>((blocks_x + c_kernel_group_extent - 1) / c_kernel_group_extent),
            static_cast<std::uintptr_t>((blocks_y + c_kernel_group_extent - 1) / c_kernel_group_extent),
            1
        );
    }
    command_buffer.buffer_barrier(*m_block_buffer, Buffer_usage_flag_bit_mask::storage_write | Buffer_usage_flag_bit_mask::compute_shader, Buffer_usage_flag_bit_mask::host_read);
    command_buffer.end();
    if (m_device.submit_command_buffer_and_wait(command_buffer) != Submit_status::completed) {
        return Submit_status::failed;
    }

    const std::span<std::byte>      mapped = m_block_buffer->map_bytes(0, block_byte_count);
    const std::uint8_t* const       blocks = reinterpret_cast<const std::uint8_t*>(mapped.data());
    dispatch.out_blocks.insert(dispatch.out_blocks.end(), blocks, blocks + block_byte_count);
    m_block_buffer->unmap();
    return Submit_status::completed;
}

} // namespace erhe::graphics
