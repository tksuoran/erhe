#include "texture_util.hpp"
#include "power_deluxe_log.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_verify/verify.hpp"

namespace power_deluxe {

auto Image::get_pixel(size_t x, size_t y) const -> glm::vec4
{
    ERHE_VERIFY(x < info.width);
    ERHE_VERIFY(y < info.height);
    const size_t       index = y * info.row_stride + x * 4;
    const std::uint8_t r_i   = static_cast<uint8_t>(data[index]);
    const std::uint8_t g_i   = static_cast<uint8_t>(data[index + 1]);
    const std::uint8_t b_i   = static_cast<uint8_t>(data[index + 2]);
    const std::uint8_t a_i   = static_cast<uint8_t>(data[index + 3]);
    const float        r     = static_cast<float>(r_i) / 255.0f;
    const float        g     = static_cast<float>(g_i) / 255.0f;
    const float        b     = static_cast<float>(b_i) / 255.0f;
    const float        a     = static_cast<float>(a_i) / 255.0f;
    return glm::vec4{r, g, b, a};
}

void Image::put_pixel(size_t x, size_t y, glm::vec4 color)
{
    ERHE_VERIFY(x < info.width);
    ERHE_VERIFY(y < info.height);
    const size_t index = y * info.row_stride + x * 4;
    data[index    ] = static_cast<uint8_t>(color.r * 255.0f);
    data[index + 1] = static_cast<uint8_t>(color.g * 255.0f);
    data[index + 2] = static_cast<uint8_t>(color.b * 255.0f);
    data[index + 3] = static_cast<uint8_t>(color.a * 255.0f);
}

auto load_png(const std::filesystem::path& path) -> Image
{
    const bool is_ok = erhe::file::check_is_existing_non_empty_regular_file("load_png", path);
    if (!is_ok) {
        return {};
    }

    Image image;
    erhe::graphics::Image_loader loader;

    const bool linear = false;
    if (!loader.open(path, image.info, linear)) {
        log_image->error("Unable to load image '{}'", erhe::file::to_string(path));
        return {};
    }

    const std::size_t byte_count = erhe::graphics::get_image_byte_count(image.info);
    if (byte_count == 0) {
        log_image->error("Unable to load image '{}': unsupported layout", erhe::file::to_string(path));
        return {};
    }
    image.data.resize(byte_count);

    const bool ok = loader.load(image.data);
    loader.close();
    if (!ok) {
        log_image->error("File PNG load error {}", erhe::file::to_string(path));
        return {};
    }
    return image;
}

auto load_tile_mask() -> Tile_mask
{
    const Image mask = load_png(erhe::file::get_resource_path("res/power_deluxe/mask.png"));
    if (mask.data.empty()) {
        log_image->error("The shape of the hexes cannot be loaded: check the working directory and ERHE_PNG_LIBRARY");
        std::abort();
    }
    if ((mask.info.width != Tile_shape::full_width) || (mask.info.height != Tile_shape::height)) {
        ERHE_FATAL("mask.png size mismatch");
    }
    Tile_mask tile_mask;
    for (std::size_t y = 0; y < Tile_shape::height; ++y) {
        for (std::size_t x = 0; x < Tile_shape::full_width; ++x) {
            const std::uint8_t red = mask.data[(y * mask.info.row_stride) + (x * 4)];
            tile_mask.set(x + (y * Tile_shape::full_width), red != 0);
        }
    }
    return tile_mask;
}

} // namespace power_deluxe
