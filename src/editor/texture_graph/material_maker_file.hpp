#pragma once

#include "texture_graph/graph_attribution.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// A Material Maker graph file, an Asset_file_material_maker row (doc/editor/asset_browser_scan.md).
[[nodiscard]] inline auto is_material_maker_file_extension(const std::filesystem::path& path) -> bool
{
    std::string extension = path.extension().string();
    std::transform(
        extension.begin(), extension.end(), extension.begin(),
        [](const unsigned char c) { return static_cast<char>(std::tolower(c)); }
    );
    return extension == ".ptex";
}

// The record of the downloader's manifest.json that names a file (scripts/download_material_maker_materials.py).
class Material_maker_manifest_record
{
public:
    Graph_attribution attribution;
    std::string       type;
    std::string       description;
};

// What the content peek of a .ptex row shows; no editor state.
class Material_maker_scan_summary
{
public:
    std::string                                error;           // non-empty: the file is refused, the rest is unset
    std::string                                label;
    std::size_t                                node_count{0};   // inline graphs' nodes included
    std::string                                material_type;   // the material node's Material Maker type, empty when none
    std::size_t                                sdf_node_count{0};
    std::size_t                                website_node_count{0};
    std::uintmax_t                             file_size{0};    // set by scan_material_maker_file()
    std::optional<Material_maker_manifest_record> manifest_record;
};

// Over this size a file is refused without being read (the limit of the import).
inline constexpr std::uintmax_t c_max_material_maker_file_size = 16u * 1024u * 1024u;

// A manifest.json over this gives no record; the real one is ~0.6 MiB for ~1800 records.
inline constexpr std::uintmax_t c_max_material_maker_manifest_size = 8u * 1024u * 1024u;

// Summary of .ptex text parsed with the importer's lenient JSON rules.
[[nodiscard]] auto scan_material_maker_graph_text(std::string_view text) -> Material_maker_scan_summary;

// Reads the file (size limit checked before the read), scans it and looks up its manifest record.
[[nodiscard]] auto scan_material_maker_file(const std::filesystem::path& path) -> Material_maker_scan_summary;

// The record of the nearest manifest.json at or up to four folders above the file's folder that names the file.
// A malformed manifest, a record without a string 'file' and a 'file' leaving the manifest's folder yield no record.
[[nodiscard]] auto find_material_maker_manifest_record(const std::filesystem::path& path) -> std::optional<Material_maker_manifest_record>;

// The tooltip lines below the file name, built once per scan.
[[nodiscard]] auto make_material_maker_tooltip_lines(const Material_maker_scan_summary& summary) -> std::vector<std::string>;

} // namespace editor
