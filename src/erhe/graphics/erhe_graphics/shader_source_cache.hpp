#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace erhe::graphics {

// The text of a source file and the write time it was read at.
class Shader_source
{
public:
    std::string                     text;
    std::filesystem::file_time_type write_time;
};

// Text of shader source files, by path. One variant of a shader program is
// built from a few dozen source files, and every variant and every stage
// reads the same ones again, so Glsl_file_loader reads through this cache.
// Owned by the Device; shader stages are built on worker threads, so every
// access takes the mutex.
//
// A cached text is used while the file keeps the write time it was read at,
// so a file edited before the Shader_monitor watches it is read again.
class Shader_source_cache
{
public:
    // Reads every regular file directly in the directory. Optional: a file
    // that is not in the cache is read from disk by find_or_read().
    void preload(const std::filesystem::path& directory);

    // The cached text for the path, reading the file on a miss. nullopt
    // when the path is not an existing, non-empty regular file.
    [[nodiscard]] auto find_or_read(const std::filesystem::path& path) -> std::optional<Shader_source>;

private:
    std::mutex                                     m_mutex;
    std::map<std::filesystem::path, Shader_source> m_sources;
};

} // namespace erhe::graphics
