// The identity of a file and the file that is read, with a user root beside the resource root.

#include "assets/asset_paths.hpp"
#include "assets/editor_asset.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_file/program_directories.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>

namespace {

using editor::Editor_asset;
using editor::Editor_asset_access;
using editor::Editor_asset_location;
using editor::Editor_asset_registry;
using editor::find_asset_file;
using editor::is_shipped_asset_file;
using editor::make_asset_path_key;

void set_user_directory(const std::string& path) // empty: none
{
#if defined(_WIN32)
    _putenv_s("ERHE_USER_DIRECTORY", path.c_str());
#else
    if (path.empty()) {
        unsetenv("ERHE_USER_DIRECTORY");
    } else {
        setenv("ERHE_USER_DIRECTORY", path.c_str(), 1);
    }
#endif
}

class Asset_paths_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_start    = std::filesystem::current_path();
        m_root     = std::filesystem::canonical(std::filesystem::temp_directory_path()) / (std::string{"erhe_asset_paths_"} + info->name());
        m_resource = m_root / "resource";
        m_user     = m_root / "user";
        std::filesystem::remove_all(m_root);
        std::filesystem::create_directories(m_resource / "res" / "fonts");
        std::filesystem::create_directories(m_resource / "res" / "scenes");
        std::filesystem::create_directories(m_resource / "config" / "asset_paths_test");
        std::filesystem::current_path(m_resource);
        set_user_directory(m_user.string());
        ASSERT_EQ(erhe::file::enter_program_directories("asset_paths_test"), erhe::file::Enter_result::entered);
        write(get_shipped());
    }

    void TearDown() override
    {
        // Both roots are one again for the other tests
        set_user_directory({});
        std::filesystem::current_path(m_resource);
        EXPECT_EQ(erhe::file::enter_program_directories("asset_paths_test"), erhe::file::Enter_result::entered);
        std::filesystem::current_path(m_start);
        std::error_code error_code;
        std::filesystem::remove_all(m_root, error_code);
    }

    [[nodiscard]] auto get_shipped() const -> std::filesystem::path
    {
        return m_resource / "res" / "scenes" / "a.glb";
    }
    [[nodiscard]] auto get_user_file() const -> std::filesystem::path
    {
        return m_user / "res" / "scenes" / "a.glb";
    }
    static void write(const std::filesystem::path& path)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream{path} << "glTF";
    }

    std::filesystem::path m_start;
    std::filesystem::path m_root;
    std::filesystem::path m_resource;
    std::filesystem::path m_user;
};

TEST_F(Asset_paths_test, a_file_keeps_its_key_when_the_user_gets_one)
{
    const std::filesystem::path relative{"res/scenes/a.glb"};
    for (const bool has_user_file : {false, true}) {
        if (has_user_file) {
            write(get_user_file());
        }
        EXPECT_EQ(make_asset_path_key(relative),      get_user_file()) << has_user_file;
        EXPECT_EQ(make_asset_path_key(get_shipped()),   get_user_file()) << has_user_file;
        EXPECT_EQ(make_asset_path_key(get_user_file()), get_user_file()) << has_user_file;
        for (const std::filesystem::path& path : {relative, get_shipped(), get_user_file()}) {
            EXPECT_EQ(std::filesystem::absolute(find_asset_file(path)), has_user_file ? get_user_file() : get_shipped()) << path;
            EXPECT_EQ(is_shipped_asset_file(path), !has_user_file) << path;
        }
    }
    const std::filesystem::path elsewhere = m_root / "elsewhere" / "b.glb";
    EXPECT_EQ(make_asset_path_key(elsewhere), elsewhere);
    EXPECT_EQ(find_asset_file(elsewhere), elsewhere);
    EXPECT_FALSE(is_shipped_asset_file(elsewhere));
    EXPECT_EQ(editor::make_stored_path(get_shipped(), m_user / "res" / "other"), std::filesystem::path{"../scenes/a.glb"});
}

TEST_F(Asset_paths_test, the_editor_asset_of_a_shipped_file_is_below_the_user_root)
{
    Editor_asset_registry registry{m_user / "cache"};
    const std::shared_ptr<Editor_asset> asset = registry.get(get_shipped(), {}, Editor_asset_access::read);
    ASSERT_TRUE(asset);
    EXPECT_EQ(asset->get_location(), Editor_asset_location::default_location);
    EXPECT_EQ(asset->get_asset_path(), m_user / "res" / "scenes" / "a.erhe_editor");
    write(get_user_file()); // the scene is saved
    EXPECT_EQ(registry.get(get_user_file(), {}, Editor_asset_access::store), asset);
    EXPECT_FALSE(std::filesystem::exists(m_resource / "res" / "scenes" / "a.erhe_editor"));
}

TEST_F(Asset_paths_test, a_shipped_editor_asset_is_read_until_the_user_has_one)
{
    const std::filesystem::path shipped_asset = m_resource / "res" / "scenes" / "a.erhe_editor";
    const std::filesystem::path user_asset    = m_user     / "res" / "scenes" / "a.erhe_editor";
    ASSERT_TRUE(erhe::asset_store::Asset_store::open(shipped_asset, erhe::asset_store::Open_mode::editor_read_write));
    {
        Editor_asset_registry registry{m_user / "cache"};
        const std::shared_ptr<Editor_asset> shipped = registry.get(get_shipped(), {}, Editor_asset_access::read);
        ASSERT_TRUE(shipped);
        EXPECT_EQ(shipped->get_location(), Editor_asset_location::shipped);
        EXPECT_EQ(shipped->get_asset_path(), shipped_asset);
        EXPECT_EQ(editor::make_editor_asset_record(&registry, get_user_file(), get_user_file(), {}), "a.erhe_editor");
        EXPECT_FALSE(std::filesystem::exists(user_asset));
        const std::shared_ptr<Editor_asset> stored = registry.get(get_shipped(), {}, Editor_asset_access::store);
        ASSERT_TRUE(stored);
        EXPECT_EQ(stored->get_asset_path(), user_asset);
        EXPECT_EQ(registry.get(get_shipped(), {}, Editor_asset_access::read), stored);
    }
    Editor_asset_registry registry{m_user / "cache"};
    const std::shared_ptr<Editor_asset> next_session = registry.get(get_shipped(), {}, Editor_asset_access::read);
    ASSERT_TRUE(next_session);
    EXPECT_EQ(next_session->get_asset_path(), user_asset);
}

} // namespace
