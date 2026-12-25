#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

class Damaged_file_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"erhe_file_tests_damaged_"} + info->name());
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
        ASSERT_TRUE(std::filesystem::create_directories(m_directory));
        m_path = m_directory / "settings.json";
        clear_notices();
    }

    void TearDown() override
    {
        clear_notices();
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    static void clear_notices()
    {
        std::string text;
        while (erhe::file::get_file_notice(text)) {
            erhe::file::dismiss_file_notice();
        }
    }

    void write(const std::string& text) const
    {
        std::ofstream stream{m_path, std::ios::binary | std::ios::trunc};
        stream << text;
    }

    [[nodiscard]] auto read(const std::string& name) const -> std::string
    {
        return erhe::file::read("test", m_directory / name).value_or(std::string{});
    }

    [[nodiscard]] auto exists(const std::string& name) const -> bool
    {
        return std::filesystem::exists(m_directory / name);
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_path;
};

using erhe::file::Damaged_file_copy;

} // anonymous namespace

TEST_F(Damaged_file_test, the_content_is_kept_beside_the_file)
{
    write("{ first");
    static_cast<void>(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make));
    EXPECT_EQ(read("settings.json"), "{ first");
    EXPECT_EQ(read("settings.json.damaged"), "{ first");

    std::string notice;
    ASSERT_TRUE(erhe::file::get_file_notice(notice));
    EXPECT_NE(notice.find("a reason"), std::string::npos) << notice;
    EXPECT_NE(notice.find("settings.json.damaged"), std::string::npos) << notice;
}

TEST_F(Damaged_file_test, another_content_does_not_replace_an_earlier_copy)
{
    write("{ first");
    static_cast<void>(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make));
    static_cast<void>(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make));
    EXPECT_FALSE(exists("settings.json.damaged.2")) << "the same content is kept once";
    write("{ second");
    static_cast<void>(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make));
    EXPECT_EQ(read("settings.json.damaged"), "{ first");
    EXPECT_EQ(read("settings.json.damaged.2"), "{ second");
}

TEST_F(Damaged_file_test, no_copy_of_an_empty_file_or_when_none_is_wanted)
{
    write("");
    static_cast<void>(erhe::file::report_damaged_file(m_path, "it is empty", Damaged_file_copy::make));
    EXPECT_FALSE(exists("settings.json.damaged"));
    write("{");
    static_cast<void>(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::none));
    EXPECT_FALSE(exists("settings.json.damaged"));
}

TEST_F(Damaged_file_test, notices_stay_until_each_is_dismissed)
{
    erhe::file::add_file_notice("one");
    erhe::file::add_file_notice("two");
    erhe::file::add_file_notice("one"); // still shown
    std::string text;
    ASSERT_TRUE(erhe::file::get_file_notice(text));
    EXPECT_EQ(text, "one");
    erhe::file::dismiss_file_notice();
    ASSERT_TRUE(erhe::file::get_file_notice(text));
    EXPECT_EQ(text, "two");
    erhe::file::dismiss_file_notice();
    EXPECT_FALSE(erhe::file::get_file_notice(text));
}

TEST_F(Damaged_file_test, tells_whether_the_file_can_be_written_anew)
{
    write("{");
    EXPECT_FALSE(erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::none));
    EXPECT_TRUE (erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make));
    EXPECT_TRUE (erhe::file::report_damaged_file(m_path, "a reason", Damaged_file_copy::make)) << "the copy is there";
    write("");
    EXPECT_TRUE (erhe::file::report_damaged_file(m_path, "it is empty", Damaged_file_copy::make));
}

TEST_F(Damaged_file_test, loggers_of_a_damaged_configuration_show_their_warnings)
{
    erhe::log::initialize_log_sinks();
    write(R"({"loggers": {"erhe.file": )");
    erhe::file::initialize_logging(m_path.generic_string());
    const spdlog::level::level_enum level = erhe::file::log_file->level();

    erhe::log::set_default_log_level(spdlog::level::err);
    spdlog::drop(erhe::file::log_file->name());
    erhe::file::log_file.reset();

    EXPECT_EQ(level, spdlog::level::info);
}
