#pragma once

#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Library groups (doc/editor/texture_graph.md "Library groups").
inline constexpr std::string_view texture_group_library_directory{"res/editor/texture_graph/library"};

class Texture_group_library_entry
{
public:
    std::string name;     // the factory type name: the file name without .json
    std::string label;
    std::string category;
    std::string stem;     // the reference stem of the per-node check, from the asset
    std::string path;     // relative to the working directory
    std::string key;      // the nesting guard key, "library:<name>"
    Palette_visibility visibility{Palette_visibility::visible}; // hidden: the asset's "hidden": true (an inline graph's asset)
};

// The library, listed once; the first call (Texture_graph_window construction) lists the directory.
[[nodiscard]] auto texture_group_library_entries() -> const std::vector<Texture_group_library_entry>&;

// The entry of a factory type name, or nullptr.
[[nodiscard]] auto find_texture_group_library_entry(std::string_view name) -> const Texture_group_library_entry*;

// The asset of an entry, read at its first use and kept; returns nullptr with the reason in out_error when it cannot be read (logged once).
[[nodiscard]] auto read_texture_group_library_asset(const Texture_group_library_entry& entry, std::string& out_error) -> const nlohmann::json*;

// Whether name is a built-in node type or a descriptor, which a library file cannot take.
[[nodiscard]] auto is_texture_group_reserved_type_name(std::string_view name) -> bool;

// Whether path names a file in the library directory, which is read-only to the editor.
[[nodiscard]] auto is_texture_group_library_path(const std::string& path) -> bool;

} // namespace editor
