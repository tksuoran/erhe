#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace erhe::file {

enum class Damaged_file_copy : unsigned int
{
    make, // the program may write the file anew
    none
};

// A file of the user that cannot be read, or only in part: keeps its content in a copy beside
// it, and tells it in the log and as a notice (doc/erhe/file.md "Damaged files"). 'path' is the
// one that is written to; a shipped file that was read in its place is not copied.
// True when 'path' can be written anew without a loss: a copy has its content, or it was empty.
auto report_damaged_file(const std::filesystem::path& path, std::string_view problem, Damaged_file_copy copy) -> bool;

// A file that a newer version of the program wrote: it is no damage, and the caller reads what it knows and does not write
// the file. Told in the log and as a notice, since what the user changes in this program is then not kept.
void report_newer_file(const std::filesystem::path& path);

// Notices are what a program shows its user about files, the oldest first, until each is dismissed. Any thread.
void add_file_notice(std::string_view text);
[[nodiscard]] auto get_file_notice(std::string& out_text) -> bool; // false: there is none
void dismiss_file_notice();

} // namespace erhe::file
