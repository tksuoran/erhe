#include "assets/asset_paths.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

#include <system_error>

namespace editor {

void make_user_directories()
{
    for (const char* const directory : {c_asset_directory, c_scene_directory, c_graph_directory}) {
        static_cast<void>(erhe::file::ensure_directory_exists(directory));
    }
}

namespace {

// Falls back to the path as it is when the system can not resolve it, as for a drive that is not there
[[nodiscard]] auto make_canonical(const std::filesystem::path& path) -> std::filesystem::path
{
    std::error_code             error_code;
    const std::filesystem::path absolute_path = std::filesystem::absolute(path, error_code); // weakly_canonical() keeps a relative path that does not exist
    if (error_code) {
        return path;
    }
    const std::filesystem::path canonical_path = std::filesystem::weakly_canonical(absolute_path, error_code);
    return error_code ? path : canonical_path;
}

} // anonymous namespace

auto make_asset_path_key(const std::filesystem::path& path) -> std::filesystem::path
{
    return path.empty() ? path : erhe::file::get_user_path(make_canonical(path));
}

auto find_asset_file(const std::filesystem::path& path) -> std::filesystem::path
{
    if (path.empty()) {
        return path;
    }
    const std::filesystem::path canonical_path = make_canonical(path);
    const std::filesystem::path file           = erhe::file::get_configuration_path(canonical_path);
    return (file == canonical_path) ? path : file; // as it was given when it names the file already
}

auto is_shipped_asset_file(const std::filesystem::path& path) -> bool
{
    const std::filesystem::path key  = make_asset_path_key(path);
    const std::filesystem::path file = erhe::file::get_configuration_path(key);
    std::error_code             error_code;
    return (file != key) && std::filesystem::exists(file, error_code);
}

auto make_stored_path(const std::filesystem::path& path, const std::filesystem::path& base_directory) -> std::filesystem::path
{
    const std::filesystem::path key = make_asset_path_key(path);
    std::error_code             error_code;
    const std::filesystem::path relative_path = std::filesystem::relative(key, base_directory, error_code);
    return (error_code || relative_path.empty()) ? key : relative_path;
}

auto asset_path_to_string(const std::filesystem::path& path) -> std::string
{
    return path.generic_string();
}

}
