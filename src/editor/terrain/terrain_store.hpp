#pragma once

#include "terrain/terrain.hpp"
#include "terrain/terrain_store_result.hpp"

#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Scene_root;

// The terrain store of a scene (doc/editor/terrain.md "Storage"): its terrains in `<scene file name>.erhe_terrain`.
// The phases run where the scene file's save runs them (begin, write, finish of Gltf_scene_save).

static constexpr int terrain_store_format_version = 1;

// Whether the container is the one the terrain was last stored to or loaded from, so it holds its clean regions.
enum class Terrain_container_state : unsigned int
{
    other = 0,
    last_stored
};

// One terrain as a save begins: its item's meta, its region list, a copy of every region's heights, the surface map of
// every painted region, the walkability layer of every region with a painted sample and the texture displacements of
// every region when the terrain has them.
class Terrain_store_entry
{
public:
    Terrain_store_entry() = default;
    Terrain_store_entry(const Terrain_store_entry&) = delete;
    auto operator=(const Terrain_store_entry&) -> Terrain_store_entry& = delete;
    Terrain_store_entry(Terrain_store_entry&&) = default;
    auto operator=(Terrain_store_entry&&) -> Terrain_store_entry& = default;

    std::uint64_t                                       storage_id{0};
    std::string                                         name;
    std::string                                         meta;
    std::vector<glm::ivec2>                             regions;
    std::vector<std::unique_ptr<erhe::terrain::Region>> heights;         // one per regions entry
    std::vector<std::vector<std::byte>>                 surfaces;        // one per regions entry: its surface byte form, empty when unpainted
    std::vector<std::vector<std::byte>>                 texcoords;       // one per regions entry: its displacement byte form, empty without
    std::vector<std::vector<std::byte>>                 walkabilities;   // one per regions entry: its walkability byte form, empty when all automatic
    std::vector<std::vector<std::byte>>                 colors;          // one per regions entry: its color byte form, empty when neutral
    Terrain_container_state                             container_state{Terrain_container_state::other};
    std::vector<glm::ivec2>                             unread_regions;
    Terrain_dirty_regions                               stored_changes;          // the dirty sets the copies were taken at
    Terrain_dirty_regions                               stored_surface_changes;
    Terrain_dirty_regions                               stored_texcoord_changes;
    Terrain_dirty_regions                               stored_walkability_changes;
    Terrain_dirty_regions                               stored_color_changes;
};

class Terrain_store_snapshot
{
public:
    std::string                      scene_name;
    std::string                      scene_id;
    std::filesystem::path            container;
    std::set<std::uint64_t>          known_storage_ids;
    std::string                      expected_token; // the token this scene last wrote or loaded; empty for none
    std::string                      save_token;     // the token this store writes
    std::vector<Terrain_store_entry> entries;
    double                           copy_ms{0.0};
    // Set by write_terrain_store().
    Terrain_store_result             result;
    bool                             mark_unreadable{false}; // the container holds what this scene does not know
    double                           write_ms{0.0};
};

// `<scene file name>.erhe_terrain` beside the scene file: `level.glb` has `level.glb.erhe_terrain`.
[[nodiscard]] auto get_terrain_container_path(const std::filesystem::path& scene_path) -> std::filesystem::path;

// The scene has terrains to store: Save Scene makes its scene id before it writes the scene settings.
[[nodiscard]] auto has_terrains_to_store(const Scene_root& scene_root) -> bool;

// Main thread, as the scene save begins: copies every terrain, region, painted surface map and painted walkability layer. Null with `out_result` set when there is
// nothing to store or the store is refused (logged).
[[nodiscard]] auto begin_terrain_store(Scene_root& scene_root, const std::filesystem::path& scene_path, Terrain_store_result& out_result) -> std::unique_ptr<Terrain_store_snapshot>;

// The save's write phase (the save worker, or the main thread for a synchronous save), after the scene file is
// written: opens the container, writes the copy in one transaction and closes it; the outcome goes to snapshot.result.
void write_terrain_store(Terrain_store_snapshot& snapshot);

// Main thread, as the save finishes: the stored regions are clean; returns the result for the save's report.
[[nodiscard]] auto finish_terrain_store(Scene_root& scene_root, const Terrain_store_snapshot& snapshot) -> Terrain_store_result;

// Main thread with a live command buffer, while a scene file opens: reads the container beside it when one exists,
// inserts its terrains and builds their chunks; the container is read read-only (a hot journal is rolled back first)
// and closed before the call returns.
void load_terrain_store(App_context& context, Scene_root& scene_root, const std::filesystem::path& scene_path);

// The container path a terrain_get reply names: the file name alone.
[[nodiscard]] auto get_terrain_container_name(const std::filesystem::path& container) -> std::string;

} // namespace editor
