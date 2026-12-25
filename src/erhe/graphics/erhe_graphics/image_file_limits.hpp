#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace erhe::graphics {

class Image_info;

// Largest width and height of a KTX2 or DDS file, whose levels go to the GPU as they are: the
// maximum of the Basis Universal transcoder, and the largest 2D texture of many GPUs.
constexpr std::uint64_t max_texture_file_extent = 16384;

// The same for a PNG, JPEG or NIE file, which a load can reduce (doc/erhe/graphics.md "Image file limits").
constexpr std::uint64_t max_pixel_file_extent = 65535;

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

// Why the loader of a container with this maximum extent opens no image of this layout; empty for a layout that fits.
[[nodiscard]] auto get_image_file_layout_error(const Image_file_layout& layout, std::uint64_t max_extent) -> std::string;

// Why an image cannot become a 2D texture of a device with this Device_info::max_texture_size; empty when it can.
[[nodiscard]] auto get_texture_extent_error(const Image_info& info, int max_texture_size) -> std::string;

// Bytes that Image_loader::load() writes for an opened image; 0 for an info that does not fit the
// limits or whose row stride is not that of tightly packed rows.
[[nodiscard]] auto get_image_byte_count(const Image_info& info) -> std::size_t;

} // namespace erhe::graphics
