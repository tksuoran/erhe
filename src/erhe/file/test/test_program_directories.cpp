// find_program_directories() and the lookups of Program_directories, in directory trees made for each test.

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace {

using erhe::file::Program_directories;
using erhe::file::Program_directory_search;

class Program_directories_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"erhe_program_directories_"} + info->name());
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
        std::filesystem::create_directories(m_directory / "started_here");
        m_search = Program_directory_search{
            .program             = "game",
            .working_directory   = m_directory / "started_here",
            .executable          = m_directory / "package" / "game",
            .user_directory      = {},
            .user_data_directory = m_directory / "data"
        };
    }

    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    static void write(const std::filesystem::path& path, const std::string& text)
    {
        std::filesystem::create_directories(path.parent_path());
        ASSERT_TRUE(erhe::file::write_file(path, text));
    }

    static void make_resource_root(const std::filesystem::path& root)
    {
        std::filesystem::create_directories(root / "res");
        write(root / "config" / "game" / "erhe_graphics.json", "{}");
    }

    static void make_package(const std::filesystem::path& root)
    {
        make_resource_root(root);
        write(root / "erhe_package.txt", "package");
    }

    [[nodiscard]] auto find() const -> Program_directories
    {
        return erhe::file::find_program_directories(m_search).value_or(Program_directories{});
    }

    std::filesystem::path    m_directory;
    Program_directory_search m_search;
};

TEST_F(Program_directories_test, a_clone_is_both_roots)
{
    make_resource_root(m_directory / "clone");
    m_search.working_directory = m_directory / "clone" / "src" / "game";
    m_search.executable        = m_directory / "clone" / "build" / "bin" / "game";
    std::filesystem::create_directories(m_search.working_directory);

    const Program_directories found = find();
    EXPECT_EQ(found.resource_root, m_directory / "clone");
    EXPECT_EQ(found.user_root,     m_directory / "clone");
    EXPECT_EQ(found.executable,    m_search.executable);
    EXPECT_EQ(found.get_resource_path     ("res/shaders"),           "res/shaders");
    EXPECT_EQ(found.get_configuration_path("config/game/some.json"), "config/game/some.json");
}

TEST_F(Program_directories_test, a_clone_found_from_the_executable_is_both_roots_too)
{
    make_resource_root(m_directory / "clone");
    m_search.executable = m_directory / "clone" / "build" / "bin" / "game";
    const Program_directories found = find();
    EXPECT_EQ(found.resource_root, m_directory / "clone");
    EXPECT_EQ(found.user_root,     m_directory / "clone");
}

TEST_F(Program_directories_test, a_scratch_directory_comes_before_the_clone_of_the_executable)
{
    make_resource_root(m_directory / "clone");
    make_resource_root(m_directory / "started_here");
    m_search.executable = m_directory / "clone" / "build" / "bin" / "game";
    const Program_directories found = find();
    EXPECT_EQ(found.resource_root, m_directory / "started_here");
    EXPECT_EQ(found.user_root,     m_directory / "started_here");
}

TEST_F(Program_directories_test, a_package_is_the_same_wherever_it_is_started)
{
    make_package(m_directory / "package");
    make_package(m_directory / "other_package");
    make_resource_root(m_directory / "clone");
    m_search.executable = m_directory / "package" / "bin" / "game";
    for (const char* const start : {"started_here", "clone", "other_package", "package", "package/res"}) {
        m_search.working_directory = m_directory / start;
        const Program_directories found = find();
        EXPECT_EQ(found.resource_root, m_directory / "package") << start;
        EXPECT_EQ(found.user_root,     m_directory / "data" / "erhe" / "game") << start;
    }
}

TEST_F(Program_directories_test, a_package_inside_a_clone_is_a_package)
{
    make_resource_root(m_directory / "clone");
    make_package(m_directory / "clone" / "releases" / "package");
    m_search.executable        = m_directory / "clone" / "releases" / "package" / "game";
    m_search.working_directory = m_directory / "clone";
    const Program_directories found = find();
    EXPECT_EQ(found.resource_root, m_directory / "clone" / "releases" / "package");
    EXPECT_EQ(found.user_root,     m_directory / "data" / "erhe" / "game");
}

TEST_F(Program_directories_test, a_package_found_from_the_working_directory_is_not_written_to)
{
    make_package(m_directory / "package");
    m_search.working_directory = m_directory / "package";
    m_search.executable        = m_directory / "elsewhere" / "game";
    const Program_directories found = find();
    EXPECT_EQ(found.resource_root, m_directory / "package");
    EXPECT_EQ(found.user_root,     m_directory / "data" / "erhe" / "game");
}

TEST_F(Program_directories_test, the_named_user_directory_comes_first)
{
    make_package(m_directory / "package");
    make_resource_root(m_directory / "clone");
    for (const char* const root : {"package", "clone"}) {
        m_search.executable     = m_directory / root / "game";
        m_search.user_directory = m_directory / "named";
        EXPECT_EQ(find().resource_root, m_directory / root);
        EXPECT_EQ(find().user_root,     m_directory / "named");
        m_search.user_directory = "../relative"; // to where the program was started
        EXPECT_EQ(find().user_root,     m_directory / "relative");
        m_search.user_directory = ".";
        EXPECT_EQ(find().user_root,     m_directory / "started_here");
    }
}

TEST_F(Program_directories_test, a_bundle_has_its_resources_beside_the_executable_directory)
{
    const std::filesystem::path contents = m_directory / "Game.app" / "Contents";
    make_package(contents / "Resources");
    m_search.executable = contents / "MacOS" / "game";
    std::filesystem::create_directories(contents / "MacOS");
    for (const std::filesystem::path& start : {m_directory / "started_here", contents / "MacOS"}) {
        m_search.working_directory = start;
        EXPECT_EQ(find().resource_root, contents / "Resources");
        EXPECT_EQ(find().user_root,     m_directory / "data" / "erhe" / "game");
    }
}

TEST_F(Program_directories_test, a_root_needs_res_and_the_configuration_of_the_program)
{
    write(m_directory / "package" / "config" / "game" / "erhe_graphics.json", "{}");
    EXPECT_FALSE(erhe::file::find_program_directories(m_search).has_value());

    std::filesystem::create_directories(m_directory / "package" / "res");
    EXPECT_TRUE(erhe::file::find_program_directories(m_search).has_value());

    m_search.program = "editor";
    EXPECT_FALSE(erhe::file::find_program_directories(m_search).has_value());
}

TEST_F(Program_directories_test, a_user_root_is_no_resource_root)
{
    make_package(m_directory / "package");
    const std::filesystem::path user_root = m_directory / "data" / "erhe" / "game";
    write(user_root / "config" / "game" / "windows.json",    "{}");
    write(user_root / "res"    / "game" / "unit_types.json", "{}");
    m_search.working_directory = user_root;

    const std::optional<Program_directories> found = erhe::file::find_program_directories(m_search);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->resource_root, m_directory / "package");
    EXPECT_EQ(found->user_root,     user_root);
}

TEST_F(Program_directories_test, a_package_without_a_place_to_write_has_no_user_root)
{
    make_package(m_directory / "package");
    m_search.user_data_directory.clear();
    EXPECT_EQ(find().resource_root, m_directory / "package");
    EXPECT_TRUE(find().user_root.empty());
}

TEST_F(Program_directories_test, an_unknown_executable_is_not_searched)
{
    m_search.executable.clear();
    EXPECT_FALSE(erhe::file::find_program_directories(m_search).has_value());
}

TEST_F(Program_directories_test, the_configuration_of_the_user_comes_before_the_shipped_one)
{
    const Program_directories directories{
        .resource_root = m_directory / "package",
        .user_root     = m_directory / "user",
        .executable    = {}
    };
    const std::filesystem::path path{"config/game/windows.json"};
    EXPECT_EQ(directories.get_configuration_path(path), m_directory / "package" / path); // also when neither is there
    write(m_directory / "package" / path, "shipped");
    EXPECT_EQ(directories.get_configuration_path(path), m_directory / "package" / path);
    write(m_directory / "user" / path, "own");
    EXPECT_EQ(directories.get_configuration_path(path), m_directory / "user" / path);
    EXPECT_EQ(directories.get_resource_path     (path), m_directory / "package" / path);
    EXPECT_EQ(directories.get_resource_path(m_directory / "elsewhere"), m_directory / "elsewhere"); // an absolute path stays
}

TEST_F(Program_directories_test, before_the_start_paths_stay_as_they_are)
{
    EXPECT_EQ(erhe::file::get_resource_path     ("res/shaders"),        "res/shaders");
    EXPECT_EQ(erhe::file::get_configuration_path("config/game/a.json"), "config/game/a.json");
}

} // anonymous namespace
