// state/item_trees.json (doc/editor/windows.md "Row open state"): what a load does with a file it cannot use.

#include "windows/item_tree_state_store.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace {

using editor::Item_tree_state_file;
using editor::Item_tree_state_store;

class Item_tree_state_store_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"editor_item_trees_"} + info->name());
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
        ASSERT_TRUE(std::filesystem::create_directories(m_directory));
        m_path = m_directory / "item_trees.json";
        dismiss_notices();
    }

    void TearDown() override
    {
        erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_write);
        dismiss_notices();
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    [[nodiscard]] static auto has_notice() -> bool
    {
        std::string text;
        return erhe::file::get_file_notice(text);
    }

    static void dismiss_notices()
    {
        while (has_notice()) {
            erhe::file::dismiss_file_notice();
        }
    }

    void write(const std::string& text) const
    {
        ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, text));
    }

    [[nodiscard]] auto read() const -> std::string
    {
        return erhe::file::read("test", m_path).value_or(std::string{});
    }

    [[nodiscard]] auto has_copy() const -> bool
    {
        return std::filesystem::exists(m_directory / "item_trees.json.damaged");
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_path;
};

TEST_F(Item_tree_state_store_test, keeps_the_state_of_the_rows)
{
    Item_tree_state_store store{Item_tree_state_file::used, m_path};
    EXPECT_FALSE(store.get_open("tree", "row").has_value());
    store.set_open("tree", "row", true);
    const Item_tree_state_store again{Item_tree_state_file::used, m_path};
    EXPECT_EQ(again.get_open("tree", "row"), std::optional<bool>{true});
    EXPECT_FALSE(has_notice());
}

TEST_F(Item_tree_state_store_test, another_version_starts_folded_without_a_notice)
{
    const std::string text = R"({"_version":2,"trees":{"tree":{"row":true}}})";
    write(text);
    const Item_tree_state_store store{Item_tree_state_file::used, m_path};
    EXPECT_FALSE(store.get_open("tree", "row").has_value());
    EXPECT_FALSE(has_notice());
    EXPECT_FALSE(has_copy());
    EXPECT_EQ(read(), text);
}

TEST_F(Item_tree_state_store_test, a_damaged_file_is_reported_once)
{
    for (const char* const text : {"{", "[]", R"({"trees":{}})", R"({"_version":"1","trees":{}})", R"({"_version":1,"trees":[]})"}) {
        write(text);
        {
            const Item_tree_state_store store{Item_tree_state_file::used, m_path};
        }
        EXPECT_TRUE(has_notice()) << text;
        EXPECT_TRUE(has_copy()) << text;
        dismiss_notices();
        const Item_tree_state_store again{Item_tree_state_file::used, m_path};
        EXPECT_FALSE(has_notice()) << text;
    }
}

TEST_F(Item_tree_state_store_test, a_read_only_run_leaves_a_damaged_file)
{
    erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
    write("{");
    const Item_tree_state_store store{Item_tree_state_file::used, m_path};
    EXPECT_TRUE(has_notice());
    EXPECT_EQ(read(), "{");
}

TEST_F(Item_tree_state_store_test, a_run_without_the_file_neither_reads_nor_writes_it)
{
    write("{");
    Item_tree_state_store store{Item_tree_state_file::none, m_path};
    store.set_open("tree", "row", true);
    EXPECT_FALSE(has_notice());
    EXPECT_EQ(read(), "{");
}

} // anonymous namespace
