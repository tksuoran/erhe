// Every texture file decode ends with pixels or with an error text.

#include "graphics/texture_file_decode.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/ktx2_container.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <fstream>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using editor::decode_texture_file;
using editor::settle_texture_file_decode;
using editor::Texture_file_decode;
using editor::Texture_file_use;
using editor::try_resize_pixels;
using erhe::graphics::Transcode_format_preference;

class Texture_file_decode_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"editor_texture_file_decode_"} + info->name());
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
        ASSERT_TRUE(std::filesystem::create_directories(m_directory));
    }

    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    // 8 x 8 raw ASTC blocks, which only a preview takes
    [[nodiscard]] auto write_ktx2() const -> std::filesystem::path
    {
        const std::vector<std::uint8_t>     blocks(4 * 16, std::uint8_t{0xFFu});
        const std::span<const std::uint8_t> view{blocks.data(), blocks.size()};
        const std::vector<std::uint8_t>     file = erhe::graphics::write_ktx2_raw_blocks(
            erhe::graphics::Ktx2_raw_blocks_image{.format = erhe::dataformat::Format::format_astc_4x4_srgb, .width = 8, .height = 8, .levels = {view}}
        );
        const std::filesystem::path path = m_directory / "blocks.ktx2";
        std::ofstream stream{path, std::ios::binary};
        stream.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        return path;
    }

    std::filesystem::path m_directory;
};

TEST_F(Texture_file_decode_test, an_exception_is_a_failed_decode)
{
    Texture_file_decode decode;
    settle_texture_file_decode(
        decode,
        [](Texture_file_decode& out) -> std::string {
            out.pixels.resize(16);
            throw std::runtime_error{"the file went away"};
        }
    );
    EXPECT_FALSE(decode.ok);
    EXPECT_NE(decode.error.find("the file went away"), std::string::npos) << decode.error;
    EXPECT_TRUE(decode.pixels.empty());

    settle_texture_file_decode(decode, [](Texture_file_decode&) -> std::string { throw std::bad_alloc{}; });
    EXPECT_FALSE(decode.ok);
    EXPECT_FALSE(decode.error.empty());

    settle_texture_file_decode(decode, [](Texture_file_decode& out) -> std::string { out.pixels.resize(4); return {}; });
    EXPECT_TRUE(decode.ok);
    EXPECT_EQ(decode.pixels.size(), 4u);
}

// The sanitizers end a program that asks for more than they can give, where new throws otherwise.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool c_is_huge_allocation_fatal = true;
#elif defined(__has_feature)
#   if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr bool c_is_huge_allocation_fatal = true;
#   else
constexpr bool c_is_huge_allocation_fatal = false;
#   endif
#else
constexpr bool c_is_huge_allocation_fatal = false;
#endif

TEST_F(Texture_file_decode_test, pixels_without_memory_are_an_answer)
{
    std::vector<std::uint8_t> pixels;
    EXPECT_FALSE(try_resize_pixels(pixels, std::numeric_limits<std::size_t>::max()));
    if constexpr (!c_is_huge_allocation_fatal) {
        EXPECT_FALSE(try_resize_pixels(pixels, std::numeric_limits<std::size_t>::max() / 4));
    }
    EXPECT_TRUE(pixels.empty());
    EXPECT_TRUE(try_resize_pixels(pixels, 4));
    EXPECT_EQ(pixels.size(), 4u);
}

TEST_F(Texture_file_decode_test, a_file_that_can_not_be_opened_fails)
{
    std::filesystem::create_directories(m_directory / "directory.png");
    for (const char* const name : {"missing.png", "missing.ktx2", "missing.dds", "directory.png"}) {
        const Texture_file_decode decode = decode_texture_file(m_directory / name, Texture_file_use::source, Transcode_format_preference::rgba8, 16384);
        EXPECT_FALSE(decode.ok) << name;
        EXPECT_FALSE(decode.error.empty()) << name;
    }
}

TEST_F(Texture_file_decode_test, the_largest_texture_of_the_device_is_the_limit)
{
    const std::filesystem::path path = write_ktx2();
    const Texture_file_decode fits = decode_texture_file(path, Texture_file_use::preview, Transcode_format_preference::rgba8, 8);
    EXPECT_TRUE(fits.ok) << fits.error;
    EXPECT_FALSE(fits.pixels.empty());

    const Texture_file_decode too_large = decode_texture_file(path, Texture_file_use::preview, Transcode_format_preference::rgba8, 4);
    EXPECT_FALSE(too_large.ok);
    EXPECT_NE(too_large.error.find("8x8"), std::string::npos) << too_large.error;
    EXPECT_NE(too_large.error.find("4x4"), std::string::npos) << too_large.error;

    const Texture_file_decode source = decode_texture_file(path, Texture_file_use::source, Transcode_format_preference::rgba8, 8);
    EXPECT_FALSE(source.ok) << "raw blocks are no source";
}

} // anonymous namespace
