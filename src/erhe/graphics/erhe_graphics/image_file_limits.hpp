#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace erhe::graphics {

class Image_info;

// Largest width and height of an image file: the maximum of the Basis Universal transcoder, and the
// largest 2D texture of many GPUs (doc/erhe/graphics.md "Key Types").
constexpr std::uint64_t max_image_file_extent = 16384;

// What the header of an image file states. A count that the container does not have, or stores as 0, is 1.
class Image_file_layout
{
public:
    std::uint64_t width      {0};
    std::uint64_t height     {0};
    std::uint64_t depth      {1};
    std::uint64_t layer_count{1};
    std::uint64_t face_count {1};
    std::uint64_t level_count{1};
};

// Why no loader opens an image of this layout; empty for a layout that fits.
[[nodiscard]] auto get_image_file_layout_error(const Image_file_layout& layout) -> std::string;

// Bytes that Image_loader::load() writes for an opened image; 0 for an info that does not fit the
// limits or whose row stride is not that of tightly packed rows.
[[nodiscard]] auto get_image_byte_count(const Image_info& info) -> std::size_t;

} // namespace erhe::graphics
