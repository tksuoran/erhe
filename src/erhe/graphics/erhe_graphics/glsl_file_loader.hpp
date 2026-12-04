#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics {

class Device;

// The #include resolution of Glsl_file_loader and Glsl_includer (doc/erhe/graphics.md "Shader includes"):
// the first candidate accepted by try_candidate; empty when none is.
template <typename Try_candidate>
[[nodiscard]] auto resolve_glsl_include(
    const std::filesystem::path&           primary_dir,
    std::span<const std::filesystem::path> extra_include_paths,
    const std::filesystem::path&           name,
    Try_candidate&&                        try_candidate
) -> std::filesystem::path
{
    const std::filesystem::path direct = primary_dir / name;
    if (try_candidate(direct)) {
        return direct;
    }
    for (const std::filesystem::path& extra : extra_include_paths) {
        const std::filesystem::path candidate = extra / name;
        if (try_candidate(candidate)) {
            return candidate;
        }
    }
    return {};
}

class Glsl_file_loader
{
public:
    explicit Glsl_file_loader(Device& device);

    [[nodiscard]] auto process_includes(std::size_t source_string_index, const std::string& source) -> std::string;
    // The #include "..." lines of a shader given as a source string, resolved (source string 0).
    [[nodiscard]] auto process_string_includes(
        const std::string&                               source,
        const std::vector<std::filesystem::path>&        extra_include_paths
    ) -> std::string;
    [[nodiscard]] auto read_shader_source_file(
        const std::filesystem::path&                     path,
        const std::vector<std::filesystem::path>&        extra_include_paths = {}
    ) -> std::string;
    [[nodiscard]] auto get_file_paths() const -> const std::vector<std::filesystem::path>&;

private:
    [[nodiscard]] auto read_include_file(const std::string& name) -> std::string;
    [[nodiscard]] auto process_file     (const std::filesystem::path& resolved_path, const std::string& source) -> std::string;
    void report_missing_file(const std::filesystem::path& requested_path);

    Device&                            m_device;
    std::vector<std::filesystem::path> m_source_string_index_to_path;
    std::vector<std::filesystem::path> m_include_stack;
    std::vector<std::filesystem::path> m_extra_include_paths;
    std::filesystem::path              m_primary_dir; // of the top file; empty for a string source
};

} // namespace erhe::graphics
