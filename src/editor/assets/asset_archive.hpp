#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace editor {

enum class Archive_selection : unsigned int {
    all_entries = 0,
    gltf_dependencies // the glTF, the buffers and images it names, and extra_paths
};

enum class Archive_packaging : unsigned int {
    zip = 0,
    loose_files // url is the root of a directory tree; files are fetched one by one
};

// One zip archive or loose-file tree of a fetch (doc/editor/asset_fetch.md).
class Asset_fetch_archive
{
public:
    Archive_packaging                  packaging{Archive_packaging::zip};
    std::string                        url{};                // followed through redirects
    std::string                        google_drive_file_id{}; // used when url is empty
    std::filesystem::path              entry_prefix{};         // archive directory taken as the archive's root
    Archive_selection                  selection{Archive_selection::all_entries};
    std::filesystem::path              gltf_path;            // relative to entry_prefix; required entry
    std::vector<std::filesystem::path> extra_paths{};        // relative to entry_prefix
    std::vector<std::filesystem::path> root_extra_paths{};     // loose_files: relative to url, written as destination/<filename>
    std::filesystem::path              destination{};          // relative to Asset_fetch_source::archive_root
    std::uint64_t                      max_received_bytes;     // of the zip, or of all loose files together
    std::uint64_t                      max_extracted_bytes{0}; // zip: of the selected entries together
    std::string                        sha256{};               // zip: lower case hex; empty when it is not known
};

inline constexpr std::size_t c_max_archive_file_count = 4096;             // zip entries, or loose files
inline constexpr std::size_t c_max_gltf_text_size     = 64 * 1024 * 1024; // the glTF read for its dependencies

// False for a path that would land outside the directory it is relative to.
[[nodiscard]] auto is_safe_relative_path(const std::filesystem::path& normal_path) -> bool;

// Buffer and image URIs relative to the glTF's directory; data URIs skipped.
[[nodiscard]] auto get_gltf_dependencies(const std::string& gltf_text, std::string& error) -> std::vector<std::filesystem::path>;

class Archive_extract_monitor
{
public:
    std::function<bool()>                             is_cancelled;
    std::function<void(std::uint64_t, std::uint64_t)> on_progress; // done, total
};

// Extracts the selected entries below extract_root, which exists. Returns an empty string or the error.
[[nodiscard]] auto extract_archive(
    const std::filesystem::path&   archive_path,
    const Asset_fetch_archive&     archive,
    const std::filesystem::path&   extract_root,
    const Archive_extract_monitor& monitor
) -> std::string;

// Moves every entry of from into to, an existing directory. Moves nothing when to has one of the names already.
// Returns an empty string or the error.
[[nodiscard]] auto move_into_directory(const std::filesystem::path& from, const std::filesystem::path& to) -> std::string;

}
