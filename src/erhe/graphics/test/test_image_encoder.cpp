#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture.hpp"

#include <astcenc.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::graphics::Block_encode_format;
using erhe::graphics::Image_info;
using erhe::graphics::Image_reduction;
using erhe::graphics::Mip_edge;
using erhe::graphics::Mip_filter;
using erhe::graphics::Mip_filtering;

[[nodiscard]] auto make_info(const int width, const int height, const Format format) -> Image_info
{
    return Image_info{
        .width       = width,
        .height      = height,
        .depth       = 1,
        .level_count = 1,
        .row_stride  = width * 4,
        .format      = format
    };
}

// Smooth diagonal gradient, opaque.
[[nodiscard]] auto make_gradient(const int width, const int height) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            pixels.push_back(static_cast<std::uint8_t>((x * 255) / (width - 1)));
            pixels.push_back(static_cast<std::uint8_t>((y * 255) / (height - 1)));
            pixels.push_back(static_cast<std::uint8_t>(((x + y) * 255) / (width + height - 2)));
            pixels.push_back(255);
        }
    }
    return pixels;
}

TEST(Image_encoder, reduced_byte_count_is_the_mip_chain_of_the_result)
{
    const Image_info info = make_info(4096, 4096, Format::format_8_vec4_srgb);
    const int levels = erhe::graphics::get_texture_level_count(4096, 4096);
    EXPECT_EQ(
        erhe::graphics::get_reduced_byte_count(info, Image_reduction{}),
        erhe::dataformat::get_mip_chain_byte_count(Format::format_8_vec4_srgb, 4096, 4096, static_cast<std::size_t>(levels))
    );
    EXPECT_EQ(
        erhe::graphics::get_reduced_byte_count(info, Image_reduction{.encode_format = Block_encode_format::bc7, .downscale_levels = 1}),
        erhe::dataformat::get_mip_chain_byte_count(Format::format_bc7_srgb, 2048, 2048, static_cast<std::size_t>(levels - 1))
    );
}

TEST(Image_encoder, downscale_averages_unorm_linearly_and_srgb_in_linear_light)
{
    // 2x1 blocks of black and white: one halving gives one texel per pair.
    const std::vector<std::uint8_t> pixels{0, 0, 0, 0, 255, 255, 255, 255};
    for (const Format format : {Format::format_8_vec4_unorm, Format::format_8_vec4_srgb}) {
        Image_info                out_info{};
        std::vector<std::uint8_t> out_pixels;
        ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(2, 1, format), pixels, Image_reduction{.downscale_levels = 1}, out_info, out_pixels));
        EXPECT_EQ(out_info.width, 1);
        EXPECT_EQ(out_info.height, 1);
        EXPECT_EQ(out_info.level_count, 1);
        ASSERT_EQ(out_pixels.size(), std::size_t{4});
        // unorm: (0 + 255) / 2; sRGB: linear 0.5 encodes to 188. Alpha is linear in both.
        EXPECT_EQ(out_pixels[0], (format == Format::format_8_vec4_unorm) ? 128 : 188);
        EXPECT_EQ(out_pixels[3], 128);
    }
}

// A periodic RGBA8 pattern of period width x height, shifted by (shift_x, shift_y) texels.
[[nodiscard]] auto make_periodic(const int width, const int height, const int shift_x, const int shift_y) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    constexpr double two_pi = 6.283185307179586;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double u = static_cast<double>(x + shift_x) / static_cast<double>(width);
            const double v = static_cast<double>(y + shift_y) / static_cast<double>(height);
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (120.0 * std::sin(two_pi * 3.0 * u)))));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (120.0 * std::cos(two_pi * 5.0 * v)))));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (120.0 * std::sin(two_pi * ((2.0 * u) + (7.0 * v)))))));
            pixels.push_back(static_cast<std::uint8_t>(((x + shift_x + width) % 4) * 60));
        }
    }
    return pixels;
}

[[nodiscard]] auto max_difference(const std::vector<std::uint8_t>& lhs, const std::vector<std::uint8_t>& rhs) -> int
{
    int result = 0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        result = std::max(result, std::abs(static_cast<int>(lhs[i]) - static_cast<int>(rhs[i])));
    }
    return result;
}

// Level 1 of an image shifted by 2 texels, shifted back by 1 texel.
[[nodiscard]] auto unshift_level_1(const std::vector<std::uint8_t>& level, const int width, const int height) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> result(level.size());
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t src = ((static_cast<std::size_t>(y) * width) + static_cast<std::size_t>(x)) * 4;
            const std::size_t dst = ((static_cast<std::size_t>((y + 1) % height) * width) + static_cast<std::size_t>((x + 1) % width)) * 4;
            for (int c = 0; c < 4; ++c) {
                result[dst + c] = level[src + c];
            }
        }
    }
    return result;
}

TEST(Image_encoder, wrapped_levels_follow_a_shift_of_a_tiling_image)
{
    constexpr int width  = 64;
    constexpr int height = 32;
    for (const Format format : {Format::format_8_vec4_unorm, Format::format_8_vec4_srgb}) {
        const bool srgb = (format == Format::format_8_vec4_srgb);
        for (const Mip_filter filter : {Mip_filter::box, Mip_filter::kaiser}) {
            std::vector<std::vector<std::uint8_t>> levels;
            std::vector<std::vector<std::uint8_t>> shifted_levels;
            const Mip_filtering wrap{.filter = filter, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
            erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 0, 0), width, height, srgb, wrap, 2, levels);
            erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 2, 2), width, height, srgb, wrap, 2, shifted_levels);
            ASSERT_EQ(levels.size(), std::size_t{2});
            ASSERT_EQ(levels[1].size(), static_cast<std::size_t>(width / 2) * (height / 2) * 4);
            EXPECT_LE(max_difference(levels[1], unshift_level_1(shifted_levels[1], width / 2, height / 2)), 1);

            if (filter == Mip_filter::kaiser) {
                // Clamped edges see the other side of the tile differently once shifted.
                const Mip_filtering clamp{.filter = filter};
                erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 0, 0), width, height, srgb, clamp, 2, levels);
                erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 2, 2), width, height, srgb, clamp, 2, shifted_levels);
                EXPECT_GT(max_difference(levels[1], unshift_level_1(shifted_levels[1], width / 2, height / 2)), 1);
            }
        }
    }
}

TEST(Image_encoder, mip_chain_keeps_a_constant_image_and_halves_odd_sizes)
{
    constexpr int width  = 37;
    constexpr int height = 10;
    std::vector<std::uint8_t> pixels;
    for (int i = 0; i < width * height; ++i) {
        pixels.insert(pixels.end(), {200, 90, 17, 128});
    }
    for (const Mip_filter filter : {Mip_filter::box, Mip_filter::kaiser}) {
        for (const Mip_edge edge : {Mip_edge::clamp, Mip_edge::wrap, Mip_edge::mirror}) {
            std::vector<std::vector<std::uint8_t>> levels;
            erhe::graphics::make_rgba8_mip_chain(pixels, width, height, true, Mip_filtering{.filter = filter, .edge_u = edge, .edge_v = edge}, 0, levels);
            ASSERT_EQ(static_cast<int>(levels.size()), erhe::graphics::get_texture_level_count(width, height));
            int level_width  = width;
            int level_height = height;
            for (const std::vector<std::uint8_t>& level : levels) {
                ASSERT_EQ(level.size(), static_cast<std::size_t>(level_width) * level_height * 4);
                for (std::size_t i = 0; i < level.size(); i += 4) {
                    EXPECT_EQ(level[i + 0], 200);
                    EXPECT_EQ(level[i + 1], 90);
                    EXPECT_EQ(level[i + 2], 17);
                    EXPECT_EQ(level[i + 3], 128);
                }
                level_width  = std::max(1, level_width  / 2);
                level_height = std::max(1, level_height / 2);
            }
        }
    }
}

TEST(Image_encoder, bc7_encodes_the_full_mip_chain)
{
    const std::vector<std::uint8_t> pixels = make_gradient(64, 48);
    Image_info                out_info{};
    std::vector<std::uint8_t> out_pixels;
    const Image_reduction reduction{.encode_format = Block_encode_format::bc7};
    ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(64, 48, Format::format_8_vec4_srgb), pixels, reduction, out_info, out_pixels));
    EXPECT_EQ(out_info.format, Format::format_bc7_srgb);
    EXPECT_EQ(out_info.level_count, 7);
    EXPECT_EQ(out_pixels.size(), erhe::graphics::get_reduced_byte_count(make_info(64, 48, Format::format_8_vec4_srgb), reduction));

    std::vector<std::uint8_t> again;
    Image_info                again_info{};
    ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(64, 48, Format::format_8_vec4_srgb), pixels, reduction, again_info, again));
    EXPECT_EQ(out_pixels, again);
}

TEST(Image_encoder, astc_level_zero_decodes_close_to_the_source)
{
    constexpr int width  = 64;
    constexpr int height = 64;
    const std::vector<std::uint8_t> pixels = make_gradient(width, height);
    Image_info                out_info{};
    std::vector<std::uint8_t> out_pixels;
    const Image_reduction reduction{.encode_format = Block_encode_format::astc_4x4};
    ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(width, height, Format::format_8_vec4_unorm), pixels, reduction, out_info, out_pixels));
    EXPECT_EQ(out_info.format, Format::format_astc_4x4_unorm);
    EXPECT_EQ(out_info.level_count, 7);
    EXPECT_EQ(out_pixels.size(), erhe::graphics::get_reduced_byte_count(make_info(width, height, Format::format_8_vec4_unorm), reduction));

    astcenc_config config{};
    ASSERT_EQ(astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &config), ASTCENC_SUCCESS);
    astcenc_context* context = nullptr;
    ASSERT_EQ(astcenc_context_alloc(&config, 1, &context), ASTCENC_SUCCESS);
    std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4);
    void* slices[1] = { decoded.data() };
    astcenc_image image{.dim_x = width, .dim_y = height, .dim_z = 1, .data_type = ASTCENC_TYPE_U8, .data = slices};
    const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    const std::size_t level_0_bytes = static_cast<std::size_t>(width / 4) * (height / 4) * 16;
    EXPECT_EQ(astcenc_decompress_image(context, out_pixels.data(), level_0_bytes, &image, &swizzle, 0), ASTCENC_SUCCESS);
    astcenc_context_free(context);

    int max_error = 0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        max_error = std::max(max_error, std::abs(static_cast<int>(pixels[i]) - static_cast<int>(decoded[i])));
    }
    EXPECT_LE(max_error, 8);
}

} // anonymous namespace

