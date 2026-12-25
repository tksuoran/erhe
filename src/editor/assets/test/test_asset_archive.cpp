#include "assets/asset_archive.hpp"

#include <gtest/gtest.h>
#include <miniz.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

using editor::Archive_extract_monitor;
using editor::Archive_selection;
using editor::Asset_fetch_archive;

class Asset_archive_test : public testing::Test
{
protected:
    void SetUp() override
    {
        m_directory = std::filesystem::temp_directory_path() / ("erhe_asset_archive_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(m_directory / "out");
    }

    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    void write_zip(const std::vector<std::pair<std::string, std::string>>& entries)
    {
        mz_zip_archive zip{};
        ASSERT_TRUE(mz_zip_writer_init_file(&zip, (m_directory / "a.zip").string().c_str(), 0));
        for (const std::pair<std::string, std::string>& entry : entries) {
            ASSERT_TRUE(mz_zip_writer_add_mem(&zip, entry.first.c_str(), entry.second.data(), entry.second.size(), static_cast<mz_uint>(MZ_DEFAULT_LEVEL)));
        }
        ASSERT_TRUE(mz_zip_writer_finalize_archive(&zip));
        ASSERT_TRUE(mz_zip_writer_end(&zip));
    }

    [[nodiscard]] auto extract(const std::uint64_t max_extracted_bytes, const Archive_selection selection, const bool cancelled = false) const -> std::string
    {
        return editor::extract_archive(
            m_directory / "a.zip",
            Asset_fetch_archive{.selection = selection, .gltf_path = "a.gltf", .max_received_bytes = 0, .max_extracted_bytes = max_extracted_bytes},
            m_directory / "out",
            Archive_extract_monitor{.is_cancelled = [cancelled]() { return cancelled; }, .on_progress = [](std::uint64_t, std::uint64_t) {}}
        );
    }

    std::filesystem::path m_directory;
};

TEST_F(Asset_archive_test, extracts_up_to_the_limit)
{
    write_zip({{"a.gltf", "{}"}, {"b.bin", std::string(1000, 'b')}});
    EXPECT_NE(extract(1001, Archive_selection::all_entries).find("more than"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(m_directory / "out" / "a.gltf"));
    EXPECT_EQ(extract(1002, Archive_selection::all_entries), "");
    EXPECT_EQ(std::filesystem::file_size(m_directory / "out" / "b.bin"), 1000u);
}

TEST_F(Asset_archive_test, only_selected_entries_count)
{
    write_zip({{"a.gltf", "{\"buffers\":[{\"uri\":\"b.bin\"}]}"}, {"b.bin", "b"}, {"c.bin", std::string(1000, 'c')}});
    EXPECT_EQ(extract(100, Archive_selection::gltf_dependencies), "");
    EXPECT_TRUE (std::filesystem::exists(m_directory / "out" / "b.bin"));
    EXPECT_FALSE(std::filesystem::exists(m_directory / "out" / "c.bin"));
}

TEST_F(Asset_archive_test, cancel_ends_the_extraction)
{
    write_zip({{"a.gltf", "{}"}});
    EXPECT_EQ(extract(100, Archive_selection::all_entries, true), "cancelled");
}

TEST_F(Asset_archive_test, a_move_never_replaces_what_is_there)
{
    const std::filesystem::path from = m_directory / "from";
    const std::filesystem::path to   = m_directory / "to";
    std::filesystem::create_directories(from / "textures");
    std::filesystem::create_directories(to);
    const auto write = [](const std::filesystem::path& path, const std::string& text) { std::ofstream{path, std::ios::binary} << text; };
    const auto read  = [](const std::filesystem::path& path) {
        std::ifstream file{path, std::ios::binary};
        return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    };
    write(from / "a.gltf", "fetched");
    write(from / "z.bin", "fetched");
    write(from / "textures" / "t.png", "fetched");
    write(to / "z.bin", "of the user");

    EXPECT_NE(editor::move_into_directory(from, to).find("z.bin exists already"), std::string::npos);
    EXPECT_EQ(read(to / "z.bin"), "of the user");
    EXPECT_FALSE(std::filesystem::exists(to / "a.gltf"));
    EXPECT_FALSE(std::filesystem::exists(to / "textures"));

    std::filesystem::remove(to / "z.bin");
    EXPECT_EQ(editor::move_into_directory(from, to), "");
    EXPECT_EQ(read(to / "z.bin"), "fetched");
    EXPECT_EQ(read(to / "textures" / "t.png"), "fetched");
    EXPECT_TRUE(std::filesystem::is_empty(from));
}

}
