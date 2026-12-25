#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_graphics/image_loader.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <bit>

namespace erhe::graphics {

auto get_image_file_layout_error(const Image_file_layout& layout, const std::uint64_t max_extent) -> std::string
{
    if ((layout.width == 0) || (layout.height == 0) || (layout.width > max_extent) || (layout.height > max_extent)) {
        return fmt::format("unsupported dimensions {}x{} (1..{} supported)", layout.width, layout.height, max_extent);
    }
    if ((layout.depth != 1) || (layout.layer_count != 1) || (layout.face_count != 1)) {
        return fmt::format("not a single 2D image (depth {}, layers {}, faces {})", layout.depth, layout.layer_count, layout.face_count);
    }
    const std::uint64_t full_level_count = static_cast<std::uint64_t>(std::bit_width(std::max(layout.width, layout.height)));
    if ((layout.level_count == 0) || (layout.level_count > full_level_count)) {
        return fmt::format("{} levels, a {}x{} image has 1..{}", layout.level_count, layout.width, layout.height, full_level_count);
    }
    return {};
}

auto get_texture_extent_error(const Image_info& info, const int max_texture_size) -> std::string
{
    if ((info.width <= max_texture_size) && (info.height <= max_texture_size)) {
        return {};
    }
    return fmt::format("{}x{} is larger than the largest texture of the graphics device, {}x{}", info.width, info.height, max_texture_size, max_texture_size);
}

auto get_image_byte_count(const Image_info& info) -> std::size_t
{
    if ((info.width <= 0) || (info.height <= 0) || (info.depth <= 0) || (info.level_count <= 0) || (info.format == erhe::dataformat::Format::format_undefined)) {
        return 0;
    }
    const Image_file_layout layout{
        .width       = static_cast<std::uint64_t>(info.width),
        .height      = static_cast<std::uint64_t>(info.height),
        .depth       = static_cast<std::uint64_t>(info.depth),
        .level_count = static_cast<std::uint64_t>(info.level_count)
    };
    if (!get_image_file_layout_error(layout, max_pixel_file_extent).empty()) {
        return 0;
    }
    const std::size_t width  = static_cast<std::size_t>(info.width);
    const std::size_t height = static_cast<std::size_t>(info.height);
    if (!erhe::dataformat::is_block_compressed(info.format) && (info.level_count == 1)) {
        const std::size_t row_byte_count = width * erhe::dataformat::get_format_size_bytes(info.format);
        if ((info.row_stride <= 0) || (static_cast<std::size_t>(info.row_stride) != row_byte_count)) {
            return 0;
        }
    }
    return erhe::dataformat::get_mip_chain_byte_count(info.format, width, height, static_cast<std::size_t>(info.level_count));
}

} // namespace erhe::graphics
