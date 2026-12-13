#include "gpu_test_fixture.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_output.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"

#include <astcenc.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>
#include <mango/image/compression.hpp>
#include <mango/image/surface.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Encode a generated image, decode it on the GPU where the device samples the format and on the CPU
// (mango-image for BC, astc-encoder for ASTC), compare PSNR against floors a few dB under the encoders' results.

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

// Two channel normal map of a bumpy height field, the same field stretched to any size: X in R, Y in G, B zero.
[[nodiscard]] auto make_normal_image(const int size = c_size) -> std::vector<std::uint8_t>
{
    constexpr double two_pi = 6.283185307179586;
    const double     scale  = static_cast<double>(c_size) / static_cast<double>(size);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double fx = two_pi * scale * static_cast<double>(x) / 32.0;
            const double fy = two_pi * scale * static_cast<double>(y) / 48.0;
            const double dx = 1.5 * std::cos(fx) * std::cos(fy);
            const double dy = -1.5 * std::sin(fx) * std::sin(fy) * (32.0 / 48.0);
            const double length = std::sqrt((dx * dx) + (dy * dy) + 1.0);
            const double nx = -dx / length;
            const double ny = -dy / length;
            const std::size_t offset = ((static_cast<std::size_t>(y) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(x)) * 4;
            pixels[offset + 0] = static_cast<std::uint8_t>(std::lround(((nx * 0.5) + 0.5) * 255.0));
            pixels[offset + 1] = static_cast<std::uint8_t>(std::lround(((ny * 0.5) + 0.5) * 255.0));
            pixels[offset + 2] = 0;
            pixels[offset + 3] = 255;
        }
    }
    return pixels;
}

// Opaque value noise of four octaves down to single texels, its channels partly correlated, crossed by dark lines.
[[nodiscard]] auto make_detail_image(const int size) -> std::vector<std::uint8_t>
{
    const auto lattice = [](const int x, const int y, const std::uint32_t seed) -> double {
        std::uint32_t h = (static_cast<std::uint32_t>(x) * 0x9e3779b1u) ^ (static_cast<std::uint32_t>(y) * 0x85ebca77u) ^ (seed * 0xc2b2ae3du);
        h = (h ^ (h >> 15u)) * 0x2c1b3c6du;
        h = (h ^ (h >> 12u)) * 0x297a2d39u;
        return static_cast<double>((h ^ (h >> 15u)) & 0xffffu) / 65535.0;
    };
    const auto noise = [&lattice](const int x, const int y, const std::uint32_t seed) -> double {
        double value  = 0.0;
        double weight = 0.5;
        for (const int cell : {16, 8, 3, 1}) {
            const int    cx = x / cell;
            const int    cy = y / cell;
            const double fx = static_cast<double>(x % cell) / static_cast<double>(cell);
            const double fy = static_cast<double>(y % cell) / static_cast<double>(cell);
            const double a  = (lattice(cx, cy,     seed) * (1.0 - fx)) + (lattice(cx + 1, cy,     seed) * fx);
            const double b  = (lattice(cx, cy + 1, seed) * (1.0 - fx)) + (lattice(cx + 1, cy + 1, seed) * fx);
            value  += weight * ((a * (1.0 - fy)) + (b * fy));
            weight *= 0.5;
        }
        return value;
    };
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const std::size_t offset = ((static_cast<std::size_t>(y) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(x)) * 4;
            const double      shared = noise(x, y, 1);
            const double      line   = (((x + (2 * y)) % 37) < 2) ? 0.3 : 1.0;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const double own = noise(x, y, static_cast<std::uint32_t>(channel) + 2u);
                pixels[offset + channel] = static_cast<std::uint8_t>(std::lround(255.0 * line * ((0.7 * shared) + (0.3 * own))));
            }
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

[[nodiscard]] auto get_lowest_alpha(std::span<const std::uint8_t> pixels) -> int
{
    int lowest = 255;
    for (std::size_t offset = 3; offset < pixels.size(); offset += 4) {
        lowest = std::min(lowest, static_cast<int>(pixels[offset]));
    }
    return lowest;
}

// One encoder of each kind the compute implementation has.
class Encoder_case
{
public:
    Format                   format;
    Block_compression_effort effort;
};

constexpr std::array<Encoder_case, 5> c_encoder_cases{
    Encoder_case{.format = Format::format_bc7_unorm,      .effort = Block_compression_effort::high},
    Encoder_case{.format = Format::format_bc5_unorm,      .effort = Block_compression_effort::high},
    Encoder_case{.format = Format::format_bc4_unorm,      .effort = Block_compression_effort::high},
    Encoder_case{.format = Format::format_astc_4x4_unorm, .effort = Block_compression_effort::fast},
    Encoder_case{.format = Format::format_astc_4x4_unorm, .effort = Block_compression_effort::high}
};

[[nodiscard]] auto describe(const Encoder_case& encoder_case) -> std::string
{
    return std::string{erhe::dataformat::c_str(encoder_case.format)} + ((encoder_case.effort == Block_compression_effort::high) ? " high" : " fast");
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

    // The image encoded in parts of row_count rows, each a request of its own.
    [[nodiscard]] auto encode_parts(
        std::span<const std::uint8_t> pixels,
        const Encoder_case&           encoder_case,
        const int                     width,
        const int                     height,
        const int                     row_count
    ) -> std::vector<std::uint8_t>
    {
        std::vector<std::uint8_t> blocks;
        const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
        for (int y = 0; y < height; y += row_count) {
            const int rows = std::min(row_count, height - y);
            const Block_compression_result part = compress_pixels(
                pixels.subspan(static_cast<std::size_t>(y) * row_bytes, static_cast<std::size_t>(rows) * row_bytes),
                encoder_case.format, encoder_case.effort, width, rows
            );
            EXPECT_EQ(part.status, Block_compression_status::ready) << part.error;
            blocks.insert(blocks.end(), part.blocks.begin(), part.blocks.end());
        }
        return blocks;
    }

    std::unique_ptr<Block_compressor> m_compressor;
};

// What the bakes ask for: Vulkan, Metal and Metal 4 encode every format of it, the others nothing. No encoder writes SNORM.
TEST_F(Block_compressor_test, formats_of_the_backend)
{
#if defined(ERHE_GRAPHICS_API_VULKAN) || defined(ERHE_GRAPHICS_API_METAL)
    constexpr bool encodes = true;
#else
    constexpr bool encodes = false;
#endif
    EXPECT_EQ(m_compressor->is_available(), encodes);
    for (
        const Format format : {
            Format::format_bc7_unorm, Format::format_bc7_srgb, Format::format_bc5_unorm, Format::format_bc4_unorm,
            Format::format_astc_4x4_unorm, Format::format_astc_4x4_srgb
        }
    ) {
        EXPECT_EQ(m_compressor->can_encode(format), encodes) << erhe::dataformat::c_str(format);
    }
    const std::vector<std::uint8_t> pixels = make_color_image();
    for (const Format format : {Format::format_bc5_snorm, Format::format_bc4_snorm}) {
        EXPECT_FALSE(m_compressor->can_encode(format)) << erhe::dataformat::c_str(format);
        const Block_compression_result result = compress_pixels(pixels, format, Block_compression_effort::high);
        EXPECT_EQ(result.status, encodes ? Block_compression_status::unsupported_format : Block_compression_status::unavailable);
        EXPECT_TRUE(result.blocks.empty());
    }
    EXPECT_FALSE(m_compressor->can_encode(Format::format_undefined));
}

TEST_F(Block_compressor_test, bc7_color)
{
    if (!m_compressor->can_encode(Format::format_bc7_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    const Block_compression_result result = compress_pixels(source, Format::format_bc7_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::rgb, 40.0));
}

TEST_F(Block_compressor_test, bc5_normal)
{
    if (!m_compressor->can_encode(Format::format_bc5_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_normal_image();
    const Block_compression_result result = compress_pixels(source, Format::format_bc5_unorm, Block_compression_effort::high);
    const double high_psnr = expect_psnr_floor(source, result, Psnr_channels::rg, 41.0);

    // The effort reaches the kernel: fast leaves out the endpoint refinement.
    const Block_compression_result fast = compress_pixels(source, Format::format_bc5_unorm, Block_compression_effort::fast);
    ASSERT_EQ(fast.status, Block_compression_status::ready) << fast.error;
    EXPECT_LT(psnr(source, decode_bc_on_cpu(fast.format, fast.blocks, fast.width, fast.height), Psnr_channels::rg), high_psnr);
}

TEST_F(Block_compressor_test, bc4_normal_x)
{
    if (!m_compressor->can_encode(Format::format_bc4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_normal_image();
    const Block_compression_result result = compress_pixels(source, Format::format_bc4_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::r, 41.0)); // the CPU encoder's floor
}

TEST_F(Block_compressor_test, astc_4x4_color)
{
    if (!m_compressor->can_encode(Format::format_astc_4x4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    const Block_compression_result result = compress_pixels(source, Format::format_astc_4x4_unorm, Block_compression_effort::high);
    static_cast<void>(expect_psnr_floor(source, result, Psnr_channels::rgb, 44.0));
}

// Evidence of dual plane: the share of High's blocks with the dual plane bit set. Secondary check:
// the single plane Fast encoder stays below the floor High clears.
TEST_F(Block_compressor_test, astc_4x4_normal_dual_plane)
{
    if (!m_compressor->can_encode(Format::format_astc_4x4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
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
    const std::vector<std::uint8_t> source = make_color_image();
    const std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, c_size, c_size, 1, 0, "block compressor source");
    seed_subresource_rgba8(*texture, 0, 0, source);
    for (const Encoder_case& encoder_case : c_encoder_cases) {
        SCOPED_TRACE(describe(encoder_case));
        if (!m_compressor->can_encode(encoder_case.format)) {
            GTEST_SKIP() << "no GPU encoder of this format on this backend";
        }
        const Block_compression_result from_texture = m_compressor->compress(
            Block_compression_request{
                .texture       = texture.get(),
                .texture_level = 0,
                .format        = encoder_case.format,
                .effort        = encoder_case.effort
            }
        );
        ASSERT_EQ(from_texture.status, Block_compression_status::ready) << from_texture.error;
        EXPECT_EQ(from_texture.width,  c_size);
        EXPECT_EQ(from_texture.height, c_size);

        const Block_compression_result from_pixels = compress_pixels(source, encoder_case.format, encoder_case.effort);
        ASSERT_EQ(from_pixels.status, Block_compression_status::ready) << from_pixels.error;
        EXPECT_EQ(from_texture.blocks, from_pixels.blocks);
    }
}

// A level past 0 with an extent that is not a multiple of 4: the view addresses the level, edge blocks are partial.
TEST_F(Block_compressor_test, texture_source_level_2_of_6x6)
{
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

    for (const Encoder_case& encoder_case : c_encoder_cases) {
        SCOPED_TRACE(describe(encoder_case));
        if (!m_compressor->can_encode(encoder_case.format)) {
            GTEST_SKIP() << "no GPU encoder of this format on this backend";
        }
        const Block_compression_result from_texture = m_compressor->compress(
            Block_compression_request{.texture = texture.get(), .texture_level = 2, .format = encoder_case.format, .effort = encoder_case.effort}
        );
        ASSERT_EQ(from_texture.status, Block_compression_status::ready) << from_texture.error;
        EXPECT_EQ(from_texture.width,  level_size);
        EXPECT_EQ(from_texture.height, level_size);
        EXPECT_EQ(from_texture.blocks.size(), 2 * 2 * erhe::dataformat::get_block_size_bytes(encoder_case.format));

        const Block_compression_result from_pixels = compress_pixels(texels, encoder_case.format, encoder_case.effort, level_size, level_size);
        ASSERT_EQ(from_pixels.status, Block_compression_status::ready) << from_pixels.error;
        EXPECT_EQ(from_texture.blocks, from_pixels.blocks);
    }
}

// The ASTC kernels write no alpha: a direct encode of a source with alpha is ready and opaque, on every backend.
TEST_F(Block_compressor_test, astc_direct_encode_is_opaque)
{
    if (!m_compressor->can_encode(Format::format_astc_4x4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    std::vector<std::uint8_t> source = make_color_image();
    for (std::size_t offset = 3; offset < source.size(); offset += 4) {
        source[offset] = static_cast<std::uint8_t>((offset / 4) % 251);
    }
    for (const Block_compression_effort effort : {Block_compression_effort::fast, Block_compression_effort::high}) {
        const Block_compression_result result = compress_pixels(source, Format::format_astc_4x4_unorm, effort);
        ASSERT_EQ(result.status, Block_compression_status::ready) << result.error;
        EXPECT_EQ(get_lowest_alpha(decode_astc_on_cpu(result.blocks, c_size, c_size)), 255);
    }
}

TEST_F(Block_compressor_test, srgb_texture_source_is_refused)
{
    if (!m_compressor->can_encode(Format::format_bc7_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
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
    if (!m_compressor->can_encode(Format::format_bc7_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();

    const Block_compression_result no_source = m_compressor->compress(Block_compression_request{.format = Format::format_bc7_unorm});
    EXPECT_EQ(no_source.status, Block_compression_status::invalid_source);

    const std::span<const std::uint8_t> short_pixels{source.data(), 64};
    const Block_compression_result too_short = compress_pixels(short_pixels, Format::format_bc7_unorm, Block_compression_effort::high);
    EXPECT_EQ(too_short.status, Block_compression_status::invalid_source);

#if defined(ERHE_GRAPHICS_API_VULKAN) // the Metal backends track no texture layout
    const std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, 16, 16, 1, 0, "block compressor unwritten");
    const Block_compression_result unwritten = m_compressor->compress(
        Block_compression_request{.texture = texture.get(), .format = Format::format_bc7_unorm}
    );
    EXPECT_EQ(unwritten.status, Block_compression_status::invalid_source) << "a level not in shader-read layout";
#endif

    const std::shared_ptr<Texture> one_level = make_sampled_texture(Texture_type::texture_2d, 16, 16, 1, 0, "block compressor one level");
    const Block_compression_result no_level = m_compressor->compress(
        Block_compression_request{.texture = one_level.get(), .texture_level = 1, .format = Format::format_bc7_unorm}
    );
    EXPECT_EQ(no_level.status, Block_compression_status::invalid_source) << "a level out of range";

    const std::shared_ptr<Texture> layered = make_sampled_texture(Texture_type::texture_2d_array, 16, 16, 1, 2, "block compressor layered");
    const Block_compression_result not_2d = m_compressor->compress(
        Block_compression_request{.texture = layered.get(), .format = Format::format_bc7_unorm}
    );
    EXPECT_EQ(not_2d.status, Block_compression_status::invalid_source) << "a texture that is not 2D";

    EXPECT_FALSE(m_compressor->can_encode(Format::format_8_vec4_unorm));
    const Block_compression_result uncompressed = compress_pixels(source, Format::format_8_vec4_unorm, Block_compression_effort::high);
    EXPECT_EQ(uncompressed.status, Block_compression_status::unsupported_format);
    EXPECT_TRUE(uncompressed.blocks.empty());
}

// reduce_rgba8_image with the compressor: level 0 is the GPU encode of the source, the chain runs down to 1 x 1.
TEST_F(Block_compressor_test, reduction_encodes_levels_on_the_gpu)
{
    if (!m_compressor->can_encode(Format::format_bc7_srgb)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    const std::vector<std::uint8_t> source = make_color_image();
    class Reduction_case
    {
    public:
        Block_encode_format encode_format;
        Format              source_format;
        Format              format;
    };
    const Reduction_case reduction_cases[] = {
        {Block_encode_format::bc7,      Format::format_8_vec4_srgb,  Format::format_bc7_srgb},
        {Block_encode_format::astc_4x4, Format::format_8_vec4_srgb,  Format::format_astc_4x4_srgb},
        {Block_encode_format::bc5,      Format::format_8_vec4_unorm, Format::format_bc5_unorm},
        {Block_encode_format::bc4,      Format::format_8_vec4_unorm, Format::format_bc4_unorm}
    };
    for (const Reduction_case& reduction_case : reduction_cases) {
        const Format format = reduction_case.format;
        SCOPED_TRACE(erhe::dataformat::c_str(format));
        ASSERT_TRUE(m_compressor->can_encode(format));
        const Image_info source_info{
            .width       = c_size,
            .height      = c_size,
            .depth       = 1,
            .level_count = 1,
            .row_stride  = c_size * 4,
            .format      = reduction_case.source_format
        };
        const Image_reduction reduction{.encode_format = reduction_case.encode_format};

        Image_info                gpu_info{};
        std::vector<std::uint8_t> gpu_chain;
        Block_encoder             encoder{Block_encoder::none};
        ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, gpu_info, gpu_chain, m_compressor.get(), &encoder));
        EXPECT_EQ(encoder, Block_encoder::gpu);
        EXPECT_EQ(gpu_info.format, format);
        EXPECT_EQ(gpu_info.level_count, get_texture_level_count(c_size, c_size));
        EXPECT_EQ(gpu_chain.size(), get_reduced_byte_count(source_info, reduction));

        Image_info                cpu_info{};
        std::vector<std::uint8_t> cpu_chain;
        ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, cpu_info, cpu_chain));
        EXPECT_EQ(cpu_info.format, gpu_info.format);
        EXPECT_EQ(cpu_chain.size(), gpu_chain.size());
        EXPECT_NE(cpu_chain, gpu_chain) << "the CPU and GPU encoders write the same bytes";

        const Block_compression_result direct = compress_pixels(source, format, Block_compression_effort::high);
        ASSERT_EQ(direct.status, Block_compression_status::ready) << direct.error;
        ASSERT_GE(gpu_chain.size(), direct.blocks.size());
        EXPECT_TRUE(std::equal(direct.blocks.begin(), direct.blocks.end(), gpu_chain.begin())) << erhe::dataformat::c_str(format) << " level 0";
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
    if (!m_compressor->can_encode(Format::format_astc_4x4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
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
    Block_encoder             encoder{Block_encoder::none};
    ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, with_compressor_info, with_compressor, m_compressor.get(), &encoder));
    EXPECT_EQ(encoder, Block_encoder::cpu);
    Image_info                cpu_info{};
    std::vector<std::uint8_t> cpu_chain;
    ASSERT_TRUE(reduce_rgba8_image(source_info, source, reduction, cpu_info, cpu_chain));
    EXPECT_EQ(with_compressor_info.format, Format::format_astc_4x4_unorm);
    EXPECT_EQ(with_compressor, cpu_chain);
}

// Extents that are not multiples of 4 encode as the image whose edge texels are repeated up to whole blocks.
TEST_F(Block_compressor_test, partial_edge_blocks)
{
    const std::vector<std::uint8_t> detail = make_detail_image(c_size);
    for (const glm::ivec2 extent : {glm::ivec2{1, 1}, glm::ivec2{2, 2}, glm::ivec2{1, 9}, glm::ivec2{7, 5}, glm::ivec2{33, 34}}) {
        const glm::ivec2 padded_extent{((extent.x + 3) / 4) * 4, ((extent.y + 3) / 4) * 4};
        const auto crop = [&detail, &extent](const glm::ivec2 size) -> std::vector<std::uint8_t> {
            std::vector<std::uint8_t> pixels;
            for (int y = 0; y < size.y; ++y) {
                for (int x = 0; x < size.x; ++x) {
                    const std::size_t texel = (static_cast<std::size_t>(std::min(y, extent.y - 1)) * c_size) + static_cast<std::size_t>(std::min(x, extent.x - 1));
                    pixels.insert(pixels.end(), detail.begin() + static_cast<std::ptrdiff_t>(texel * 4), detail.begin() + static_cast<std::ptrdiff_t>((texel * 4) + 4));
                }
            }
            return pixels;
        };
        for (const Encoder_case& encoder_case : c_encoder_cases) {
            SCOPED_TRACE(describe(encoder_case));
            if (!m_compressor->can_encode(encoder_case.format)) {
                GTEST_SKIP() << "no GPU encoder of this format on this backend";
            }
            const Block_compression_result partial = compress_pixels(crop(extent), encoder_case.format, encoder_case.effort, extent.x, extent.y);
            const Block_compression_result whole   = compress_pixels(crop(padded_extent), encoder_case.format, encoder_case.effort, padded_extent.x, padded_extent.y);
            ASSERT_EQ(partial.status, Block_compression_status::ready) << partial.error;
            ASSERT_EQ(whole.status, Block_compression_status::ready) << whole.error;
            EXPECT_EQ(partial.width, extent.x);
            EXPECT_EQ(partial.height, extent.y);
            EXPECT_EQ(partial.blocks, whole.blocks) << extent.x << " x " << extent.y;
        }
    }
}

// An image taller than one upload of the compute encoder (at most 1024 rows) equals its parts encoded alone.
TEST_F(Block_compressor_test, tall_image_equals_its_parts)
{
    constexpr int width  = 20;
    constexpr int height = 2054;
    const std::vector<std::uint8_t> detail = make_detail_image(c_size);
    std::vector<std::uint8_t> pixels;
    for (int y = 0; y < height; ++y) {
        const std::size_t offset = static_cast<std::size_t>((y * 7) % c_size) * c_size * 4;
        pixels.insert(pixels.end(), detail.begin() + static_cast<std::ptrdiff_t>(offset), detail.begin() + static_cast<std::ptrdiff_t>(offset + (width * 4)));
    }
    for (const Encoder_case& encoder_case : c_encoder_cases) {
        SCOPED_TRACE(describe(encoder_case));
        if (!m_compressor->can_encode(encoder_case.format)) {
            GTEST_SKIP() << "no GPU encoder of this format on this backend";
        }
        const Block_compression_result whole = compress_pixels(pixels, encoder_case.format, encoder_case.effort, width, height);
        ASSERT_EQ(whole.status, Block_compression_status::ready) << whole.error;
        // 384 rows is no multiple of any upload band (256 or 1024), so the parts split elsewhere.
        EXPECT_TRUE(whole.blocks == encode_parts(pixels, encoder_case, width, height, 384));
    }
}

// A texture of 4096 x 4096 is more than one chunk of the ASTC High plan (639104 blocks) in one submit.
TEST_F(Block_compressor_test, astc_4x4_chunks_equal_parts)
{
    if (!m_compressor->can_encode(Format::format_astc_4x4_unorm)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    constexpr int size = 4096;
    if (device().get_info().max_texture_size < size) {
        GTEST_SKIP() << "the device has no texture of this size";
    }
    const std::vector<std::uint8_t> detail = make_detail_image(c_size);
    std::vector<std::uint8_t> pixels;
    pixels.reserve(static_cast<std::size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; x += c_size) {
            // Rows of the detail image, shifted from tile to tile.
            const std::size_t offset = static_cast<std::size_t>(((y * 7) + (y / c_size) + (x / c_size) * 5) % c_size) * c_size * 4;
            pixels.insert(pixels.end(), detail.begin() + static_cast<std::ptrdiff_t>(offset), detail.begin() + static_cast<std::ptrdiff_t>(offset + (c_size * 4)));
        }
    }
    const std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, size, size, 1, 0, "block compressor chunked source");
    seed_subresource_rgba8(*texture, 0, 0, pixels);
    const Encoder_case encoder_case{.format = Format::format_astc_4x4_unorm, .effort = Block_compression_effort::high};
    const Block_compression_result whole = m_compressor->compress(
        Block_compression_request{.texture = texture.get(), .format = encoder_case.format, .effort = encoder_case.effort}
    );
    ASSERT_EQ(whole.status, Block_compression_status::ready) << whole.error;
    EXPECT_TRUE(whole.blocks == encode_parts(pixels, encoder_case, size, size, 1024));
}

// A worker builds the kernel and encodes while this thread begins, submits, ends and retires frames.
class Block_compressor_worker_test : public Block_compressor_test
{
protected:
    void encode_while_frames_run(const Encoder_case& encoder_case);
};

void Block_compressor_worker_test::encode_while_frames_run(const Encoder_case& encoder_case)
{
    if (!m_compressor->can_encode(encoder_case.format)) {
        GTEST_SKIP() << "no GPU encoder of this format on this backend";
    }
    constexpr int image_size   = 1024;
    constexpr int encode_count = 60;
    const std::vector<std::uint8_t> pixels = make_detail_image(image_size);
    const Block_compression_result  expected = compress_pixels(pixels, encoder_case.format, encoder_case.effort, image_size, image_size);
    ASSERT_EQ(expected.status, Block_compression_status::ready) << expected.error;

    Block_compressor worker_compressor{Block_compressor_create_info{.device = device()}};
    std::mutex mutex; // guards done and different_count
    bool       done           {false};
    int        different_count{0};
    std::thread worker{
        [&]() {
            int different = 0;
            for (int i = 0; i < encode_count; ++i) {
                const Block_compression_result result = worker_compressor.compress(
                    Block_compression_request{.pixels = pixels, .width = image_size, .height = image_size, .format = encoder_case.format, .effort = encoder_case.effort}
                );
                if ((result.status != Block_compression_status::ready) || (result.blocks != expected.blocks)) {
                    ++different;
                }
            }
            const std::lock_guard<std::mutex> lock{mutex};
            different_count = different;
            done            = true;
        }
    };
    const std::shared_ptr<Texture> target = make_color_target(64, 64, Format::format_8_vec4_unorm, true);
    int frame_count = 0;
    for (;;) {
        submit_and_wait([&](Command_buffer& command_buffer) { command_buffer.clear_texture(*target, {0.25, 0.5, 0.75, 1.0}); });
        ++frame_count;
        const std::lock_guard<std::mutex> lock{mutex};
        if (done) {
            break;
        }
    }
    worker.join();
    EXPECT_EQ(different_count, 0) << "of " << encode_count << " encodes";
    EXPECT_GT(frame_count, 2) << "the encodes crossed no frame end";
    GTEST_LOG_(INFO) << encode_count << " encodes during " << frame_count << " frames";
}

TEST_F(Block_compressor_worker_test, bc7)
{
    encode_while_frames_run(Encoder_case{.format = Format::format_bc7_unorm, .effort = Block_compression_effort::high});
}

TEST_F(Block_compressor_worker_test, astc_4x4)
{
    encode_while_frames_run(Encoder_case{.format = Format::format_astc_4x4_unorm, .effort = Block_compression_effort::high});
}

// Not a test of anything: the PSNR of the GPU encoders beside the CPU encoder's of the bakes; the cases above hold the floors.
TEST_F(Block_compressor_test, DISABLED_quality_beside_the_cpu)
{
    if (!m_compressor->is_available()) {
        GTEST_SKIP() << "no GPU encoder on this backend";
    }
    class Quality_case
    {
    public:
        const char*               name;
        int                       size;
        std::vector<std::uint8_t> pixels;
        Psnr_channels             channels;
        Cpu_astc_effort           cpu_astc_effort;
    };
    const Quality_case cases[] = {
        {"color",       c_size, make_color_image(),        Psnr_channels::rgb, Cpu_astc_effort::medium},
        {"normal",      c_size, make_normal_image(),       Psnr_channels::rg,  Cpu_astc_effort::medium_dual_plane},
        {"normal 1024", 1024,   make_normal_image(1024),   Psnr_channels::rg,  Cpu_astc_effort::medium_dual_plane},
        {"normal 2048", 2048,   make_normal_image(2048),   Psnr_channels::rg,  Cpu_astc_effort::medium_dual_plane},
        {"detail",      c_size, make_detail_image(c_size), Psnr_channels::rgb, Cpu_astc_effort::medium}
    };
    for (const Quality_case& quality_case : cases) {
        const int        size = quality_case.size;
        const Image_info source_info{.width = size, .height = size, .depth = 1, .level_count = 1, .row_stride = size * 4, .format = Format::format_8_vec4_unorm};
        const auto log_psnr = [&](const std::string& encoder, const Format format, std::span<const std::uint8_t> blocks) {
            const Psnr_channels channels =
                (format == Format::format_bc4_unorm) ? Psnr_channels::r  :
                (format == Format::format_bc5_unorm) ? Psnr_channels::rg : quality_case.channels;
            const bool                      astc    = (format == Format::format_astc_4x4_unorm);
            const std::vector<std::uint8_t> decoded = astc ? decode_astc_on_cpu(blocks, size, size) : decode_bc_on_cpu(format, blocks, size, size);
            GTEST_LOG_(INFO) << quality_case.name << ", " << encoder << ": " << psnr(quality_case.pixels, decoded, channels)
                             << " dB, lowest alpha " << get_lowest_alpha(decoded) << ", dual plane share " << (astc ? dual_plane_share(blocks) : 0.0);
        };
        for (const Encoder_case& encoder_case : c_encoder_cases) {
            const Block_compression_result gpu = compress_pixels(quality_case.pixels, encoder_case.format, encoder_case.effort, size, size);
            ASSERT_EQ(gpu.status, Block_compression_status::ready) << gpu.error;
            log_psnr("GPU " + describe(encoder_case), encoder_case.format, gpu.blocks);
        }
        for (const Block_encode_format encode_format : {Block_encode_format::bc7, Block_encode_format::bc5, Block_encode_format::bc4, Block_encode_format::astc_4x4}) {
            Image_info                cpu_info{};
            std::vector<std::uint8_t> cpu_blocks;
            const Image_reduction     reduction{.encode_format = encode_format, .cpu_astc_effort = quality_case.cpu_astc_effort, .max_level_count = 1};
            ASSERT_TRUE(reduce_rgba8_image(source_info, quality_case.pixels, reduction, cpu_info, cpu_blocks));
            log_psnr(std::string{"CPU "} + erhe::dataformat::c_str(cpu_info.format) + " of the bakes", cpu_info.format, cpu_blocks);
        }
    }
}

// Not a test of anything: wall time of a full chain with and without the GPU encoder, BC7 of a color image, the others of a two channel one.
TEST_F(Block_compressor_test, DISABLED_chain_timing)
{
    const auto milliseconds_since = [](const std::chrono::steady_clock::time_point start) -> double {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    class Timing_case
    {
    public:
        Block_encode_format encode_format;
        Format              format;
    };
    const Timing_case timing_cases[] = {
        {Block_encode_format::bc7,      Format::format_bc7_unorm},
        {Block_encode_format::bc5,      Format::format_bc5_unorm},
        {Block_encode_format::bc4,      Format::format_bc4_unorm},
        {Block_encode_format::astc_4x4, Format::format_astc_4x4_unorm}
    };
    for (const Timing_case& timing_case : timing_cases) {
        const Format      format = timing_case.format;
        const char* const name   = erhe::dataformat::c_str(format);
        if (m_compressor->can_encode(format)) {
            const std::vector<std::uint8_t> block(64, std::uint8_t{128});
            for (const char* const encode : {"first encode (builds the kernel)", "second encode"}) {
                const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
                EXPECT_EQ(compress_pixels(block, format, Block_compression_effort::high, 4, 4).status, Block_compression_status::ready);
                GTEST_LOG_(INFO) << name << " 4 x 4 " << encode << ": " << milliseconds_since(start) << " ms";
            }
        }
        for (const int size : {1024, 2048, 4096}) {
            const std::vector<std::uint8_t> pixels = (format == Format::format_bc7_unorm) ? make_detail_image(size) : make_normal_image(size);
            const Image_info      source_info{.width = size, .height = size, .depth = 1, .level_count = 1, .row_stride = size * 4, .format = Format::format_8_vec4_unorm};
            const Image_reduction reduction{.encode_format = timing_case.encode_format, .cpu_astc_effort = Cpu_astc_effort::medium_dual_plane};
            const auto run = [&](Block_compressor* const compressor) -> double {
                Image_info                info{};
                std::vector<std::uint8_t> chain;
                const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
                EXPECT_TRUE(reduce_rgba8_image(source_info, pixels, reduction, info, chain, compressor));
                return milliseconds_since(start);
            };
            for (int round = 0; round < 3; ++round) {
                const double gpu = run(m_compressor.get());
                GTEST_LOG_(INFO) << name << " chain " << size << ": with the GPU encoder " << gpu << " ms";
            }
            GTEST_LOG_(INFO) << name << " chain " << size << ": CPU alone " << run(nullptr) << " ms";
        }
    }
}

// The writers of the two cases below: a texel's pattern behind enough work that the encode is submitted while it runs.
constexpr int         c_written_size  = 512;
constexpr const char* c_pattern_glsl  = R"glsl(
vec4 slow_pattern(uvec2 p)
{
    uint h = p.x + (p.y * 512u);
    for (uint i = 0u; i < (4096u + (p.x & 1u)); ++i) {
        h = (h ^ (h >> 13u)) * 1664525u + 1013904223u;
    }
    float b = (h == 12345u) ? 0.0 : (64.0 / 255.0);
    return vec4(float(p.x & 255u) / 255.0, float(p.y & 255u) / 255.0, b, 1.0);
}
)glsl";

class Block_compressor_written_source_test : public Block_compressor_test
{
protected:
    // What the writer's barrier orders. Vulkan's encoder relies on it naming compute reads; the compute encoder does not.
#if defined(ERHE_GRAPHICS_API_VULKAN)
    static constexpr std::uint64_t c_usage_after = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::fragment_shader | Image_usage_flag_bit_mask::compute_shader;
#else
    static constexpr std::uint64_t c_usage_after = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::fragment_shader;
#endif

    void SetUp() override
    {
        Block_compressor_test::SetUp();
        if (!m_compressor->can_encode(Format::format_bc7_unorm)) {
            GTEST_SKIP() << "no GPU encoder of this format on this backend";
        }
        m_texture = std::make_shared<Texture>(
            device(),
            Texture_create_info{
                .device      = device(),
                .usage_mask  =
                    Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst |
                    Image_usage_flag_bit_mask::color_attachment | Image_usage_flag_bit_mask::storage,
                .type        = Texture_type::texture_2d,
                .pixelformat = Format::format_8_vec4_unorm,
                .width       = c_written_size,
                .height      = c_written_size,
                .debug_label = erhe::utility::Debug_label{"block compressor written source"}
            }
        );
        // Stale texels, which an encode that does not wait for the writer reads.
        seed_subresource_rgba8(*m_texture, 0, 0, std::vector<std::uint8_t>(static_cast<std::size_t>(c_written_size) * c_written_size * 4, std::uint8_t{200}));
    }

    void TearDown() override
    {
        m_texture.reset();
        Block_compressor_test::TearDown();
    }

    // Submits the writer without waiting for it, then encodes the texture.
    void encode_behind(const std::function<void(Command_buffer&)>& record_writer)
    {
        std::vector<std::uint8_t> pixels;
        for (int y = 0; y < c_written_size; ++y) {
            for (int x = 0; x < c_written_size; ++x) {
                pixels.insert(pixels.end(), {static_cast<std::uint8_t>(x & 255), static_cast<std::uint8_t>(y & 255), std::uint8_t{64}, std::uint8_t{255}});
            }
        }
        // Also builds the kernel, which must not give the writer time to finish.
        const Block_compression_result expected = compress_pixels(pixels, Format::format_bc7_unorm, Block_compression_effort::high, c_written_size, c_written_size);
        ASSERT_EQ(expected.status, Block_compression_status::ready) << expected.error;

        ASSERT_TRUE(device().wait_frame());
        Command_buffer& writer = device().get_command_buffer(0);
        writer.begin();
        record_writer(writer);
        writer.end();
        Command_buffer* writers[] = { &writer };
        device().submit_command_buffers(std::span<Command_buffer* const>{writers});
        const Block_compression_result result = m_compressor->compress(
            Block_compression_request{.texture = m_texture.get(), .format = Format::format_bc7_unorm}
        );
        device().wait_idle();
        ASSERT_TRUE(device().end_frame());
        ASSERT_EQ(result.status, Block_compression_status::ready) << result.error;
        EXPECT_TRUE(result.blocks == expected.blocks) << "the encode read texels the writer had not written";
    }

    std::shared_ptr<Texture> m_texture;
};

TEST_F(Block_compressor_written_source_test, render_pass)
{
    const Bind_group_layout layout{
        device(), Bind_group_layout_create_info{.debug_label = erhe::utility::Debug_label{"block compressor writer layout"}, .uses_texture_heap = false}
    };
    const Fragment_outputs fragment_outputs{{Fragment_output{.name = "out_color", .type = Glsl_type::float_vec4, .location = 0}}};
    const std::string fragment_source = std::string{c_pattern_glsl} + "void main() { out_color = slow_pattern(uvec2(floor(gl_FragCoord.xy))); }\n";
    constexpr const char* vertex_source = R"glsl(
void main()
{
    vec2 positions[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(positions[gl_VertexID], 0.0, 1.0);
}
)glsl";
    Shader_stages_prototype prototype = build_shader_stages(
        device(),
        Shader_stages_create_info{
            .name              = "block_compressor_writer",
            .fragment_outputs  = &fragment_outputs,
            .no_vertex_input   = true,
            .shaders           = {
                {Shader_type::vertex_shader,   std::string_view{vertex_source}},
                {Shader_type::fragment_shader, std::string_view{fragment_source}}
            },
            .bind_group_layout = &layout
        }
    );
    ASSERT_TRUE(prototype.is_valid());
    Shader_stages shader_stages{device(), std::move(prototype)};

    Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = m_texture.get();
    descriptor.color_attachments[0].clear_value   = std::array<double, 4>{0.0, 0.0, 0.0, 1.0};
    descriptor.color_attachments[0].load_action   = Load_action::Clear;
    descriptor.color_attachments[0].store_action  = Store_action::Store;
    descriptor.color_attachments[0].usage_before  = Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_before = Image_layout::shader_read_only_optimal;
    descriptor.color_attachments[0].usage_after   = c_usage_after;
    descriptor.color_attachments[0].layout_after  = Image_layout::shader_read_only_optimal;
    descriptor.render_target_width  = c_written_size;
    descriptor.render_target_height = c_written_size;
    descriptor.debug_label          = erhe::utility::Debug_label{"block compressor writer"};

    Render_pipeline_create_info pipeline_create_info;
    pipeline_create_info.base.input_assembly                    = Input_assembly_state::triangle;
    pipeline_create_info.base.rasterization                     = Rasterization_state::cull_mode_none;
    pipeline_create_info.base.depth_stencil.depth_test_enable   = false;
    pipeline_create_info.base.depth_stencil.depth_write_enable  = false;
    pipeline_create_info.base.depth_stencil.stencil_test_enable = false;
    pipeline_create_info.base.bind_group_layout                 = &layout;
    pipeline_create_info.base.color_blend                       = &Color_blend_state::color_blend_disabled;
    pipeline_create_info.shader_stages                          = &shader_stages;
    pipeline_create_info.vertex_input                           = nullptr;
    pipeline_create_info.set_format_from_render_pass(descriptor);
    const Render_pipeline pipeline{device(), pipeline_create_info};
    ASSERT_TRUE(pipeline.is_valid());

    encode_behind(
        [&](Command_buffer& command_buffer) {
            Render_pass              render_pass{device(), descriptor};
            Render_command_encoder   encoder = device().make_render_command_encoder(command_buffer);
            const Scoped_render_pass scoped{render_pass, command_buffer};
            encoder.set_viewport_rect    (0, 0, c_written_size, c_written_size);
            encoder.set_scissor_rect     (0, 0, c_written_size, c_written_size);
            encoder.set_bind_group_layout(&layout);
            encoder.set_render_pipeline  (pipeline);
            encoder.draw_primitives      (Primitive_type::triangle, 0, 3);
        }
    );
}

TEST_F(Block_compressor_written_source_test, compute_dispatch)
{
    const Bind_group_layout layout{
        device(),
        Bind_group_layout_create_info{
            .bindings = {
                Bind_group_layout_binding{
                    .binding_point = 0,
                    .type          = Binding_type::storage_image,
                    .name          = "i_image",
                    .glsl_type     = Glsl_type::image_2d,
                    .image_format  = "rgba8",
                    .stage_flags   = Shader_stage_flags::compute
                }
            },
            .debug_label       = erhe::utility::Debug_label{"block compressor compute writer layout"},
            .uses_texture_heap = false
        }
    };
    const std::string source =
        std::string{"layout(local_size_x = 8, local_size_y = 8) in;\n"} + c_pattern_glsl +
        "void main() { imageStore(i_image, ivec2(gl_GlobalInvocationID.xy), slow_pattern(gl_GlobalInvocationID.xy)); }\n";
    const Compute_program program = make_compute_program("block_compressor_compute_writer", source, {}, {}, {}, layout);
    ASSERT_TRUE(program.is_valid());

    constexpr std::uint64_t storage_usage = Image_usage_flag_bit_mask::storage | Image_usage_flag_bit_mask::compute_shader;
    encode_behind(
        [&](Command_buffer& command_buffer) {
            command_buffer.texture_barrier(*m_texture, Image_usage_flag_bit_mask::sampled, storage_usage, Barrier_scope::earlier_submissions);
            {
                Compute_command_encoder encoder = device().make_compute_command_encoder(command_buffer);
                encoder.set_bind_group_layout(&layout);
                encoder.set_compute_pipeline (*program.pipeline);
                encoder.set_storage_image    (0, *m_texture);
                encoder.dispatch_compute     (c_written_size / 8, c_written_size / 8, 1);
            }
            command_buffer.texture_barrier(*m_texture, storage_usage, c_usage_after);
        }
    );
}

} // namespace erhe::graphics::test
