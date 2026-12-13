#include "erhe_graphics/block_compression_validation.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/texture.hpp"

#include <fmt/format.h>

#include <cstddef>
#include <utility>

namespace erhe::graphics {

namespace {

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

// Empty when the pixels of the request can be encoded.
[[nodiscard]] auto find_pixel_source_error(const Block_compression_request& request) -> std::string
{
    if ((request.width <= 0) || (request.height <= 0)) {
        return "width and height must be positive";
    }
    const std::size_t byte_count = static_cast<std::size_t>(request.width) * static_cast<std::size_t>(request.height) * 4;
    if (request.pixels.size() < byte_count) {
        return fmt::format("{} pixel bytes, {} x {} RGBA8 needs {}", request.pixels.size(), request.width, request.height, byte_count);
    }
    return {};
}

// Empty when the texture level of the request can be encoded.
[[nodiscard]] auto find_texture_source_error(const Block_compression_request& request) -> std::string
{
    const Texture&                 texture        = *request.texture;
    const erhe::dataformat::Format texture_format = texture.get_pixelformat();
    if (texture.get_texture_type() != Texture_type::texture_2d) {
        return "the texture is not 2D";
    }
    if (texture.get_sample_count() > 1) {
        return "the texture is multisampled";
    }
    if (static_cast<int>(request.texture_level) >= texture.get_level_count()) {
        return "the level is out of range";
    }
    if ((texture.get_usage_mask() & Image_usage_flag_bit_mask::sampled) == 0) {
        return "the texture has no sampled usage";
    }
    if (
        erhe::dataformat::is_block_compressed(texture_format) ||
        !erhe::dataformat::has_color(texture_format) ||
        (erhe::dataformat::get_format_kind(texture_format) != erhe::dataformat::Format_kind::format_kind_float) ||
        is_scaled(texture_format)
    ) {
        return "the texture format is not an uncompressed normalized or float color format";
    }
    // The encoders take the sampled values as stored codes; an sRGB view would hand them linear values.
    if (erhe::dataformat::is_srgb(texture_format)) {
        return "an sRGB texture cannot be a source; give its RGBA8 codes as pixels";
    }
    return {};
}

} // anonymous namespace

auto make_block_compression_failure(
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

auto find_block_compression_error(
    const Block_compression_request& request,
    const Block_compression_target   target
) -> std::optional<Block_compression_result>
{
    const bool has_texture = (request.texture != nullptr);
    const bool has_pixels  = !request.pixels.empty();
    if (has_texture == has_pixels) {
        return make_block_compression_failure(request, Block_compression_status::invalid_source, "give either a texture or pixels");
    }
    if (target == Block_compression_target::not_encodable) {
        return make_block_compression_failure(request, Block_compression_status::unsupported_format, "the encoder cannot write this format");
    }
    std::string error = has_texture ? find_texture_source_error(request) : find_pixel_source_error(request);
    if (!error.empty()) {
        return make_block_compression_failure(request, Block_compression_status::invalid_source, std::move(error));
    }
    return {};
}

} // namespace erhe::graphics
