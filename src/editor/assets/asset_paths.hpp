#pragma once

#include <filesystem>
#include <string>

namespace editor {

// Where the editor writes, below its working directory
inline constexpr const char* c_asset_directory = "res/editor/assets"; // fetched assets, materials
inline constexpr const char* c_scene_directory = "res/editor/scenes"; // saved scenes
inline constexpr const char* c_graph_directory = "res/editor/graphs"; // group files

// Startup: a user root that is new has none of them
void make_user_directories();

// A file of the user and the shipped one with the same name are one asset (doc/editor/config.md "Files"): every map and
// comparison uses the key, and every read opens find_asset_file() of a key or a path.

// The identity of a file: its canonical absolute path, that of a shipped file as if it were below the user root.
// A key is also where the file is written.
[[nodiscard]] auto make_asset_path_key(const std::filesystem::path& path) -> std::filesystem::path;

// The file to open now for a key or a path: that of the user, else the shipped one
[[nodiscard]] auto find_asset_file(const std::filesystem::path& path) -> std::filesystem::path;

// Whether find_asset_file() gives a file of the package, which is never written
[[nodiscard]] auto is_shipped_asset_file(const std::filesystem::path& path) -> bool;

// How a file in base_directory stores its reference to path: relative to base_directory, a shipped file as if it were
// below the user root, so the reference holds when the package moves.
[[nodiscard]] auto make_stored_path(const std::filesystem::path& path, const std::filesystem::path& base_directory) -> std::filesystem::path;

// Portable display / serialization form: generic (forward-slash) string.
[[nodiscard]] auto asset_path_to_string(const std::filesystem::path& path) -> std::string;

}
