// convert(): one known element of every source format, and the range handling of the destinations.

#include "erhe_dataformat/dataformat.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using erhe::dataformat::convert;
using erhe::dataformat::convert_clamped;
using erhe::dataformat::Format;

class Source_case
{
public:
    Format                    format;
    std::vector<std::uint8_t> bytes;
    std::array<float, 4>      expected;
};

template <typename T>
[[nodiscard]] auto to_bytes(const std::vector<T>& values) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> bytes(values.size() * sizeof(T));
    std::memcpy(bytes.data(), values.data(), bytes.size());
    return bytes;
}

// The four formats of one component type: scalar .. vec4 of the same values.
template <typename T>
void add_cases(std::vector<Source_case>& cases, const std::array<Format, 4>& formats, const std::array<T, 4>& values, const std::array<float, 4>& expected)
{
    for (std::size_t count = 1; count <= 4; ++count) {
        std::array<float, 4> expected_value{0.0f, 0.0f, 0.0f, 0.0f};
        for (std::size_t i = 0; i < count; ++i) {
            expected_value[i] = expected[i];
        }
        cases.push_back(Source_case{formats[count - 1], to_bytes(std::vector<T>(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(count))), expected_value});
    }
}

[[nodiscard]] auto make_cases() -> std::vector<Source_case>
{
    std::vector<Source_case> cases;
#define ERHE_FORMATS(bits, kind) {Format::format_##bits##_scalar_##kind, Format::format_##bits##_vec2_##kind, Format::format_##bits##_vec3_##kind, Format::format_##bits##_vec4_##kind}
    const std::array<std::int8_t,   4> s8   {-128, 127, -1, 64};
    const std::array<std::uint8_t,  4> u8   {255, 128, 51, 1};
    const std::array<std::int16_t,  4> s16  {-32768, 32767, -1, 256};
    const std::array<std::uint16_t, 4> u16  {65535, 32768, 13107, 1};
    const std::array<std::int32_t,  4> s32  {-100000, 100000, -1, 7};
    const std::array<std::uint32_t, 4> u32  {100000, 1, 2, 3};
    const std::array<float,         4> f32  {-1.5f, 0.25f, 1000.0f, 3.0f};
    const std::array<std::uint16_t, 4> half {0x3C00u, 0xC000u, 0x3800u, 0x7BFFu};
    add_cases(cases, ERHE_FORMATS( 8, sint),    s8,  {-128.0f, 127.0f, -1.0f, 64.0f});
    add_cases(cases, ERHE_FORMATS( 8, sscaled), s8,  {-128.0f, 127.0f, -1.0f, 64.0f});
    add_cases(cases, ERHE_FORMATS( 8, snorm),   s8,  {-1.0f, 1.0f, -1.0f / 127.0f, 64.0f / 127.0f});
    add_cases(cases, ERHE_FORMATS( 8, uint),    u8,  {255.0f, 128.0f, 51.0f, 1.0f});
    add_cases(cases, ERHE_FORMATS( 8, uscaled), u8,  {255.0f, 128.0f, 51.0f, 1.0f});
    add_cases(cases, ERHE_FORMATS( 8, unorm),   u8,  {1.0f, 128.0f / 255.0f, 0.2f, 1.0f / 255.0f});
    add_cases(cases, ERHE_FORMATS( 8, srgb),    u8,  {1.0f, 0.215861f, 0.033105f, 1.0f / 255.0f}); // the fourth is alpha: linear
    add_cases(cases, ERHE_FORMATS(16, sint),    s16, {-32768.0f, 32767.0f, -1.0f, 256.0f});
    add_cases(cases, ERHE_FORMATS(16, sscaled), s16, {-32768.0f, 32767.0f, -1.0f, 256.0f});
    add_cases(cases, ERHE_FORMATS(16, snorm),   s16, {-1.0f, 1.0f, -1.0f / 32767.0f, 256.0f / 32767.0f});
    add_cases(cases, ERHE_FORMATS(16, uint),    u16, {65535.0f, 32768.0f, 13107.0f, 1.0f});
    add_cases(cases, ERHE_FORMATS(16, uscaled), u16, {65535.0f, 32768.0f, 13107.0f, 1.0f});
    add_cases(cases, ERHE_FORMATS(16, unorm),   u16, {1.0f, 32768.0f / 65535.0f, 0.2f, 1.0f / 65535.0f});
    add_cases(cases, ERHE_FORMATS(16, float),   half, {1.0f, -2.0f, 0.5f, 65504.0f});
    add_cases(cases, ERHE_FORMATS(32, sint),    s32, {-100000.0f, 100000.0f, -1.0f, 7.0f});
    add_cases(cases, ERHE_FORMATS(32, uint),    u32, {100000.0f, 1.0f, 2.0f, 3.0f});
    add_cases(cases, ERHE_FORMATS(32, float),   f32, f32);
#undef ERHE_FORMATS

    cases.push_back({Format::format_8_vec4_bgra_unorm, {51, 128, 255, 1}, {1.0f, 128.0f / 255.0f, 0.2f, 1.0f / 255.0f}});
    cases.push_back({Format::format_8_vec4_bgra_srgb,  {51, 128, 255, 1}, {1.0f, 0.215861f, 0.033105f, 1.0f / 255.0f}});

    // First component in the low bits: 1023, 512, 1 and 2.
    const std::vector<std::uint8_t> packed = to_bytes(std::vector<std::uint32_t>{1023u | (512u << 10) | (1u << 20) | (2u << 30)});
    cases.push_back({Format::format_packed1010102_vec4_unorm,      packed, {1.0f, 512.0f / 1023.0f, 1.0f / 1023.0f, 2.0f / 3.0f}});
    cases.push_back({Format::format_packed1010102_vec4_bgra_unorm, packed, {1.0f / 1023.0f, 512.0f / 1023.0f, 1.0f, 2.0f / 3.0f}});
    cases.push_back({Format::format_packed1010102_vec4_snorm,      packed, {-1.0f / 511.0f, -1.0f, 1.0f / 511.0f, -1.0f}});
    cases.push_back({Format::format_packed1010102_vec4_uint,       packed, {1023.0f, 512.0f, 1.0f, 2.0f}});
    cases.push_back({Format::format_packed1010102_vec4_sint,       packed, {-1.0f, -512.0f, 1.0f, -2.0f}});

    // 11, 11 and 10 bit floats 1.0, 0.5 and 2.0: exponent 15, 14 and 16, mantissa 0.
    const std::vector<std::uint8_t> small_floats = to_bytes(std::vector<std::uint32_t>{(15u << 6) | (14u << 17) | (16u << 27)});
    cases.push_back({Format::format_packed111110_vec3_unorm, small_floats, {1.0f, 0.5f, 2.0f, 0.0f}});
    return cases;
}

[[nodiscard]] auto is_source_format(const Format format) -> bool
{
    const bool is_depth_stencil =
        (erhe::dataformat::get_depth_size_bits(format) != 0) ||
        (erhe::dataformat::get_stencil_size_bits(format) != 0);
    return !is_depth_stencil && !erhe::dataformat::is_block_compressed(format);
}

} // anonymous namespace

TEST(Convert, every_source_format_reads_its_components)
{
    for (const Source_case& source : make_cases()) {
        SCOPED_TRACE(erhe::dataformat::c_str(source.format));
        ASSERT_EQ(source.bytes.size(), erhe::dataformat::get_format_size_bytes(source.format));
        // An odd address: a source has no alignment, and a read past the element finds 0xAA.
        std::vector<std::uint8_t> storage(source.bytes.size() + 33, std::uint8_t{0xAAu});
        std::memcpy(storage.data() + 1, source.bytes.data(), source.bytes.size());
        std::array<float, 4> value{9.0f, 9.0f, 9.0f, 9.0f};
        convert(storage.data() + 1, source.format, value.data(), Format::format_32_vec4_float, 1.0f);
        for (std::size_t i = 0; i < 4; ++i) {
            EXPECT_NEAR(value[i], source.expected[i], 1e-5f) << "component " << i;
        }
    }
}

TEST(Convert, the_table_has_every_source_format)
{
    const std::vector<Source_case> cases = make_cases();
    std::size_t source_format_count = 0;
    for (unsigned int i = 1; i <= static_cast<unsigned int>(Format::format_packed1010102_vec4_bgra_unorm); ++i) {
        const Format format = static_cast<Format>(i);
        if (!is_source_format(format)) {
            continue;
        }
        ++source_format_count;
        bool found = false;
        for (const Source_case& source : cases) {
            found = found || (source.format == format);
        }
        EXPECT_TRUE(found) << erhe::dataformat::c_str(format);
    }
    EXPECT_EQ(source_format_count, cases.size());
}

TEST(Convert, integers_keep_their_value_between_integer_formats)
{
    const std::array<std::int8_t, 2>  source{-128, 127};
    std::array<std::int32_t, 4>       wide{};
    convert(source.data(), Format::format_8_vec2_sint, wide.data(), Format::format_32_vec4_sint, 1.0f);
    EXPECT_EQ(wide, (std::array<std::int32_t, 4>{-128, 127, 0, 0}));

    std::array<std::uint32_t, 4> unsigned_wide{};
    convert(source.data(), Format::format_8_vec2_sint, unsigned_wide.data(), Format::format_32_vec4_uint, 1.0f);
    EXPECT_EQ(unsigned_wide, (std::array<std::uint32_t, 4>{0, 127, 0, 0}));
}

TEST(Convert, floats_outside_an_integer_range_take_the_nearest_end)
{
    const std::array<float, 4> source{-1.0e20f, 1.0e20f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
    std::array<std::int32_t, 4>  signed_value{};
    std::array<std::uint32_t, 4> unsigned_value{};
    convert(source.data(), Format::format_32_vec4_float, signed_value.data(),   Format::format_32_vec4_sint, 1.0f);
    convert(source.data(), Format::format_32_vec4_float, unsigned_value.data(), Format::format_32_vec4_uint, 1.0f);
    constexpr std::int32_t  lowest  = std::numeric_limits<std::int32_t>::lowest();
    constexpr std::int32_t  highest = std::numeric_limits<std::int32_t>::max();
    constexpr std::uint32_t highest_unsigned = std::numeric_limits<std::uint32_t>::max();
    EXPECT_EQ(signed_value,   (std::array<std::int32_t,  4>{lowest, highest, 0, highest}));
    EXPECT_EQ(unsigned_value, (std::array<std::uint32_t, 4>{0, highest_unsigned, 0, highest_unsigned}));
}

TEST(Convert, clamped_values_fit_the_destination)
{
    const std::array<std::uint16_t, 4> joints{3, 255, 256, 65535};
    std::array<std::uint8_t, 4>        joints8{};
    convert_clamped(joints.data(), Format::format_16_vec4_uint, joints8.data(), Format::format_8_vec4_uint);
    EXPECT_EQ(joints8, (std::array<std::uint8_t, 4>{3, 255, 255, 255}));

    const std::array<float, 4>  color{-0.5f, 1.5f, std::numeric_limits<float>::quiet_NaN(), 1.0f};
    std::array<std::uint8_t, 4> color8{};
    convert_clamped(color.data(), Format::format_32_vec4_float, color8.data(), Format::format_8_vec4_unorm);
    EXPECT_EQ(color8, (std::array<std::uint8_t, 4>{0, 255, 0, 255}));

    // A destination without a range of its own takes the value as it is.
    std::array<float, 4> wide{};
    convert_clamped(joints.data(), Format::format_16_vec4_uint, wide.data(), Format::format_32_vec4_float);
    EXPECT_EQ(wide, (std::array<float, 4>{3.0f, 255.0f, 256.0f, 65535.0f}));
}

#if GTEST_HAS_DEATH_TEST
TEST(ConvertDeathTest, refuses_what_it_cannot_convert)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    std::array<std::uint8_t, 16> bytes{};
    std::array<float, 4>         value{};
    EXPECT_DEATH(convert(bytes.data(), Format::format_bc7_unorm, value.data(), Format::format_32_vec4_float, 1.0f), "");
    EXPECT_DEATH(convert(bytes.data(), Format::format_d32_sfloat, value.data(), Format::format_32_vec4_float, 1.0f), "");

    const std::uint32_t joint = 256;
    EXPECT_DEATH(convert(&joint, Format::format_32_scalar_uint, bytes.data(), Format::format_8_scalar_uint, 1.0f), "");
}
#endif
