#pragma once

#include <filesystem>
#include <string>

namespace erhe::window {

// An absolute path as a file: address for a browser
[[nodiscard]] auto make_file_url(const std::filesystem::path& path) -> std::string;

enum class Open_file_result : unsigned int
{
    opened = 0,
    not_opened // the reason is in the log
};

// Opens the file at an absolute path in the browser of the system (doc/erhe/window.md "Opening a file in the browser"). Main thread.
[[nodiscard]] auto open_file_in_browser(const std::filesystem::path& path) -> Open_file_result;

} // namespace erhe::window
