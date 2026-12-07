#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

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

} // namespace editor
