#include "erhe_graphics/vulkan/vulkan_block_compressor.hpp"
#include "erhe_graphics/vulkan/vulkan_device.hpp"
#include "erhe_graphics/vulkan/vulkan_helpers.hpp"
#include "erhe_graphics/vulkan/vulkan_texture.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_profile/profile.hpp"

#include <mango/vulkan/allocator.hpp>
#include <mango/vulkan/texture_compressor.hpp>

#include <fmt/format.h>

#include <string>
#include <utility>

namespace erhe::graphics {

namespace {

[[nodiscard]] auto make_failure(
    const Block_compression_request& request,
    const Block_compression_status   status,
    std::string                      error
) -> Block_compression_result
{
    log_texture->warn(
        "Block compression to {} failed: {} ({})",
        erhe::dataformat::c_str(request.format), c_str(status), error
    );
    return Block_compression_result{
        .status = status,
        .format = request.format,
        .width  = request.width,
        .height = request.height,
        .blocks = {},
        .error  = std::move(error)
    };
}

[[nodiscard]] auto is_scaled(const erhe::dataformat::Format format) -> bool
{
    using erhe::dataformat::Format;
    switch (format) {
        case Format::format_8_scalar_uscaled:  case Format::format_8_scalar_sscaled:
        case Format::format_8_vec2_uscaled:    case Format::format_8_vec2_sscaled:
        case Format::format_8_vec3_uscaled:    case Format::format_8_vec3_sscaled:
        case Format::format_8_vec4_uscaled:    case Format::format_8_vec4_sscaled:
        case Format::format_16_scalar_uscaled: case Format::format_16_scalar_sscaled:
        case Format::format_16_vec2_uscaled:   case Format::format_16_vec2_sscaled:
        case Format::format_16_vec3_uscaled:   case Format::format_16_vec3_sscaled:
        case Format::format_16_vec4_uscaled:   case Format::format_16_vec4_sscaled:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] auto to_mango(const Block_compression_effort effort) -> mango::vulkan::CompressEffort
{
    switch (effort) {
        case Block_compression_effort::fast: return mango::vulkan::CompressEffort::Fast;
        case Block_compression_effort::high: return mango::vulkan::CompressEffort::High;
        default:                             return mango::vulkan::CompressEffort::High;
    }
}

[[nodiscard]] auto to_result(
    const Block_compression_request& request,
    mango::vulkan::CompressResult&&  mango_result
) -> Block_compression_result
{
    if (mango_result.status != mango::vulkan::TextureStatus::Ready) {
        return make_failure(request, Block_compression_status::failed, std::move(mango_result.error));
    }
    const erhe::dataformat::Format written = (mango_result.format != VK_FORMAT_UNDEFINED)
        ? to_erhe(mango_result.format)
        : request.format;
    return Block_compression_result{
        .status = Block_compression_status::ready,
        .format = written,
        .width  = static_cast<int>(mango_result.width),
        .height = static_cast<int>(mango_result.height),
        .blocks = std::move(mango_result.blocks),
        .error  = {}
    };
}

} // anonymous namespace

Block_compressor_impl::Block_compressor_impl(const Block_compressor_create_info& create_info)
    : m_device_impl{create_info.device.get_impl()}
{
    // Cheap (a command pool and a fence); each codec compiles its shaders on its first encode.
    m_allocator = std::make_unique<mango::vulkan::Allocator>(
        m_device_impl.get_allocator(),
        m_device_impl.get_vulkan_device()
    );

    Device_impl* const device_impl = &m_device_impl;
    mango::vulkan::TextureCompressorConfig config{};
    config.submit = [device_impl](
        VkQueue             queue,
        uint32_t            submit_count,
        const VkSubmitInfo* submits,
        VkFence             fence
    ) -> VkResult
    {
        const std::lock_guard<std::mutex> queue_lock{device_impl->get_queue_mutex()};
        return vkQueueSubmit(queue, submit_count, submits, fence);
    };

    m_compressor = std::make_unique<mango::vulkan::TextureCompressor>(
        m_device_impl.get_vulkan_physical_device(),
        m_device_impl.get_vulkan_device(),
        m_device_impl.get_graphics_queue(),
        m_device_impl.get_graphics_queue_family_index(),
        *m_allocator,
        config
    );
}

Block_compressor_impl::~Block_compressor_impl() noexcept
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_compressor.reset();
    m_allocator.reset();
}

auto Block_compressor_impl::is_available() const -> bool
{
    return true;
}

auto Block_compressor_impl::can_encode(const erhe::dataformat::Format format) const -> bool
{
    // erhe::dataformat names ASTC 4x4 only, the one footprint both efforts encode.
    const VkFormat vk_format = to_vulkan(format);
    return (vk_format != VK_FORMAT_UNDEFINED) && m_compressor->canEncode(vk_format);
}

auto Block_compressor_impl::compress(const Block_compression_request& request) -> Block_compression_result
{
    ERHE_PROFILE_FUNCTION();

    const bool has_texture = (request.texture != nullptr);
    const bool has_pixels  = !request.pixels.empty();
    if (has_texture == has_pixels) {
        return make_failure(request, Block_compression_status::invalid_source, "give either a texture or pixels");
    }
    if (!can_encode(request.format)) {
        return make_failure(request, Block_compression_status::unsupported_format, "the encoder cannot write this format");
    }

    const std::lock_guard<std::mutex> lock{m_mutex};
    return has_texture ? compress_texture(request) : compress_pixels(request);
}

auto Block_compressor_impl::compress_pixels(const Block_compression_request& request) -> Block_compression_result
{
    if ((request.width <= 0) || (request.height <= 0)) {
        return make_failure(request, Block_compression_status::invalid_source, "width and height must be positive");
    }
    const std::size_t byte_count = static_cast<std::size_t>(request.width) * static_cast<std::size_t>(request.height) * 4;
    if (request.pixels.size() < byte_count) {
        return make_failure(
            request, Block_compression_status::invalid_source,
            fmt::format("{} pixel bytes, {} x {} RGBA8 needs {}", request.pixels.size(), request.width, request.height, byte_count)
        );
    }

    // UNORM view: the codes are encoded unchanged, the target format names their color space.
    mango::vulkan::CompressRequest mango_request{};
    mango_request.format       = to_vulkan(request.format);
    mango_request.effort       = to_mango(request.effort);
    mango_request.output       = mango::vulkan::CompressOutput::Blocks;
    mango_request.width        = static_cast<uint32_t>(request.width);
    mango_request.height       = static_cast<uint32_t>(request.height);
    mango_request.pixels       = request.pixels.data();
    mango_request.stride       = 0;
    mango_request.pixelFormat  = VK_FORMAT_R8G8B8A8_UNORM;
    return to_result(request, m_compressor->compress(mango_request));
}

auto Block_compressor_impl::compress_texture(const Block_compression_request& request) -> Block_compression_result
{
    const Texture&                 texture        = *request.texture;
    const Texture_impl&            texture_impl   = texture.get_impl();
    const erhe::dataformat::Format texture_format = texture.get_pixelformat();
    if (texture.get_texture_type() != Texture_type::texture_2d) {
        return make_failure(request, Block_compression_status::invalid_source, "the texture is not 2D");
    }
    if (texture.get_sample_count() > 1) {
        return make_failure(request, Block_compression_status::invalid_source, "the texture is multisampled");
    }
    if (static_cast<int>(request.texture_level) >= texture.get_level_count()) {
        return make_failure(request, Block_compression_status::invalid_source, "the level is out of range");
    }
    if ((texture_impl.get_usage_mask() & Image_usage_flag_bit_mask::sampled) == 0) {
        return make_failure(request, Block_compression_status::invalid_source, "the texture has no sampled usage");
    }
    if (
        erhe::dataformat::is_block_compressed(texture_format) ||
        !erhe::dataformat::has_color(texture_format) ||
        (erhe::dataformat::get_format_kind(texture_format) != erhe::dataformat::Format_kind::format_kind_float) ||
        is_scaled(texture_format)
    ) {
        return make_failure(request, Block_compression_status::invalid_source, "the texture format is not an uncompressed normalized or float color format");
    }
    // The encoders take the sampled values as stored codes; an sRGB view would hand them linear values.
    if (erhe::dataformat::is_srgb(texture_format)) {
        return make_failure(request, Block_compression_status::invalid_source, "an sRGB texture cannot be a source; give its RGBA8 codes as pixels");
    }
    // Unlocked like every reader of the tracked layout: the caller is ordered after the recording thread.
    const VkImageLayout layout = texture_impl.get_layout(request.texture_level, 0);
    if (layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        return make_failure(
            request, Block_compression_status::invalid_source,
            fmt::format("the level is in {}, not SHADER_READ_ONLY_OPTIMAL", image_layout_str(layout))
        );
    }

    const VkDevice vulkan_device = m_device_impl.get_vulkan_device();
    const VkImageViewCreateInfo view_create_info{
        .sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext            = nullptr,
        .flags            = 0,
        .image            = texture_impl.get_vk_image(),
        .viewType         = VK_IMAGE_VIEW_TYPE_2D,
        .format           = to_vulkan(texture_format),
        .components       = {
            .r = VK_COMPONENT_SWIZZLE_IDENTITY,
            .g = VK_COMPONENT_SWIZZLE_IDENTITY,
            .b = VK_COMPONENT_SWIZZLE_IDENTITY,
            .a = VK_COMPONENT_SWIZZLE_IDENTITY
        },
        .subresourceRange = {
            .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel   = request.texture_level + static_cast<uint32_t>(texture_impl.get_view_base_level()),
            .levelCount     = 1,
            .baseArrayLayer = static_cast<uint32_t>(texture_impl.get_view_base_array_layer()),
            .layerCount     = 1
        }
    };
    VkImageView view = VK_NULL_HANDLE;
    const VkResult view_result = vkCreateImageView(vulkan_device, &view_create_info, nullptr, &view);
    if (view_result != VK_SUCCESS) {
        return make_failure(request, Block_compression_status::failed, fmt::format("vkCreateImageView failed with {}", static_cast<int>(view_result)));
    }

    mango::vulkan::CompressRequest mango_request{};
    mango_request.format       = to_vulkan(request.format);
    mango_request.effort       = to_mango(request.effort);
    mango_request.output       = mango::vulkan::CompressOutput::Blocks;
    mango_request.width        = static_cast<uint32_t>(texture.get_width (request.texture_level));
    mango_request.height       = static_cast<uint32_t>(texture.get_height(request.texture_level));
    mango_request.source       = texture_impl.get_vk_image();
    mango_request.sourceView   = view;

    // The encode has waited for its fence when compress() returns, so the view is idle.
    mango::vulkan::CompressResult mango_result = m_compressor->compress(mango_request);
    vkDestroyImageView(vulkan_device, view, nullptr);
    return to_result(request, std::move(mango_result));
}

} // namespace erhe::graphics
