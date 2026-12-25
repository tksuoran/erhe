#pragma once

#include "erhe_graphics/image_loader.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace editor {

// What a texture file load is for: a preview shows any file Image_loader
// decodes; a source (an import into a content library) refuses raw block KTX2,
// which is derived data (doc/editor/content_library.md "Importing texture files").
enum class Texture_file_use : unsigned int
{
    preview = 0,
    source
};

class Texture_file_decode
{
public:
    bool                       ok{false};
    std::string                error;  // why it is not ok
    erhe::graphics::Image_info info{};
    std::vector<std::uint8_t>  pixels; // empty when it is not ok
};

// Runs 'decode', which returns the error text or an empty one. What it throws is an error too,
// so a request always ends.
void settle_texture_file_decode(Texture_file_decode& out, const std::function<std::string(Texture_file_decode&)>& decode);

// False when there is no memory for the bytes.
[[nodiscard]] auto try_resize_pixels(std::vector<std::uint8_t>& pixels, std::size_t byte_count) -> bool;

// Any thread. max_texture_size is that of Device_info.
[[nodiscard]] auto decode_texture_file(
    const std::filesystem::path&                path,
    Texture_file_use                            use,
    erhe::graphics::Transcode_format_preference transcode_format_preference,
    int                                         max_texture_size
) -> Texture_file_decode;

} // namespace editor
