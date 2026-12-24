// The expected values are those of XXH32() in the reference implementation (xxhash.c).

#include "erhe_hash/xxhash.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace {

constexpr uint32_t c_seed = 0x9E3779B1u;

[[nodiscard]] constexpr auto xxh32(const std::string_view text, const uint32_t seed) -> uint32_t
{
    return compiletime_xxhash::xxh32(text.data(), text.size(), seed);
}

// Usable in constant expressions: the values the editor's widget ids come from
static_assert(ERHE_HASH("move")   == 0x32371CBDu);
static_assert(ERHE_HASH("rotate") == 0x064429BCu);
static_assert(ERHE_HASH("scale")  == 0xFF1691EEu);
static_assert(ERHE_HASH("select") == 0x80535EB8u);
static_assert(ERHE_HASH("")       == 0x02CC5D05u);

} // anonymous namespace

TEST(Xxh32, empty)
{
    static_assert(xxh32("", 0) == 0x02CC5D05u);
    EXPECT_EQ(xxh32("", 0),      0x02CC5D05u);
    EXPECT_EQ(xxh32("", c_seed), 0x36B78AE7u);
    EXPECT_EQ(compiletime_xxhash::xxh32(nullptr, 0, 0), 0x02CC5D05u);
}

TEST(Xxh32, shorter_than_a_lane)
{
    static_assert(xxh32("abc", 0) == 0x32D153FFu);
    EXPECT_EQ(xxh32("a",   0),      0x550D7456u);
    EXPECT_EQ(xxh32("a",   c_seed), 0x9E1633E4u);
    EXPECT_EQ(xxh32("abc", 0),      0x32D153FFu);
    EXPECT_EQ(xxh32("abc", c_seed), 0xA1AE7709u);
    // Bytes above 127 are unsigned whether char is or not
    EXPECT_EQ(xxh32("\xff\x80\x7f", 0),      0x53AD5372u);
    EXPECT_EQ(xxh32("\xff\x80\x7f", c_seed), 0xF0591715u);
}

TEST(Xxh32, shorter_than_a_stripe)
{
    static_assert(xxh32("0123456789", c_seed) == 0xCA18BB34u);
    EXPECT_EQ(xxh32("abcd",            0),      0xA3643705u);
    EXPECT_EQ(xxh32("abcd",            c_seed), 0x0A7E979Cu);
    EXPECT_EQ(xxh32("0123456789",      0),      0x950C9C0Au);
    EXPECT_EQ(xxh32("0123456789",      c_seed), 0xCA18BB34u);
    EXPECT_EQ(xxh32("123456789012345", 0),      0xDA7B17E8u);
    EXPECT_EQ(xxh32("123456789012345", c_seed), 0xEA34B98Bu);
}

TEST(Xxh32, stripes)
{
    static_assert(xxh32("Nobody inspects the spammish repetition", 0) == 0xE2293B2Fu);
    EXPECT_EQ(xxh32("1234567890123456",                            0),      0x03BF5152u);
    EXPECT_EQ(xxh32("1234567890123456",                            c_seed), 0x361FD668u);
    EXPECT_EQ(xxh32("0123456789abcdef0123456789abcdef",            0),      0xEB888D30u);
    EXPECT_EQ(xxh32("0123456789abcdef0123456789abcdef",            c_seed), 0xD5CBF572u);
    EXPECT_EQ(xxh32("Nobody inspects the spammish repetition",     0),      0xE2293B2Fu);
    EXPECT_EQ(xxh32("Nobody inspects the spammish repetition",     c_seed), 0xC9E89E68u);
    EXPECT_EQ(xxh32("The quick brown fox jumps over the lazy dog", 0),      0xE85EA4DEu);
    EXPECT_EQ(xxh32("The quick brown fox jumps over the lazy dog", c_seed), 0x98C7F3BFu);
}

TEST(Xxh32, literal_is_hashed_without_its_terminating_zero)
{
    const std::string text{"select"};
    EXPECT_EQ(ERHE_HASH("select"), compiletime_xxhash::xxh32(text.data(), text.size(), 0));
}
