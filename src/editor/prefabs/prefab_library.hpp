#pragma once

#include "erhe_gltf/gltf.hpp"
#include "erhe_item/composition_arc.hpp"
#include "erhe_scene/instance_override.hpp"

#include <glm/glm.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace erhe {
    class Hierarchy;
    class Item_base;
}
namespace erhe::primitive {
    class Material;
}
namespace erhe::scene {
    class Xformable; using Node = Xformable;
    class Scene;
}

namespace editor {

class App_context;
class Content_library;
class Scene_root;

// What one loaded template is: the source file, the prim of it the template
// was taken from - for a USD source (doc/erhe/usd_compatibility_design.md X1) - and
// the `variants` selection the arc that named it carries in. An empty prim
// path is a glTF file, or a USD file taken at its default prim, so the two
// formats share one key. The selection is part of the identity because USD
// composes a target selected differently as a different prim index: two
// carriers of one prim with different selections are two templates
// (doc/erhe/usd_compatibility_design.md C7).
//
// The selection here is the part of the arc's selection the target CONSUMES:
// the entries naming a variant set the target's own file declares, or one a
// file below it declares (Prefab::consumed_variant_sets). An entry outside
// that list selects nothing anywhere in the template, so two arcs differing
// only in such entries name one and the same template and parse the chain
// once (doc/editor/parsers.md, "A `variants` selection an arc carries").
// The arc's full
// selection - what a USD save writes back on the carrier - is the carrier
// prim's own Composition_arc record, not the key's.
// One variant set a prefab template's tree declares: the set `set_name` of
// the prim `relative_path` names below the template's root prim, an empty
// path being the root prim itself. The same coordinates
// erhe::Composition_variant_selection uses, so a selection entry names the
// set it selects in exactly when its two path/name fields match one of
// these.
//
// A template reports the sets it CONSUMES - the ones its own file declares
// plus the ones the files its arcs bring in declare, re-rooted at this
// template's root - and a selection entry naming a set outside that list
// selects nothing anywhere in the template, so it is not part of the
// template's identity (doc/editor/parsers.md, "A `variants` selection an
// arc carries").
class Prefab_variant_set_key final
{
public:
    std::string relative_path;
    std::string set_name;

    [[nodiscard]] auto operator< (const Prefab_variant_set_key& rhs) const -> bool;
    [[nodiscard]] auto operator==(const Prefab_variant_set_key& rhs) const -> bool;
};

class Prefab_key
{
public:
    std::filesystem::path                            source_path{}; // make_asset_path_key()
    std::string                                      prim_path{};
    std::vector<erhe::Composition_variant_selection> variant_selections{};

    [[nodiscard]] auto operator< (const Prefab_key& rhs) const -> bool
    {
        if (source_path != rhs.source_path) {
            return source_path < rhs.source_path;
        }
        if (prim_path != rhs.prim_path) {
            return prim_path < rhs.prim_path;
        }
        return variant_selections < rhs.variant_selections;
    }
    [[nodiscard]] auto operator==(const Prefab_key& rhs) const -> bool
    {
        return (source_path == rhs.source_path) &&
            (prim_path == rhs.prim_path) &&
            (variant_selections == rhs.variant_selections);
    }
};

// A source file parsed once and kept as an instantiable template. The
// template nodes live in a private holding scene (no Scene_host, never
// rendered); gltf_data keeps a glTF parse's resources (materials, textures,
// primitives) alive and `materials` names the template's materials whichever
// format produced them. Instances are deep clones of the template subtree
// whose Mesh clones share the template's Primitives, so instantiation
// performs no GPU upload.
class Prefab
{
public:
    std::filesystem::path                                   source_path;   // make_asset_path_key()
    std::string                                             prim_path;     // USD source prim, empty for glTF
    std::vector<erhe::Composition_variant_selection>        variant_selections; // the consumed part of the arc's `variants`, empty for glTF
    // The variant sets this template's tree declares, its arcs' targets
    // included, in this template's own coordinates. Empty for glTF, which has
    // no variant sets. What Prefab_library reduces an arc's selection against.
    std::vector<Prefab_variant_set_key>                     consumed_variant_sets;
    std::string                                             name;          // display name
    erhe::gltf::Gltf_data                                   gltf_data;     // empty for a USD source
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    std::shared_ptr<erhe::scene::Scene>                     holding_scene;
    std::shared_ptr<erhe::scene::Node>                      template_root; // parent of the template's scene roots
    // The nested references of the template that did not resolve: its instances lack their content (R10.8).
    std::vector<std::filesystem::path>                      unresolved_sources;

    [[nodiscard]] auto get_key() const -> Prefab_key { return Prefab_key{source_path, prim_path, variant_selections}; }
};

// App-wide cache of prefab templates, keyed by canonical source path plus USD
// prim path. Loading is main-thread only (it runs inside Editor::tick(), from
// the asset browser or a dispatched MCP call, and needs
// App_context::current_command_buffer for texture upload).
class Prefab_library
{
public:
    explicit Prefab_library(App_context& context);

    // Parse + mesh-finalize a source file once; cached by Prefab_key. A USD
    // source takes `prim_path` as the prim the template is rooted at (empty =
    // the file's default prim); a glTF source ignores it. Returns nullptr
    // (with a log_parsers error) when the file is missing, produces no nodes,
    // or participates in a prefab reference cycle (prohibited by glTF 2.1, and
    // rejected for USD the same way). `variant_selections` is the `variants`
    // selection the arc carries into the target, which selects among the
    // target's variant sets before the target's own selection does; a glTF
    // source has none. Only the entries the target consumes take part in the
    // cache key, so two arcs whose selections differ only in entries the
    // target declares no variant set for share one template.
    auto get_or_load(
        const std::filesystem::path&                            path,
        const std::string&                                      prim_path = {},
        const std::vector<erhe::Composition_variant_selection>& variant_selections = {}
    ) -> std::shared_ptr<Prefab>;

    // Asynchronous form (doc/editor/async_asset_loading_design.md step 7): the file is
    // read, parsed and made GPU-resident off the tick, then the template is
    // finished on the main thread and on_ready is called with it.
    //
    // on_ready runs on the MAIN thread. It is called INLINE and immediately
    // when the prefab is already cached, when the path is bad, or when
    // asynchronous loading is off (in which case this falls back to the
    // blocking get_or_load) - so callers must not assume it is deferred.
    // A null prefab means the load failed.
    void get_or_load_async(
        const std::filesystem::path&                       path,
        std::function<void(const std::shared_ptr<Prefab>&)> on_ready
    );
    void get_or_load_async(
        const std::filesystem::path&                            path,
        const std::string&                                      prim_path,
        const std::vector<erhe::Composition_variant_selection>& variant_selections,
        std::function<void(const std::shared_ptr<Prefab>&)>     on_ready
    );

    // Re-parse a previously loaded prefab from its source file and propagate
    // the change everywhere: templates of prefabs that (transitively)
    // reference the reloaded prefab are rebuilt in dependency order, then
    // every carrier prim in every registered scene whose source was
    // rebuilt is re-cloned in place, preserving the carrier node's
    // transform, name and flags. Deliberately not undoable: instances are
    // projections of the prefab source file, not scene edits. Returns false
    // (with log_parsers errors) when the prefab is not loaded or any
    // affected template fails to re-parse; templates that did rebuild still
    // have their instances refreshed.
    auto reload(const std::filesystem::path& path) -> bool;

    // Why a tree cannot be written as this glTF file: it holds an instance of the file, directly or through
    // other files, and glTF 2.1 prohibits the cycle. Empty when it can.
    [[nodiscard]] auto get_self_reference_refusal(const erhe::scene::Node& root_node, const std::filesystem::path& gltf_path) const -> std::string;

    // The same for a USD file. A USD file may reference its own prims, so an arc to the file the scene was
    // opened from is refused only when the prim it names holds the instance.
    [[nodiscard]] auto get_usd_self_reference_refusal(
        const erhe::scene::Node&     root_node,
        const std::filesystem::path& scene_source_path,
        const std::filesystem::path& usd_path
    ) const -> std::string;

    [[nodiscard]] auto get_prefabs() const -> const std::map<Prefab_key, std::shared_ptr<Prefab>>&;

    // True when a loaded template supplies `material`, or supplies the
    // material `material` is an instance's clone of (its counterpart, and so
    // on up the chain). The materials a template supplies live in the
    // template's holding scene, so no scene lists them and no container
    // record defines them (doc/erhe/usd_compatibility_design.md U4 2e), and a clone
    // of one exists only because the template supplies it. A scene an
    // instance's meshes enter asks this to tell an owned material from a
    // material nobody owns. Linear in the number of loaded templates and
    // their materials, which is what a mesh registration can afford; a
    // pointer-keyed set maintained at template load and unload is the form to
    // take if it ever becomes hot.
    [[nodiscard]] auto owns_material(const erhe::primitive::Material& material) const -> bool;

    // The key a source file, prim path and arc selection name: the selection
    // reduced to the entries the already loaded template of that file and prim
    // consumes. Identity for a file no template of which is loaded yet, and
    // for glTF. Public because a carrier prim's arc records the FULL
    // selection, so finding the template an instance came from goes through
    // this.
    [[nodiscard]] auto make_key(
        const std::filesystem::path&                            path,
        const std::string&                                      prim_path,
        const std::vector<erhe::Composition_variant_selection>& variant_selections
    ) const -> Prefab_key;

private:
    // The selection entries of `variant_selections` that name a variant set
    // the loaded templates of (path, prim_path) declare. Everything when
    // nothing is known about that file and prim yet.
    [[nodiscard]] auto reduce_variant_selections(
        const std::filesystem::path&                            path,
        const std::string&                                      prim_path,
        const std::vector<erhe::Composition_variant_selection>& variant_selections
    ) const -> std::vector<erhe::Composition_variant_selection>;

    // Merge one loaded template's consumed variant sets into what is known
    // about its file and prim.
    void remember_consumed_variant_sets(
        const std::filesystem::path&               path,
        const std::string&                         prim_path,
        const std::vector<Prefab_variant_set_key>& consumed_variant_sets
    );

    // Parse the prefab's source file into a fresh holding scene / template
    // root inside the (already constructed) Prefab, finalize meshes and
    // resolve nested external assets. Shared by get_or_load and reload.
    auto load_template(Prefab& prefab) -> bool;

    // The USD branch of load_template (doc/erhe/usd_compatibility_design.md X1): the
    // template is the prim `Prefab::prim_path` names, and the arcs authored
    // inside it are instantiated recursively through this library.
    auto load_usd_template(Prefab& prefab) -> bool;

    // The MAIN-THREAD tail of load_template, shared with the asynchronous
    // path: hosts the parsed template under a fresh holding scene, finalizes
    // the meshes and resolves nested external assets. template_root must be
    // the unhosted node the parse filled.
    //
    // NOTE the nested external-asset resolution inside this is still
    // SYNCHRONOUS: it recurses through get_or_load, so a prefab that
    // references further prefabs loads those inline here. Plan 2.10's
    // dependent child tasks would lift that; the top-level parse - which
    // dominates - is already off the main thread.
    auto finish_load_template(
        Prefab&                                   prefab,
        erhe::gltf::Gltf_data&&                   gltf_data,
        const std::shared_ptr<erhe::scene::Node>& template_root
    ) -> bool;

    // Record that the prefab currently being loaded (top of the active load
    // stack, if any) directly references referenced_key. Feeds reload's
    // dependent propagation.
    void record_reference(const Prefab_key& referenced_key);

    // The seed prefabs plus every loaded prefab that transitively references
    // one of them, ordered so a referenced prefab precedes every prefab whose
    // template instantiates it (the reference graph is acyclic: glTF 2.1
    // prohibits cycles and loading rejects them).
    [[nodiscard]] auto collect_affected_in_dependency_order(const std::vector<Prefab_key>& seeds) const -> std::vector<Prefab_key>;

    // Re-clone every carrier prim in every registered scene whose
    // source is in rebuilt_keys, and replace the affected scenes'
    // content-library texture / material entries (the re-parse produced new
    // objects).
    void refresh_instances(const std::vector<Prefab_key>& rebuilt_keys);

    App_context&                                      m_context;
    std::map<Prefab_key, std::shared_ptr<Prefab>>     m_prefabs;
    std::vector<Prefab_key>                           m_active_load_stack; // cycle detection
    std::map<Prefab_key, std::set<Prefab_key>>        m_references;        // template -> prefabs it directly instantiates
    // The variant sets each loaded (file, prim path) is known to consume, the
    // union over the templates of it loaded so far. What an arc's selection is
    // reduced against before it becomes a key.
    std::map<std::pair<std::filesystem::path, std::string>, std::set<Prefab_variant_set_key>> m_consumed_variant_sets;
};

// Instantiate a prefab into a scene: clone the template subtree under a new
// instance root node carrying the composition arc, register the
// prefab's shared resources in the scene's content library, and queue the
// whole insertion as one undoable Compound_operation (mirrors
// place_brush_in_scene). Returns the instance root node. The parent is any
// prim; when parent is null the scene's root node is used; index_in_parent selects the child
// slot under the parent (clamped to the child count).
auto instantiate_prefab(
    App_context&                              context,
    const std::shared_ptr<Prefab>&            prefab,
    Scene_root&                               scene_root,
    const glm::mat4&                          world_from_node,
    const std::shared_ptr<erhe::Hierarchy>&   parent = {},
    std::size_t                               index_in_parent = 0
) -> std::shared_ptr<erhe::scene::Node>;

// Append a composition arc naming the prefab (doc/erhe/item.md "Composition
// arcs") to an existing node and clone the prefab's template
// under it, retargeting cloned meshes to content_layer_id and
// appending mesh-carrying nodes to out_mesh_node_items when non-null. The
// building block shared by instantiate_prefab and glTF external-asset
// import. `arc_kind` is the composition arc the instance was authored as,
// which a USD save writes back (X1); a glTF prefab is a reference.
// `overrides`, when non-null, are the sparse overrides the instance holds
// (doc/erhe/usd_compatibility_design.md X2): they are applied to the fresh clones
// before a glTF instance is sealed, so a sealed item still receives them.
// `authored_variant_selections`, when non-null, is the `variants` selection
// the arc carries as the file spells it; the arc record holds that, which is
// what a USD save writes back, while the template is keyed on the part of it
// the target consumes. The template's own selection stands when it is null.
void attach_prefab_instance(
    const std::shared_ptr<Prefab>&                          prefab,
    const std::shared_ptr<erhe::scene::Node>&               node,
    erhe::scene::Layer_id                                   content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>*          out_mesh_node_items,
    erhe::Composition_arc_kind                              arc_kind = erhe::Composition_arc_kind::reference,
    const std::vector<erhe::scene::Instance_override>*      overrides = nullptr,
    const std::vector<erhe::Composition_variant_selection>* authored_variant_selections = nullptr
);

// Collect glTF 2.1 external-asset references for export: walks the subtree
// under root_node and maps each node carrying a composition arc
// to a files-array entry (URI relativized against export_directory when
// possible, MIME type by source extension). Does not descend into instance
// subtrees - their content lives in the referenced file. Pass the result to
// erhe::gltf::export_gltf via Gltf_export_arguments::external_assets.
[[nodiscard]] auto collect_prefab_external_assets(
    const erhe::scene::Node&     root_node,
    const std::filesystem::path& export_directory
) -> std::map<const erhe::scene::Node*, erhe::gltf::Gltf_export_external_asset>;

// Resolve glTF 2.1 external assets in freshly parsed gltf_data: for each
// node that instantiates an external asset, load the referenced prefab
// through the library (recursively; reference cycles are errors, per the
// glTF 2.1 spec) and clone its template under the carrier node, which
// records the arc. Cloned meshes are pointed at
// content_layer_id and appended to out_mesh_node_items when non-null.
// The instancing scene lists nothing of the template: a material a template
// supplies is owned by the prefab library (Prefab_library::owns_material) and
// stays there, and the scene renders it through the binding its meshes carry
// (doc/erhe/usd_compatibility_design.md U4 2e). `content_library` is accepted for
// that reason alone and is not written to.
// Used by import_gltf / open_scene_gltf (destination scene's content layer
// and library) and by Prefab_library itself when the loaded template
// contains nested external assets (layer 0, null library; instances
// retarget on instantiation). Returns the files of the references that did
// not resolve (their carriers hold no content; R10.8).
[[nodiscard]] auto resolve_external_assets(
    Prefab_library&                                prefab_library,
    const erhe::gltf::Gltf_data&                   gltf_data,
    erhe::scene::Layer_id                          content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items,
    Content_library*                               content_library
) -> std::vector<std::filesystem::path>;

}
