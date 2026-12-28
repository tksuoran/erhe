// erhe::file::write_file_via_temp: the target is replaced only by a
// completed write; a failed write leaves it byte-identical and leaves no
// temporary file behind.

#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

#include <csignal>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>

#if defined(ERHE_OS_WINDOWS)
#   include <chrono>
#   include <vector>
#else
#   include <sys/resource.h>
#   include <unistd.h>
#endif

namespace {

class Write_file_via_temp_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const ::testing::TestInfo* const info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_directory = std::filesystem::temp_directory_path() / (std::string{"erhe_file_tests_"} + info->name());
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
        ASSERT_TRUE(std::filesystem::create_directories(m_directory));
        m_path = m_directory / "scene.glb";
    }

    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    [[nodiscard]] auto read_back() const -> std::string
    {
        const std::optional<std::string> content = erhe::file::read("test", m_path);
        return content.has_value() ? content.value() : std::string{};
    }

    [[nodiscard]] auto entry_count() const -> std::size_t
    {
        std::size_t count = 0;
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{m_directory}) {
            static_cast<void>(entry);
            ++count;
        }
        return count;
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_path;
};

} // anonymous namespace

TEST_F(Write_file_via_temp_test, writes_a_new_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"first"}));
    EXPECT_EQ(read_back(), "first");
    EXPECT_EQ(entry_count(), 1u) << "no temporary file is left";
}

TEST_F(Write_file_via_temp_test, replaces_an_existing_file_while_the_writer_reads_it)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old content"}));
    // The writer reads the file it replaces: the old content is intact
    // until the write completes.
    std::string seen_during_write;
    const bool ok = erhe::file::write_file_via_temp(
        m_path,
        [this, &seen_during_write](std::FILE* const file) -> bool {
            seen_during_write = read_back();
            const std::string text = seen_during_write + " + new";
            return std::fwrite(text.data(), 1, text.size(), file) == text.size();
        }
    );
    ASSERT_TRUE(ok);
    EXPECT_EQ(seen_during_write, "old content");
    EXPECT_EQ(read_back(), "old content + new");
    EXPECT_EQ(entry_count(), 1u);
}

TEST_F(Write_file_via_temp_test, a_failed_write_keeps_the_old_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    const bool ok = erhe::file::write_file_via_temp(
        m_path,
        [](std::FILE* const file) -> bool {
            const std::string partial{"partial"};
            static_cast<void>(std::fwrite(partial.data(), 1, partial.size(), file));
            return false; // the save fails mid-write
        }
    );
    EXPECT_FALSE(ok);
    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u) << "the temporary file is removed";
}

TEST_F(Write_file_via_temp_test, a_failed_open_keeps_the_old_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    // The temporary file goes next to the target: a target in a missing
    // directory cannot be written at all.
    const std::filesystem::path missing = m_directory / "missing" / "scene.glb";
    EXPECT_FALSE(erhe::file::write_file_via_temp(missing, std::string_view{"new"}));
    EXPECT_FALSE(std::filesystem::exists(missing));
    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u);
}

TEST_F(Write_file_via_temp_test, a_failed_write_tells_the_reason)
{
    std::string error;
    EXPECT_FALSE(erhe::file::write_file_via_temp(m_directory, std::string_view{"new"}, &error));
    EXPECT_NE(error.find("not a regular file"), std::string::npos) << error;
    error.clear();
    EXPECT_FALSE(erhe::file::write_file_via_temp(std::filesystem::path{}, std::string_view{"new"}, &error));
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_FALSE(erhe::file::write_file_via_temp(m_path, [](std::FILE*) -> bool { return false; }, &error));
    EXPECT_NE(error.find("scene.glb"), std::string::npos) << error;
    EXPECT_EQ(entry_count(), 0u);
}

TEST_F(Write_file_via_temp_test, a_writer_that_throws_leaves_no_temporary)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    EXPECT_THROW(
        static_cast<void>(erhe::file::write_file_via_temp(m_path, [](std::FILE*) -> bool { throw std::runtime_error{"writer"}; })),
        std::runtime_error
    );
    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u);
}

#if !defined(ERHE_OS_WINDOWS)
TEST_F(Write_file_via_temp_test, a_private_file_is_for_the_user_only)
{
    constexpr std::filesystem::perms owner_only = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;
    ASSERT_TRUE(erhe::file::write_private_file(m_path, "secret"));
    EXPECT_EQ(std::filesystem::status(m_path).permissions(), owner_only);
    EXPECT_EQ(read_back(), "secret");

    // Also in place of one that others can read
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"open"}));
    std::filesystem::permissions(m_path, std::filesystem::perms::group_read | std::filesystem::perms::others_read, std::filesystem::perm_options::add);
    ASSERT_TRUE(erhe::file::write_private_file(m_path, "secret"));
    EXPECT_EQ(std::filesystem::status(m_path).permissions(), owner_only);
    EXPECT_EQ(entry_count(), 1u);
}
#endif

TEST_F(Write_file_via_temp_test, a_temporary_that_is_not_there_keeps_the_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old"}));
    std::string error;
    EXPECT_FALSE(erhe::file::replace_file_with_temp(m_directory / "own.tmp", m_path, &error));
    EXPECT_NE(error.find("scene.glb"), std::string::npos) << error;
    EXPECT_EQ(read_back(), "old");
}

TEST_F(Write_file_via_temp_test, a_temporary_of_the_writer_replaces_the_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old"}));
    const std::filesystem::path temp_path = m_directory / "own.tmp";
    ASSERT_TRUE(erhe::file::write_file_via_temp(temp_path, std::string_view{"new"}));
    EXPECT_TRUE(erhe::file::replace_file_with_temp(temp_path, m_path));
    EXPECT_EQ(read_back(), "new");
    EXPECT_EQ(entry_count(), 1u);

    // A target that must not be replaced: the temporary is gone all the same
    ASSERT_TRUE(erhe::file::write_file_via_temp(temp_path, std::string_view{"new"}));
    const std::filesystem::path directory = m_directory / "directory";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    std::string error;
    EXPECT_FALSE(erhe::file::replace_file_with_temp(temp_path, directory, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(std::filesystem::exists(temp_path));
}

#if !defined(ERHE_OS_WINDOWS)
TEST_F(Write_file_via_temp_test, the_permissions_of_the_file_are_kept)
{
    using std::filesystem::perms;
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old"}));
    for (const perms permissions : {perms{0600}, perms{0640}, perms{0666}, perms{0755}}) {
        std::filesystem::permissions(m_path, permissions);
        ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"new"}));
        EXPECT_EQ(std::filesystem::status(m_path).permissions(), permissions);
        const std::filesystem::path temp_path = m_directory / "own.tmp";
        ASSERT_TRUE(erhe::file::write_file_via_temp(temp_path, std::string_view{"new"}));
        ASSERT_TRUE(erhe::file::replace_file_with_temp(temp_path, m_path));
        EXPECT_EQ(std::filesystem::status(m_path).permissions(), permissions);
    }
}

TEST_F(Write_file_via_temp_test, a_symbolic_link_stays_and_its_file_is_written)
{
    ASSERT_TRUE(std::filesystem::create_directory(m_directory / "files"));
    const std::filesystem::path file = m_directory / "files" / "real.glb";
    std::filesystem::create_symlink(std::filesystem::path{"files"} / "real.glb", m_path);
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"first"})) << "the file need not exist";
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"second"}));
    EXPECT_TRUE(std::filesystem::is_symlink(m_path));
    EXPECT_FALSE(std::filesystem::is_symlink(file));
    EXPECT_EQ(erhe::file::read("test", file).value_or(std::string{}), "second");
    EXPECT_EQ(entry_count(), 2u);

    const std::filesystem::path loop = m_directory / "loop";
    std::filesystem::create_symlink("loop", loop);
    EXPECT_FALSE(erhe::file::write_file_via_temp(loop, std::string_view{"new"}));
}

// Neither a write protected file nor one in a write protected directory is replaced.
TEST_F(Write_file_via_temp_test, a_write_protected_place_keeps_the_old_file)
{
    using std::filesystem::perms;
    if (geteuid() == 0) {
        GTEST_SKIP() << "root may write everywhere";
    }
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    std::string error;

    std::filesystem::permissions(m_path, perms{0444});
    EXPECT_FALSE(erhe::file::write_file_via_temp(m_path, std::string_view{"new"}, &error));
    EXPECT_FALSE(error.empty());
    std::filesystem::permissions(m_path, perms{0644});

    error.clear();
    std::filesystem::permissions(m_directory, perms{0555});
    EXPECT_FALSE(erhe::file::write_file_via_temp(m_path, std::string_view{"new"}, &error));
    EXPECT_FALSE(error.empty());
    std::filesystem::permissions(m_directory, perms{0755});

    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u);
}

// A write past the file size limit of the process fails as one on a full disk does, and for a
// short text only when the stream is flushed.
TEST_F(Write_file_via_temp_test, a_write_that_fails_in_the_flush_keeps_the_old_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    rlimit old_limit{};
    ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old_limit), 0);
    using Signal_handler = void (*)(int);
    const Signal_handler old_handler = std::signal(SIGXFSZ, SIG_IGN);
    rlimit limit = old_limit;
    limit.rlim_cur = 16;
    ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
    std::string error;
    const bool ok = erhe::file::write_file_via_temp(m_path, std::string(100, 'x'), &error);
    ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &old_limit), 0);
    std::signal(SIGXFSZ, old_handler);
    EXPECT_FALSE(ok);
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u);
}
#endif

#if defined(ERHE_OS_WINDOWS)
// Windows refuses to replace a file another handle holds open without
// FILE_SHARE_DELETE (the CRT opens files that way): the rename fails after
// the temporary file is complete, and the target keeps its old bytes.
TEST_F(Write_file_via_temp_test, a_failed_replace_keeps_the_old_file)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    std::FILE* const holder = _wfopen(m_path.wstring().c_str(), L"rb");
    ASSERT_NE(holder, nullptr);
    const bool ok = erhe::file::write_file_via_temp(m_path, std::string_view{"new"});
    std::fclose(holder);
    EXPECT_FALSE(ok);
    EXPECT_EQ(read_back(), "original bytes");
    EXPECT_EQ(entry_count(), 1u) << "the temporary file is removed";
}

// A virus scanner lets go of the file after a moment: the last step of a write waits for that (doc/erhe/file.md "Writing a file").
TEST_F(Write_file_via_temp_test, a_target_that_is_held_for_a_moment_is_replaced)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"original bytes"}));
    std::FILE* const holder = _wfopen(m_path.wstring().c_str(), L"rb");
    ASSERT_NE(holder, nullptr);
    const std::filesystem::path temp_path = m_directory / "own.tmp";
    ASSERT_TRUE(erhe::file::write_file_via_temp(temp_path, std::string_view{"new"}));
    using namespace std::chrono_literals;
    using Waits = std::vector<std::chrono::milliseconds>;
    Waits      waits;
    const auto wait = [&waits](const std::chrono::milliseconds time) -> void { waits.push_back(time); };
    EXPECT_FALSE(erhe::file::rename_file_with_wait(temp_path, m_path, wait)) << "held for longer than the waits";
    EXPECT_EQ(waits, (Waits{10ms, 20ms, 40ms, 80ms, 160ms}));
    EXPECT_EQ(read_back(), "original bytes");

    waits.clear();
    const auto wait_for_scanner = [&waits, holder](const std::chrono::milliseconds time) -> void {
        waits.push_back(time);
        if (waits.size() == 2) {
            std::fclose(holder);
        }
    };
    EXPECT_TRUE(erhe::file::rename_file_with_wait(temp_path, m_path, wait_for_scanner));
    EXPECT_EQ(waits, (Waits{10ms, 20ms}));
    EXPECT_EQ(read_back(), "new");
}
#endif

// write_files_via_temp(): a file that cannot be written replaces none of the
// others, and no temporary stays behind; a complete set replaces them all.
TEST_F(Write_file_via_temp_test, files_are_replaced_only_when_all_are_written)
{
    const std::filesystem::path buffer_path = m_directory / "scene.bin";
    ASSERT_TRUE(erhe::file::write_file_via_temp(buffer_path, std::string_view{"old buffer"}));
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old document"}));
    const std::string new_buffer   = "new buffer";
    const std::string new_document = "new document";
    const std::span<const std::byte> buffer_bytes   = std::as_bytes(std::span<const char>{new_buffer});
    const std::span<const std::byte> document_bytes = std::as_bytes(std::span<const char>{new_document});

    const erhe::file::File_write failing[] = {
        {.path = buffer_path,                           .bytes = buffer_bytes},
        {.path = m_directory / "missing" / "scene.glb", .bytes = document_bytes}
    };
    EXPECT_FALSE(erhe::file::write_files_via_temp(failing));
    EXPECT_EQ(erhe::file::read("test", buffer_path).value_or(std::string{}), "old buffer");
    EXPECT_EQ(entry_count(), 2u) << "no temporary file stays";

    const erhe::file::File_write complete[] = {
        {.path = buffer_path, .bytes = buffer_bytes},
        {.path = m_path,      .bytes = document_bytes}
    };
    EXPECT_TRUE(erhe::file::write_files_via_temp(complete));
    EXPECT_EQ(erhe::file::read("test", buffer_path).value_or(std::string{}), "new buffer");
    EXPECT_EQ(read_back(), "new document");
    EXPECT_EQ(entry_count(), 2u);
}

namespace {

// The platform rename, failing at call number 'fail_at' (0-based).
[[nodiscard]] auto make_failing_rename(std::size_t& call_count, const std::size_t fail_at) -> erhe::file::Rename_function
{
    return [&call_count, fail_at](const std::filesystem::path& from, const std::filesystem::path& to) -> bool {
        const std::size_t call = call_count++;
        return (call != fail_at) && erhe::file::rename_file(from, to);
    };
}

} // anonymous namespace

// Every rename of a two-file replace failing in turn: the old files come back
// byte-identical, the new ones vanish and no temporary stays. Renames:
// 0, 1 move the old files aside, 2, 3 move the new ones in.
TEST_F(Write_file_via_temp_test, a_failed_rename_restores_every_old_file)
{
    const std::filesystem::path buffer_path = m_directory / "scene.bin";
    const std::string new_buffer   = "new buffer";
    const std::string new_document = "new document";
    const erhe::file::File_write files[] = {
        {.path = buffer_path, .bytes = std::as_bytes(std::span<const char>{new_buffer})},
        {.path = m_path,      .bytes = std::as_bytes(std::span<const char>{new_document})}
    };
    for (std::size_t fail_at = 0; fail_at < 4; ++fail_at) {
        ASSERT_TRUE(erhe::file::write_file_via_temp(buffer_path, std::string_view{"old buffer"}));
        ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old document"}));
        std::size_t call_count = 0;
        EXPECT_FALSE(erhe::file::write_files_via_temp(files, make_failing_rename(call_count, fail_at))) << fail_at;
        EXPECT_EQ(erhe::file::read("test", buffer_path).value_or(std::string{}), "old buffer") << fail_at;
        EXPECT_EQ(read_back(), "old document") << fail_at;
        EXPECT_EQ(entry_count(), 2u) << "no temporary file stays, rename " << fail_at;
    }
}

// A set whose second target is new: a failed move-in removes the first new file
// and restores its old one, and leaves the second target absent.
TEST_F(Write_file_via_temp_test, a_failed_rename_removes_a_new_target)
{
    const std::filesystem::path buffer_path = m_directory / "scene.bin";
    ASSERT_TRUE(erhe::file::write_file_via_temp(buffer_path, std::string_view{"old buffer"}));
    const std::string new_buffer   = "new buffer";
    const std::string new_document = "new document";
    const erhe::file::File_write files[] = {
        {.path = buffer_path, .bytes = std::as_bytes(std::span<const char>{new_buffer})},
        {.path = m_path,      .bytes = std::as_bytes(std::span<const char>{new_document})}
    };
    std::size_t call_count = 0;
    // Renames: 0 moves the old buffer aside, 1 moves the new buffer in, 2 fails the document.
    EXPECT_FALSE(erhe::file::write_files_via_temp(files, make_failing_rename(call_count, 2)));
    EXPECT_EQ(erhe::file::read("test", buffer_path).value_or(std::string{}), "old buffer");
    EXPECT_FALSE(std::filesystem::exists(m_path));
    EXPECT_EQ(entry_count(), 1u);
}

// A target that is a directory refuses the set before anything is written.
TEST_F(Write_file_via_temp_test, a_target_that_is_not_a_file_is_refused)
{
    const std::filesystem::path buffer_path = m_directory / "scene.bin";
    ASSERT_TRUE(erhe::file::write_file_via_temp(buffer_path, std::string_view{"old buffer"}));
    ASSERT_TRUE(std::filesystem::create_directory(m_path));
    const std::string new_bytes = "new";
    const erhe::file::File_write files[] = {
        {.path = buffer_path, .bytes = std::as_bytes(std::span<const char>{new_bytes})},
        {.path = m_path,      .bytes = std::as_bytes(std::span<const char>{new_bytes})}
    };
    EXPECT_FALSE(erhe::file::write_files_via_temp(files));
    EXPECT_EQ(erhe::file::read("test", buffer_path).value_or(std::string{}), "old buffer");
    EXPECT_TRUE(std::filesystem::is_directory(m_path));
    EXPECT_EQ(entry_count(), 2u);
}

// One file: a failed rename leaves the old target in place (never absent).
TEST_F(Write_file_via_temp_test, a_single_file_is_one_rename_over_the_target)
{
    ASSERT_TRUE(erhe::file::write_file_via_temp(m_path, std::string_view{"old"}));
    const std::string new_bytes = "new";
    const erhe::file::File_write files[] = {{.path = m_path, .bytes = std::as_bytes(std::span<const char>{new_bytes})}};
    std::size_t call_count = 0;
    EXPECT_FALSE(erhe::file::write_files_via_temp(files, make_failing_rename(call_count, 0)));
    EXPECT_EQ(call_count, 1u) << "no move aside";
    EXPECT_EQ(read_back(), "old");
    EXPECT_EQ(entry_count(), 1u);
    EXPECT_TRUE(erhe::file::write_files_via_temp(files));
    EXPECT_EQ(read_back(), "new");
}
