#include "assets/asset_paths.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

namespace editor {

void make_user_directories()
{
    for (const char* const directory : {c_asset_directory, c_scene_directory, c_graph_directory}) {
        static_cast<void>(erhe::file::ensure_directory_exists(directory));
    }
}

auto normalize_asset_path(const std::filesystem::path& path) -> std::filesystem::path
{
    std::error_code error_code;
    std::filesystem::path canonical_path = std::filesystem::weakly_canonical(path, error_code);
    if (error_code) {
        return path;
    }
    return canonical_path;
}

auto find_asset_file(const std::filesystem::path& path) -> std::filesystem::path
{
    return normalize_asset_path(erhe::file::get_configuration_path(normalize_asset_path(path)));
}

auto make_stored_path(const std::filesystem::path& path, const std::filesystem::path& base_directory) -> std::filesystem::path
{
    const std::filesystem::path user_path = erhe::file::get_user_path(normalize_asset_path(path));
    std::error_code             error_code;
    const std::filesystem::path relative_path = std::filesystem::relative(user_path, base_directory, error_code);
    return (error_code || relative_path.empty()) ? user_path : relative_path;
}

auto asset_path_to_string(const std::filesystem::path& path) -> std::string
{
    return path.generic_string();
}

}
