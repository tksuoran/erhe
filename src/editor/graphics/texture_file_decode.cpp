#include "graphics/texture_file_decode.hpp"

#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_graphics/ktx2_container.hpp"

#include <fmt/format.h>

#include <cstddef>
#include <exception>
#include <new>
#include <span>
#include <stdexcept>

namespace editor {

void settle_texture_file_decode(Texture_file_decode& out, const std::function<std::string(Texture_file_decode&)>& decode)
{
    try {
        out.error = decode(out);
    } catch (const std::exception& e) {
        out.error = fmt::format("decoding failed: {}", e.what());
    }
    out.ok = out.error.empty();
    if (!out.ok) {
        out.pixels = std::vector<std::uint8_t>{};
    }
}

auto try_resize_pixels(std::vector<std::uint8_t>& pixels, const std::size_t byte_count) -> bool
{
    try {
        pixels.resize(byte_count);
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
    return true;
}

auto decode_texture_file(
    const std::filesystem::path&                      path,
    const Texture_file_use                            use,
    const erhe::graphics::Transcode_format_preference transcode_format_preference,
    const int                                         max_texture_size
) -> Texture_file_decode
{
    Texture_file_decode result;
    settle_texture_file_decode(
        result,
        [&path, use, transcode_format_preference, max_texture_size](Texture_file_decode& out) -> std::string {
            if ((use == Texture_file_use::source) && erhe::graphics::is_ktx2_raw_blocks_file(path)) {
                return "a raw block KTX2 file is raw GPU block data, derived data that is not accepted as a texture source";
            }
            erhe::graphics::Image_loader loader;
            // A standalone image file carries no usage information, so it is
            // decoded as sRGB color data - the common case for the textures a
            // user browses. A normal / ORM map imported this way needs its
            // material slot to treat it as non-color data.
            const bool linear = false;
            if (!loader.open(path, out.info, linear, transcode_format_preference)) {
                return "could not decode image";
            }
            const std::size_t byte_count = erhe::graphics::get_image_byte_count(out.info);
            if (byte_count == 0) {
                return "image is empty";
            }
            const std::string extent_error = erhe::graphics::get_texture_extent_error(out.info, max_texture_size);
            if (!extent_error.empty()) {
                return extent_error;
            }
            out.pixels.resize(byte_count);
            if (!loader.load(std::span<std::uint8_t>{out.pixels.data(), out.pixels.size()})) {
                return "could not read image pixels";
            }
            return {};
        }
    );
    return result;
}

} // namespace editor
