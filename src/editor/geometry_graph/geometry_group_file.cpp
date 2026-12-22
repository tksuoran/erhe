#include "geometry_graph/geometry_group_file.hpp"

#include <fmt/format.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <sstream>
#include <system_error>

namespace editor {

namespace {

class Save_record
{
public:
    std::uint64_t                        serial{0};
    std::map<std::string, std::uint64_t> serial_by_file_key; // of the last save of each file
};

[[nodiscard]] auto get_save_record() -> Save_record&
{
    static Save_record s_record;
    return s_record;
}

} // anonymous namespace

auto make_geometry_group_file_key(const std::string& path) -> std::string
{
    std::error_code             error;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(std::filesystem::absolute(std::filesystem::path{path}, error), error);
    return error ? path : canonical.generic_string();
}

auto parse_geometry_group_file(const std::string& path, const std::string_view bytes, Geometry_group_file& out_file) -> std::string
{
    out_file.root = nlohmann::json::parse(bytes, nullptr, false);
    if (out_file.root.is_discarded() || !out_file.root.is_object()) {
        return fmt::format("group asset '{}' is not valid JSON", path);
    }
    if (!out_file.root.contains("version") || (out_file.root["version"] != 1)) {
        return fmt::format("group asset '{}' is not a version 1 geometry graph", path);
    }
    out_file.hash        = erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{bytes.data(), bytes.size()}));
    out_file.save_serial = get_geometry_group_save_serial();
    return {};
}

auto read_geometry_group_file(const std::string& path, Geometry_group_file& out_file) -> std::string
{
    std::ifstream stream{std::filesystem::path{path}, std::ios::binary};
    if (!stream) {
        return fmt::format("cannot open group asset '{}'", path);
    }
    std::stringstream buffer;
    buffer << stream.rdbuf();
    return parse_geometry_group_file(path, buffer.str(), out_file);
}

auto get_geometry_group_save_serial() -> std::uint64_t
{
    return get_save_record().serial;
}

auto is_geometry_group_file_saved_since(const std::string& path, const std::uint64_t save_serial) -> bool
{
    const Save_record& record = get_save_record();
    if (path.empty() || (record.serial == save_serial)) {
        return false;
    }
    const std::map<std::string, std::uint64_t>::const_iterator i = record.serial_by_file_key.find(make_geometry_group_file_key(path));
    return (i != record.serial_by_file_key.end()) && (i->second > save_serial);
}

void note_geometry_group_file_save(const std::string& path)
{
    Save_record& record = get_save_record();
    ++record.serial;
    record.serial_by_file_key[make_geometry_group_file_key(path)] = record.serial;
}

} // namespace editor
