#pragma once

#include "prefabs/prefab_library.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace erhe::primitive { class Build_info; class Material; }
namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class Operation;
class Prefab_library;
class Scene_root;

// Result of make_import_usd_operation(). `operation` is null exactly when
// `error` is non-empty; the counts describe what the import will insert and
// are what the MCP reply reports.
class Usd_import_result
{
public:
    std::shared_ptr<Operation> operation;
    std::string                error;
    std::size_t                node_count    {0};
    std::size_t                mesh_count    {0};
    std::size_t                material_count{0};
    std::size_t                texture_count {0};
};

// Builds (but does not run) the undoable compound operation that imports the
// USD file at `path` into `scene_root`: content-library attaches for the
// textures and materials the file names, and the insert of the imported node
// tree under an import_root node. The same Item_insert_remove_operation /
// library attach path glTF import takes, so an undo
// announces the removals (doc/editor/import_undo_reference_clearing.md).
//
// Failures - USD support not built (ERHE_USD_LIBRARY=none), no target scene,
// an unreadable file, a conversion error - are values in `error`, and are
// logged as well.
[[nodiscard]] auto make_import_usd_operation(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path
) -> Usd_import_result;

// Queues the import compound built by make_import_usd_operation().
void import_usd(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path
);

// Opens the USD file at `path` as a NEW scene: a fresh Scene_root with its
// own content library, the file's top-level prims as the scene's top-level
// nodes (no import_root wrapper - the file is the scene) and the file's
// materials and textures as the scene's own library items. Editor state
// comes from the root layer's `customLayerData` (`erhe:scene`), written by
// a USD scene save; when it is absent the scene keeps editor defaults. The
// scene's source format is Scene_source_format::usd, so Save Scene writes
// USDA back to `path`.
//
// Not undoable, the way opening an erhe-authored glTF scene is not: the
// caller (the Load Scene message handler, MCP open_scene / load_scene) shows
// the scene through Operations::on_scene_opened. Returns null on failure,
// which is logged.
[[nodiscard]] auto open_scene_usd(
    App_context&                 context,
    const std::filesystem::path& path
) -> std::shared_ptr<Scene_root>;

// One USD scene save split by thread, as Gltf_scene_save is
// (doc/editor/scene_serialization.md "Saving in the background").
class Usd_scene_save
{
public:
    class Impl;
    Usd_scene_save();
    ~Usd_scene_save() noexcept;
    Usd_scene_save(const Usd_scene_save&) = delete;
    auto operator=(const Usd_scene_save&) -> Usd_scene_save& = delete;

    std::unique_ptr<Impl> impl;
};

// Writes `scene_root` to `path` as one USDA layer through erhe::usd:
// the scene graph, the content library's materials with the image files
// their texture slots name, and the editor's scene state (ambient light,
// enable_physics and the per-scene setting overrides) as the `erhe:scene`
// entry of `customLayerData`, in the same JSON shape the glTF ERHE_scene
// block carries. Editor-state kinds a USD file does not carry yet - brushes,
// node graphs, library folders, styles - are logged, one line per kind.
//
// Main thread: reads the scene; null when the save is refused (logged).
[[nodiscard]] auto begin_scene_save_usd(
    Scene_root&                  scene_root,
    const std::filesystem::path& path
) -> std::unique_ptr<Usd_scene_save>;
// Any thread, once; reads no scene item. False when nothing was written (logged).
[[nodiscard]] auto write_scene_save_usd(Usd_scene_save& save) -> bool;
// Why the write failed; empty when it did not.
[[nodiscard]] auto get_scene_save_error(const Usd_scene_save& save) -> const std::string&;
// What the written file leaves out or says another way because USD or the writer has no form for it; empty when nothing.
[[nodiscard]] auto get_scene_save_warning(const Usd_scene_save& save) -> const std::string&;
// The part of the warning that is content of the scene which the file does not have, one entry each.
[[nodiscard]] auto get_scene_save_lost_content(const Usd_scene_save& save) -> const std::vector<std::string>&;
// Main thread, after a successful write: the clean container record and Scene_saved_message.
void finish_scene_save_usd(App_context& context, Usd_scene_save& save);

// What one USD file contributes as a prefab template
// (doc/erhe/usd_compatibility_design.md X1). `root` is an unhosted node whose
// children are what an instance clones: the prim the arc named, wrapped so
// that the prim's own class, transform and content ride the instance.
class Usd_prefab_template
{
public:
    std::shared_ptr<erhe::scene::Node>                      root;
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    // The variant sets the template's tree declares - the file's own plus the
    // ones the files its arcs bring in declare - in the template root's
    // coordinates. Prefab_library keys the template on the selection entries
    // naming one of these; the rest select nothing here
    // (doc/editor/parsers.md, "A `variants` selection an arc carries").
    std::vector<Prefab_variant_set_key>                     consumed_variant_sets;
    std::string                                             error;
};

// Loads the USD file at `path` as a prefab template rooted at `prim_path`
// (empty = the file's default prim, and the whole file when it names none).
// Meshes are finalized and textures created, and the composition arcs
// authored inside the template subtree are instantiated recursively through
// `prefab_library`, so a reference cycle is caught there. Failures are values
// in `error`; a build without USD support answers with one.
//
// `variant_selections` is the `variants` selection the arc that named this
// template carries in, measured from the prim the arc targets: it selects
// among the target's variant sets before the target's own selection does
// (doc/erhe/usd_compatibility_design.md C7).
[[nodiscard]] auto load_usd_prefab_template(
    App_context&                                            context,
    Prefab_library&                                         prefab_library,
    const std::filesystem::path&                            path,
    const std::string&                                      prim_path,
    const std::vector<erhe::Composition_variant_selection>& variant_selections = {}
) -> Usd_prefab_template;

// True for the file extensions the USD importer accepts (.usd / .usda /
// .usdc / .usdz), case-insensitive. Answers the same in a build without USD
// support, so the asset browser classifies files the same way everywhere.
[[nodiscard]] auto is_usd_file_extension(const std::filesystem::path& path) -> bool;

} // namespace editor
