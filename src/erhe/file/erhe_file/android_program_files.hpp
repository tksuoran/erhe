#pragma once

#include <filesystem>
#include <string>

namespace erhe::file {

enum class Program_files_result : unsigned int
{
    none_in_package = 0, // the APK has no program files
    up_to_date,
    installed,
    failed
};

// Makes 'directory' hold the program files of the APK (doc/android.md "Program files"). Before the log is open:
// out_report says what was done, or why it failed.
[[nodiscard]] auto install_android_program_files(const std::filesystem::path& directory, std::string& out_report) -> Program_files_result;

} // namespace erhe::file
