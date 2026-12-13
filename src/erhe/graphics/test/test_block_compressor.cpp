#include "gpu_test_fixture.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture.hpp"

#include <astcenc.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>
#include <mango/image/compression.hpp>
#include <mango/image/surface.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Encode a generated image, decode it on the GPU where the device samples the format and on the CPU
// (mango-image for BC, astc-encoder for ASTC), compare PSNR against floors a few dB under MoltenVK.

namespace erhe::graphics::test {

namespace {

using erhe::dataformat::Format;

constexpr int c_size = 128;

enum class Psnr_channels : unsigned int { rgb, rg, r };

// Smooth gradients with a sine pattern in blue and a small high contrast checker.
[[nodiscard]] auto make_color_image() -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(c_size) * c_size * 4);
    for (int y = 0; y < c_size; ++y) {
        for (int x = 0; x < c_size; ++x) {
            const std::size_t offset  = ((static_cast<std::size_t>(y) * c_size) + x) * 4;
            const bool        checker = (x >= 96) && (y >= 96) && ((((x / 4) + (y / 4)) % 2) == 0);
            const double      wave    = 0.5 + (0.5 * std::sin((static_cast<double>(x) + (2.0 * y)) * 0.11));
            pixels[offset + 0] = static_cast<std::uint8_t>(checker ? 255 : (x * 2));
            pixels[offset + 1] = static_cast<std::uint8_t>(checker ? 255 : (y * 2));
            pixels[offset + 2] = static_cast<std::uint8_t>(std::lround(wave * 255.0));
            pixels[offset + 3] = 255;
        }
    }
    return pixels;
}

// Two channel normal map of a bumpy height field: X in R, Y in G, B zero.
[[nodiscard]] auto make_normal_image() -> std::vector<std::uint8_t>
{
    constexpr double two_pi = 6.283185307179586;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(c_size) * c_size * 4);
    for (int y = 0; y < c_size; ++y) {
        for (int x = 0; x < c_size; ++x) {
            const double fx = two_pi * static_cast<double>(x) / 32.0;
            const double fy = two_pi * static_cast<double>(y) / 48.0;
            const double dx = 1.5 * std::cos(fx) * std::cos(fy);
            const double dy = -1.5 * std::sin(fx) * std::sin(fy) * (32.0 / 48.0);
            const double length = std::sqrt((dx * dx) + (dy * dy) + 1.0);
            const double nx = -dx / length;
            const double ny = -dy / length;
            const std::size_t offset = ((static_cast<std::size_t>(y) * c_size) + x) * 4;
            pixels[offset + 0] = static_cast<std::uint8_t>(std::lround(((nx * 0.5) + 0.5) * 255.0));
            pixels[offset + 1] = static_cast<std::uint8_t>(std::lround(((ny * 0.5) + 0.5) * 255.0));
            pixels[offset + 2] = 0;
            pixels[offset + 3] = 255;
        }
    }
    return pixels;
}

[[nodiscard]] auto psnr(std::span<const std::uint8_t> reference, std::span<const std::uint8_t> decoded, const Psnr_channels channels) -> double
{
    const std::size_t channel_count = (channels == Psnr_channels::rgb) ? 3 : ((channels == Psnr_channels::rg) ? 2 : 1);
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
    const double mse = squared_error / static_cast<double>(sample_count);
    return 10.0 * std::log10((255.0 * 255.0) / mse);
}

[[nodiscard]] auto decode_astc_on_cpu(std::span<const std::uint8_t> blocks, const int width, const int height) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4);
    astcenc_config config{};
    EXPECT_EQ(astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &config), ASTCENC_SUCCESS);
    astcenc_context* context = nullptr;
    EXPECT_EQ(astcenc_context_alloc(&config, 1, &context), ASTCENC_SUCCESS);
    if (context == nullptr) {
        return decoded;
    }
    void* slices[1] = { decoded.data() };
    astcenc_image image{
        .dim_x     = static_cast<unsigned int>(width),
        .dim_y     = static_cast<unsigned int>(height),
        .dim_z     = 1,
        .data_type = ASTCENC_TYPE_U8,
        .data      = slices
    };
    const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    EXPECT_EQ(astcenc_decompress_image(context, blocks.data(), blocks.size(), &image, &swizzle, 0), ASTCENC_SUCCESS);
    astcenc_context_free(context);
    return decoded;
}

// Share of the non void extent ASTC blocks whose block mode sets the dual plane bit (ASTC spec, block mode).
[[nodiscard]] auto dual_plane_share(std::span<const std::uint8_t> blocks) -> double
{
    std::size_t counted = 0;
    std::size_t dual    = 0;
    for (std::size_t offset = 0; (offset + 16) <= blocks.size(); offset += 16) {
        const unsigned int mode = static_cast<unsigned int>(blocks[offset]) | (static_cast<unsigned int>(blocks[offset + 1]) << 8u);
        if ((mode & 0x1ffu) == 0x1fcu) {
            continue; // void extent
        }
        if (((mode & 0x3u) == 0u) && ((mode & 0xcu) == 0u)) {
            continue; // reserved
        }
        ++counted;
        const bool no_d_bit = ((mode & 0x3u) == 0u) && (((mode >> 7u) & 0x3u) == 0x2u);
        if (!no_d_bit && (((mode >> 10u) & 0x1u) != 0u)) {
            ++dual;
        }
    }
    return (counted == 0) ? 0.0 : (static_cast<double>(dual) / static_cast<double>(counted));
}

[[nodiscard]] auto decode_bc_on_cpu(const Format format, std::span<const std::uint8_t> blocks, const int width, const int height) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4);
    const mango::u32 compression =
        (format == Format::format_bc7_unorm) ? static_cast<mango::u32>(mango::image::TextureCompression::BC7_UNORM) :
        (format == Format::format_bc5_unorm) ? static_cast<mango::u32>(mango::image::TextureCompression::BC5_UNORM) :
        (format == Format::format_bc4_unorm) ? static_cast<mango::u32>(mango::image::TextureCompression::BC4_UNORM) :
        static_cast<mango::u32>(mango::image::TextureCompression::NONE);
    const mango::image::TextureCompression info{compression};
    const mango::image::Surface surface{
        width, height,
        mango::image::Format(32, mango::image::Format::UNORM, mango::image::Format::RGBA, 8, 8, 8, 8),
        static_cast<std::size_t>(width) * 4,
        decoded.data()
    };
    const mango::image::TextureCompression::Status status = info.decompress(surface, mango::ConstMemory{blocks.data(), blocks.size()});
    EXPECT_TRUE(status.success) << status.info;
    return decoded;
}

constexpr const char* c_fetch_source = R"glsl(
void main()
{
    out_color = texelFetch(s_texture, ivec2(floor(IMAGE_POSITION)), 0);
}
)glsl";

} // namespace

class Block_compressor_test : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        m_compressor = std::make_unique<Block_compressor>(Block_compressor_create_info{.device = device()});
    }

    void TearDown() override
    {
        m_compressor.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto compress_pixels(
        std::span<const std::uint8_t>  pixels,
        const Format                   format,
        const Block_compression_effort effort,
        const int                      width  = c_size,
        const int                      height = c_size
    ) -> Block_compression_result
    {
        return m_compressor->compress(
            Block_compression_request{
                .pixels = pixels,
                .width  = width,
                .height = height,
                .format = format,
                .effort = effort
            }
        );
    }

    [[nodiscard]] auto can_sample(const Format format) -> bool
    {
        return device().probe_image_format_support(
            format,
            Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst
        );
    }

    // Uploads the blocks to a texture of their format and reads it back through texelFetch, in image rows.
    [[nodiscard]] auto decode_on_gpu(const Block_compression_result& result) -> std::vector<std::uint8_t>
    {
        Device& graphics_device = device();
        const std::shared_ptr<Texture> texture = std::make_shared<Texture>(
            graphics_device,
            Texture_create_info{
                .device      = graphics_device,
                .usage_mask  = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst,
                .type        = Texture_type::texture_2d,
                .pixelformat = result.format,
                .width       = result.width,
                .height      = result.height,
                .debug_label = erhe::utility::Debug_label{"block compressor decode"}
            }
        );
        const std::size_t byte_count    = result.blocks.size();
        const std::size_t bytes_per_row = static_cast<std::size_t>(result.width / 4) * erhe::dataformat::get_block_size_bytes(result.format);
        const std::shared_ptr<Buffer> source = make_host_buffer(byte_count, Buffer_usage::transfer_src, "block compressor blocks");
        {
            const std::span<std::byte> mapped = source->map_bytes(0, byte_count);
            std::memcpy(mapped.data(), result.blocks.data(), byte_count);
            source->unmap();
        }
        submit_and_wait(
            [&](Command_buffer& command_buffer) {
                Blit_command_encoder blit = graphics_device.make_blit_command_encoder(command_buffer);
                blit.copy_from_buffer(
                    Buffer_texel_location{.buffer = source.get(), .offset = 0, .bytes_per_row = static_cast<std::uintptr_t>(bytes_per_row), .bytes_per_image = static_cast<std::uintptr_t>(byte_count)},
                    glm::ivec3{result.width, result.height, 1},
                    Texture_location{.texture = texture.get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
                );
            }
        );

        const Sampler sampler{
            graphics_device,
            Sampler_create_info{
                .min_filter   = Filter::nearest,
                .mag_filter   = Filter::nearest,
                .mipmap_mode  = Sampler_mipmap_mode::not_mipmapped,
                .address_mode = {Sampler_address_mode::clamp_to_edge, Sampler_address_mode::clamp_to_edge, Sampler_address_mode::clamp_to_edge},
                .debug_label  = erhe::utility::Debug_label{"block compressor decode sampler"}
            }
        };
        const Bind_group_layout layout{
            graphics_device,
            Bind_group_layout_create_info{
                .bindings = {
                    Bind_group_layout_binding{
                        .binding_point = 0,
                        .type          = Binding_type::combined_image_sampler,
                        .name          = "s_texture",
                        .glsl_type     = Glsl_type::sampler_2d,
                        .stage_flags   = Shader_stage_flags::fragment
                    }
                },
                .debug_label       = erhe::utility::Debug_label{"block compressor decode layout"},
                .uses_texture_heap = false
            }
        };
        const std::array<Sampled_image, 1> images{Sampled_image{.binding_point = 0, .texture = texture.get(), .sampler = &sampler}};
        const std::shared_ptr<Texture> output = render_fullscreen_pass(layout, c_fetch_source, {}, images, result.width, result.height);
        const std::vector<std::uint8_t> pixels = read_texture_rgba8(*output);
        return memory_rows_to_image_rows(pixels, static_cast<std::size_t>(result.width) * 4, result.height);
    }

    // Decodes every available way and checks each PSNR against the floor; returns the lowest.
    auto expect_psnr_floor(
        std::span<const std::uint8_t>   source,
        const Block_compression_result& result,
        const Psnr_channels             channels,
        const double                    floor
    ) -> double
    {
        const Format format = result.format;
        EXPECT_EQ(result.status, Block_compression_status::ready) << result.error;
        if (result.status != Block_compression_status::ready) {
            return 0.0;
        }
        EXPECT_EQ(result.blocks.size(), erhe::dataformat::get_image_level_size_bytes(result.format, c_size, c_size));

        const bool is_astc = (format == Format::format_astc_4x4_unorm) || (format == Format::format_astc_4x4_srgb);
        double lowest  = std::numeric_limits<double>::infinity();
        bool   decoded = false;
        if (can_sample(result.format)) {
            const double gpu_psnr = psnr(source, decode_on_gpu(result), channels);
            EXPECT_GE(gpu_psnr, floor) << erhe::dataformat::c_str(format) << " GPU decode";
            lowest  = std::min(lowest, gpu_psnr);
            decoded = true;
        }
        // The CPU decode always runs: it is the only decode where the device does not sample the format.
        {
            const std::vector<std::uint8_t> cpu_decoded = is_astc
                ? decode_astc_on_cpu(result.blocks, result.width, result.height)
                : decode_bc_on_cpu(result.format, result.blocks, result.width, result.height);
            const double cpu_psnr = psnr(source, cpu_decoded, channels);
            EXPECT_GE(cpu_psnr, floor) << erhe::dataformat::c_str(format) << " CPU decode";
            lowest = std::min(lowest, cpu_psnr);
        }
        return lowest;
    }

    std::unique_ptr<Block_compressor> m_compressor;
};

TEST_F(Block_compressor_test, unavailable_off_vulkan)
{
    if (m_compressor->is_available()) {
        GTEST_SKIP() << "the backend has a GPU block encoder";
    }
    const std::vector<std::uint8_t> pixels = make_color_image();
    const Block_compression_result result = compress_pixels(pixels, Format::format_bc7_unorm, Block_compression_effort::high);
    EXPECT_EQ(result.status, Block_compression_status::unavailable);
    EXPECT_TRUE(result.blocks.empty());
    EXPECT_FALSE(m_compressor->can_encode(Format::format_bc7_unorm));
}

TEST_F(Block_compressor_test, bc7_color)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    const Block_compression_result result = compress_pixels(source, Format::format_bc7_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::rgb, 40.0));
}

TEST_F(Block_compressor_test, bc5_normal)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_normal_image();
    const Block_compression_result result = compress_pixels(source, Format::format_bc5_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::rg, 41.0));
}

TEST_F(Block_compressor_test, astc_4x4_color)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    const Block_compression_result result = compress_pixels(source, Format::format_astc_4x4_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::rgb, 44.0));
}

// Evidence of dual plane: the share of High's blocks with the dual plane bit set. Secondary check:
// the single plane Fast encoder stays below the floor High clears.
TEST_F(Block_compressor_test, astc_4x4_normal_dual_plane)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_normal_image();
    constexpr double floor = 45.0;

    const Block_compression_result high = compress_pixels(source, Format::format_astc_4x4_unorm, Block_compression_effort::high);
    ASSERT_EQ(high.status, Block_compression_status::ready) << high.error;
    EXPECT_GE(dual_plane_share(high.blocks), 0.5) << "ASTC High writes few dual plane blocks for a two channel normal map";
    const double high_psnr = expect_psnr_floor(source, high, Psnr_channels::rg, floor);

    const Block_compression_result fast = compress_pixels(source, Format::format_astc_4x4_unorm, Block_compression_effort::fast);
    ASSERT_EQ(fast.status, Block_compression_status::ready) << fast.error;
    EXPECT_EQ(dual_plane_share(fast.blocks), 0.0);
    const double fast_psnr = psnr(source, decode_astc_on_cpu(fast.blocks, fast.width, fast.height), Psnr_channels::rg);
    EXPECT_LT(fast_psnr, floor) << "secondary check: single plane Fast reaches the floor";
    EXPECT_GT(high_psnr, fast_psnr);
}

// A texture level as source: the same blocks as the host pixel source of the same texels.
TEST_F(Block_compressor_test, texture_source_matches_pixels)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    const std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, c_size, c_size, 1, 0, "block compressor source");
    seed_subresource_rgba8(*texture, 0, 0, source);

    const Block_compression_result from_texture = m_compressor->compress(
        Block_compression_request{
            .texture       = texture.get(),
            .texture_level = 0,
            .format        = Format::format_bc7_unorm,
            .effort        = Block_compression_effort::high
        }
    );
    ASSERT_EQ(from_texture.status, Block_compression_status::ready) << from_texture.error;
    EXPECT_EQ(from_texture.width,  c_size);
    EXPECT_EQ(from_texture.height, c_size);

    const Block_compression_result from_pixels = compress_pixels(source, Format::format_bc7_unorm, Block_compression_effort::high);
    ASSERT_EQ(from_pixels.status, Block_compression_status::ready) << from_pixels.error;
    EXPECT_EQ(from_texture.blocks, from_pixels.blocks);
}

// A level past 0 with an extent that is not a multiple of 4: the view addresses the level, edge blocks are partial.
TEST_F(Block_compressor_test, texture_source_level_2_of_6x6)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    constexpr int level_size = 6;
    std::vector<std::uint8_t> texels(static_cast<std::size_t>(level_size) * level_size * 4);
    for (std::size_t i = 0; i < texels.size(); ++i) {
        texels[i] = static_cast<std::uint8_t>((i * 37) % 251);
    }
    Device& graphics_device = device();
    const std::shared_ptr<Texture> texture = std::make_shared<Texture>(
        graphics_device,
        Texture_create_info{
            .device      = graphics_device,
            .usage_mask  = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst | Image_usage_flag_bit_mask::transfer_src,
            .type        = Texture_type::texture_2d,
            .pixelformat = Format::format_8_vec4_unorm,
            .width       = 4 * level_size,
            .height      = 4 * level_size,
            .level_count = 3,
            .debug_label = erhe::utility::Debug_label{"block compressor mip source"}
        }
    );
    seed_subresource_rgba8(*texture, 0, 2, texels);

    const Block_compression_result from_texture = m_compressor->compress(
        Block_compression_request{.texture = texture.get(), .texture_level = 2, .format = Format::format_bc7_unorm}
    );
    ASSERT_EQ(from_texture.status, Block_compression_status::ready) << from_texture.error;
    EXPECT_EQ(from_texture.width,  level_size);
    EXPECT_EQ(from_texture.height, level_size);
    EXPECT_EQ(from_texture.blocks.size(), std::size_t{2 * 2 * 16});

    const Block_compression_result from_pixels = compress_pixels(texels, Format::format_bc7_unorm, Block_compression_effort::high, level_size, level_size);
    ASSERT_EQ(from_pixels.status, Block_compression_status::ready) << from_pixels.error;
    EXPECT_EQ(from_texture.blocks, from_pixels.blocks);
}

TEST_F(Block_compressor_test, srgb_texture_source_is_refused)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    Device& graphics_device = device();
    const Texture texture{
        graphics_device,
        Texture_create_info{
            .device      = graphics_device,
            .usage_mask  = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst,
            .type        = Texture_type::texture_2d,
            .pixelformat = Format::format_8_vec4_srgb,
            .width       = 16,
            .height      = 16,
            .debug_label = erhe::utility::Debug_label{"block compressor srgb source"}
        }
    };
    for (const Format target : {Format::format_bc7_unorm, Format::format_bc7_srgb}) {
        const Block_compression_result result = m_compressor->compress(
            Block_compression_request{.texture = &texture, .format = target}
        );
        EXPECT_EQ(result.status, Block_compression_status::invalid_source) << erhe::dataformat::c_str(target);
        EXPECT_TRUE(result.blocks.empty());
    }
}

TEST_F(Block_compressor_test, invalid_source_and_unsupported_format)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();

    const Block_compression_result no_source = m_compressor->compress(Block_compression_request{.format = Format::format_bc7_unorm});
    EXPECT_EQ(no_source.status, Block_compression_status::invalid_source);

    const std::span<const std::uint8_t> short_pixels{source.data(), 64};
    const Block_compression_result too_short = compress_pixels(short_pixels, Format::format_bc7_unorm, Block_compression_effort::high);
    EXPECT_EQ(too_short.status, Block_compression_status::invalid_source);

    const std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, 16, 16, 1, 0, "block compressor unwritten");
    const Block_compression_result unwritten = m_compressor->compress(
        Block_compression_request{.texture = texture.get(), .format = Format::format_bc7_unorm}
    );
    EXPECT_EQ(unwritten.status, Block_compression_status::invalid_source) << "a level not in shader-read layout";

    EXPECT_FALSE(m_compressor->can_encode(Format::format_8_vec4_unorm));
    const Block_compression_result uncompressed = compress_pixels(source, Format::format_8_vec4_unorm, Block_compression_effort::high);
    EXPECT_EQ(uncompressed.status, Block_compression_status::unsupported_format);
    EXPECT_TRUE(uncompressed.blocks.empty());
}

// reduce_rgba8_image with the compressor: level 0 is the GPU encode of the source, the chain runs down to 1 x 1.
TEST_F(Block_compressor_test, reduction_encodes_levels_on_the_gpu)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    for (const Block_encode_format encode_format : {Block_encode_format::bc7, Block_encode_format::astc_4x4}) {
        const Format format = (encode_format == Block_encode_format::bc7) ? Format::format_bc7_srgb : Format::format_astc_4x4_srgb;
        ASSERT_TRUE(m_compressor->can_encode(format)) << erhe::dataformat::c_str(format);
        const Image_info source_info{
            .width       = c_size,
            .height      = c_size,
            .depth       = 1,
            .level_count = 1,
            .row_stride  = c_size * 4,
            .format      = Format::format_8_vec4_srgb
        };
        const Image_reduction reduction{.encode_format = encode_format};

        Image_info                gpu_info{};
        std::vector<std::uint8_t> gpu_chain;
        ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, gpu_info, gpu_chain, m_compressor.get()));
        EXPECT_EQ(gpu_info.format, format);
        EXPECT_EQ(gpu_info.level_count, get_texture_level_count(c_size, c_size));
        EXPECT_EQ(gpu_chain.size(), get_reduced_byte_count(source_info, reduction));

        const Block_compression_result direct = compress_pixels(source, format, Block_compression_effort::high);
        ASSERT_EQ(direct.status, Block_compression_status::ready) << direct.error;
        ASSERT_GE(gpu_chain.size(), direct.blocks.size());
        EXPECT_TRUE(std::equal(direct.blocks.begin(), direct.blocks.end(), gpu_chain.begin())) << erhe::dataformat::c_str(format) << " level 0";

        Image_info                cpu_info{};
        std::vector<std::uint8_t> cpu_chain;
        ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, cpu_info, cpu_chain));
        EXPECT_EQ(cpu_info.format, gpu_info.format);
        EXPECT_EQ(cpu_chain.size(), gpu_chain.size());
        EXPECT_NE(cpu_chain, gpu_chain) << "the CPU and GPU encoders write the same bytes";
    }
}

// reduce_rgba8_image without a compressor: the CPU encoders of every format hold the floors of the GPU cases.
TEST_F(Block_compressor_test, reduction_encodes_levels_on_the_cpu)
{
    class Cpu_case
    {
    public:
        Block_encode_format encode_format;
        Cpu_astc_effort     effort;
        Format              format;
        bool                normal_image;
        Psnr_channels       channels;
        double              floor;
    };
    const Cpu_case cases[] = {
        {Block_encode_format::bc7,      Cpu_astc_effort::fast,              Format::format_bc7_unorm,       false, Psnr_channels::rgb, 40.0},
        {Block_encode_format::bc5,      Cpu_astc_effort::fast,              Format::format_bc5_unorm,       true,  Psnr_channels::rg,  41.0},
        {Block_encode_format::bc4,      Cpu_astc_effort::fast,              Format::format_bc4_unorm,       true,  Psnr_channels::r,   41.0},
        {Block_encode_format::astc_4x4, Cpu_astc_effort::medium,            Format::format_astc_4x4_unorm,  false, Psnr_channels::rgb, 44.0},
        {Block_encode_format::astc_4x4, Cpu_astc_effort::medium_dual_plane, Format::format_astc_4x4_unorm,  true,  Psnr_channels::rg,  42.0} // the CPU encoder's floor; the GPU high encoder has 45
    };
    const std::vector<std::uint8_t> color  = make_color_image();
    const std::vector<std::uint8_t> normal = make_normal_image();
    const Image_info source_info{
        .width       = c_size,
        .height      = c_size,
        .depth       = 1,
        .level_count = 1,
        .row_stride  = c_size * 4,
        .format      = Format::format_8_vec4_unorm
    };
    for (const Cpu_case& cpu_case : cases) {
        const std::vector<std::uint8_t>& source = cpu_case.normal_image ? normal : color;
        const Image_reduction reduction{.encode_format = cpu_case.encode_format, .cpu_astc_effort = cpu_case.effort};
        Image_info                info{};
        std::vector<std::uint8_t> chain;
        ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, info, chain)) << erhe::dataformat::c_str(cpu_case.format);
        EXPECT_EQ(info.format, cpu_case.format);
        EXPECT_EQ(info.level_count, get_texture_level_count(c_size, c_size));
        EXPECT_EQ(chain.size(), get_reduced_byte_count(source_info, reduction));

        Block_compression_result level_0{};
        level_0.status = Block_compression_status::ready;
        level_0.format = cpu_case.format;
        level_0.width  = c_size;
        level_0.height = c_size;
        const std::size_t level_0_bytes = erhe::dataformat::get_image_level_size_bytes(cpu_case.format, c_size, c_size);
        ASSERT_GE(chain.size(), level_0_bytes);
        level_0.blocks.assign(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(level_0_bytes));
        const double lowest = expect_psnr_floor(source, level_0, cpu_case.channels, cpu_case.floor);
        GTEST_LOG_(INFO) << erhe::dataformat::c_str(cpu_case.format) << " lowest PSNR " << lowest;
    }
}

// ASTC with alpha below one: the GPU encoders write no alpha (t0rakka/mango#69), so the CPU encodes.
TEST_F(Block_compressor_test, reduction_keeps_astc_with_alpha_on_the_cpu)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU block encoder on this backend";
    }
    std::vector<std::uint8_t> source = make_color_image();
    source[3] = 128;
    const Image_info source_info{
        .width       = c_size,
        .height      = c_size,
        .depth       = 1,
        .level_count = 1,
        .row_stride  = c_size * 4,
        .format      = Format::format_8_vec4_unorm
    };
    const Image_reduction reduction{.encode_format = Block_encode_format::astc_4x4};
    Image_info                with_compressor_info{};
    std::vector<std::uint8_t> with_compressor;
    ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, with_compressor_info, with_compressor, m_compressor.get()));
    Image_info                cpu_info{};
    std::vector<std::uint8_t> cpu_chain;
    ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, cpu_info, cpu_chain));
    EXPECT_EQ(with_compressor_info.format, Format::format_astc_4x4_unorm);
    EXPECT_EQ(with_compressor, cpu_chain);
}

} // namespace erhe::graphics::test
