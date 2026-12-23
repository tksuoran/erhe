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

// Shared path conventions for asset identity (asset-manager plan D1).
// Every asset-key / container-registry path conversion goes through these
// helpers so the normalization cannot drift between subsystems (it used to
// be ad-hoc in prefab_library.cpp / gltf.cpp).

// Runtime registry form: weakly_canonical absolute path. Falls back to the
// input path unchanged when canonicalization fails (nonexistent drive etc.)
// - the Prefab_library precedent.
[[nodiscard]] auto normalize_asset_path(const std::filesystem::path& path) -> std::filesystem::path;

// Runtime registry form of the file a path names for reading: that of the user, else the shipped one
// (doc/erhe/file.md "Program directories").
[[nodiscard]] auto find_asset_file(const std::filesystem::path& path) -> std::filesystem::path;

// How a file in base_directory stores its reference to path: relative to base_directory, a shipped file as if it were
// below the user root, so the reference holds when the package moves. find_asset_file() resolves it.
[[nodiscard]] auto make_stored_path(const std::filesystem::path& path, const std::filesystem::path& base_directory) -> std::filesystem::path;

// Portable display / serialization form: generic (forward-slash) string.
[[nodiscard]] auto asset_path_to_string(const std::filesystem::path& path) -> std::string;

}
