#pragma once

#include "erhe_asset_store/key.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace editor {

class App_context;
class Embedded_group;

// The content of a group file as one read or save of it gave it (doc/editor/geometry_nodes.md "Group files").
class Geometry_group_file
{
public:
    nlohmann::json         root;
    erhe::asset_store::Key hash;           // of the bytes
    std::uint64_t          save_serial{0}; // get_geometry_group_save_serial() when the content was current
};

// What a group node is an instance of: an entry, or the content of the file path names.
class Geometry_group_definition
{
public:
    std::string                                path;
    std::shared_ptr<const Embedded_group>      entry;
    std::shared_ptr<const Geometry_group_file> file; // null: read path
};

// The reload of one instance by a save of its file.
class Geometry_group_reload_result
{
public:
    std::string graph_mesh;
    std::size_t node_id{0};       // of the top-level node; the instance itself may be in its subgraph
    bool        is_nested{false};
    std::string refusal;          // not empty: the instance keeps its old definition, or stays failed without one
};

// Tells whether two paths name the same file.
[[nodiscard]] auto make_geometry_group_file_key(const std::string& path) -> std::string;

// Main thread. A file names the pins its links join; in memory a link has slots alone. The text of a file:
[[nodiscard]] auto make_geometry_group_file_text(App_context& context, nlohmann::json root) -> std::string;
// Both return the error, else empty; path is what the error names. A link that names no pin of its node is one.
[[nodiscard]] auto parse_geometry_group_file(App_context& context, const std::string& path, std::string_view bytes, Geometry_group_file& out_file) -> std::string;
[[nodiscard]] auto read_geometry_group_file (App_context& context, const std::string& path, Geometry_group_file& out_file) -> std::string;

// Main thread. The saves of group files by this editor are counted, so an instance that returns to a
// graph (undo) knows whether its file was saved since the instance read it.
[[nodiscard]] auto get_geometry_group_save_serial() -> std::uint64_t;
[[nodiscard]] auto is_geometry_group_file_saved_since(const std::string& path, std::uint64_t save_serial) -> bool;
void               note_geometry_group_file_save     (const std::string& path);

} // namespace editor
