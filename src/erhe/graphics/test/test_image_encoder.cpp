#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture.hpp"

#include <astcenc.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::graphics::Block_encode_format;
using erhe::graphics::Cpu_astc_effort;
using erhe::graphics::Image_info;
using erhe::graphics::Image_reduction;
using erhe::graphics::Mip_edge;
using erhe::graphics::Mip_filter;
using erhe::graphics::Mip_content;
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

TEST(Image_encoder, level_count_follows_the_largest_extent)
{
    EXPECT_EQ(erhe::graphics::get_texture_level_count(16, 4, 4), 5);
    EXPECT_EQ(erhe::graphics::get_texture_level_count(4, 16, 4), 5);
    EXPECT_EQ(erhe::graphics::get_texture_level_count(4, 4, 16), 5);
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
        for (const Mip_filter filter : {Mip_filter::box, Mip_filter::lanczos, Mip_filter::kaiser, Mip_filter::mitchell}) {
            std::vector<std::vector<std::uint8_t>> levels;
            std::vector<std::vector<std::uint8_t>> shifted_levels;
            const Mip_filtering wrap{.filter = filter, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
            erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 0, 0), width, height, srgb, wrap, 2, levels);
            erhe::graphics::make_rgba8_mip_chain(make_periodic(width, height, 2, 2), width, height, srgb, wrap, 2, shifted_levels);
            ASSERT_EQ(levels.size(), std::size_t{2});
            ASSERT_EQ(levels[1].size(), static_cast<std::size_t>(width / 2) * (height / 2) * 4);
            EXPECT_LE(max_difference(levels[1], unshift_level_1(shifted_levels[1], width / 2, height / 2)), 1);

            if (filter != Mip_filter::box) {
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
    for (const Mip_filter filter : {Mip_filter::box, Mip_filter::lanczos, Mip_filter::kaiser, Mip_filter::mitchell}) {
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
    erhe::graphics::Block_encoder encoder{erhe::graphics::Block_encoder::none};
    ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(64, 48, Format::format_8_vec4_srgb), pixels, reduction, again_info, again, nullptr, &encoder));
    EXPECT_EQ(encoder, erhe::graphics::Block_encoder::cpu);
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
    ASSERT_EQ(astcenc_context_alloc(&config, 1, &context, nullptr), ASTCENC_SUCCESS);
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

// Lanczos a = 3 at resizing step k, the kernel LANCIR designs.
[[nodiscard]] auto lanczos3(const double t) -> double
{
    constexpr double pi = 3.141592653589793;
    if (std::abs(t) >= 3.0) {
        return 0.0;
    }
    if (std::abs(t) < 1.0e-12) {
        return 1.0;
    }
    const double x = pi * t;
    return (std::sin(x) / x) * (std::sin(x / 3.0) / (x / 3.0));
}

// One halving of one channel of a wrapped image, from the kernel directly.
[[nodiscard]] auto reference_halving(
    const std::vector<std::uint8_t>& pixels,
    const int                        width,
    const int                        height,
    const int                        channel
) -> std::vector<std::uint8_t>
{
    constexpr double k     = 2.0;
    constexpr int    reach = 6; // 3 * k
    const int dst_width  = width  / 2;
    const int dst_height = height / 2;
    std::vector<std::uint8_t> result(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height));
    for (int dst_y = 0; dst_y < dst_height; ++dst_y) {
        for (int dst_x = 0; dst_x < dst_width; ++dst_x) {
            // LANCIR centers the kernel at ox + ((k - 1) / 2) + (k * i).
            const double center_x = (k * static_cast<double>(dst_x)) + ((k - 1.0) * 0.5);
            const double center_y = (k * static_cast<double>(dst_y)) + ((k - 1.0) * 0.5);
            const int    first_x  = static_cast<int>(std::floor(center_x)) - reach;
            const int    first_y  = static_cast<int>(std::floor(center_y)) - reach;
            double sum    = 0.0;
            double weight = 0.0;
            for (int y = first_y; y <= (first_y + (2 * reach)); ++y) {
                const double weight_y = lanczos3((static_cast<double>(y) - center_y) / k);
                const int    src_y    = ((y % height) + height) % height;
                for (int x = first_x; x <= (first_x + (2 * reach)); ++x) {
                    const double weight_x = lanczos3((static_cast<double>(x) - center_x) / k);
                    const int    src_x    = ((x % width) + width) % width;
                    const std::size_t index =
                        ((((static_cast<std::size_t>(src_y) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(src_x)) * 4) +
                         static_cast<std::size_t>(channel));
                    sum    += weight_y * weight_x * (static_cast<double>(pixels[index]) / 255.0);
                    weight += weight_y * weight_x;
                }
            }
            const double value = std::clamp(sum / weight, 0.0, 1.0);
            result[(static_cast<std::size_t>(dst_y) * static_cast<std::size_t>(dst_width)) + static_cast<std::size_t>(dst_x)] =
                static_cast<std::uint8_t>(std::lround(value * 255.0));
        }
    }
    return result;
}

TEST(Image_encoder, lanczos_level_matches_a_reference_halving)
{
    constexpr int    width  = 16;
    constexpr int    height = 16;
    constexpr double two_pi = 6.283185307179586;
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double u     = static_cast<double>(x) / static_cast<double>(width);
            const double v     = static_cast<double>(y) / static_cast<double>(height);
            const double value = 127.5 + (80.0 * std::sin(two_pi * ((2.0 * u) + v)));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(value)));
            pixels.push_back(0);
            pixels.push_back(0);
            pixels.push_back(255);
        }
    }
    const Mip_filtering wrap{.filter = Mip_filter::lanczos, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
    std::vector<std::vector<std::uint8_t>> levels;
    erhe::graphics::make_rgba8_mip_chain(pixels, width, height, false, wrap, 2, levels);
    ASSERT_EQ(levels.size(), std::size_t{2});

    const std::vector<std::uint8_t> reference = reference_halving(pixels, width, height, 0);
    ASSERT_EQ(reference.size(), static_cast<std::size_t>(width / 2) * (height / 2));
    int max_error = 0;
    for (std::size_t i = 0; i < reference.size(); ++i) {
        max_error = std::max(max_error, std::abs(static_cast<int>(levels[1][i * 4]) - static_cast<int>(reference[i])));
    }
    EXPECT_LE(max_error, 1);
}

TEST(Image_encoder, lanczos_levels_stay_in_range)
{
    constexpr int width  = 32;
    constexpr int height = 8;

    // A step edge: the texels the kernel does not reach keep the plateau value exactly.
    std::vector<std::uint8_t> step;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::uint8_t value = (x < (width / 2)) ? 20 : 230;
            step.insert(step.end(), {value, value, value, 255});
        }
    }
    std::vector<std::vector<std::uint8_t>> levels;
    const Mip_filtering clamp_edges{.filter = Mip_filter::lanczos};
    erhe::graphics::make_rgba8_mip_chain(step, width, height, false, clamp_edges, 2, levels);
    ASSERT_EQ(levels.size(), std::size_t{2});
    for (int x = 0; x <= 4; ++x) { // the kernel reaches 6 source texels from 2x + 0.5
        EXPECT_EQ(levels[1][static_cast<std::size_t>(x) * 4], 20);
    }
    for (int x = 11; x < (width / 2); ++x) {
        EXPECT_EQ(levels[1][static_cast<std::size_t>(x) * 4], 230);
    }

    // A Nyquist checkerboard reduces to its mean, so the normalized kernel keeps [0, 1].
    std::vector<std::uint8_t> checker;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::uint8_t value = (((x + y) % 2) == 0) ? 0 : 255;
            checker.insert(checker.end(), {value, value, value, 255});
        }
    }
    const Mip_filtering wrap{.filter = Mip_filter::lanczos, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
    erhe::graphics::make_rgba8_mip_chain(checker, width, height, false, wrap, 0, levels);
    ASSERT_EQ(static_cast<int>(levels.size()), erhe::graphics::get_texture_level_count(width, height));
    for (std::size_t i = 0; i < levels[1].size(); i += 4) {
        EXPECT_NEAR(static_cast<int>(levels[1][i]), 128, 2);
    }
}

// A step edge and a Nyquist checkerboard, of every filter: the plateaus the
// kernel does not reach keep their value, and the checkerboard is its mean.
TEST(Image_encoder, every_filter_keeps_plateaus_and_the_checkerboard_mean)
{
    constexpr int width  = 32;
    constexpr int height = 8;

    std::vector<std::uint8_t> step;
    std::vector<std::uint8_t> checker;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::uint8_t step_value    = (x < (width / 2)) ? 20 : 230;
            const std::uint8_t checker_value = (((x + y) % 2) == 0) ? 0 : 255;
            step.insert   (step.end(),    {step_value,    step_value,    step_value,    255});
            checker.insert(checker.end(), {checker_value, checker_value, checker_value, 255});
        }
    }

    for (const Mip_filter filter : {Mip_filter::box, Mip_filter::lanczos, Mip_filter::kaiser, Mip_filter::mitchell}) {
        std::vector<std::vector<std::uint8_t>> levels;
        const Mip_filtering clamp_edges{.filter = filter};
        erhe::graphics::make_rgba8_mip_chain(step, width, height, false, clamp_edges, 2, levels);
        ASSERT_EQ(levels.size(), std::size_t{2});
        for (int x = 0; x <= 4; ++x) { // the widest kernel reaches 8 source texels from 2x + 0.5
            EXPECT_EQ(levels[1][static_cast<std::size_t>(x) * 4], 20) << "filter " << static_cast<unsigned int>(filter);
        }
        for (int x = 11; x < (width / 2); ++x) {
            EXPECT_EQ(levels[1][static_cast<std::size_t>(x) * 4], 230) << "filter " << static_cast<unsigned int>(filter);
        }

        const Mip_filtering wrap{.filter = filter, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
        erhe::graphics::make_rgba8_mip_chain(checker, width, height, false, wrap, 0, levels);
        ASSERT_EQ(static_cast<int>(levels.size()), erhe::graphics::get_texture_level_count(width, height));
        for (std::size_t level = 1; level < levels.size(); ++level) {
            for (std::size_t i = 0; i < levels[level].size(); i += 4) {
                EXPECT_NEAR(static_cast<int>(levels[level][i]), 128, 2) << "filter " << static_cast<unsigned int>(filter) << " level " << level;
            }
        }
    }
}

// A smooth tiling field: period 8 texels, so a halving loses little of it.
[[nodiscard]] auto make_smooth(const int size) -> std::vector<std::uint8_t>
{
    constexpr double two_pi = 6.283185307179586;
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double u = static_cast<double>(x) / 8.0;
            const double v = static_cast<double>(y) / 8.0;
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (110.0 * std::sin(two_pi * u)))));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (110.0 * std::cos(two_pi * v)))));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(127.5 + (110.0 * std::sin(two_pi * (u + v))))));
            pixels.push_back(255);
        }
    }
    return pixels;
}

TEST(Image_encoder, kaiser_at_three_lobes_is_close_to_lanczos_at_three)
{
    constexpr int size = 32;
    const std::vector<std::uint8_t> pixels = make_smooth(size);
    std::vector<std::vector<std::uint8_t>> lanczos_levels;
    std::vector<std::vector<std::uint8_t>> kaiser_levels;
    const Mip_filtering lanczos{.filter = Mip_filter::lanczos, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
    const Mip_filtering kaiser {.filter = Mip_filter::kaiser,  .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
    erhe::graphics::make_rgba8_mip_chain(pixels, size, size, false, lanczos, 3, lanczos_levels);
    erhe::graphics::make_rgba8_mip_chain(pixels, size, size, false, kaiser,  3, kaiser_levels);
    ASSERT_EQ(lanczos_levels.size(), std::size_t{3});
    for (std::size_t level = 1; level < lanczos_levels.size(); ++level) {
        // The windows differ; the lobe count, which decides the result, does not.
        EXPECT_LE(max_difference(lanczos_levels[level], kaiser_levels[level]), 2) << "level " << level;
    }
}

TEST(Image_encoder, the_lobe_count_changes_the_level)
{
    constexpr int width  = 64;
    constexpr int height = 32;
    const std::vector<std::uint8_t> pixels = make_periodic(width, height, 0, 0);
    for (const Mip_filter filter : {Mip_filter::lanczos, Mip_filter::kaiser}) {
        std::vector<std::vector<std::uint8_t>> two_lobes;
        std::vector<std::vector<std::uint8_t>> three_lobes;
        Mip_filtering filtering{.filter = filter, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
        filtering.lobes = 2.0f;
        erhe::graphics::make_rgba8_mip_chain(pixels, width, height, false, filtering, 2, two_lobes);
        filtering.lobes = 3.0f;
        erhe::graphics::make_rgba8_mip_chain(pixels, width, height, false, filtering, 2, three_lobes);
        EXPECT_GT(max_difference(two_lobes[1], three_lobes[1]), 1) << "filter " << static_cast<unsigned int>(filter);
    }
}

// A tilted, tiling normal field: a constant one, or a sine height field's gradient.
[[nodiscard]] auto make_normal_field(const int size, const bool sine) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float nx = 0.5f;
            float ny = 0.2f;
            if (sine) {
                const float phase = 6.2831853f / 8.0f;
                nx = 0.6f * std::cos(phase * static_cast<float>(x));
                ny = 0.6f * std::sin(phase * static_cast<float>(y));
            }
            const float nz = std::sqrt(1.0f - (nx * nx) - (ny * ny));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(((0.5f * nx) + 0.5f) * 255.0f)));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(((0.5f * ny) + 0.5f) * 255.0f)));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(((0.5f * nz) + 0.5f) * 255.0f)));
            pixels.push_back(255);
        }
    }
    return pixels;
}

[[nodiscard]] auto texel_length(const std::vector<std::uint8_t>& level, const std::size_t texel) -> float
{
    float sum = 0.0f;
    for (std::size_t c = 0; c < 3; ++c) {
        const float n = ((static_cast<float>(level[(texel * 4) + c]) / 255.0f) * 2.0f) - 1.0f;
        sum += n * n;
    }
    return std::sqrt(sum);
}

[[nodiscard]] auto min_length(const std::vector<std::uint8_t>& level) -> float
{
    float result = 10.0f;
    for (std::size_t texel = 0; texel < (level.size() / 4); ++texel) {
        result = std::min(result, texel_length(level, texel));
    }
    return result;
}

[[nodiscard]] auto max_length_error(const std::vector<std::uint8_t>& level) -> float
{
    float result = 0.0f;
    for (std::size_t texel = 0; texel < (level.size() / 4); ++texel) {
        result = std::max(result, std::abs(texel_length(level, texel) - 1.0f));
    }
    return result;
}

TEST(Image_encoder, unit_vector_levels_stay_unit_length_where_color_levels_shorten)
{
    constexpr int   size  = 32;
    constexpr float bound = 2.0f / 255.0f; // a length moves by at most this when its three codes round
    for (const bool sine : {false, true}) {
        const std::vector<std::uint8_t> source = make_normal_field(size, sine);
        for (const Mip_filter filter : {Mip_filter::box, Mip_filter::lanczos, Mip_filter::kaiser, Mip_filter::mitchell}) {
            Mip_filtering unit{.content = Mip_content::unit_vector_xyz};
            Mip_filtering color{};
            unit.filter  = filter;
            color.filter = filter;
            unit.edge_u = unit.edge_v = color.edge_u = color.edge_v = Mip_edge::wrap;
            std::vector<std::vector<std::uint8_t>> unit_levels;
            std::vector<std::vector<std::uint8_t>> color_levels;
            erhe::graphics::make_rgba8_mip_chain(source, size, size, false, unit,  0, unit_levels);
            erhe::graphics::make_rgba8_mip_chain(source, size, size, false, color, 0, color_levels);
            ASSERT_EQ(unit_levels.size(), color_levels.size());
            for (std::size_t level = 0; level < unit_levels.size(); ++level) {
                EXPECT_LE(max_length_error(unit_levels[level]), bound) << "sine " << sine << " level " << level;
            }
            if (sine && (filter == Mip_filter::box)) {
                EXPECT_LT(min_length(color_levels[2]), 1.0f - (4.0f * bound));
            }
        }
    }
}

TEST(Image_encoder, unit_vector_xy_level_is_the_xyz_level_without_z)
{
    constexpr int size = 32;
    const std::vector<std::uint8_t> source = make_normal_field(size, true);
    Mip_filtering xyz{.content = Mip_content::unit_vector_xyz};
    Mip_filtering xy {.content = Mip_content::unit_vector_xy};
    xyz.edge_u = xyz.edge_v = xy.edge_u = xy.edge_v = Mip_edge::wrap;
    std::vector<std::vector<std::uint8_t>> xyz_levels;
    std::vector<std::vector<std::uint8_t>> xy_levels;
    erhe::graphics::make_rgba8_mip_chain(source, size, size, false, xyz, 0, xyz_levels);
    erhe::graphics::make_rgba8_mip_chain(source, size, size, false, xy,  0, xy_levels);
    ASSERT_EQ(xyz_levels.size(), xy_levels.size());
    for (std::size_t level = 0; level < xy_levels.size(); ++level) {
        for (std::size_t texel = 0; texel < (xy_levels[level].size() / 4); ++texel) {
            const std::uint8_t* a = &xyz_levels[level][texel * 4];
            const std::uint8_t* b = &xy_levels [level][texel * 4];
            EXPECT_EQ(a[0], b[0]);
            EXPECT_EQ(a[1], b[1]);
            EXPECT_EQ(b[2], 0);
            EXPECT_EQ(b[3], 255);
            const float x = ((static_cast<float>(b[0]) / 255.0f) * 2.0f) - 1.0f;
            const float y = ((static_cast<float>(b[1]) / 255.0f) * 2.0f) - 1.0f;
            const float z = std::sqrt(std::max(0.0f, 1.0f - (x * x) - (y * y)));
            const float z_code = ((z * 0.5f) + 0.5f) * 255.0f;
            EXPECT_LE(std::abs(z_code - static_cast<float>(a[2])), 2.0f) << "level " << level;
        }
    }
}

TEST(Image_encoder, unit_vector_sources_without_a_direction_write_the_flat_normal)
{
    constexpr int size = 4;
    std::vector<std::uint8_t> grey;
    std::vector<std::uint8_t> cancelling;
    std::vector<std::uint8_t> flat;
    for (int i = 0; i < (size * size); ++i) {
        const std::uint8_t cancel_x = ((i % 2) == 0) ? 255 : 1; // +x and -x average to zero
        grey.insert      (grey.end(),       {128, 128, 128, 255});
        cancelling.insert(cancelling.end(), {cancel_x, 128, 128, 255});
        flat.insert      (flat.end(),       {128, 128, 255, 255});
    }
    for (const Mip_content content : {Mip_content::unit_vector_xyz, Mip_content::unit_vector_xy}) {
        const Mip_filtering filtering{.content = content, .edge_u = Mip_edge::wrap, .edge_v = Mip_edge::wrap};
        const std::uint8_t flat_z = (content == Mip_content::unit_vector_xyz) ? 255 : 0;
        for (const std::vector<std::uint8_t>* source : {&grey, &cancelling, &flat}) {
            std::vector<std::vector<std::uint8_t>> levels;
            erhe::graphics::make_rgba8_mip_chain(*source, size, size, false, filtering, 0, levels);
            const std::size_t first = (source == &cancelling) ? 1 : 0; // level 0 of the cancelling source holds real vectors
            for (std::size_t level = first; level < levels.size(); ++level) {
                for (std::size_t texel = 0; texel < (levels[level].size() / 4); ++texel) {
                    EXPECT_EQ(levels[level][(texel * 4) + 0], 128);
                    EXPECT_EQ(levels[level][(texel * 4) + 1], 128);
                    EXPECT_EQ(levels[level][(texel * 4) + 2], flat_z);
                    EXPECT_EQ(levels[level][(texel * 4) + 3], 255);
                }
            }
        }
    }
}

using erhe::graphics::Mip_roughness_widening;

[[nodiscard]] auto normal_code(const float n) -> std::uint8_t
{
    return static_cast<std::uint8_t>(std::lround(((0.5f * n) + 0.5f) * 255.0f));
}

// A normal field with the tilt of texel (x, y) from the callback, as an RGBA8 image.
template <typename Tilt>
[[nodiscard]] auto make_tilted_field(const int size, const Tilt& tilt) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float nx = 0.0f;
            float ny = 0.0f;
            tilt(x, y, nx, ny);
            const float nz = std::sqrt(std::max(0.0f, 1.0f - (nx * nx) - (ny * ny)));
            pixels.push_back(normal_code(nx));
            pixels.push_back(normal_code(ny));
            pixels.push_back(normal_code(nz));
            pixels.push_back(255);
        }
    }
    return pixels;
}

// Roughness (G) of a constant value; R, B, A are other constants.
[[nodiscard]] auto make_roughness_image(const int size, const std::uint8_t g) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    for (int i = 0; i < (size * size); ++i) {
        pixels.push_back(200); pixels.push_back(g); pixels.push_back(40); pixels.push_back(255);
    }
    return pixels;
}

[[nodiscard]] auto make_noise_normals(const int size) -> std::vector<std::uint8_t>
{
    std::uint32_t state = 12345u;
    return make_tilted_field(size, [&state](const int, const int, float& nx, float& ny) {
        state = (state * 1664525u) + 1013904223u;
        const float angle = 6.2831853f * (static_cast<float>(state >> 8) / 16777216.0f);
        state = (state * 1664525u) + 1013904223u;
        const float tilt  = 0.7f * (static_cast<float>(state >> 8) / 16777216.0f);
        nx = tilt * std::cos(angle);
        ny = tilt * std::sin(angle);
    });
}

[[nodiscard]] auto make_chain(
    const std::vector<std::uint8_t>& image,
    const int                        size,
    const Mip_roughness_widening&    widening
) -> std::vector<std::vector<std::uint8_t>>
{
    std::vector<std::vector<std::uint8_t>> levels;
    erhe::graphics::make_rgba8_mip_chain(image, size, size, false, Mip_filtering{}, 0, levels, widening);
    return levels;
}

[[nodiscard]] auto make_widening(const std::vector<std::uint8_t>& normals, const float scale, const float factor, const float strength) -> Mip_roughness_widening
{
    return Mip_roughness_widening{
        .unit_vectors     = normals,
        .vector_xy_scale  = scale,
        .channel          = 1,
        .roughness_factor = factor,
        .strength         = strength
    };
}

[[nodiscard]] auto channel_sum(const std::vector<std::uint8_t>& level, const std::size_t channel) -> long
{
    long sum = 0;
    for (std::size_t i = channel; i < level.size(); i += 4) {
        sum += level[i];
    }
    return sum;
}

TEST(Image_encoder, widening_keeps_the_bytes_where_the_normals_do_not_spread)
{
    constexpr int size = 512;
    const std::vector<std::vector<std::uint8_t>> normal_fields = {
        make_tilted_field(size, [](const int, const int, float&, float&) {}),
        make_tilted_field(size, [](const int, const int, float& nx, float& ny) { nx = 0.5f; ny = 0.2f; }),
        make_tilted_field(size, [](const int, const int, float& nx, float& ny) { nx = -0.3f; ny = 0.6f; }),
        make_tilted_field(size, [](const int, const int, float& nx, float& ny) { nx = 0.05f; ny = -0.01f; })
    };
    for (const std::uint8_t g : std::initializer_list<std::uint8_t>{0, 1, 5, 77, 255}) {
        const std::vector<std::uint8_t> image = make_roughness_image(size, g);
        const std::vector<std::vector<std::uint8_t>> plain = make_chain(image, size, {});
        for (std::size_t field = 0; field < normal_fields.size(); ++field) {
            for (const float scale : {1.0f, 2.0f}) {
                const std::vector<std::vector<std::uint8_t>> widened = make_chain(image, size, make_widening(normal_fields[field], scale, 1.0f, 1.0f));
                ASSERT_EQ(plain.size(), widened.size());
                for (std::size_t level = 0; level < plain.size(); ++level) {
                    EXPECT_EQ(plain[level], widened[level]) << "g " << static_cast<int>(g) << " field " << field << " scale " << scale << " level " << level;
                }
            }
        }
    }
}

// The length of a mean of equal normals rounds below one for a third of these directions.
TEST(Image_encoder, widening_keeps_a_mirror_for_every_constant_normal)
{
    constexpr int size = 4;
    const std::vector<std::uint8_t>              mirror = make_roughness_image(size, 0);
    const std::vector<std::vector<std::uint8_t>> plain  = make_chain(mirror, size, {});
    for (int y = -9; y <= 9; ++y) {
        for (int x = -9; x <= 9; ++x) {
            const float tilt_x = 0.07f * static_cast<float>(x);
            const float tilt_y = 0.07f * static_cast<float>(y);
            const std::vector<std::uint8_t> normals = make_tilted_field(size, [tilt_x, tilt_y](const int, const int, float& nx, float& ny) { nx = tilt_x; ny = tilt_y; });
            for (const float scale : {1.0f, 2.0f}) {
                EXPECT_EQ(plain, make_chain(mirror, size, make_widening(normals, scale, 1.0f, 1.0f))) << "normal " << tilt_x << ", " << tilt_y << " scale " << scale;
            }
        }
    }
}

// One code between two normals is spread, not rounding.
TEST(Image_encoder, widening_sees_one_code_of_spread)
{
    constexpr int size = 4;
    const std::vector<std::uint8_t>              mirror = make_roughness_image(size, 0);
    std::vector<std::uint8_t>                    normals;
    for (int i = 0; i < (size * size); ++i) {
        normals.push_back(static_cast<std::uint8_t>(128 + (i % 2))); normals.push_back(128); normals.push_back(255); normals.push_back(255);
    }
    const std::vector<std::vector<std::uint8_t>> widened = make_chain(mirror, size, make_widening(normals, 1.0f, 1.0f, 1.0f));
    EXPECT_GT(widened[1][1], 0);
}

TEST(Image_encoder, widening_two_opposite_normals_gives_the_formula_at_level_one)
{
    constexpr int   size  = 16;
    constexpr float angle = 0.34906585f; // 20 degrees
    const std::vector<std::uint8_t> normals = make_tilted_field(size, [angle](const int x, const int, float& nx, float&) {
        nx = ((x % 2) == 0) ? std::sin(angle) : -std::sin(angle);
    });
    const std::vector<std::uint8_t> image = make_roughness_image(size, 77);
    for (const float factor : {1.0f, 0.8f}) {
        const std::vector<std::vector<std::uint8_t>> levels = make_chain(image, size, make_widening(normals, 1.0f, factor, 1.0f));
        // r from the 8-bit normals the chain reads
        float mean[3] = {0.0f, 0.0f, 0.0f};
        for (int x = 0; x < 2; ++x) {
            float n[3];
            for (int c = 0; c < 3; ++c) {
                n[c] = (2.0f * static_cast<float>(normals[(static_cast<std::size_t>(x) * 4) + static_cast<std::size_t>(c)]) / 255.0f) - 1.0f;
            }
            const float length = std::sqrt((n[0] * n[0]) + (n[1] * n[1]) + (n[2] * n[2]));
            for (int c = 0; c < 3; ++c) {
                mean[c] += 0.5f * n[c] / length;
            }
        }
        const float r     = std::sqrt((mean[0] * mean[0]) + (mean[1] * mean[1]) + (mean[2] * mean[2]));
        const float kappa = ((3.0f * r) - (r * r * r)) / (1.0f - (r * r));
        const float g     = 77.0f / 255.0f;
        const float alpha = (factor * g) * (factor * g);
        const float alpha_p = std::min(1.0f, std::sqrt((alpha * alpha) + (1.0f / kappa)));
        const float g_p   = std::min(1.0f, std::sqrt(alpha_p) / factor);
        const int   expected = static_cast<int>(std::lround(g_p * 255.0f));
        EXPECT_GT(expected, 77);
        EXPECT_LE(std::abs(static_cast<int>(levels[1][1]) - expected), 1) << "factor " << factor << " expected " << expected << " got " << static_cast<int>(levels[1][1]);
        EXPECT_EQ(levels[0], image);
    }
}

TEST(Image_encoder, widening_noise_only_raises_levels_below_zero)
{
    constexpr int size = 32;
    const std::vector<std::uint8_t> normals = make_noise_normals(size);
    const std::vector<std::uint8_t> image   = make_roughness_image(size, 77);
    const std::vector<std::vector<std::uint8_t>> plain  = make_chain(image, size, {});
    const std::vector<std::vector<std::uint8_t>> widened = make_chain(image, size, make_widening(normals, 1.0f, 1.0f, 1.0f));
    ASSERT_EQ(plain.size(), widened.size());
    EXPECT_EQ(plain[0], widened[0]);
    for (std::size_t level = 1; level < plain.size(); ++level) {
        for (std::size_t i = 0; i < plain[level].size(); i += 4) {
            EXPECT_GE(widened[level][i + 1], plain[level][i + 1]);
            EXPECT_EQ(widened[level][i], plain[level][i]);
            EXPECT_EQ(widened[level][i + 2], plain[level][i + 2]);
        }
        EXPECT_GT(channel_sum(widened[level], 1), channel_sum(plain[level], 1)) << "level " << level;
    }
}

TEST(Image_encoder, widening_with_no_strength_or_no_factor_changes_nothing)
{
    constexpr int size = 32;
    const std::vector<std::uint8_t> normals = make_noise_normals(size);
    const std::vector<std::uint8_t> image   = make_roughness_image(size, 77);
    const std::vector<std::vector<std::uint8_t>> plain = make_chain(image, size, {});
    EXPECT_EQ(plain, make_chain(image, size, make_widening(normals, 1.0f, 1.0f, 0.0f)));
    EXPECT_EQ(plain, make_chain(image, size, make_widening(normals, 1.0f, 0.0f, 1.0f)));
}

TEST(Image_encoder, widening_grows_with_the_normal_scale)
{
    constexpr int size = 32;
    const std::vector<std::uint8_t> normals = make_noise_normals(size);
    const std::vector<std::uint8_t> image   = make_roughness_image(size, 40);
    const std::vector<std::vector<std::uint8_t>> one = make_chain(image, size, make_widening(normals, 1.0f, 1.0f, 1.0f));
    const std::vector<std::vector<std::uint8_t>> two = make_chain(image, size, make_widening(normals, 2.0f, 1.0f, 1.0f));
    for (std::size_t level = 1; level < one.size(); ++level) {
        EXPECT_GT(channel_sum(two[level], 1), channel_sum(one[level], 1)) << "level " << level;
    }
}

TEST(Image_encoder, widening_a_smooth_field_adds_only_the_quantization)
{
    constexpr int size = 512;
    const std::vector<std::uint8_t> normals = make_tilted_field(size, [](const int x, const int y, float& nx, float& ny) {
        const float phase = 6.2831853f / static_cast<float>(size);
        nx = 0.2f * std::cos(phase * static_cast<float>(x));
        ny = 0.2f * std::sin(phase * static_cast<float>(y));
    });
    const std::vector<std::uint8_t> image = make_roughness_image(size, 26); // g 0.1
    const std::vector<std::vector<std::uint8_t>> plain   = make_chain(image, size, {});
    const std::vector<std::vector<std::uint8_t>> widened = make_chain(image, size, make_widening(normals, 1.0f, 1.0f, 1.0f));
    // Levels 1 and 2 cover 2 and 4 texels of a 256 texel period; coarser levels hold real spread.
    int worst = 0;
    for (std::size_t level = 1; level <= 2; ++level) {
        for (std::size_t i = 1; i < plain[level].size(); i += 4) {
            worst = std::max(worst, static_cast<int>(widened[level][i]) - static_cast<int>(plain[level][i]));
        }
    }
    EXPECT_LE(worst, 2) << "worst added codes " << worst;
}

// Two channel normal map of a bumpy height field: X in R, Y in G, B zero (the layout of the normal bakes).
[[nodiscard]] auto make_two_channel_normals(const int size) -> std::vector<std::uint8_t>
{
    constexpr double two_pi = 6.283185307179586;
    const double     scale  = 128.0 / static_cast<double>(size);
    std::vector<std::uint8_t> pixels;
    pixels.reserve(static_cast<std::size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double fx = two_pi * static_cast<double>(x) * scale / 32.0;
            const double fy = two_pi * static_cast<double>(y) * scale / 48.0;
            const double dx = 1.5 * std::cos(fx) * std::cos(fy);
            const double dy = -1.5 * std::sin(fx) * std::sin(fy) * (32.0 / 48.0);
            const double length = std::sqrt((dx * dx) + (dy * dy) + 1.0);
            pixels.push_back(static_cast<std::uint8_t>(std::lround(((-dx / length * 0.5) + 0.5) * 255.0)));
            pixels.push_back(static_cast<std::uint8_t>(std::lround(((-dy / length * 0.5) + 0.5) * 255.0)));
            pixels.push_back(0);
            pixels.push_back(255);
        }
    }
    return pixels;
}

[[nodiscard]] auto make_constant_image(const int size, const std::uint8_t value) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4, value);
    return pixels;
}

// One BC4 block (8 bytes) of 16 values; the 8 value mode (red0 > red1) and the 6 value mode.
void decode_bc4_block(const std::uint8_t* block, std::uint8_t out[16])
{
    const int r0 = block[0];
    const int r1 = block[1];
    int palette[8];
    palette[0] = r0;
    palette[1] = r1;
    if (r0 > r1) {
        for (int i = 1; i < 7; ++i) {
            palette[1 + i] = (((7 - i) * r0) + (i * r1) + 3) / 7;
        }
    } else {
        for (int i = 1; i < 5; ++i) {
            palette[1 + i] = (((5 - i) * r0) + (i * r1) + 2) / 5;
        }
        palette[6] = 0;
        palette[7] = 255;
    }
    std::uint64_t indices = 0;
    for (int i = 0; i < 6; ++i) {
        indices |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = static_cast<std::uint8_t>(palette[(indices >> (3 * i)) & 7u]);
    }
}

// Level 0 of a BC5 (two blocks per 4 x 4, R then G) or BC4 chain as RGBA8 with the missing channels zero.
[[nodiscard]] auto decode_bc45_level_0(const std::vector<std::uint8_t>& blocks, const int width, const int height, const Block_encode_format encode_format) -> std::vector<std::uint8_t>
{
    const bool bc5 = (encode_format == Block_encode_format::bc5);
    std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4, 0);
    const int         block_columns = (width + 3) / 4;
    const std::size_t block_bytes   = bc5 ? 16 : 8;
    for (int block_row = 0; block_row < ((height + 3) / 4); ++block_row) {
        for (int block_column = 0; block_column < block_columns; ++block_column) {
            const std::uint8_t* block = &blocks[((static_cast<std::size_t>(block_row) * block_columns) + block_column) * block_bytes];
            std::uint8_t red[16];
            std::uint8_t green[16] = {};
            decode_bc4_block(block, red);
            if (bc5) {
                decode_bc4_block(block + 8, green);
            }
            for (int texel = 0; texel < 16; ++texel) {
                const int x = (block_column * 4) + (texel % 4);
                const int y = (block_row    * 4) + (texel / 4);
                if ((x < width) && (y < height)) {
                    std::uint8_t* out = &decoded[((static_cast<std::size_t>(y) * width) + x) * 4];
                    out[0] = red[texel];
                    out[1] = green[texel];
                    out[3] = 255;
                }
            }
        }
    }
    return decoded;
}

// PSNR over the first channel_count channels of RGBA8 images.
[[nodiscard]] auto channel_psnr(const std::vector<std::uint8_t>& reference, const std::vector<std::uint8_t>& decoded, const std::size_t channel_count) -> double
{
    double      squared_error = 0.0;
    std::size_t sample_count  = 0;
    for (std::size_t texel = 0; (texel * 4) < reference.size(); ++texel) {
        for (std::size_t channel = 0; channel < channel_count; ++channel) {
            const double difference = static_cast<double>(reference[(texel * 4) + channel]) - static_cast<double>(decoded[(texel * 4) + channel]);
            squared_error += difference * difference;
            ++sample_count;
        }
    }
    if (squared_error == 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    return 10.0 * std::log10((255.0 * 255.0) / (squared_error / static_cast<double>(sample_count)));
}

class Astc_decoder
{
public:
    Astc_decoder()
    {
        astcenc_config config{};
        EXPECT_EQ(astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &config), ASTCENC_SUCCESS);
        EXPECT_EQ(astcenc_context_alloc(&config, 1, &m_context, nullptr), ASTCENC_SUCCESS);
    }
    ~Astc_decoder() noexcept { astcenc_context_free(m_context); }
    Astc_decoder(const Astc_decoder&) = delete;
    Astc_decoder& operator=(const Astc_decoder&) = delete;

    [[nodiscard]] auto decode_level_0(const std::vector<std::uint8_t>& blocks, const int width, const int height) -> std::vector<std::uint8_t>
    {
        std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4);
        void* slices[1] = { decoded.data() };
        astcenc_image image{.dim_x = static_cast<unsigned int>(width), .dim_y = static_cast<unsigned int>(height), .dim_z = 1, .data_type = ASTCENC_TYPE_U8, .data = slices};
        const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
        const std::size_t level_0_bytes = static_cast<std::size_t>((width + 3) / 4) * static_cast<std::size_t>((height + 3) / 4) * 16;
        EXPECT_EQ(astcenc_decompress_image(m_context, blocks.data(), level_0_bytes, &image, &swizzle, 0), ASTCENC_SUCCESS);
        return decoded;
    }

    // Share of the level 0 blocks that are dual plane blocks (astcenc_get_block_info()).
    [[nodiscard]] auto get_dual_plane_share(const std::vector<std::uint8_t>& blocks, const int width, const int height) -> double
    {
        const std::size_t block_count = static_cast<std::size_t>((width + 3) / 4) * static_cast<std::size_t>((height + 3) / 4);
        std::size_t dual = 0;
        for (std::size_t i = 0; i < block_count; ++i) {
            astcenc_block_info info{};
            EXPECT_EQ(astcenc_get_block_info(m_context, &blocks[i * 16], &info), ASTCENC_SUCCESS);
            if ((info.profile != ASTCENC_PRF_LDR) && (info.profile != ASTCENC_PRF_LDR_SRGB)) {
                continue;
            }
            if (!info.is_constant_block && info.is_dual_plane_block) {
                ++dual;
            }
        }
        return static_cast<double>(dual) / static_cast<double>(block_count);
    }

private:
    astcenc_context* m_context{nullptr};
};

[[nodiscard]] auto reduce_to(
    const std::vector<std::uint8_t>& pixels,
    const int                        size,
    const Image_reduction&           reduction,
    Image_info&                      out_info,
    std::vector<std::uint8_t>&       out_pixels
) -> bool
{
    return erhe::graphics::reduce_rgba8_image(make_info(size, size, Format::format_8_vec4_unorm), pixels, reduction, out_info, out_pixels);
}

TEST(Image_encoder, bc5_and_bc4_chains_have_the_reduced_size_and_level_count)
{
    // 48 x 36: edge blocks and odd levels (clamped past the edge).
    constexpr int width  = 48;
    constexpr int height = 36;
    const std::vector<std::uint8_t> pixels = make_gradient(width, height);
    for (const Block_encode_format encode_format : {Block_encode_format::bc5, Block_encode_format::bc4}) {
        const Image_reduction reduction{.encode_format = encode_format};
        Image_info                out_info{};
        std::vector<std::uint8_t> out_pixels;
        ASSERT_TRUE(erhe::graphics::reduce_rgba8_image(make_info(width, height, Format::format_8_vec4_unorm), pixels, reduction, out_info, out_pixels));
        EXPECT_EQ(out_info.format, (encode_format == Block_encode_format::bc5) ? Format::format_bc5_unorm : Format::format_bc4_unorm);
        EXPECT_EQ(out_info.level_count, erhe::graphics::get_texture_level_count(width, height));
        EXPECT_EQ(out_pixels.size(), erhe::graphics::get_reduced_byte_count(make_info(width, height, Format::format_8_vec4_unorm), reduction));
    }
}

TEST(Image_encoder, bc5_and_bc4_level_zero_decode_close_to_the_source)
{
    constexpr int size = 128;
    const std::vector<std::uint8_t> pixels = make_two_channel_normals(size);
    {
        Image_info                out_info{};
        std::vector<std::uint8_t> out_pixels;
        ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::bc5}, out_info, out_pixels));
        EXPECT_GE(channel_psnr(pixels, decode_bc45_level_0(out_pixels, size, size, Block_encode_format::bc5), 2), 41.0);
    }
    {
        Image_info                out_info{};
        std::vector<std::uint8_t> out_pixels;
        ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::bc4}, out_info, out_pixels));
        EXPECT_GE(channel_psnr(pixels, decode_bc45_level_0(out_pixels, size, size, Block_encode_format::bc4), 1), 41.0);
    }
}

TEST(Image_encoder, bc5_and_bc4_constant_images_decode_exactly)
{
    constexpr int size = 16;
    for (const std::uint8_t value : {std::uint8_t{0}, std::uint8_t{255}}) {
        const std::vector<std::uint8_t> pixels = make_constant_image(size, value);
        for (const bool bc5 : {true, false}) {
            Image_info                out_info{};
            std::vector<std::uint8_t> out_pixels;
            ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = bc5 ? Block_encode_format::bc5 : Block_encode_format::bc4}, out_info, out_pixels));
            const std::vector<std::uint8_t> decoded = decode_bc45_level_0(out_pixels, size, size, bc5 ? Block_encode_format::bc5 : Block_encode_format::bc4);
            for (std::size_t texel = 0; texel < (static_cast<std::size_t>(size) * size); ++texel) {
                ASSERT_EQ(decoded[(texel * 4) + 0], value) << "red, value " << static_cast<int>(value);
                if (bc5) {
                    ASSERT_EQ(decoded[(texel * 4) + 1], value) << "green, value " << static_cast<int>(value);
                }
            }
        }
    }
}

TEST(Image_encoder, astc_dual_plane_config_writes_dual_plane_blocks_for_two_channel_normals)
{
    constexpr int    size  = 128;
    constexpr double floor = 42.0; // the CPU encoder's floor; the GPU high encoder has 45
    const std::vector<std::uint8_t> pixels = make_two_channel_normals(size);
    Astc_decoder decoder;

    Image_info                fast_info{};
    std::vector<std::uint8_t> fast_blocks;
    ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::astc_4x4, .cpu_astc_effort = Cpu_astc_effort::fast}, fast_info, fast_blocks));
    const double fast_share = decoder.get_dual_plane_share(fast_blocks, size, size);
    const double fast_psnr  = channel_psnr(pixels, decoder.decode_level_0(fast_blocks, size, size), 2);

    Image_info                medium_info{};
    std::vector<std::uint8_t> medium_blocks;
    ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::astc_4x4, .cpu_astc_effort = Cpu_astc_effort::medium}, medium_info, medium_blocks));
    const double medium_share = decoder.get_dual_plane_share(medium_blocks, size, size);
    const double medium_psnr  = channel_psnr(pixels, decoder.decode_level_0(medium_blocks, size, size), 2);

    Image_info                dual_info{};
    std::vector<std::uint8_t> dual_blocks;
    ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::astc_4x4, .cpu_astc_effort = Cpu_astc_effort::medium_dual_plane}, dual_info, dual_blocks));
    const double dual_share = decoder.get_dual_plane_share(dual_blocks, size, size);
    const double dual_psnr  = channel_psnr(pixels, decoder.decode_level_0(dual_blocks, size, size), 2);

    GTEST_LOG_(INFO) << "dual plane share / PSNR(R,G): fast " << fast_share << " / " << fast_psnr
                     << ", medium " << medium_share << " / " << medium_psnr
                     << ", medium_dual_plane " << dual_share << " / " << dual_psnr;
    EXPECT_GE(dual_share, 0.5);
    EXPECT_GE(dual_psnr, floor);
    EXPECT_LT(fast_share, dual_share);
    EXPECT_LT(fast_psnr, floor);
}

// Where medium quits early (a smooth field passes its 52.9 dB target in one plane), dual plane is what medium_dual_plane adds.
TEST(Image_encoder, astc_dual_plane_config_beats_medium_where_medium_quits_early)
{
    constexpr int size = 512;
    const std::vector<std::uint8_t> pixels = make_two_channel_normals(size);
    Astc_decoder decoder;
    Image_info                medium_info{};
    std::vector<std::uint8_t> medium_blocks;
    ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::astc_4x4, .cpu_astc_effort = Cpu_astc_effort::medium}, medium_info, medium_blocks));
    Image_info                dual_info{};
    std::vector<std::uint8_t> dual_blocks;
    ASSERT_TRUE(reduce_to(pixels, size, Image_reduction{.encode_format = Block_encode_format::astc_4x4, .cpu_astc_effort = Cpu_astc_effort::medium_dual_plane}, dual_info, dual_blocks));
    const double medium_share = decoder.get_dual_plane_share(medium_blocks, size, size);
    const double dual_share   = decoder.get_dual_plane_share(dual_blocks, size, size);
    const double medium_psnr  = channel_psnr(pixels, decoder.decode_level_0(medium_blocks, size, size), 2);
    const double dual_psnr    = channel_psnr(pixels, decoder.decode_level_0(dual_blocks, size, size), 2);
    GTEST_LOG_(INFO) << "512: medium share / PSNR " << medium_share << " / " << medium_psnr << ", medium_dual_plane " << dual_share << " / " << dual_psnr;
    EXPECT_GE(dual_share, 0.5);
    EXPECT_GE(dual_share, medium_share + 0.2);
    EXPECT_GE(dual_psnr, medium_psnr + 1.0);
}

// Not a test of anything: wall time and PSNR of one chain per format and config (doc/plans/metal_block_compression.md "Measurements").
TEST(Image_encoder, DISABLED_encode_timing)
{
    class Timing_case
    {
    public:
        const char*         name;
        Block_encode_format encode_format;
        Cpu_astc_effort     effort;
    };
    const Timing_case cases[] = {
        {"bc7",                         Block_encode_format::bc7,      Cpu_astc_effort::fast},
        {"bc5",                         Block_encode_format::bc5,      Cpu_astc_effort::fast},
        {"bc4",                         Block_encode_format::bc4,      Cpu_astc_effort::fast},
        {"astc_4x4 fast",               Block_encode_format::astc_4x4, Cpu_astc_effort::fast},
        {"astc_4x4 medium",             Block_encode_format::astc_4x4, Cpu_astc_effort::medium},
        {"astc_4x4 medium_dual_plane",  Block_encode_format::astc_4x4, Cpu_astc_effort::medium_dual_plane}
    };
    Astc_decoder decoder;
    for (const int size : {1024, 2048}) {
        const std::vector<std::uint8_t> pixels = make_two_channel_normals(size);
        for (const Timing_case& timing_case : cases) {
            Image_info                out_info{};
            std::vector<std::uint8_t> out_pixels;
            const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            const bool ok = reduce_to(pixels, size, Image_reduction{.encode_format = timing_case.encode_format, .cpu_astc_effort = timing_case.effort}, out_info, out_pixels);
            const double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            ASSERT_TRUE(ok);
            double psnr = -1.0; // BC7 has no decoder in this test (Block_compressor_test.reduction_encodes_levels_on_the_cpu)
            double share = -1.0;
            if (timing_case.encode_format == Block_encode_format::bc5) {
                psnr = channel_psnr(pixels, decode_bc45_level_0(out_pixels, size, size, Block_encode_format::bc5), 2);
            } else if (timing_case.encode_format == Block_encode_format::bc4) {
                psnr = channel_psnr(pixels, decode_bc45_level_0(out_pixels, size, size, Block_encode_format::bc4), 1);
            } else if (timing_case.encode_format == Block_encode_format::astc_4x4) {
                psnr  = channel_psnr(pixels, decoder.decode_level_0(out_pixels, size, size), 2);
                share = decoder.get_dual_plane_share(out_pixels, size, size);
            }
            GTEST_LOG_(INFO) << "encode_timing " << size << " " << timing_case.name << ": " << milliseconds << " ms, PSNR(level 0) " << psnr
                             << ", dual plane share " << share;
        }
    }
}

} // anonymous namespace
