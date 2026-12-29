#include "icon_cache.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace power_deluxe {

namespace {

[[nodiscard]] auto hash_of(const std::string& text) -> erhe::hash::Content_hash
{
    return erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(std::span<const char>{text}));
}

[[nodiscard]] auto read_bytes(const std::filesystem::path& path) -> std::vector<char>
{
    std::ifstream file{path, std::ios::binary};
    return std::vector<char>{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void write_bytes(const std::filesystem::path& path, const std::vector<char>& bytes)
{
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

}

class Icon_cache_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"power_deluxe_icon_cache_"} + info->name());
        std::filesystem::remove_all(m_directory);
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(m_directory, error);
    }

    std::filesystem::path                 m_directory;
    std::vector<erhe::hash::Content_hash> m_sources{hash_of("tank"), erhe::hash::Content_hash{}, hash_of("markers")};
    erhe::hash::Content_hash              m_key{make_icon_cache_key(m_sources, "plutosvg 1")};
    std::vector<uint8_t>                  m_content{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
};

TEST_F(Icon_cache_test, a_stored_content_is_loaded)
{
    const Icon_cache cache{m_directory / "made" / "by it"};
    EXPECT_FALSE(cache.load(m_key).has_value());
    cache.store(m_key, m_content);
    EXPECT_EQ(cache.load(m_key), std::optional<std::vector<uint8_t>>{m_content});
}

TEST_F(Icon_cache_test, the_key_follows_each_source_its_place_and_the_renderer)
{
    EXPECT_EQ(m_key, make_icon_cache_key(m_sources, "plutosvg 1"));
    EXPECT_NE(m_key, make_icon_cache_key(m_sources, "plutosvg 2"));
    std::vector<erhe::hash::Content_hash> changed = m_sources;
    changed[0] = hash_of("another tank");
    EXPECT_NE(m_key, make_icon_cache_key(changed, "plutosvg 1"));
    std::vector<erhe::hash::Content_hash> moved = m_sources;
    std::swap(moved[0], moved[1]);
    EXPECT_NE(m_key, make_icon_cache_key(moved, "plutosvg 1"));
}

TEST_F(Icon_cache_test, a_file_that_is_cut_at_any_place_is_not_loaded)
{
    const Icon_cache cache{m_directory};
    cache.store(m_key, m_content);
    const std::vector<char> whole = read_bytes(cache.get_path(m_key));
    for (std::size_t size = 0; size < whole.size(); ++size) {
        write_bytes(cache.get_path(m_key), std::vector<char>{whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size)});
        EXPECT_FALSE(cache.load(m_key).has_value()) << size << " bytes";
    }
    cache.store(m_key, m_content);
    EXPECT_TRUE(cache.load(m_key).has_value());
}

TEST_F(Icon_cache_test, a_file_with_a_damaged_byte_is_not_loaded)
{
    const Icon_cache cache{m_directory};
    cache.store(m_key, m_content);
    const std::vector<char> whole = read_bytes(cache.get_path(m_key));
    for (std::size_t i = 0; i < whole.size(); ++i) {
        std::vector<char> damaged = whole;
        damaged[i] = static_cast<char>(damaged[i] ^ 0x10);
        write_bytes(cache.get_path(m_key), damaged);
        EXPECT_FALSE(cache.load(m_key).has_value()) << "byte " << i;
    }
    std::vector<char> longer = whole;
    longer.push_back('x');
    write_bytes(cache.get_path(m_key), longer);
    EXPECT_FALSE(cache.load(m_key).has_value());
}

TEST_F(Icon_cache_test, another_key_is_a_miss_and_its_file_replaces_the_old_one)
{
    const Icon_cache               cache{m_directory};
    const erhe::hash::Content_hash other = make_icon_cache_key(m_sources, "plutosvg 2");
    cache.store(m_key, m_content);
    write_bytes(m_directory / "not_an_icon_file.txt", {'x'});
    EXPECT_FALSE(cache.load(other).has_value());
    std::filesystem::copy_file(cache.get_path(m_key), cache.get_path(other)); // the content of another key under this name
    EXPECT_FALSE(cache.load(other).has_value());
    cache.store(other, m_content);
    EXPECT_TRUE(cache.load(other).has_value());
    EXPECT_FALSE(std::filesystem::exists(cache.get_path(m_key)));
    EXPECT_TRUE(std::filesystem::exists(m_directory / "not_an_icon_file.txt"));
}

TEST_F(Icon_cache_test, a_directory_that_cannot_be_made_is_only_logged)
{
    std::filesystem::create_directories(m_directory);
    write_bytes(m_directory / "file", {'x'});
    const Icon_cache cache{m_directory / "file" / "cache"};
    cache.store(m_key, m_content);
    EXPECT_FALSE(cache.load(m_key).has_value());
}

} // namespace power_deluxe
