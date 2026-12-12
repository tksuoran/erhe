#include "erhe_graphics/zstd_codec.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

TEST(Zstd_codec, round_trip)
{
    std::vector<std::uint8_t> data(100000);
    for (std::size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<std::uint8_t>((i / 7) & 0xffu);
    }
    const std::vector<std::uint8_t> frame = erhe::graphics::zstd_compress(data, 3);
    ASSERT_FALSE(frame.empty());
    EXPECT_LT(frame.size(), data.size());
    std::vector<std::uint8_t> out(data.size());
    ASSERT_TRUE(erhe::graphics::zstd_decompress(frame, out));
    EXPECT_EQ(out, data);
}

TEST(Zstd_codec, refuses_damaged_or_other_size)
{
    const std::vector<std::uint8_t> data(1000, 7);
    const std::vector<std::uint8_t> frame = erhe::graphics::zstd_compress(data, 3);
    std::vector<std::uint8_t> shorter(data.size() - 1);
    EXPECT_FALSE(erhe::graphics::zstd_decompress(frame, shorter));
    std::vector<std::uint8_t> longer(data.size() + 1);
    EXPECT_FALSE(erhe::graphics::zstd_decompress(frame, longer));
    const std::vector<std::uint8_t> zeros(frame.size(), 0);
    std::vector<std::uint8_t> out(data.size());
    EXPECT_FALSE(erhe::graphics::zstd_decompress(zeros, out));
}

} // anonymous namespace
