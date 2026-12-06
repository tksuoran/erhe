#include "gpu_test_fixture.hpp"

#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/device.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace erhe::graphics::test {

// Smoke test: host pixels to BC7 blocks, or the unavailable status off Vulkan.
TEST_F(Gpu_test, block_compressor_pixels_to_bc7)
{
    constexpr int width  = 64;
    constexpr int height = 64;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t offset = static_cast<std::size_t>(((y * width) + x) * 4);
            pixels[offset + 0] = static_cast<std::uint8_t>(x * 4);
            pixels[offset + 1] = static_cast<std::uint8_t>(y * 4);
            pixels[offset + 2] = 128;
            pixels[offset + 3] = 255;
        }
    }

    Block_compressor compressor{Block_compressor_create_info{.device = device()}};
    const Block_compression_result result = compressor.compress(
        Block_compression_request{
            .pixels = pixels,
            .width  = width,
            .height = height,
            .format = erhe::dataformat::Format::format_bc7_unorm,
            .effort = Block_compression_effort::high
        }
    );

    if (!compressor.is_available()) {
        EXPECT_EQ(result.status, Block_compression_status::unavailable);
        return;
    }
    ASSERT_EQ(result.status, Block_compression_status::ready) << result.error;
    EXPECT_EQ(result.format, erhe::dataformat::Format::format_bc7_unorm);
    EXPECT_EQ(result.width,  width);
    EXPECT_EQ(result.height, height);
    EXPECT_EQ(result.blocks.size(), static_cast<std::size_t>((width / 4) * (height / 4) * 16));
}

} // namespace erhe::graphics::test
