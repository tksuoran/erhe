#pragma once

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace erhe::file {

auto to_string(const std::filesystem::path& path) -> std::string;

auto from_string(const std::string& path) -> std::filesystem::path;

// return value will be empty if file does not exist, or is not regular file, or is empty
[[nodiscard]] auto read(std::string_view description, const std::filesystem::path& path) -> std::optional<std::string>;

// The way to write a file: 'write' fills a new file beside 'path', which then
// replaces it in one rename. On any failure 'path' keeps its old content, the
// reason is logged and goes to 'out_error' (doc/erhe/file.md "Writing a file").
[[nodiscard]] auto write_file_via_temp(const std::filesystem::path& path, const std::function<bool(std::FILE*)>& write, std::string* out_error = nullptr) -> bool;
[[nodiscard]] auto write_file_via_temp(const std::filesystem::path& path, std::string_view text, std::string* out_error = nullptr) -> bool;

// The same for a file with a secret: only the user can read it, from the moment it is made (on Windows who can read the directory).
[[nodiscard]] auto write_private_file(const std::filesystem::path& path, std::string_view text, std::string* out_error = nullptr) -> bool;

// The last step of write_file_via_temp(), for a writer that made its complete and
// closed 'temp_path' in the directory of 'path' itself; it is gone afterwards.
[[nodiscard]] auto replace_file_with_temp(const std::filesystem::path& temp_path, const std::filesystem::path& path, std::string* out_error = nullptr) -> bool;

class File_write
{
public:
    std::filesystem::path      path;
    std::span<const std::byte> bytes;
};

// Moves 'from' over 'to' in one rename (logged on failure).
[[nodiscard]] auto rename_file(const std::filesystem::path& from, const std::filesystem::path& to) -> bool;
// The same with every wait for a file that is held open through 'wait' (a test seam; only Windows waits).
using Wait_function = std::function<void(std::chrono::milliseconds)>;
[[nodiscard]] auto rename_file_with_wait(const std::filesystem::path& from, const std::filesystem::path& to, const Wait_function& wait) -> bool;

// Writes several files through temporaries, all or none (doc/erhe/file.md
// "Writing several files"); the order given is the order they move in.
[[nodiscard]] auto write_files_via_temp(std::span<const File_write> files) -> bool;
// The same with every rename through 'rename' (a test seam for failures).
using Rename_function = std::function<bool(const std::filesystem::path& from, const std::filesystem::path& to)>;
[[nodiscard]] auto write_files_via_temp(std::span<const File_write> files, const Rename_function& rename) -> bool;

// TODO open, save, ...
[[nodiscard]] auto select_file_for_read() -> std::optional<std::filesystem::path>;
[[nodiscard]] auto select_file_for_write() -> std::optional<std::filesystem::path>;

// Select an existing (or newly created) directory. Used for scene directory
// bundles (see editor scene save / load). The optional default_dir is the
// folder the dialog opens at. Returns empty if cancelled or unsupported on the
// platform. On SDL builds the editor uses SDL_ShowOpenFolderDialog directly;
// this is the native Windows fallback for non-SDL builds.
[[nodiscard]] auto select_folder(const std::filesystem::path& default_dir = {}) -> std::optional<std::filesystem::path>;

[[nodiscard]] auto check_is_existing_non_empty_regular_file(
    std::string_view             description,
    const std::filesystem::path& path,
    bool                         silent_if_not_exists = false
) -> bool;

// The entries of a directory, with those read before an error. The range for over a
// std::filesystem::directory_iterator throws when the directory cannot be read on.
[[nodiscard]] auto list_directory(const std::filesystem::path& path, std::error_code& out_error) -> std::vector<std::filesystem::directory_entry>;

[[nodiscard]] auto ensure_directory_exists(std::filesystem::path path) -> bool;

#if defined(ERHE_OS_ANDROID)
// First-launch asset migration on Android.
//
// Reads a manifest file from the APK assets via SDL_IOFromFile. The manifest
// is one asset-relative path per line (LF or CRLF). For each listed path,
// the file is read from the APK and written to the same relative path under
// the current working directory (which on Android is the per-app writable
// internal storage, set by main()). Files that already exist at the
// destination are NOT overwritten -- this means user edits and any
// previously saved config persist across re-launches.
//
// 'migrated_directories' ("config/", with forward slashes) are the ones that
// the manifest covers: read() looks for a file of them in the writable storage
// first, and for every other file only in the APK. Call it before any read().
//
// Returns the number of files newly copied. Returns -1 if the manifest
// itself cannot be read.
[[nodiscard]] auto migrate_android_assets_to_writable(
    const std::string&                manifest_asset_path,
    std::span<const std::string_view> migrated_directories
) -> int;
#endif

} // namespace erhe::file
