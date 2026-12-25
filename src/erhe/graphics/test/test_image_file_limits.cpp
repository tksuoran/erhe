// What an image file may state (erhe_graphics/image_file_limits.hpp), and that the KTX2 and DDS
// loaders refuse a file whose header does not agree with the limits or with the size of the file.

#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_graphics/image_loader.hpp"
#include "erhe_graphics/ktx2_container.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::graphics::get_image_byte_count;
using erhe::graphics::get_image_file_layout_error;
using erhe::graphics::get_texture_extent_error;
using erhe::graphics::Image_file_layout;
using erhe::graphics::Image_info;
using erhe::graphics::Image_loader;
using erhe::graphics::max_pixel_file_extent;
using erhe::graphics::max_texture_file_extent;

void put_u32(std::vector<std::uint8_t>& bytes, const std::size_t offset, const std::uint32_t value)
{
    ASSERT_LE(offset + sizeof(value), bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void put_u64(std::vector<std::uint8_t>& bytes, const std::size_t offset, const std::uint64_t value)
{
    ASSERT_LE(offset + sizeof(value), bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

[[nodiscard]] auto opens(const std::vector<std::uint8_t>& file, Image_info& info) -> bool
{
    Image_loader loader;
    const bool ok = loader.open(
        std::span<const std::uint8_t>{file.data(), file.size()}, info, false,
        erhe::graphics::Transcode_format_preference::rgba8, erhe::graphics::Alpha_mode::premultiplied, erhe::graphics::Astc_support::native
    );
    loader.close();
    return ok;
}

[[nodiscard]] auto opens(const std::vector<std::uint8_t>& file) -> bool
{
    Image_info info{};
    return opens(file, info);
}

// Offsets in a KTX2 file (KTX 2.0 specification, "File Structure").
constexpr std::size_t ktx2_vk_format        = 12;
constexpr std::size_t ktx2_pixel_width      = 20;
constexpr std::size_t ktx2_pixel_height     = 24;
constexpr std::size_t ktx2_pixel_depth      = 28;
constexpr std::size_t ktx2_layer_count      = 32;
constexpr std::size_t ktx2_face_count       = 36;
constexpr std::size_t ktx2_level_count      = 40;
constexpr std::size_t ktx2_level_0_inflated = 80 + 16; // uncompressedByteLength of level 0

// 8 x 8 ASTC, levels 8x8, 4x4, 2x2, 1x1: 4 + 1 + 1 + 1 blocks.
[[nodiscard]] auto make_ktx2() -> std::vector<std::uint8_t>
{
    const std::vector<std::uint8_t> blocks(4 * 16, std::uint8_t{0xFFu});
    const std::span<const std::uint8_t> view{blocks.data(), blocks.size()};
    return erhe::graphics::write_ktx2_raw_blocks(
        erhe::graphics::Ktx2_raw_blocks_image{
            .format = Format::format_astc_4x4_srgb,
            .width  = 8,
            .height = 8,
            .levels = {view, view.first(16), view.first(16), view.first(16)}
        }
    );
}

[[nodiscard]] auto make_ktx2_with(const std::size_t offset, const std::uint32_t value) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> file = make_ktx2();
    put_u32(file, offset, value);
    return file;
}

// Offsets in a DDS file: the magic, then DDS_HEADER with DDS_PIXELFORMAT at 76.
constexpr std::size_t dds_header_size  = 4;
constexpr std::size_t dds_height       = 4 + 8;
constexpr std::size_t dds_width        = 4 + 12;
constexpr std::size_t dds_mipmap_count = 4 + 24;
constexpr std::size_t dds_pixel_format = 4 + 72;
constexpr std::size_t dds_data         = 128;

// 8 x 8 DXT1, levels 8x8, 4x4, 2x2, 1x1: 4 + 1 + 1 + 1 blocks of 8 bytes.
[[nodiscard]] auto make_dds() -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> file(dds_data + (7 * 8), std::uint8_t{0});
    std::memcpy(file.data(), "DDS ", 4);
    put_u32(file, dds_header_size,      124);
    put_u32(file, 4 + 4,                0x000A1007u); // caps, height, width, pixel format, mipmap count, linear size
    put_u32(file, dds_height,           8);
    put_u32(file, dds_width,            8);
    put_u32(file, dds_mipmap_count,     4);
    put_u32(file, dds_pixel_format,     32);
    put_u32(file, dds_pixel_format + 4, 4);           // DDPF_FOURCC
    std::memcpy(file.data() + dds_pixel_format + 8, "DXT1", 4);
    put_u32(file, 4 + 104,              0x00401008u); // complex, texture, mipmap
    for (std::size_t i = dds_data; i < file.size(); ++i) {
        file[i] = static_cast<std::uint8_t>(i);
    }
    return file;
}

[[nodiscard]] auto make_dds_with(const std::size_t offset, const std::uint32_t value) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> file = make_dds();
    put_u32(file, offset, value);
    return file;
}

void append_u32_big_endian(std::vector<std::uint8_t>& bytes, const std::uint32_t value)
{
    for (const int shift : {24, 16, 8, 0}) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
    }
}

void append_png_chunk(std::vector<std::uint8_t>& file, const std::string& type, const std::vector<std::uint8_t>& data)
{
    append_u32_big_endian(file, static_cast<std::uint32_t>(data.size()));
    const std::size_t begin = file.size();
    file.insert(file.end(), type.begin(), type.end());
    file.insert(file.end(), data.begin(), data.end());
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = begin; i < file.size(); ++i) {
        crc ^= file[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = ((crc & 1u) != 0) ? ((crc >> 1) ^ 0xedb88320u) : (crc >> 1);
        }
    }
    append_u32_big_endian(file, crc ^ 0xffffffffu);
}

// RGBA8, up to the start of the pixels
[[nodiscard]] auto make_png_header(const std::uint32_t width, const std::uint32_t height) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> file{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::vector<std::uint8_t> header;
    append_u32_big_endian(header, width);
    append_u32_big_endian(header, height);
    header.insert(header.end(), {8, 6, 0, 0, 0});
    append_png_chunk(file, "IHDR", header);
    append_png_chunk(file, "IDAT", {0x78, 0x01});
    return file;
}

// Gray, up to the end of the frame header
[[nodiscard]] auto make_jpeg_header(const std::uint32_t width, const std::uint32_t height) -> std::vector<std::uint8_t>
{
    return std::vector<std::uint8_t>{
        0xff, 0xd8,
        0xff, 0xc0, 0x00, 0x0b, 0x08,
        static_cast<std::uint8_t>(height >> 8), static_cast<std::uint8_t>(height & 0xffu),
        static_cast<std::uint8_t>(width  >> 8), static_cast<std::uint8_t>(width  & 0xffu),
        0x01, 0x01, 0x11, 0x00,
        0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00
    };
}

} // anonymous namespace

TEST(Image_file_limits, layout)
{
    EXPECT_TRUE (get_image_file_layout_error(Image_file_layout{.width = 1,     .height = 1}, max_texture_file_extent).empty());
    EXPECT_TRUE (get_image_file_layout_error(Image_file_layout{.width = 16384, .height = 16384, .level_count = 15}, max_texture_file_extent).empty());
    EXPECT_TRUE (get_image_file_layout_error(Image_file_layout{.width = 12,    .height = 8,     .level_count = 4}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 0,     .height = 1}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 1,     .height = 0}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 16385, .height = 1}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 1,     .height = 16385}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 12,    .height = 8,     .level_count = 5}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 12,    .height = 8,     .level_count = 0}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 4,     .height = 4,     .depth       = 2}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 4,     .height = 4,     .layer_count = 2}, max_texture_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 4,     .height = 4,     .face_count  = 6}, max_texture_file_extent).empty());

    EXPECT_TRUE (get_image_file_layout_error(Image_file_layout{.width = 65535, .height = 65535}, max_pixel_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 65536, .height = 1},     max_pixel_file_extent).empty());
    EXPECT_FALSE(get_image_file_layout_error(Image_file_layout{.width = 1,     .height = 65536}, max_pixel_file_extent).empty());
}

TEST(Image_file_limits, texture_extent)
{
    Image_info info{.width = 16384, .height = 16384, .depth = 1, .level_count = 1, .row_stride = 65536, .format = Format::format_8_vec4_unorm};
    EXPECT_EQ(get_texture_extent_error(info, 16384), "");
    info.height = 16385;
    const std::string error = get_texture_extent_error(info, 16384);
    EXPECT_NE(error.find("16384x16385"), std::string::npos) << error;
    EXPECT_NE(error.find("16384x16384"), std::string::npos) << error;
}

// The first 33 bytes of a PNG file state its size.
TEST(Image_file_limits, png_and_jpeg_take_the_extents_of_their_format)
{
    for (const std::uint32_t extent : {16384u, 16385u, 65535u}) {
        Image_info info{};
        ASSERT_TRUE(opens(make_png_header(extent, extent), info)) << extent;
        EXPECT_EQ(info.width,  static_cast<int>(extent));
        EXPECT_EQ(info.height, static_cast<int>(extent));
        EXPECT_EQ(static_cast<std::uint64_t>(get_image_byte_count(info)), std::uint64_t{4} * extent * extent);
    }
    EXPECT_FALSE(opens(make_png_header(65536, 1)));
    EXPECT_FALSE(opens(make_png_header(1, 65536)));

    Image_info info{};
    ASSERT_TRUE(opens(make_jpeg_header(65535, 16385), info));
    EXPECT_EQ(info.width,  65535);
    EXPECT_EQ(info.height, 16385);
}

TEST(Image_file_limits, byte_count)
{
    const Image_info rgba8{.width = 5, .height = 3, .depth = 1, .level_count = 1, .row_stride = 20, .format = Format::format_8_vec4_unorm};
    EXPECT_EQ(get_image_byte_count(rgba8), 60u);

    Image_info info = rgba8;
    info.row_stride = 24;
    EXPECT_EQ(get_image_byte_count(info), 0u) << "the rows are not tightly packed";

    info = rgba8;
    info.level_count = 3;
    EXPECT_EQ(get_image_byte_count(info), 60u + (2u * 1u * 4u) + 4u);
    info.level_count = 4;
    EXPECT_EQ(get_image_byte_count(info), 0u);

    info = rgba8;
    info.format = Format::format_undefined;
    EXPECT_EQ(get_image_byte_count(info), 0u);

    info = rgba8;
    info.width = -5;
    EXPECT_EQ(get_image_byte_count(info), 0u);

    // Past 32 bits.
    const Image_info largest{.width = 16384, .height = 16384, .depth = 1, .level_count = 1, .row_stride = 16384 * 16, .format = Format::format_32_vec4_float};
    EXPECT_EQ(static_cast<std::uint64_t>(get_image_byte_count(largest)), std::uint64_t{1} << 32);

    const Image_info blocks{.width = 12, .height = 8, .depth = 1, .level_count = 4, .row_stride = 48, .format = Format::format_astc_4x4_unorm};
    EXPECT_EQ(get_image_byte_count(blocks), (6u + 2u + 1u + 1u) * 16u);
}

TEST(Image_file_limits, ktx2_layout_outside_the_limits_is_refused)
{
    Image_info info{};
    ASSERT_TRUE(opens(make_ktx2(), info));
    EXPECT_EQ(info.level_count, 4);

    EXPECT_FALSE(opens(make_ktx2_with(ktx2_level_count,  5)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_level_count,  40)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_pixel_width,  0)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_pixel_width,  16385)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_pixel_height, 16385)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_pixel_depth,  2)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_layer_count,  2)));
    EXPECT_FALSE(opens(make_ktx2_with(ktx2_face_count,   6)));

    // The same check answers from the header alone.
    const std::vector<std::uint8_t> file = make_ktx2_with(ktx2_level_count, 40);
    erhe::graphics::Ktx2_container  container;
    EXPECT_EQ(
        erhe::graphics::parse_ktx2_prefix(std::span<const std::uint8_t>{file.data(), 80}, container),
        erhe::graphics::Ktx2_prefix_result::malformed
    );
}

TEST(Image_file_limits, ktx2_level_that_inflates_to_another_size_is_refused)
{
    std::vector<std::uint8_t> file = make_ktx2();
    put_u64(file, ktx2_level_0_inflated, 5 * 16);
    EXPECT_FALSE(opens(file)) << "raw blocks";

    put_u32(file, ktx2_vk_format, 0); // a Basis Universal file: 4 blocks take at most 64 bytes
    EXPECT_FALSE(opens(file)) << "Basis Universal";
}

TEST(Image_file_limits, ktx2_writer_refuses_more_levels_than_the_chain)
{
    const std::vector<std::uint8_t> blocks(16, std::uint8_t{0xFFu});
    const std::span<const std::uint8_t> view{blocks.data(), blocks.size()};
    EXPECT_TRUE(
        erhe::graphics::write_ktx2_raw_blocks(
            erhe::graphics::Ktx2_raw_blocks_image{.format = Format::format_astc_4x4_srgb, .width = 4, .height = 4, .levels = {view, view, view, view}}
        ).empty()
    );
}

TEST(Image_file_limits, load_refuses_a_buffer_that_is_too_small)
{
    for (const std::vector<std::uint8_t>& file : {make_ktx2(), make_dds()}) {
        Image_loader loader;
        Image_info   info{};
        ASSERT_TRUE(
            loader.open(
                std::span<const std::uint8_t>{file.data(), file.size()}, info, false,
                erhe::graphics::Transcode_format_preference::rgba8, erhe::graphics::Alpha_mode::premultiplied, erhe::graphics::Astc_support::native
            )
        );
        const std::size_t byte_count = get_image_byte_count(info);
        ASSERT_GT(byte_count, 0u);
        std::vector<std::uint8_t> pixels(byte_count, std::uint8_t{0});
        EXPECT_FALSE(loader.load(std::span<std::uint8_t>{pixels.data(), byte_count - 1}));
        EXPECT_TRUE (loader.load(std::span<std::uint8_t>{pixels.data(), byte_count}));
    }
}

TEST(Image_file_limits, dds_levels_are_read_in_order)
{
    const std::vector<std::uint8_t> file = make_dds();
    Image_loader loader;
    Image_info   info{};
    ASSERT_TRUE(loader.open(std::span<const std::uint8_t>{file.data(), file.size()}, info, false));
    EXPECT_EQ(info.width,       8);
    EXPECT_EQ(info.height,      8);
    EXPECT_EQ(info.level_count, 4);
    std::vector<std::uint8_t> pixels(get_image_byte_count(info));
    ASSERT_EQ(pixels.size(), file.size() - dds_data);
    ASSERT_TRUE(loader.load(std::span<std::uint8_t>{pixels.data(), pixels.size()}));
    EXPECT_EQ(std::memcmp(pixels.data(), file.data() + dds_data, pixels.size()), 0);
}

TEST(Image_file_limits, dds_header_that_does_not_fit_the_file_is_refused)
{
    ASSERT_TRUE(opens(make_dds()));

    std::vector<std::uint8_t> file = make_dds();
    file.pop_back();
    EXPECT_FALSE(opens(file)) << "one byte of the last level is missing";
    file.resize(dds_data);
    EXPECT_FALSE(opens(file)) << "no level data";
    file.resize(dds_data - 1);
    EXPECT_FALSE(opens(file)) << "the header is cut";
    file.resize(4);
    EXPECT_FALSE(opens(file)) << "the magic alone";

    EXPECT_FALSE(opens(make_dds_with(dds_header_size,  100)));
    EXPECT_FALSE(opens(make_dds_with(dds_mipmap_count, 5)));
    EXPECT_FALSE(opens(make_dds_with(dds_mipmap_count, 40)));
    EXPECT_FALSE(opens(make_dds_with(dds_width,        0)));
    EXPECT_FALSE(opens(make_dds_with(dds_width,        16)));
    EXPECT_FALSE(opens(make_dds_with(dds_width,        16385)));
    EXPECT_FALSE(opens(make_dds_with(dds_height,       16385)));
}
