#include "erhe_graphics/metal4/metal4_pipeline_archive_file.hpp"
#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include <cerrno>
#include <csignal>
#include <cstdlib>

#include <unistd.h>

namespace erhe::graphics {

namespace {

constexpr std::string_view c_manifest_header = "erhe metal4 pipeline archive 1\n";
constexpr std::string_view c_archive_suffix  = ".mtl4archive";

auto fnv1a_64(const std::span<const uint8_t> bytes) -> uint64_t
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const uint8_t byte : bytes) {
        hash ^= static_cast<uint64_t>(byte);
        hash *= 0x100000001b3ull;
    }
    return hash;
}

auto read_file(const std::filesystem::path& path, std::vector<uint8_t>& out_bytes) -> bool
{
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec) {
        return false;
    }
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        return false;
    }
    out_bytes.resize(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(out_bytes.data()), static_cast<std::streamsize>(size));
    return static_cast<std::uintmax_t>(file.gcount()) == size;
}

auto read_text_file(const std::filesystem::path& path, std::string& out_text) -> bool
{
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        return false;
    }
    out_text.assign(std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{});
    return !file.bad();
}

} // anonymous namespace

auto make_metal4_pipeline_archive_stem(const std::string_view gpu_name, const std::string_view os_build) -> std::string
{
    const std::span<const uint8_t> name_bytes{reinterpret_cast<const uint8_t*>(gpu_name.data()), gpu_name.size()};
    return fmt::format("metal4_{:016x}_{}", fnv1a_64(name_bytes), os_build);
}

auto make_metal4_pipeline_archive_path(
    const std::filesystem::path& directory,
    const std::string_view       stem,
    const uint64_t               generation
) -> std::filesystem::path
{
    return directory / fmt::format("{}.{}{}", stem, generation, c_archive_suffix);
}

auto find_metal4_pipeline_archive_generations(
    const std::filesystem::path& directory,
    const std::string_view       stem
) -> std::vector<Metal4_pipeline_archive_generation>
{
    std::vector<Metal4_pipeline_archive_generation> generations;
    const std::string prefix = fmt::format("{}.", stem);
    std::error_code   ec;
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(directory, ec)) {
        const std::string name = entry.path().filename().string();
        if (!name.starts_with(prefix) || !name.ends_with(c_archive_suffix) || (name.size() <= (prefix.size() + c_archive_suffix.size()))) {
            continue;
        }
        const char* const            begin = name.data() + prefix.size();
        const char* const            end   = name.data() + name.size() - c_archive_suffix.size();
        uint64_t                     generation{0};
        const std::from_chars_result result = std::from_chars(begin, end, generation);
        if ((result.ec != std::errc{}) || (result.ptr != end)) {
            continue;
        }
        generations.push_back(Metal4_pipeline_archive_generation{.generation = generation, .path = entry.path()});
    }
    std::sort(
        generations.begin(), generations.end(),
        [](const Metal4_pipeline_archive_generation& lhs, const Metal4_pipeline_archive_generation& rhs) { return lhs.generation > rhs.generation; }
    );
    return generations;
}

auto remove_old_metal4_pipeline_archive_generations(
    const std::filesystem::path& directory,
    const std::string_view       stem,
    const std::size_t            keep_count
) -> std::size_t
{
    const std::vector<Metal4_pipeline_archive_generation> generations = find_metal4_pipeline_archive_generations(directory, stem);
    std::size_t removed = 0;
    for (std::size_t i = keep_count; i < generations.size(); ++i) {
        std::error_code ec;
        std::filesystem::remove(get_metal4_pipeline_archive_manifest_path(generations[i].path), ec);
        if (std::filesystem::remove(generations[i].path, ec)) {
            ++removed;
        }
    }
    return removed;
}

auto get_metal4_pipeline_archive_manifest_path(const std::filesystem::path& archive_path) -> std::filesystem::path
{
    std::filesystem::path manifest_path = archive_path;
    manifest_path += ".manifest";
    return manifest_path;
}

auto make_metal4_pipeline_archive_manifest(const std::span<const uint8_t> archive_bytes) -> std::string
{
    return fmt::format("{}size {}\nfnv1a64 {:016x}\n", c_manifest_header, archive_bytes.size(), fnv1a_64(archive_bytes));
}

auto check_metal4_pipeline_archive(const std::filesystem::path& archive_path, std::string& out_reason) -> bool
{
    std::error_code ec;
    if (!std::filesystem::exists(archive_path, ec)) {
        out_reason = "no archive";
        return false;
    }
    std::string manifest;
    if (!read_text_file(get_metal4_pipeline_archive_manifest_path(archive_path), manifest)) {
        out_reason = "no manifest";
        return false;
    }
    std::vector<uint8_t> archive_bytes;
    if (!read_file(archive_path, archive_bytes)) {
        out_reason = "archive not readable";
        return false;
    }
    if (manifest != make_metal4_pipeline_archive_manifest(archive_bytes)) {
        out_reason = "archive does not match its manifest";
        return false;
    }
    return true;
}

auto install_metal4_pipeline_archive(
    const std::filesystem::path& temporary_archive_path,
    const std::filesystem::path& directory,
    const std::string_view       stem,
    std::string&                 out_error
) -> std::filesystem::path
{
    std::error_code ec;
    std::vector<uint8_t> archive_bytes;
    if (!read_file(temporary_archive_path, archive_bytes) || archive_bytes.empty()) {
        out_error = "serialized archive not readable";
        std::filesystem::remove(temporary_archive_path, ec);
        return {};
    }

    // A hard link fails when the name exists: of two processes writing at the same time each gets its own generation.
    const std::vector<Metal4_pipeline_archive_generation> generations = find_metal4_pipeline_archive_generations(directory, stem);
    uint64_t              generation = generations.empty() ? 1 : (generations.front().generation + 1);
    std::filesystem::path archive_path;
    do {
        archive_path = make_metal4_pipeline_archive_path(directory, stem, generation++);
        std::filesystem::create_hard_link(temporary_archive_path, archive_path, ec);
    } while (ec == std::errc::file_exists);
    std::error_code remove_ec;
    std::filesystem::remove(temporary_archive_path, remove_ec);
    if (ec) {
        out_error = ec.message();
        return {};
    }
    const std::filesystem::path manifest_path = get_metal4_pipeline_archive_manifest_path(archive_path);
    if (!erhe::file::write_file_via_temp(manifest_path, make_metal4_pipeline_archive_manifest(archive_bytes), &out_error)) {
        std::filesystem::remove(archive_path, remove_ec);
        return {};
    }
    return archive_path;
}

auto remove_stale_metal4_pipeline_archive_temporaries(const std::filesystem::path& directory, const std::string_view stem) -> std::size_t
{
    const std::string          prefix = fmt::format("{}.", stem);
    constexpr std::string_view suffix = ".tmp";
    std::error_code ec;
    std::size_t removed = 0;
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(directory, ec)) {
        const std::string name = entry.path().filename().string();
        if (!name.starts_with(prefix) || !name.ends_with(suffix)) {
            continue;
        }
        const std::string stripped  = name.substr(0, name.size() - suffix.size());
        const std::size_t pid_begin = stripped.rfind('.') + 1;
        const std::string pid_text  = stripped.substr(pid_begin);
        if (pid_text.empty() || (pid_text.find_first_not_of("0123456789") != std::string::npos)) {
            continue;
        }
        const long pid = std::strtol(pid_text.c_str(), nullptr, 10);
        if (pid <= 0) {
            continue;
        }
        const bool alive = (kill(static_cast<pid_t>(pid), 0) == 0) || (errno == EPERM);
        if (alive) {
            continue;
        }
        if (std::filesystem::remove(entry.path(), ec)) {
            ++removed;
        }
    }
    return removed;
}

} // namespace erhe::graphics
