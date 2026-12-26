#include "erhe_graphics/shader_source_cache.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"

namespace erhe::graphics {

namespace {

// file_time_type::min() for a path the file system cannot see (Android APK assets).
[[nodiscard]] auto get_write_time(const std::filesystem::path& path) -> std::filesystem::file_time_type
{
    std::error_code error_code;
    return std::filesystem::last_write_time(path, error_code);
}

} // anonymous namespace

void Shader_source_cache::preload(const std::filesystem::path& directory)
{
    ERHE_PROFILE_FUNCTION();

    // APK assets are not filesystem entries (Android): the iteration finds
    // nothing there and every file is read through find_or_read() instead.
    std::error_code error_code{};
    const std::vector<std::filesystem::directory_entry> entries = erhe::file::list_directory(directory, error_code);
    if (error_code && entries.empty()) {
        log_glsl->info("Shader_source_cache: '{}' is not a readable directory", erhe::file::to_string(directory));
        return;
    }
    std::size_t file_count = 0;
    for (const std::filesystem::directory_entry& entry : entries) {
        if (!entry.is_regular_file(error_code)) {
            continue;
        }
        const std::filesystem::file_time_type write_time = get_write_time(entry.path());
        std::optional<std::string> source = erhe::file::read("Shader_source_cache::preload", entry.path());
        if (!source.has_value()) {
            continue;
        }
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_sources.insert_or_assign(entry.path(), Entry{.text = std::move(source.value()), .write_time = write_time});
        ++file_count;
    }
    log_glsl->info("Shader_source_cache: preloaded {} files from '{}'", file_count, erhe::file::to_string(directory));
}

auto Shader_source_cache::find_or_read(const std::filesystem::path& path) -> std::optional<std::string>
{
    // Taken before the read: a write during the read makes the next lookup read again.
    const std::filesystem::file_time_type write_time = get_write_time(path);
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        const std::map<std::filesystem::path, Entry>::const_iterator i = m_sources.find(path);
        if ((i != m_sources.end()) && (i->second.write_time == write_time)) {
            return i->second.text;
        }
    }
    // Use erhe::file's existence helper rather than std::filesystem::exists
    // directly: on Android the helper probes via SDL_IOFromFile so APK
    // assets are visible (std::filesystem cannot see them).
    if (!erhe::file::check_is_existing_non_empty_regular_file("Shader_source_cache::find_or_read", path, /*silent_if_not_exists=*/true)) {
        return std::nullopt;
    }
    std::optional<std::string> source = erhe::file::read("Shader_source_cache::find_or_read", path);
    if (source.has_value()) {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_sources.insert_or_assign(path, Entry{.text = source.value(), .write_time = write_time});
    }
    return source;
}

} // namespace erhe::graphics
