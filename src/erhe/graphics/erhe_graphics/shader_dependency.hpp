#pragma once

#include <filesystem>
#include <vector>

namespace erhe::graphics {

// A source file a shader build read, with the write time it had when it was read.
class Shader_dependency
{
public:
    std::filesystem::path           path;
    std::filesystem::file_time_type write_time;
};

// file_time_type::min() for a path the file system cannot see (Android APK assets).
[[nodiscard]] inline auto get_shader_file_write_time(const std::filesystem::path& path) -> std::filesystem::file_time_type
{
    std::error_code error_code;
    return std::filesystem::last_write_time(path, error_code);
}

// Lists each path once: the first read of a build is its oldest.
inline void add_shader_dependency(std::vector<Shader_dependency>& dependencies, const Shader_dependency& dependency)
{
    for (const Shader_dependency& listed : dependencies) {
        if (listed.path == dependency.path) {
            return;
        }
    }
    dependencies.push_back(dependency);
}

} // namespace erhe::graphics
