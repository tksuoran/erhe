#include "erhe_net/ring_buffer.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

using erhe::net::Ring_buffer;

namespace {

constexpr std::array<uint8_t, 8> c_bytes{1, 2, 3, 4, 5, 6, 7, 8};

}

TEST(Ring_buffer, producing_nothing_keeps_an_empty_buffer_empty)
{
    Ring_buffer buffer{8};
    buffer.end_produce(0);
    EXPECT_TRUE(buffer.empty());
    EXPECT_FALSE(buffer.full());
    EXPECT_EQ(buffer.size_available_for_write(), 8u);
}

TEST(Ring_buffer, consuming_nothing_keeps_a_full_buffer_full)
{
    Ring_buffer buffer{8};
    ASSERT_EQ(buffer.write(c_bytes.data(), 8), 8u);
    buffer.end_consume(0);
    EXPECT_TRUE(buffer.full());
    EXPECT_EQ(buffer.size(), 8u);
}

TEST(Ring_buffer, rotate_makes_wrapped_content_contiguous)
{
    Ring_buffer buffer{8};
    ASSERT_EQ(buffer.write(c_bytes.data(), 6), 6u);
    ASSERT_EQ(buffer.discard(5), 5u);
    ASSERT_EQ(buffer.write(c_bytes.data(), 5), 5u); // content: 6 1 2 3 4 5, wrapped

    buffer.rotate();

    std::size_t    before_wrap{0};
    std::size_t    after_wrap {0};
    const uint8_t* content = buffer.begin_consume(before_wrap, after_wrap);
    ASSERT_EQ(before_wrap, 6u);
    EXPECT_EQ(after_wrap, 0u);
    const std::array<uint8_t, 6> expected{6, 1, 2, 3, 4, 5};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(content[i], expected[i]);
    }
    buffer.end_consume(6);
    EXPECT_TRUE(buffer.empty());
}
