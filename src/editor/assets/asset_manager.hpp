#pragma once

#include "app_message.hpp"
#include "assets/asset_key.hpp"
#include "assets/pending_item_removals.hpp"
#include "assets/asset_reference.hpp"

#include "erhe_gltf/gltf.hpp"
#include "erhe_utility/memory_budget.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace erhe {
    class Item_base;
    class Item_host;
}
namespace erhe::primitive {
    class Material;
}
namespace erhe::scene {
    class Xformable; using Node = Xformable;
}

namespace editor {

class App_context;
class App_message_bus;
class App_scenes;
class Asset_load_handle;
class Asset_load_request;
class Asset_load_result;
class Asset_load_task;
class Asset_load_tick_context;
class Scene_root;

// A glTF container file parsed once by the Asset_manager (plan D3). The
// parsed Gltf_data keeps every contained object alive; the free root node
// (no holding scene - container node trees are never rendered) keeps the
// parsed node tree parented. Managed asset types get per-type resolution
// maps built at load, with identifiability validated per plan decision 11.
//
// Since R5.3 every scene registered with App_scenes also has a record.
// Since the R5.6 single-loader flip the record's per-type SCENE ENTRIES
// hold STRONG references: runtime ownership of a scene's asset-typed
// content (brushes, materials, animations) belongs to the manager. The
// scene's content-library nodes still hold the objects for UI and
// serialization and declare per-entry userships; asset-typed items never
// claim the scene as their Item_host. A scene record keeps its entries
// until the courtesy unload at scene close (plan resolution 4) releases
// them - or keeps the whole container loaded when declared users refuse
// the unload, in which case the record survives the scene as a plain
// loaded container.
class Asset_container_record
{
public:
    // Resolution maps for one managed asset type within this container.
    // Only identifiable assets (uid, or a unique non-empty name) are
    // acquirable; violations are recorded in Asset_container_record::errors.
    class Type_entries
    {
    public:
        std::vector<std::shared_ptr<erhe::Item_base>>                     items;          // identifiable, acquirable
        std::unordered_map<std::string, std::shared_ptr<erhe::Item_base>> by_uid;
        std::unordered_map<std::string, std::shared_ptr<erhe::Item_base>> by_unique_name; // names occurring exactly once
        std::unordered_map<std::string, std::size_t>                      name_counts;    // for exact ambiguity errors
    };

    // R5.6 scene entries: one STRONG reference per owning asset-typed item
    // of a scene's content library - the manager's runtime ownership of the
    // scene's assets. Unlike Type_entries there are no prebuilt name maps:
    // scene content is mutable (items get renamed while listed), so
    // resolution reads names live from the items.
    class Scene_entries
    {
    public:
        std::vector<std::shared_ptr<erhe::Item_base>> items;
    };

    [[nodiscard]] auto get_type_entries (Asset_type type) -> Type_entries*;
    [[nodiscard]] auto get_type_entries (Asset_type type) const -> const Type_entries*;
    [[nodiscard]] auto get_scene_entries(Asset_type type) -> Scene_entries*;
    [[nodiscard]] auto get_scene_entries(Asset_type type) const -> const Scene_entries*;

    // True for a record created for a registered scene. Such records resolve
    // through their scene entries (live names) for their whole lifetime,
    // including after the scene closed with a refused courtesy unload.
    [[nodiscard]] auto is_scene_record() const -> bool { return scene_record; }
    // True while the record's scene is registered (open). Cleared at scene
    // unregistration; the identity pointers below survive until the courtesy
    // unload point so close_scene subscribers can keep resolving "is this
    // the closing scene's asset" regardless of subscription order.
    [[nodiscard]] auto is_open_as_scene() const -> bool { return scene_open; }

    std::uint64_t                      id{0};
    std::filesystem::path              canonical_path;  // path-index key (make_asset_path_key()); empty for session (never-saved) scene records
    std::string                        display_path;    // portable string for messages / MCP; empty for session scene records
    erhe::gltf::Gltf_data              gltf_data;
    std::shared_ptr<erhe::scene::Node> root_node;
    std::vector<std::string>           errors;          // decision-11 identifiability violations
    bool                               dirty{false};    // live asset edits not yet written back (used from R5 on)
    // R7 make-external: a record created around a LIVE object by
    // rehome_definition_to_container - no parse, no gltf_data. Only such
    // authored material containers may be rewritten by save_container: a
    // container parsed from an arbitrary glTF may hold content the manager
    // does not manage (nodes, meshes), which a materials-only rewrite would
    // silently destroy.
    bool                               authored_material_container{false};

    // Scene identity link (R5.3): weak so the record never pins the scene;
    // the raw pointer duplicates the identity for matching during
    // unregistration paths where the weak_ptr can no longer lock
    // (~Scene_root calls unregister while shared_from_this is gone). The
    // cached scene_name keeps messages readable after the scene is gone.
    bool                               scene_record{false};
    bool                               scene_open{false};
    std::string                        scene_name;
    std::weak_ptr<Scene_root>          scene_root;
    Scene_root*                        scene_root_identity{nullptr};

    Type_entries                       materials;
    Type_entries                       animations;

    // R5.6 strong scene entries (scene records only; loaded containers keep
    // using Type_entries). Maintained by the content-library claim/release
    // hooks through Asset_manager::on_library_node_attached / _detached and
    // seeded by the registration sweep in on_scene_registered; released by
    // the courtesy unload at scene close (or by explicit request_unload of
    // a surviving path-bound record).
    Scene_entries                      scene_brushes;
    Scene_entries                      scene_materials;
    Scene_entries                      scene_animations;
};

class Asset_user_info
{
public:
    std::string label;      // Asset_reference user label
    std::string asset_name; // name of the used asset
};

class Unload_result
{
public:
    bool                         ok{false};
    std::string                  message;
    std::vector<Asset_user_info> users;                  // populated when refused because users exist
    std::size_t                  undeclared_survivors{0}; // post-unload exclusivity check hits
};

// Observability snapshots for the MCP query_asset_manager tool.
class Asset_info
{
public:
    Asset_key                key;
    std::vector<std::string> user_labels;
};

class Asset_container_info
{
public:
    std::uint64_t            id{0};
    std::string              path;          // empty for session scene records
    std::size_t              brush_count{0};
    std::size_t              material_count{0};
    std::size_t              animation_count{0};
    std::vector<std::string> errors;
    bool                     dirty{false};
    bool                     open_as_scene{false}; // record belongs to an open scene (R5.3)
    bool                     session{false};       // no bound path (scene never saved)
    std::string              scene_name;           // when open_as_scene
};

// The parse a scene-open import adopts from an already-loaded container
// record (R5.7, plan resolution 3): the record's structure pins, moved out
// by take_adopted_parse so the nodes die with the scene that adopts them.
class Adopted_container_parse
{
public:
    erhe::gltf::Gltf_data              gltf_data;
    std::shared_ptr<erhe::scene::Node> root_node;
};

// The asset registry and the only asset loader (plan D3, single-loader
// axiom). Guarantees every asset is loaded at most once: two references to
// the same asset always resolve to the same object. Loads on request
// (acquire), unloads on request (request_unload, refused while users
// exist). Main-thread only in v1 (container parsing needs the frame command
// buffer for texture upload).
//
// Since the R5.6 flip the manager OWNS the runtime lifetime of every
// scene's asset-typed content: scene records hold strong entries, library
// entries are declared users, and scene close issues a courtesy unload
// (resolution 4) at the watchdog arming point. A file-scope acquire of a
// path open as a scene serves THE scene's object (no second parse), and
// since R5.7 the open direction is single-loader too: opening a scene over
// an already-loaded container ADOPTS the record (resolution 3) - the
// record becomes the scene's record and the import reuses its parse.
// save_container() / dirty tracking arrive with R5.8.
// What a pending-capable acquire found (doc/editor/async_asset_loading_design.md 2.9).
// `pending` is the state that must not be confused with `failed`: the
// container is loading, so the caller retries (Asset_reference) or suspends
// its task (the parse-time substitution sites) instead of falling through to
// the "keep the imported copy" path.
enum class Asset_acquire_state : int {
    resolved = 0,
    pending  = 1,
    failed   = 2
};

[[nodiscard]] auto c_str(Asset_acquire_state state) -> const char*;

class Asset_acquire_result
{
public:
    std::shared_ptr<erhe::Item_base> item;                                 // non-null only when resolved
    Asset_acquire_state              state{Asset_acquire_state::failed};
    std::string                      error;                                // populated when failed
};

// A load that settled as failed, kept after its task is reaped.
class Asset_load_failure
{
public:
    std::filesystem::path path;
    std::string           error;
};

class Asset_manager
{
public:
    Asset_manager(App_context& context, App_message_bus& app_message_bus, App_scenes& app_scenes);
    ~Asset_manager() noexcept;

    Asset_manager(const Asset_manager&)            = delete;
    Asset_manager& operator=(const Asset_manager&) = delete;

    // The per-frame entry point for asynchronous asset loading
    // (doc/editor/async_asset_loading_design.md 2.1). Called from Editor::tick()
    // immediately after Scene_commit_queue::flush() - worker results land
    // first - with the frame's command buffer recording, so that a task may
    // create GPU objects and record transfers from here and only from here.
    // Advances every live Asset_load_task a bounded amount, sharing one
    // Frame_load_budget round-robin between them.
    void tick(Asset_load_tick_context& tick_context);

    // The only way assets come to exist (single-loader axiom): loads on
    // first request, otherwise returns THE copy. Resolution precedence
    // within a container: uid match wins; else a unique conforming name;
    // ambiguous identities fail with a clear error (plan decision 11).
    // Synchronous load-or-fail: a not-yet-loaded container is loaded here and
    // now, so these never report `pending`. This is what the user-facing verbs
    // keep using (asset browser / Scene_root context menu / debug_acquire).
    auto acquire(const Asset_key& key) -> std::shared_ptr<erhe::Item_base>;
    // own_scene: see Asset_reference::resolve().
    auto acquire(const Asset_key& key, std::string& out_error, const Scene_root* own_scene = nullptr) -> std::shared_ptr<erhe::Item_base>;

    // Pending-capable acquire (plan 2.9): a container that is loading reports
    // `pending` with a null item rather than failing. Used by Asset_reference
    // and, from step 6 on, by the parse-time substitution sites, which must
    // suspend rather than silently keep an imported copy.
    auto acquire_or_pending(const Asset_key& key, const Scene_root* own_scene = nullptr) -> Asset_acquire_result;

    // Queue an asynchronous load of an erhe-authored glTF scene. The handle
    // is returned immediately, before the load has advanced at all - the
    // message bus is pumped later in the tick than the asset tick slot, so a
    // load queued by a message first advances on the FOLLOWING frame.
    // Returns null when asynchronous loading is disabled (async_gltf_load).
    // on_done runs on the MAIN thread from the tick that publishes, with the
    // opened Scene_root, or with null when the load failed or was cancelled.
    auto queue_load(
        const std::filesystem::path&                  path,
        std::function<void(const Asset_load_result&)> on_done = {}
    ) -> std::shared_ptr<Asset_load_handle>;

    // General form: see Asset_load_request (open a new scene vs import into
    // an existing one).
    auto queue_load(
        Asset_load_request                            request,
        std::function<void(const Asset_load_result&)> on_done = {}
    ) -> std::shared_ptr<Asset_load_handle>;

    // Scene-close reap (plan 2.11 first reap point): cancels every load
    // importing INTO this scene. Does NOT wait - GPU objects a cancelled load
    // recorded are released through frame-completion handlers, which cannot
    // fire in the same tick as the close, so waiting here would reintroduce
    // exactly the blocking drain this work removes. The tasks are reaped from
    // tick() once their workers go idle, well before the scene-close leak
    // CHECK 60 frames later.
    void cancel_loads_for_scene(const Scene_root* scene_root);

    // Handles of every live load, for UI progress (plan 3 step 8). The
    // handles outlive their tasks, so holding one is safe.
    [[nodiscard]] auto get_load_handles() const -> std::vector<std::shared_ptr<Asset_load_handle>>;

    // Number of asset load tasks currently in flight. Feeds the `asset_loads`
    // term of App_context::get_async_in_flight_count(), so that "idle" accounts
    // for loading (plan 2.12). Atomic: the idle accounting is read from
    // stale-data guards that do not all run on the main thread.
    [[nodiscard]] auto get_load_task_count() const -> std::size_t;

    // The most recent failed loads (oldest first, at most
    // c_max_failed_loads).
    [[nodiscard]] auto get_failed_loads() const -> const std::vector<Asset_load_failure>&;
    void clear_failed_loads();
    // Records and announces a load that failed; load tasks and the synchronous paths.
    void report_failed_load(const std::filesystem::path& path, std::string_view error);

    // This frame's GPU upload allowance for the asynchronous loads
    // (doc/editor/async_asset_loading.md "Upload budget while loading"):
    // load.gpu_upload_bytes_per_frame_while_loading (0: the platform default)
    // while at least one load task is live, load.gpu_upload_bytes_per_frame
    // otherwise. The phase switches where load tasks are queued and reaped.
    [[nodiscard]] auto get_gpu_upload_bytes_per_frame() const -> std::size_t;

    // The load memory budget shared by every load task
    // (doc/editor/async_asset_loading.md "Load memory budget"), and its
    // capacity: load.max_in_flight_bytes, 0 selecting the platform default
    // (128 MiB desktop, 64 MiB OpenXR).
    [[nodiscard]] auto get_load_memory_budget() const -> const std::shared_ptr<erhe::utility::Memory_budget>& { return m_load_memory_budget; }
    [[nodiscard]] auto get_max_in_flight_bytes(std::size_t configured_byte_count) const -> std::size_t;

    // Registers a procedural item as a builtin-scope asset (Scene_builder
    // palette brushes). Builtin names are a persistence contract.
    void register_builtin(Asset_type type, const std::shared_ptr<erhe::Item_base>& item);

    // True when the item is registered in builtin scope: editor-owned,
    // shared by every scene's content library, and never unloaded.
    [[nodiscard]] auto is_builtin_asset(const erhe::Item_base& item) const -> bool;

    // The in-editor asset creation funnel (R5 sub-plan step R5.5): every
    // in-editor site that brings a new managed asset into existence
    // constructs it through the manager, naming the scene whose container
    // record is the asset's defining container. The caller adds the object
    // to the scene's content library; the library attach hooks give the
    // scene record its strong entry (manager ownership) and the library
    // entry its usership.
    template <typename T, typename... Args>
    auto create(Scene_root& defining_scene, Args&&... args) -> std::shared_ptr<T>
    {
        std::shared_ptr<T> item = std::make_shared<T>(std::forward<Args>(args)...);
        register_created(item, defining_scene);
        return item;
    }

    // Library bookkeeping hooks (R5.6), called by the content library as a
    // resource enters or leaves its index (and by the on_scene_registered
    // sweep). An OWNED resource adds/removes the scene record's strong entry;
    // every listed resource, owned and referenced alike, holds a declared
    // usership ("scene '<name>' library <type> '<item>'") in the library's
    // metadata slot passed here, so unload refusals name library resources.
    // No-ops for owners without a record (preview scenes, the tool scene).
    // recorded_key is the library's own record of where the resource is
    // DEFINED, when it has one (an R6 asset reference carries a file-scope
    // key naming its container, even while that container is missing and the
    // resource is a stub). A scene never claims the definition of a resource
    // whose key names another container.
    void on_library_prim_attached(
        erhe::Item_host*                        owner,
        const std::shared_ptr<erhe::Item_base>& item,
        const std::optional<Asset_key>&         recorded_key
    );
    void on_library_prim_detached(erhe::Item_host* owner, const std::shared_ptr<erhe::Item_base>& item);

    // Removal announcement (doc/editor/import_undo_reference_clearing.md). The
    // library claim / release walks call these for EVERY entry type, not only
    // the manager-owned ones the two hooks above handle: the graph editor
    // windows hold Graph_mesh / Graph_texture assets, which are not
    // manager-owned but are removed by the same undo. note_item_attached()
    // cancels a pending note so a library folder move - a detach immediately
    // followed by an attach - announces nothing.
    void note_item_detached(const std::shared_ptr<erhe::Item_base>& item);
    void note_item_attached(const erhe::Item_base* item);

    // Publishes one Items_removed_message for everything noted since the last
    // call, and returns immediately when nothing was noted. Called once per
    // frame from Editor::tick, just before the message bus pump: after the
    // operation stack has run (so an undo made this frame is announced this
    // frame) and outside every lock the producing operations hold.
    void flush_pending_removals();

    // Observability for the removal announcement, so a test can assert that
    // one happened - or that no further one followed. An absence is otherwise
    // indistinguishable from a subscriber that was never wired.
    [[nodiscard]] auto get_items_removed_announcement_count() const -> std::size_t;
    [[nodiscard]] auto get_last_announced_uids() const -> const std::vector<std::size_t>&;

    // Identity
    [[nodiscard]] auto find_loaded(const Asset_key& key) const -> std::shared_ptr<erhe::Item_base>;
    // Finds a loaded managed asset object by its unique item id (scans the
    // builtins and every loaded container's entries). MCP id-addressed
    // tools use this to reach container assets, which live in no scene
    // library.
    [[nodiscard]] auto find_loaded_by_id(std::size_t item_id) const -> std::shared_ptr<erhe::Item_base>;
    [[nodiscard]] auto make_key(const erhe::Item_base& item) const -> Asset_key;

    // Defining-scene lookups (R5.6, plan resolution 2): asset types are not
    // hosted, so "the scene that owns this asset" is the manager's recorded
    // fact - the scene whose container record holds the item.
    [[nodiscard]] auto get_defining_scene_root(const erhe::Item_base& item) const -> std::shared_ptr<Scene_root>;
    // The file of the container record that defines the item (a scene's or a
    // loaded container's); empty when no path-bound record defines it.
    [[nodiscard]] auto get_defining_container_path(const erhe::Item_base& item) const -> std::filesystem::path;
    // The retained source image of every texture a loaded container's parse holds.
    void collect_container_image_sources(
        std::unordered_map<const erhe::graphics::Texture*, std::shared_ptr<const erhe::gltf::Gltf_image_source>>& out_sources
    ) const;
    // True when the item's defining container record is the scene identified
    // by host (identity compare - stays valid through the whole close_scene
    // dispatch regardless of subscription order).
    [[nodiscard]] auto is_defined_by(const erhe::Item_base& item, const erhe::Item_host* host) const -> bool;
    // "Does this item belong to this host": items with a defining record
    // compare against the record's scene identity; everything else falls
    // back to Item_host comparison (structure and library hosting).
    [[nodiscard]] auto is_hosted_or_defined_by(const erhe::Item_base& item, const erhe::Item_host* host) const -> bool;
    // True when the item is known to the manager: a builtin, a loaded
    // container's asset, or a scene record's entry.
    [[nodiscard]] auto is_managed(const erhe::Item_base& item) const -> bool;
    // True when a loaded prefab template supplies the material: the prefab
    // library owns what its templates supply and the manager does not, so
    // this is the second live home a material an instance's mesh binds can
    // have (Prefab_library::owns_material).
    [[nodiscard]] auto is_prefab_template_material(const erhe::primitive::Material& material) const -> bool;
    // Cross-scene use rule (plan resolution 11): referencing an asset
    // defined in another scene is accepted when the defining container is
    // path-bound - exactly the condition under which a durable file-scope
    // key exists. Session-only scene assets are rejected; builtins and
    // items without a defining record are trivially referenceable.
    [[nodiscard]] auto is_cross_scene_referenceable(const erhe::Item_base& item) const -> bool;

    // Users / unload. v1 unload granularity is the container: the parsed
    // Gltf_data pins every contained object, so unloading a single asset of
    // a live container could never actually release it. request_unload on a
    // file-scope key unloads the containing container; it is refused while
    // ANY asset of the container has users (naming them), and a successful
    // unload verifies exclusivity: a managed asset still alive afterwards
    // means a raw shared_ptr bypassed Asset_reference - logged loudly as an
    // undeclared user.
    [[nodiscard]] auto get_users(const Asset_key& key) const -> std::vector<Asset_user_info>;
    // discard (R5.8): a dirty container - live asset edits not yet written
    // back - refuses unload with "unsaved changes"; discard=true unloads it
    // anyway, dropping the edits (the MCP / test escape hatch, and until
    // R7's asset-file save the ONLY way to release a dirty non-scene
    // container).
    auto request_unload(const Asset_key& key, bool discard = false) -> Unload_result;

    // R5.8 dirty tracking: asset-edit paths (Material_change_operation,
    // Animation_edit_operation, Animation_structure_operation - every
    // material / animation edit funnels through them) mark the edited
    // asset's DEFINING container dirty. No-op for builtins and unmanaged
    // items.
    void mark_item_dirty(const erhe::Item_base& item);
    // Scene save clears the scene's own record (called by a scene save
    // after a successful write).
    void on_scene_saved(Scene_root& scene_root);

    // The scene a container is open as, whose save is a Scene_save_service request; null when it is not open as one.
    [[nodiscard]] auto find_open_scene(const std::filesystem::path& path) const -> std::shared_ptr<Scene_root>;

    // Rewrites a material container; false with a reason for any other
    // (doc/editor/asset_manager.md "Dirty tracking and saving").
    auto save_container(const std::filesystem::path& path, std::string& out_error) -> bool;

    // One parse per container. Refuses (with a clear error) a missing file
    // and a file that produces no content. A path currently open as a scene
    // returns the scene's record, whose strong entries serve the scene's
    // own objects - no second parse.
    auto get_or_load_container(const std::filesystem::path& path, std::string& out_error) -> std::shared_ptr<Asset_container_record>;

    // R7 make-external primitives. can_bind_container_path: true when no
    // record (scene or container) is bound to the path - checked BEFORE
    // writing the container file. rehome_definition_to_container: move the
    // asset's defining record from its scene to a fresh path-bound record
    // built around THE live object (no re-parse; meshes keep pointing at
    // the same object - single-loader axiom). The caller has already
    // written the container file at `path` (the item carries the uid the
    // export stamped). v1 scope: materials only.
    [[nodiscard]] auto can_bind_container_path(const std::filesystem::path& path, std::string& out_error) const -> bool;
    auto rehome_definition_to_container(const std::shared_ptr<erhe::Item_base>& item, const std::filesystem::path& path, std::string& out_error) -> bool;

    // R5.3 scene identity records. Called by App_scenes when a Scene_root
    // registers / unregisters, and (via App_scenes) whenever a scene's
    // source path changes: registration creates the scene's record (picking
    // up the source path an opened scene already carries), the first save
    // binds the record to the path, save-as re-homes it. Since R5.6
    // unregistration KEEPS the record (it owns the scene's assets); the
    // Editor severs the scene link at the watchdog arming point via
    // detach_scene_record and then issues the courtesy unload.
    void on_scene_registered         (const std::shared_ptr<Scene_root>& scene_root);
    void on_scene_unregistered       (Scene_root* scene_root);
    void on_scene_source_path_changed(Scene_root& scene_root);

    // Scene-close teardown (R5.6, plan resolution 4), driven by the Editor
    // at the update_scene_close_leak_watches arming point:
    // detach_scene_record severs the record's scene identity (called while
    // the closing Scene_root is still alive; returns the record id, 0 when
    // the scene has no record), and courtesy_unload_container - called
    // after the Scene_root's destruction released the library's entry
    // userships - unloads the record unless declared users (slots, other
    // scenes' reference entries, debug holds) refuse it, which is normal
    // and keeps the container loaded.
    auto detach_scene_record     (Scene_root* scene_root) -> std::uint64_t;
    void courtesy_unload_container(std::uint64_t record_id);

    // R5.7 record adoption (plan resolution 3). Scene open of a path whose
    // container is already loaded reuses the record's parse instead of
    // parsing again:
    // - find_adoptable_container peeks at a loaded (non-scene, not open)
    //   record bound to `path` that still carries its parse. The scene-open
    //   path reads the record's gltf_data / root_node in place BEFORE the
    //   Scene_root exists (open_scene_gltf needs the ERHE_scene payload to
    //   construct it); registering the scene then adopts the record.
    // - take_adopted_parse, called on the SCENE's record after registration,
    //   moves the structure pins out - the parsed Gltf_data and the free
    //   root node - and drops the parsed Type_entries (ownership of the
    //   asset objects re-arrives through the library attach hooks as the
    //   open attaches the SAME objects). Returns nullopt when there is
    //   nothing to adopt (fresh open, re-import into an existing scene,
    //   redo), in which case the caller parses the file as before. Callers
    //   that already consumed the parse in place discard the return value -
    //   the call then just severs the record's structure pins (nodes must
    //   die with the adopting scene).
    [[nodiscard]] auto find_adoptable_container(const std::filesystem::path& path) const -> std::shared_ptr<Asset_container_record>;
    auto take_adopted_parse(const Scene_root& scene_root, const std::filesystem::path& path) -> std::optional<Adopted_container_parse>;

    // Observability (MCP query_asset_manager)
    [[nodiscard]] auto inspect_assets    () const -> std::vector<Asset_info>;
    [[nodiscard]] auto inspect_containers() const -> std::vector<Asset_container_info>;
    // Memory reports (MCP get_memory_usage): the image bytes the container
    // records' parses still hold - the retained encoded source streams
    // (Gltf_data::image_sources) and decoded pixels not yet released by
    // image residency. Streams already in `counted` are not added again.
    void add_retained_image_bytes(std::unordered_set<const void*>& counted, std::size_t& out_source_bytes, std::size_t& out_decoded_pixel_bytes) const;

    // Scene-close leak watchdog integration: true when the manager keeps
    // this item alive intentionally - a manager-owned strong reference
    // (builtin registry, loaded container) or a declared usership (a
    // registered Asset_reference holds it). Such scene-close survivors are
    // reported as info, not leak warnings.
    [[nodiscard]] auto is_pinned(const erhe::Item_base* item) const -> bool;

    // Debug holds: named manager-owned Asset_references, the MCP test hooks
    // for driving acquire / release / unload headless. A hold is a declared
    // user like any other.
    auto debug_acquire(std::string_view hold_name, const Asset_key& key, std::string& out_error) -> std::shared_ptr<erhe::Item_base>;
    auto debug_release(std::string_view hold_name) -> bool;
    [[nodiscard]] auto get_debug_holds() const -> const std::map<std::string, Asset_reference>&;

private:
    friend class Asset_reference;
    enum class User_filter : int { all = 0, owning = 1 };
    void register_user  (Asset_reference* reference);
    void unregister_user(Asset_reference* reference);
    // Re-points a registration from a moved-from Asset_reference to the one
    // that took its resolved item over. The registry is keyed by the item,
    // and a moved-from reference no longer holds it, so unregister_user()
    // cannot find its entry any more - this is what a move must call.
    void replace_user   (Asset_reference* moved_from, Asset_reference* moved_to);
    [[nodiscard]] auto get_user_labels(const erhe::Item_base* item, User_filter filter) const -> std::vector<std::string>; // empty when item is gone

    void verify_main_thread() const;

    // Cancels every live load task and BLOCKS until their workers are idle.
    // Called from the destructor; see the definition for why it must block.
    void cancel_and_reap_load_tasks();

    // Live Asset_load_task count (plan 2.12). Mirrors m_load_tasks, kept as
    // an atomic because the idle accounting is read from stale-data guards
    // that do not all run on the main thread.
    std::atomic<std::size_t> m_load_task_count{0};

    // Owned by the manager, advanced from tick(), reaped once settled AND
    // their workers are idle (plan 2.3 invariant 4).
    std::vector<std::unique_ptr<Asset_load_task>> m_load_tasks;

    static constexpr std::size_t    c_max_failed_loads{8};
    std::vector<Asset_load_failure> m_failed_loads;

    // Whether any load task is live, switched by set_upload_phase() when the
    // first task is queued and when the last one is reaped (main thread).
    enum class Upload_phase : unsigned int {
        idle,
        loading
    };
    void set_upload_phase(Upload_phase phase);
    Upload_phase m_upload_phase{Upload_phase::idle};

    // create<T>() bookkeeping (R5.5): validates the type and records the
    // creation against the defining scene's container record.
    void register_created(const std::shared_ptr<erhe::Item_base>& item, Scene_root& defining_scene);

    // Registration tail shared by fresh registration, record adoption and
    // re-registration (redo): sweeps present library entries into the
    // scene's record and arms the library's claim/release hooks.
    void arm_scene_library(const std::shared_ptr<Scene_root>& scene_root);

    // close_scene subscription: resolution 5 - resets every manager-known
    // animation channel target that points at a node of the closing scene
    // (nodes must die with the scene; a surviving animation must not pin
    // them). Channels keep their sampler data.
    void on_close_scene(Scene_root* scene_root);

    Pending_item_removals m_pending_removals;
    // Re-entrancy guard: Message_bus::send_message holds its non-recursive
    // receivers mutex across every handler, so a subscriber that reached
    // flush_pending_removals() would deadlock. Fail loudly instead.
    bool                  m_in_flush{false};
    std::size_t              m_items_removed_announcement_count{0};
    std::vector<std::size_t> m_last_announced_uids;

    // The unload core shared by request_unload and the courtesy unload:
    // refuses (naming users) while any asset of the record has declared
    // users or undo/redo history references, otherwise drops the record and
    // weak-verifies exclusivity (undeclared-user detection).
    auto unload_record(std::shared_ptr<Asset_container_record> record) -> Unload_result;

    [[nodiscard]] auto find_defining_record(const erhe::Item_base& item) const -> std::shared_ptr<Asset_container_record>;

    auto resolve_builtin     (const Asset_key& key, std::string& out_error) const -> std::shared_ptr<erhe::Item_base>;
    auto resolve_in_container(const Asset_container_record& record, const Asset_key& key, std::string& out_error) const -> std::shared_ptr<erhe::Item_base>;
    auto resolve_scene_local (const Asset_key& key, std::string& out_error, const Scene_root* own_scene = nullptr) const -> std::shared_ptr<erhe::Item_base>;

    // Points the path index at the record's (possibly new) path: releases
    // the slot the record held, then claims the new one. A path already
    // bound to ANOTHER record logs a loud warning and is not re-claimed
    // (two records sharing one path is the open-direction two-loader
    // hazard surfacing; resolved by the R5.7 record adoption).
    void bind_record_path(Asset_container_record& record, const std::filesystem::path& path);
    [[nodiscard]] auto find_scene_record(const Scene_root* scene_root) const -> std::shared_ptr<Asset_container_record>;
    [[nodiscard]] auto find_record_by_path(const std::filesystem::path& canonical_path) const -> std::shared_ptr<Asset_container_record>;
    // Scene record lookup by the Item_host identity the content-library
    // hooks carry (a Scene_root IS the erhe::Item_host of its library items).
    [[nodiscard]] auto find_record_by_owner(const erhe::Item_host* owner) const -> std::shared_ptr<Asset_container_record>;

    App_context&     m_context;
    App_message_bus& m_app_message_bus;
    App_scenes&      m_app_scenes;
    // After m_context: its initializer reads the context.
    std::shared_ptr<erhe::utility::Memory_budget> m_load_memory_budget;

    erhe::message_bus::Subscription<Close_scene_message> m_close_scene_subscription;

    std::uint64_t m_next_container_id{1};

    std::map<Asset_type, std::map<std::string, std::shared_ptr<erhe::Item_base>>>  m_builtins;
    // Registry re-keyed by session container id (R5.3); the path index maps
    // a bound path to its record. Session (never-saved) scene records are
    // only in the id map.
    std::map<std::uint64_t, std::shared_ptr<Asset_container_record>>               m_containers;
    std::map<std::filesystem::path, std::uint64_t>                                 m_path_index;
    // Declared users per live asset object (usership belongs to the object:
    // a name-keyed and a uid-keyed reference to the same asset are users of
    // one object). Entries are maintained by Asset_reference's special
    // members through register_user / unregister_user.
    std::unordered_map<const erhe::Item_base*, std::vector<Asset_reference*>>      m_users;
    // Declared usership of every listed library resource of a manager-owned
    // asset type (R5.6), keyed by the resource: a resource is listed by
    // exactly one library, so one entry per resource. The weak guard says
    // whether a pointer key is still that resource's.
    class Library_usership
    {
    public:
        std::weak_ptr<erhe::Item_base>   resource;
        std::unique_ptr<Asset_reference> reference;
    };
    std::unordered_map<const erhe::Item_base*, Library_usership>                   m_library_userships;
    // Declared LAST so the holds (which unregister into m_users on
    // destruction) are destroyed while the maps above are still alive; the
    // destructor also clears them explicitly.
    std::map<std::string, Asset_reference>                                         m_debug_holds;
};

// Visits the items an item keeps alive that no Asset_reference declares: a material's textures and the item's style chain.
void visit_items_kept_by(const erhe::Item_base& item, const std::function<void(const erhe::Item_base&)>& visitor);

}
