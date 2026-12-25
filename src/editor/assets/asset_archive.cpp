#include "assets/asset_archive.hpp"

#include "json_read.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_uri.hpp"

#include <fmt/format.h>
#include <miniz.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <set>
#include <system_error>

namespace editor {

namespace {

// Empty for an entry that would land outside the extraction directory.
auto to_safe_relative_path(const char* entry_name) -> std::filesystem::path
{
    const std::u8string u8_name{reinterpret_cast<const char8_t*>(entry_name)};
    const std::filesystem::path path = std::filesystem::path{u8_name}.lexically_normal();
    return is_safe_relative_path(path) ? path : std::filesystem::path{};
}

// The part of path below prefix, or nothing when path is not under prefix.
auto strip_prefix(const std::filesystem::path& path, const std::filesystem::path& prefix) -> std::optional<std::filesystem::path>
{
    std::filesystem::path::const_iterator path_it = path.begin();
    for (const std::filesystem::path& prefix_part : prefix) {
        if (prefix_part.empty()) {
            continue;
        }
        if ((path_it == path.end()) || (*path_it != prefix_part)) {
            return std::nullopt;
        }
        ++path_it;
    }
    std::filesystem::path result;
    for (; path_it != path.end(); ++path_it) {
        result /= *path_it;
    }
    return result;
}

class Extract_context
{
public:
    std::ofstream*                         file;
    std::function<bool(std::uint64_t)>*    on_bytes;
};

auto extract_write(void* opaque, mz_uint64 /*file_offset*/, const void* data, std::size_t size) -> std::size_t
{
    Extract_context* context = static_cast<Extract_context*>(opaque);
    context->file->write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!context->file->good()) {
        return 0;
    }
    if (!(*context->on_bytes)(size)) {
        return 0;
    }
    return size;
}

} // anonymous namespace

auto is_safe_relative_path(const std::filesystem::path& normal_path) -> bool
{
    if (normal_path.empty() || normal_path.has_root_path() || normal_path.is_absolute()) {
        return false;
    }
    const std::filesystem::path::const_iterator first = normal_path.begin();
    return (first == normal_path.end()) || (*first != "..");
}

auto get_gltf_dependencies(const std::string& gltf_text, std::string& error) -> std::vector<std::filesystem::path>
{
    std::vector<std::filesystem::path> result;
    const nlohmann::json json = parse_json(gltf_text);
    if (json.is_discarded() || !json.is_object()) {
        error = "glTF JSON does not parse";
        return result;
    }
    for (const char* key : {"buffers", "images"}) {
        const nlohmann::json::const_iterator array = json.find(key);
        if ((array == json.end()) || !array->is_array()) {
            continue;
        }
        for (const nlohmann::json& item : *array) {
            const nlohmann::json::const_iterator uri = item.find("uri");
            if ((uri == item.end()) || !uri->is_string()) {
                continue;
            }
            const std::optional<std::filesystem::path> path = erhe::gltf::gltf_uri_to_file_path(uri->get<std::string>());
            if (path.has_value()) {
                result.push_back(path.value());
            }
        }
    }
    return result;
}

auto extract_archive(
    const std::filesystem::path&   archive_path,
    const Asset_fetch_archive&     archive,
    const std::filesystem::path&   extract_root,
    const Archive_extract_monitor& monitor
) -> std::string
{
    const std::string archive_name = erhe::file::to_string(archive_path);
    mz_zip_archive zip{};
    mz_zip_zero_struct(&zip);
    if (!mz_zip_reader_init_file(&zip, archive_name.c_str(), 0)) {
        return fmt::format("{}: {}", archive_name, mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
    }
    ERHE_DEFER( mz_zip_reader_end(&zip); );

    // Entry paths relative to the entry prefix; empty for entries outside it.
    const mz_uint entry_count = mz_zip_reader_get_num_files(&zip);
    if (entry_count > c_max_archive_file_count) {
        return fmt::format("{} has {} entries, at most {} are taken", archive_name, entry_count, c_max_archive_file_count);
    }
    std::vector<std::filesystem::path> entry_paths(entry_count);
    std::optional<mz_uint> gltf_index{};
    const std::filesystem::path gltf_path = archive.gltf_path.lexically_normal();
    for (mz_uint i = 0; i < entry_count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
            return fmt::format("{}: entry {}: {}", archive_name, i, mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
        }
        const std::filesystem::path entry_path = to_safe_relative_path(stat.m_filename);
        if (entry_path.empty()) {
            return fmt::format("{}: entry {} is not a relative path inside the archive root", archive_name, stat.m_filename);
        }
        const std::optional<std::filesystem::path> relative = strip_prefix(entry_path, archive.entry_prefix);
        if (relative.has_value()) {
            entry_paths[i] = relative.value();
            if (entry_paths[i] == gltf_path) {
                gltf_index = i;
            }
        }
    }
    if (!gltf_index.has_value()) {
        return fmt::format("{} does not contain {}", archive_name, erhe::file::to_string(archive.entry_prefix / gltf_path));
    }

    std::vector<bool> selected(entry_count, false);
    if (archive.selection == Archive_selection::all_entries) {
        for (mz_uint i = 0; i < entry_count; ++i) {
            selected[i] = !entry_paths[i].empty();
        }
    } else {
        mz_zip_archive_file_stat gltf_stat{};
        if (!mz_zip_reader_file_stat(&zip, gltf_index.value(), &gltf_stat) || (gltf_stat.m_uncomp_size > c_max_gltf_text_size)) {
            return fmt::format("{}: {} has more than {} bytes", archive_name, erhe::file::to_string(gltf_path), c_max_gltf_text_size);
        }
        std::size_t gltf_size = 0;
        void* gltf_data = mz_zip_reader_extract_to_heap(&zip, gltf_index.value(), &gltf_size, 0);
        if (gltf_data == nullptr) {
            return fmt::format("{}: {}: {}", archive_name, erhe::file::to_string(gltf_path), mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
        }
        const std::string gltf_text{static_cast<const char*>(gltf_data), gltf_size};
        mz_free(gltf_data);

        std::string parse_error;
        std::set<std::filesystem::path> wanted;
        wanted.insert(gltf_path);
        for (const std::filesystem::path& dependency : get_gltf_dependencies(gltf_text, parse_error)) {
            wanted.insert((gltf_path.parent_path() / dependency).lexically_normal());
        }
        if (!parse_error.empty()) {
            return fmt::format("{}: {}: {}", archive_name, erhe::file::to_string(gltf_path), parse_error);
        }
        for (const std::filesystem::path& extra_path : archive.extra_paths) {
            wanted.insert(extra_path.lexically_normal());
        }
        for (mz_uint i = 0; i < entry_count; ++i) {
            if (!entry_paths[i].empty() && (wanted.erase(entry_paths[i]) > 0)) {
                selected[i] = true;
            }
        }
        if (!wanted.empty()) {
            return fmt::format("{} lacks {} file(s) its glTF needs, e.g. {}", archive_name, wanted.size(), erhe::file::to_string(*wanted.begin()));
        }
    }

    std::uint64_t total_bytes = 0;
    for (mz_uint i = 0; i < entry_count; ++i) {
        if (selected[i]) {
            mz_zip_archive_file_stat stat{};
            static_cast<void>(mz_zip_reader_file_stat(&zip, i, &stat));
            if (stat.m_uncomp_size > (archive.max_extracted_bytes - total_bytes)) {
                return fmt::format("{} extracts to more than the {} bytes it can have", archive_name, archive.max_extracted_bytes);
            }
            total_bytes += stat.m_uncomp_size;
        }
    }
    std::error_code space_error;
    const std::filesystem::space_info space = std::filesystem::space(extract_root, space_error);
    if (!space_error && (space.available < total_bytes)) {
        return fmt::format("{} extracts to {} bytes, the disk has {} free", archive_name, total_bytes, space.available);
    }
    const std::filesystem::path target_directory = extract_root / archive.destination;

    std::uint64_t done_bytes = 0;
    monitor.on_progress(0, total_bytes);
    std::function<bool(std::uint64_t)> on_bytes = [&](const std::uint64_t byte_count) -> bool {
        done_bytes += byte_count;
        if (done_bytes > total_bytes) {
            return false; // more than the archive states
        }
        monitor.on_progress(done_bytes, total_bytes);
        return !monitor.is_cancelled();
    };

    std::error_code error_code;
    for (mz_uint i = 0; i < entry_count; ++i) {
        if (monitor.is_cancelled()) {
            return "cancelled";
        }
        if (!selected[i]) {
            continue;
        }
        const std::filesystem::path output_path = target_directory / entry_paths[i];
        if (mz_zip_reader_is_file_a_directory(&zip, i)) {
            std::filesystem::create_directories(output_path, error_code);
            if (error_code) {
                return fmt::format("cannot create {}: {}", erhe::file::to_string(output_path), error_code.message());
            }
            continue;
        }
        std::filesystem::create_directories(output_path.parent_path(), error_code);
        if (error_code) {
            return fmt::format("cannot create {}: {}", erhe::file::to_string(output_path.parent_path()), error_code.message());
        }
        std::ofstream file{output_path, std::ios::binary | std::ios::trunc};
        if (!file.is_open()) {
            return fmt::format("cannot write {}", erhe::file::to_string(output_path));
        }
        Extract_context context{.file = &file, .on_bytes = &on_bytes};
        if (!mz_zip_reader_extract_to_callback(&zip, i, extract_write, &context, 0)) {
            if (monitor.is_cancelled()) {
                return "cancelled";
            }
            return fmt::format("{}: {}: {}", archive_name, erhe::file::to_string(entry_paths[i]), mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
        }
        file.close();
        if (!file.good()) {
            return fmt::format("cannot write {}", erhe::file::to_string(output_path));
        }
    }
    return {};
}

auto move_into_directory(const std::filesystem::path& from, const std::filesystem::path& to) -> std::string
{
    std::error_code error_code;
    const std::vector<std::filesystem::directory_entry> entries = erhe::file::list_directory(from, error_code);
    if (error_code) {
        return fmt::format("cannot read {}: {}", erhe::file::to_string(from), error_code.message());
    }
    for (const std::filesystem::directory_entry& entry : entries) {
        const std::filesystem::path destination = to / entry.path().filename();
        if (std::filesystem::exists(destination, error_code)) {
            return fmt::format("{} exists already; remove it to fetch again", erhe::file::to_string(destination));
        }
        if (error_code) {
            return fmt::format("cannot read {}: {}", erhe::file::to_string(destination), error_code.message());
        }
    }
    for (const std::filesystem::directory_entry& entry : entries) {
        const std::filesystem::path destination = to / entry.path().filename();
        std::filesystem::rename(entry.path(), destination, error_code);
        if (error_code) {
            return fmt::format("cannot move {} to {}: {}", erhe::file::to_string(entry.path()), erhe::file::to_string(destination), error_code.message());
        }
    }
    return {};
}

}
