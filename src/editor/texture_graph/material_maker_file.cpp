#include "texture_graph/material_maker_file.hpp"
#include "texture_graph/material_maker_import.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>
#include <system_error>

namespace editor {

namespace {

[[nodiscard]] auto is_material_type(const std::string& type) -> bool
{
    return (type == "material") || (type == "material_tesselated") || (type == "material_dynamic") || (type == "material_unlit");
}

[[nodiscard]] auto string_field(const nlohmann::json& object, const char* key) -> std::string
{
    const nlohmann::json::const_iterator i = object.find(key);
    return ((i != object.end()) && i->is_string()) ? i->get<std::string>() : std::string{};
}

// Counts the nodes of a 'nodes' array, descending into inline graphs; depth is bounded by the parse's depth limit.
void count_nodes(const nlohmann::json& nodes, Material_maker_scan_summary& summary)
{
    for (const nlohmann::json& node : nodes) {
        if (!node.is_object()) {
            continue;
        }
        ++summary.node_count;
        const std::string type = string_field(node, "type");
        if (type.starts_with("sdf3d")) {
            ++summary.sdf_node_count;
        } else if (type.starts_with("website:")) {
            ++summary.website_node_count;
        } else if (is_material_type(type) && summary.material_type.empty()) {
            summary.material_type = type;
        }
        const nlohmann::json::const_iterator inner = node.find("nodes");
        if ((inner != node.end()) && inner->is_array()) {
            count_nodes(*inner, summary);
        }
    }
}

[[nodiscard]] auto to_u8string(const std::string& text) -> std::u8string
{
    return std::u8string{reinterpret_cast<const char8_t*>(text.data()), text.size()};
}

// A record's 'file' as a path relative to the manifest's folder, empty when it is absolute or has a '..'.
[[nodiscard]] auto record_relative_path(const std::string& file) -> std::filesystem::path
{
    // Manifest text is UTF-8; a plain std::string path would go through the Windows ANSI code page.
    std::filesystem::path path;
    try {
        path = std::filesystem::path{to_u8string(file)}.lexically_normal();
    } catch (const std::system_error&) {
        return {}; // text that is not valid UTF-8 on a platform that converts paths strictly
    }
    if (path.empty() || path.is_absolute() || path.has_root_name()) {
        return {};
    }
    for (const std::filesystem::path& part : path) {
        if (part == "..") {
            return {};
        }
    }
    return path;
}

[[nodiscard]] auto read_record(const std::filesystem::path& manifest_path, const std::filesystem::path& relative_file) -> std::optional<Material_maker_manifest_record>
{
    std::error_code error_code;
    const std::uintmax_t manifest_size = std::filesystem::file_size(manifest_path, error_code);
    if (error_code || (manifest_size > c_max_material_maker_manifest_size)) {
        return std::nullopt;
    }
    std::ifstream stream{manifest_path, std::ios::binary};
    if (!stream) {
        return std::nullopt;
    }
    const nlohmann::json manifest = nlohmann::json::parse(stream, nullptr, false);
    if (!manifest.is_array()) {
        return std::nullopt;
    }
    const std::u8string wanted = relative_file.generic_u8string();
    for (const nlohmann::json& record : manifest) {
        if (!record.is_object()) {
            continue;
        }
        const std::string file = string_field(record, "file");
        if (file.empty()) {
            continue;
        }
        const std::filesystem::path relative_record = record_relative_path(file);
        if (relative_record.empty() || (relative_record.generic_u8string() != wanted)) {
            continue;
        }
        Material_maker_manifest_record result;
        result.attribution.name    = string_field(record, "name");
        result.attribution.author  = string_field(record, "author");
        result.attribution.license = string_field(record, "license");
        result.attribution.url     = string_field(record, "url");
        result.type                = string_field(record, "type");
        result.description         = string_field(record, "description");
        return result;
    }
    return std::nullopt;
}

} // namespace

auto scan_material_maker_graph_text(const std::string_view text) -> Material_maker_scan_summary
{
    Material_maker_scan_summary summary;
    const nlohmann::json root = parse_material_maker_ptex_text(text, summary.error);
    if (root.is_discarded()) {
        return summary;
    }
    const nlohmann::json::const_iterator nodes = root.is_object() ? root.find("nodes") : root.cend();
    if (!root.is_object() || (nodes == root.end()) || !nodes->is_array()) {
        summary.error = "the file is not a Material Maker graph";
        return summary;
    }
    summary.label = string_field(root, "label");
    count_nodes(*nodes, summary);
    return summary;
}

auto find_material_maker_manifest_record(const std::filesystem::path& path) -> std::optional<Material_maker_manifest_record>
{
    std::error_code error_code;
    const std::filesystem::path absolute_file = std::filesystem::absolute(path, error_code).lexically_normal();
    if (error_code || absolute_file.empty()) {
        return std::nullopt;
    }
    std::filesystem::path folder = absolute_file.parent_path();
    for (int level = 0; level <= 4; ++level) {
        const std::filesystem::path manifest_path = folder / "manifest.json";
        if (std::filesystem::is_regular_file(manifest_path, error_code)) {
            const std::filesystem::path relative_file = absolute_file.lexically_relative(folder);
            if (!relative_file.empty()) {
                std::optional<Material_maker_manifest_record> record = read_record(manifest_path, relative_file);
                if (record.has_value()) {
                    return record;
                }
            }
        }
        const std::filesystem::path parent = folder.parent_path();
        if (parent == folder) {
            break;
        }
        folder = parent;
    }
    return std::nullopt;
}

auto scan_material_maker_file(const std::filesystem::path& path) -> Material_maker_scan_summary
{
    Material_maker_scan_summary summary;
    std::error_code error_code;
    const std::uintmax_t file_size = std::filesystem::file_size(path, error_code);
    if (error_code) {
        summary.error = fmt::format("cannot read the file: {}", error_code.message());
        return summary;
    }
    if (file_size > c_max_material_maker_file_size) {
        summary.error     = fmt::format("the file is {} bytes, over the limit of {}", file_size, c_max_material_maker_file_size);
        summary.file_size = file_size;
        return summary;
    }
    std::ifstream stream{path, std::ios::binary};
    if (!stream) {
        summary.error = "cannot open the file";
        return summary;
    }
    const std::string text{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    summary           = scan_material_maker_graph_text(text);
    summary.file_size = file_size;
    summary.manifest_record = find_material_maker_manifest_record(path);
    return summary;
}

auto make_material_maker_tooltip_lines(const Material_maker_scan_summary& summary) -> std::vector<std::string>
{
    std::vector<std::string> lines;
    if (summary.manifest_record.has_value()) {
        const Material_maker_manifest_record& record = summary.manifest_record.value();
        if (!record.attribution.name.empty())    { lines.push_back(fmt::format("Name: {}",    record.attribution.name));    }
        if (!record.attribution.author.empty())  { lines.push_back(fmt::format("Author: {}",  record.attribution.author));  }
        if (!record.attribution.license.empty()) { lines.push_back(fmt::format("License: {}", record.attribution.license)); }
        if (!record.type.empty())                { lines.push_back(fmt::format("Type: {}",    record.type));                }
    }
    if (!summary.error.empty()) {
        lines.push_back(fmt::format("Error: {}", summary.error));
        return lines;
    }
    if (!summary.label.empty()) {
        lines.push_back(fmt::format("Graph: {}", summary.label));
    }
    lines.push_back(fmt::format("Nodes: {}", summary.node_count));
    lines.push_back(summary.material_type.empty() ? std::string{"Material node: none"} : fmt::format("Material node: {}", summary.material_type));
    if (summary.sdf_node_count > 0) {
        lines.push_back(fmt::format("3D SDF nodes: {}", summary.sdf_node_count));
    }
    if (summary.website_node_count > 0) {
        lines.push_back(fmt::format("Website nodes: {}", summary.website_node_count));
    }
    lines.push_back(fmt::format("Size: {} bytes", summary.file_size));
    return lines;
}

} // namespace editor
