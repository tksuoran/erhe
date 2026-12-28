#pragma once

#include "app_message.hpp"
#include "editor_item_bits.hpp"
#include "operations/saved_point.hpp"
#include "scene/mesh_form.hpp"
#include "scene/generated/scene_settings.hpp"
#include "renderers/render_settings.hpp"

#include "erhe_message_bus/message_bus.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene_renderer/cull_classification.hpp"
#include "erhe_scene_renderer/joint_poses.hpp"
#include "erhe_scene_renderer/light_set.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"
#include "scene/draw_list_scene_dependencies.hpp"
#include "scene/variant_table.hpp"

#include <deque>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class btCollisionShape;
struct Physics_config; // erhe_codegen generated, global namespace

namespace erhe {
    class Item_base;
}
namespace erhe::geometry {
    class Geometry;
}
namespace erhe::graphics {
    class Buffer;
    class Buffer_transfer_queue;
    class Texture;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}
namespace erhe::physics {
    class IRigid_body;
    class IWorld;
    class Trigger_event;
}
namespace erhe::primitive {
    class Material;
    class Buffer_mesh;
    class Primitive;
}
namespace erhe::raytrace {
    class IScene;
}
namespace erhe::scene_renderer {
    class Draw_list_scene;
}
namespace erhe::scene {
    using Layer_id = uint64_t;
    class Camera;
    class Curve;
    enum class Curve_change : unsigned int;
    class Light;
    class Light_layer;
    class Mesh;
    class Mesh_layer;
    class Mesh_primitive;
    class Pvs_database;
    enum class Pvs_state : unsigned int;
    class Xformable; using Node = Xformable;
    class Scene;
}

struct Editor_settings_config;

namespace editor {

class Content_library;
class Ray_trace_scene;
class App_context;
class App_message_bus;
class App_scenes;
class Scene_payload_release;
class App_settings;
class Item_tree_window;
class Draw_mode_system;
class Rig_system;
class Geometry_graph_mesh_system;
class Node_physics_system;
class Scene_animation;
class Scene_characters;
class Scene_exclusivity;
class Scene_play;
class Foliage_system;
class Scene_schematic;
class Schematic_shown_system;
class Joint_system;
class Terrain;
class Terrain_system;
class Physics_drag_constraint;
class Node_physics;
class Rendertarget_mesh;
class Scene_root;

// The file format a scene is bound to. It decides what Save Scene writes:
// `gltf` writes the erhe-authored glTF of doc/editor/scene_serialization.md, `usd`
// writes a USDA layer through erhe::usd, and `none` is a scene that has no
// file yet - it saves as glTF, the editor's default. A scene never converts
// between the two formats (doc/erhe/usd_compatibility_design.md G3).
enum class Scene_source_format : unsigned int {
    none = 0,
    gltf = 1,
    usd  = 2
};

[[nodiscard]] auto c_str(Scene_source_format format) -> const char*;

class Prepared_asset;
class Prepared_keys;
class Prepared_status_report;
class Scene_navigation;
class World_space_form;

// One `DomeLight` prim a USD-backed scene was opened from authored. erhe has
// no environment map, so a dome is read as the scene's ambient light
// (erhe::scene::Scene::ambient_light) and the prim itself is kept here so a
// save spells it back as the `DomeLight` it was. The record is USD-only
// state: an erhe-authored scene carries its ambient light in the scene block
// and holds no dome (doc/erhe/usd.md).
class Usd_dome_light_record
{
public:
    std::string name;
    glm::vec3   color    {1.0f, 1.0f, 1.0f};
    float       intensity{1.0f};
    float       exposure {0.0f};
    std::string texture_file;
};
// The time coordinates a USD-backed scene was opened from authored
// (doc/erhe/usd.md, "Time samples"). A time code becomes seconds by
// dividing by `time_codes_per_second`; the `*_authored` flags say which of
// the three the file spelled, so a save writes back what the file had. The
// record is USD-only state, held the way the dome lights are: an
// erhe-authored scene keeps USD's own defaults.
class Usd_time_code_record
{
public:
    double time_codes_per_second{24.0};
    double start_time_code      {0.0};
    double end_time_code        {0.0};
    bool   time_codes_per_second_authored{false};
    bool   start_time_code_authored      {false};
    bool   end_time_code_authored        {false};
};

class Scene_view;
class Viewport_scene_view;

class Mesh_layer_id
{
public:
    static constexpr erhe::scene::Layer_id brush        = 0;
    static constexpr erhe::scene::Layer_id content      = 1;
    static constexpr erhe::scene::Layer_id sky          = 2;
    static constexpr erhe::scene::Layer_id controller   = 3;
    static constexpr erhe::scene::Layer_id tool         = 4;
    static constexpr erhe::scene::Layer_id rendertarget = 5;
    static constexpr erhe::scene::Layer_id bone         = 6;
    static constexpr erhe::scene::Layer_id navigation   = 7;
    static constexpr erhe::scene::Layer_id navigation_steep = 8;
    static constexpr erhe::scene::Layer_id navigation_blocked = 9;
    static constexpr erhe::scene::Layer_id navigation_span_tops = 10;
};

class Scene_layers
{
public:
    Scene_layers();

    void add_layers_to_scene(erhe::scene::Scene& scene);

    [[nodiscard]] auto brush       () const -> erhe::scene::Mesh_layer*;
    [[nodiscard]] auto content     () const -> erhe::scene::Mesh_layer*;
    [[nodiscard]] auto controller  () const -> erhe::scene::Mesh_layer*;
    [[nodiscard]] auto tool        () const -> erhe::scene::Mesh_layer*;
    [[nodiscard]] auto rendertarget() const -> erhe::scene::Mesh_layer*;
    // Editor-generated bone pick/display proxies (see editor::Editor_item_flags::bone_proxy).
    // A separate layer so they can be rendered, id-rendered and raytraced as a
    // group without ever being mistaken for scene content.
    [[nodiscard]] auto bone        () const -> erhe::scene::Mesh_layer*;
    // The navigation mesh visualization (doc/editor/navigation.md "Visualization"): drawn by its own passes only.
    [[nodiscard]] auto navigation  () const -> erhe::scene::Mesh_layer*;
    [[nodiscard]] auto light       () const -> erhe::scene::Light_layer*;
    [[nodiscard]] auto mesh_layers () const -> std::array<erhe::scene::Mesh_layer*, 6>;

private:
    std::shared_ptr<erhe::scene::Mesh_layer>  m_content;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_controller;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_tool;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_brush;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_rendertarget;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_bone;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_navigation;
    std::shared_ptr<erhe::scene::Mesh_layer>  m_navigation_steep; // its steep polygons: no flag bit tells them from the unreachable ones
    std::shared_ptr<erhe::scene::Mesh_layer>  m_navigation_blocked; // its painted blocked polygons, likewise
    std::shared_ptr<erhe::scene::Mesh_layer>  m_navigation_span_tops; // the kept span tops of its build, likewise
    std::shared_ptr<erhe::scene::Light_layer> m_light;
};

// One entry of the shape-to-meshes index (Scene_root::m_meshes_by_primitive):
// a mesh that names the entry's Primitive. The raw pointer is the identity the
// index removes by, so removal and expiry scans compare pointers instead of
// locking every weak reference; the weak reference is what the query hands
// out, and it keeps the index from holding a mesh of a closed scene alive.
class Mesh_sharer
{
public:
    const erhe::scene::Mesh*        mesh{nullptr};
    std::weak_ptr<erhe::scene::Mesh> weak_mesh;
};

// The locked section of a task in a scene (doc/editor/coding_rules.md "Scenes and tasks"):
// locks the scene's item_host_mutex, then reads whether the scene is closed.
class Scene_task_lock
{
public:
    explicit Scene_task_lock(Scene_root& scene_root);
    explicit Scene_task_lock(erhe::Item_host& item_host); // a Scene_root
    Scene_task_lock(const Scene_task_lock&) = delete;
    auto operator=(const Scene_task_lock&) -> Scene_task_lock& = delete;

    [[nodiscard]] auto is_scene_open() const -> bool;

private:
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> m_lock;
    bool                                                    m_scene_open{false};
};

class Scene_root
    : public std::enable_shared_from_this<Scene_root>
    , public erhe::scene::Scene_host
{
public:
    // draw_list_dependencies: non-null and valid -> this scene root owns a
    // Draw_list_scene and its content renders through persistent draw lists
    // (doc/erhe/draw_list_renderer.md); null -> no Draw_list_scene,
    // Forward_renderer / Shadow_renderer fallback for every pass (R1b).
    //
    // material_set_create_info: what this root's FORWARD Material_set is built
    // from (doc/erhe/draw_list_material_set.md D3, D4). Every root has one,
    // including roots with no draw list - it is the slot space the
    // Forward_renderer bucket path and the shadow bucket path resolve
    // materials through, and its object references come from this root's own
    // mesh hooks. A default-constructed one (no device) leaves the set
    // membership-only, which is what the deviceless configurations get.
    Scene_root(
        App_message_bus*                                     app_message_bus,
        const std::shared_ptr<Content_library>&              content_library,
        std::string_view                                     name,
        bool                                                 enable_physics,
        const Draw_list_scene_dependencies*                  draw_list_dependencies,
        const erhe::scene_renderer::Material_set_create_info& material_set_create_info
    );
    ~Scene_root() noexcept override;

    // Implements erhe::Item_host
    auto get_host_name() const -> const char* override;
    // Scene prims (Scene_host) plus the content library's
    // materials (expression references, D22).
    auto find_hosted_item(std::string_view name_or_path) -> erhe::Item_base* override;

    // Public API
    auto make_browser_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 context,
        App_settings&                app_settings
    ) -> std::shared_ptr<Item_tree_window>;
    void remove_browser_window();
    [[nodiscard]] auto get_browser_window() const -> Item_tree_window*;

    void register_to_editor_scenes    (App_scenes& app_scenes);
    void unregister_from_editor_scenes(App_scenes& app_scenes);
    // The one way to close a scene: queues the Close_scene_message that
    // Editor::on_close_scene tears the scene down from (the teardown destroys
    // ImGui windows, so it runs from the message bus pump on a following
    // frame, outside ImGui iteration). Returns false, queuing nothing, when a
    // close is already pending or the scene is not registered - a second
    // request would otherwise reach the teardown a second time after the
    // scene has already been unregistered.
    [[nodiscard]] auto request_close(App_message_bus& app_message_bus) -> bool;
    [[nodiscard]] auto is_close_requested() const -> bool { return m_close_requested; }
    // Editor::on_close_scene() sets it, holding item_host_mutex; a closed scene never registers again.
    void set_closed();
    // Read under item_host_mutex (Scene_task_lock), or on the main thread.
    [[nodiscard]] auto is_closed() const -> bool { return m_closed; }
    // Set by Scene_save_service while a save reads this scene; a close is refused meanwhile.
    void set_save_in_progress(const bool value) { m_save_in_progress = value; }
    [[nodiscard]] auto is_save_in_progress() const -> bool { return m_save_in_progress; }
    // Read through Operation_stack::has_unsaved_changes(). Main thread.
    [[nodiscard]] auto get_saved_point()       -> Saved_point&       { return m_saved_point; }
    [[nodiscard]] auto get_saved_point() const -> const Saved_point& { return m_saved_point; }
    // What the last save of this session found that the file cannot hold, one entry each; Close and Exit ask about it
    // (doc/editor/operations.md "Unsaved changes"). Main thread.
    void set_lost_content(const std::vector<std::string>& entries) { m_lost_content = entries; }
    [[nodiscard]] auto get_lost_content() const -> const std::vector<std::string>& { return m_lost_content; }
    // Clears this scene_root's registration state without touching the
    // App_scenes registry. Called by ~App_scenes while it tears down its
    // own list, so that the later ~Scene_root does not try to unregister
    // from a registry that has already released it.
    void detach_from_editor_scenes    (App_scenes& app_scenes);

    // Every `Typed` prim of this scene's tree that is not an `Xformable` (a
    // `Scope`, a resource prim): forwarded to the content library, which keeps
    // the scene's resource index (doc/erhe/usd_compatibility_design.md U4).
    void register_prim    (const std::shared_ptr<erhe::Typed>&         prim)   override;
    void unregister_prim  (const std::shared_ptr<erhe::Typed>&         prim)   override;
    void on_prim_moved    (erhe::Typed& prim) override;

    void register_node    (const std::shared_ptr<erhe::scene::Node>&   node)   override;
    void unregister_node  (const std::shared_ptr<erhe::scene::Node>&   node)   override;
    void register_camera  (const std::shared_ptr<erhe::scene::Camera>& camera) override;
    void unregister_camera(const std::shared_ptr<erhe::scene::Camera>& camera) override;
    void register_mesh    (const std::shared_ptr<erhe::scene::Mesh>&   mesh)   override;
    void unregister_mesh  (const std::shared_ptr<erhe::scene::Mesh>&   mesh)   override;
    void register_skin    (const std::shared_ptr<erhe::scene::Skin>&   skin)   override;
    void unregister_skin  (const std::shared_ptr<erhe::scene::Skin>&   skin)   override;
    void register_light   (const std::shared_ptr<erhe::scene::Light>&  light)  override;
    void unregister_light (const std::shared_ptr<erhe::scene::Light>&  light)  override;
    void on_mesh_primitives_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_mesh_material_changed  (const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_mesh_flags_changed     (const std::shared_ptr<erhe::scene::Mesh>& mesh, uint64_t old_flag_bits, uint64_t new_flag_bits) override;
    void on_mesh_transform_changed     (const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_mesh_primitive_data_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_mesh_display_color_changed (const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_mesh_lod_changed           (const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod) override;
    void on_mesh_bounds_changed        (const std::shared_ptr<erhe::scene::Mesh>& mesh) override;
    void on_light_changed          (const std::shared_ptr<erhe::scene::Light>& light) override;
    // Any thread, enqueue only; App_scenes::flush_curve_changes() announces the queue once per frame.
    void on_curve_changed          (const std::shared_ptr<erhe::scene::Curve>& curve, erhe::scene::Curve_change change) override;
    [[nodiscard]] auto get_curve_write_refusal(const erhe::scene::Curve& curve) const -> std::string override;

    // The registered meshes of this scene that reference any Primitive of
    // mesh_primitives, read from the shape-to-meshes index: out_meshes is
    // cleared and filled with `mesh` first (whether or not it is registered
    // here), then every other registered mesh naming one of those
    // primitives, each mesh once. The caller owns out_meshes and keeps its
    // capacity between calls. Callers hold item_host_mutex.
    //
    // Shapes are shared - glTF instances, brush instances and prefab clones
    // hold the same Primitive - so a shape-level swap has to refresh every
    // mesh naming the swapped primitive, not only the one that built it.
    void collect_meshes_sharing_primitives(
        const std::shared_ptr<erhe::scene::Mesh>&        mesh,
        const std::vector<erhe::scene::Mesh_primitive>&  mesh_primitives,
        std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes
    );

    // The meshes whose Gprim.display_color changed since the last call, moved
    // out of this scene root. App_scenes::rebuild_display_colors() is what
    // rebuilds them: the rebuild needs Mesh_memory, which the scene root does
    // not have, and the property may be written from a worker thread.
    void take_display_color_meshes(std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes);

    // The scene's resolved light set (which lights are shaded / shadow-mapped,
    // in light UBO slot order, as render phase copies of the lights) as
    // resolved for frame_index, one Light_set per frame in flight.
    // snapshot_render_settings() resolves the set of the frame it prepares
    // (the layout recomputes only when a light hook - register / unregister /
    // on_light_changed - invalidated the scene's lights since that set's last
    // resolve, or when the limits changed; the copies refresh every frame),
    // so the render phase of frame N reads the set the prepare phase of
    // frame N resolved while the prepare phase of frame N+1 resolves
    // another. Callers pass the role-keyed Device::get_frame_index() (the
    // prepare frame on the main thread, the render frame in R). Verifies
    // that frame resolved the set. Pointers into the set stay valid until
    // the frame's slot is resolved again, N frames later.
    [[nodiscard]] auto get_light_set(uint64_t frame_index) const -> const erhe::scene_renderer::Light_set&;

    // The posed joints of the scene's skins as snapshot_render_settings()
    // captured them for frame_index (erhe::scene_renderer::Joint_poses), one
    // capture per frame in flight; the render phase of that frame feeds them
    // to Joint_buffer::update(). Verifies the slot was captured for that
    // frame. Empty for a root the frame loop never prepares (the preview
    // roots, which hold no skins).
    [[nodiscard]] auto get_render_joint_poses(uint64_t frame_index) const -> std::span<const erhe::scene_renderer::Joint_pose>;

    // This root's FORWARD material slot space (D0): the one the bucket path
    // binds. A root that also has a Draw_list_scene has a SECOND, independent
    // set inside that object - ask it, not this - and the same Material
    // normally holds a different slot in each. Each call site picks by the
    // path it is on, and that choice stays visible where it is made.
    [[nodiscard]] auto get_material_set()       -> erhe::scene_renderer::Material_set&;
    [[nodiscard]] auto get_material_set() const -> const erhe::scene_renderer::Material_set&;

    // Prepare phase: gives both material sets the content library's materials when one was added or removed.
    void sync_library_materials();

    // Enqueue this mesh's current material list (or its release) into the
    // forward set. Called from the mesh hooks, which the Scene_host contract
    // allows to run on a worker thread, so both enqueue rather than apply.
    void enqueue_mesh_materials        (const std::shared_ptr<erhe::scene::Mesh>& mesh);
    void enqueue_release_mesh_materials(const std::shared_ptr<erhe::scene::Mesh>& mesh);

    // Draw lists (doc/erhe/draw_list_renderer.md). get_draw_list_scene()
    // is null for scene roots constructed without dependencies.
    [[nodiscard]] auto get_draw_list_scene() -> erhe::scene_renderer::Draw_list_scene*;
    // Main thread, once per frame before any rendering of this scene:
    // applies queued register / unregister / flag changes under
    // item_host_mutex. No-op without a Draw_list_scene.
    void flush_draw_lists();
    // M2, after flush_draw_lists() and the transform updates
    // (App_scenes::snapshot_render_settings): gathers the content layer's
    // shadow caster and receiver bounds into the draw list scene's slot for
    // the frame being prepared (Draw_list_scene::prepare_shadow_bounds;
    // a full gather only when the records changed), under item_host_mutex.
    // No-op without a Draw_list_scene.
    void prepare_shadow_bounds(uint64_t frame_index, std::size_t frames_in_flight);
    // M2, after snapshot_render_settings() captured the frame's joint poses
    // (App_scenes::snapshot_render_settings): rewrites the joint slots of the
    // skinned draw list records and publishes the changed draw lists into
    // the frame's slot (Draw_list_scene::publish), under item_host_mutex,
    // with the frame's culling classification and occlusion culling
    // settings. No-op without a Draw_list_scene.
    void publish_draw_lists(uint64_t frame_index, std::size_t frames_in_flight, erhe::scene_renderer::Cull_classification classification, erhe::scene_renderer::Occlusion_culling occlusion, erhe::scene_renderer::Pvs_culling pvs, const erhe::scene_renderer::Lod_frame_settings& lod);
    // The content layer as the ray-query consumers (Ray_trace_renderer, DDGI,
    // radiance cascades) see it (doc/editor/raytrace.md "Ray_trace_scene"):
    // null for a root built without device dependencies or on a device
    // without ray queries. prepare_ray_trace_scene() is the M2 step
    // (App_scenes::prepare_ray_trace_scenes(), after update_material_sets(),
    // every frame), under item_host_mutex; no-op without one.
    [[nodiscard]] auto get_ray_trace_scene() -> Ray_trace_scene*;
    [[nodiscard]] auto get_ray_trace_scene() const -> const Ray_trace_scene*;
    void prepare_ray_trace_scene(uint64_t frame_index, std::size_t frames_in_flight);
    [[nodiscard]] auto is_content_mesh(const std::shared_ptr<erhe::scene::Mesh>& mesh) const -> bool;
    auto get_hosted_scene () -> erhe::scene::Scene* override;

    void begin_mesh_rt_update(const std::shared_ptr<erhe::scene::Mesh>& mesh);
    void end_mesh_rt_update  (const std::shared_ptr<erhe::scene::Mesh>& mesh);

    // The runtime state of this scene's draw modes: the nodes carrying one,
    // their cached extent and their card proxies
    // (doc/erhe/usd_compatibility.md, "Draw modes"). The scene drives it from
    // the node-system change sites, so no pass scans the tree for them.
    [[nodiscard]] auto get_draw_mode_system() -> Draw_mode_system&;

    // The runtime state of this scene's geometry-graph bindings: the mesh,
    // ghost mesh and rigid body each bound node's graph controls on it
    // (doc/editor/geometry_graph_mesh.md). The scene drives it from the
    // node-system change sites.
    [[nodiscard]] auto get_geometry_graph_mesh_system() -> Geometry_graph_mesh_system&;

    // The runtime state of this scene's rigid bodies: the collision shape and
    // the live body of every node carrying Node_physics values
    // (doc/editor/physics.md). The scene drives it from the node-system change
    // sites, so no pass scans the tree for bodies.
    [[nodiscard]] auto get_node_physics_system() -> Node_physics_system&;

    // The scene's play state and the record a stop restores (doc/editor/game.md "Play and stop").
    [[nodiscard]] auto get_scene_play() -> Scene_play&;
    [[nodiscard]] auto get_scene_play() const -> const Scene_play&;

    // The scene's animation playback (doc/editor/editor.md "Scene playback"), independent of the play state.
    [[nodiscard]] auto get_scene_animation() -> Scene_animation&;
    [[nodiscard]] auto get_scene_animation() const -> const Scene_animation&;

    // The nodes that are animated and physics-bound (doc/editor/physics.md "Conflicts in loaded data").
    [[nodiscard]] auto get_scene_exclusivity() -> Scene_exclusivity&;
    [[nodiscard]] auto get_scene_exclusivity() const -> const Scene_exclusivity&;

    // The scene's game characters (doc/editor/character_controller.md "Scene"),
    // driven from the node-system change sites and stepped in the physics fixed step.
    [[nodiscard]] auto get_scene_characters() -> Scene_characters&;
    [[nodiscard]] auto get_scene_characters() const -> const Scene_characters&;

    // The scene's foliage index and the node system that feeds it (doc/editor/level_tools.md "Foliage paint").
    [[nodiscard]] auto get_foliage_system() -> Foliage_system&;

    // The scene's schematic (doc/editor/schematic_view.md), made at the first call; find_schematic() makes none. Main thread.
    [[nodiscard]] auto get_schematic (App_context& context) -> Scene_schematic&;
    [[nodiscard]] auto find_schematic() const -> Scene_schematic*;

    // The scene's navigation seed nodes (doc/editor/navigation.md "Seeds"),
    // kept at node registration, unregistration and on_navigation_seed_changed().
    void get_navigation_seed_nodes(std::vector<std::shared_ptr<erhe::scene::Node>>& out_nodes) const;
    [[nodiscard]] auto get_navigation_seed_count() const -> std::size_t;
    // A writer of Editor_item_flags::navigation_seed calls this after the write.
    void on_navigation_seed_changed(const std::shared_ptr<erhe::scene::Node>& node);
    // Terrain_system::on_navigation_content_changed() calls this after the heights, walkability layer or regions of a
    // terrain of this scene changed.
    void on_terrain_content_changed(const Terrain& terrain);

    // The scene's curve prims (doc/editor/curves.md), kept at node registration and unregistration.
    void get_curves(std::vector<std::shared_ptr<erhe::scene::Curve>>& out_curves) const;
    // The curves changed since the last call, each once, with whether the path changed; clears the queue.
    void take_changed_curves(std::vector<std::shared_ptr<erhe::scene::Curve>>& out_curves, std::vector<bool>& out_shape_changed);
    // Curve_changed_message count of this scene, for the MCP curve tools.
    void count_curve_change_message();
    [[nodiscard]] auto get_curve_change_message_count() const -> uint64_t;

    // The card images the draw-mode proxies of this scene read, keyed by the
    // file each was read from, so two prims naming the same file share
    // one texture. Weakly held: the proxy materials own the textures, the
    // cache only finds them, and it dies with the scene.
    [[nodiscard]] auto find_card_texture(const std::string& path) const -> std::shared_ptr<erhe::graphics::Texture>;
    void add_card_texture(const std::string& path, const std::shared_ptr<erhe::graphics::Texture>& texture);


    // The constraints of this scene's `Joint` prims
    // (doc/erhe/property_system.md section 4.17). register_prim() and
    // unregister_prim() report every joint entering and leaving the tree.
    [[nodiscard]] auto get_joint_system() -> Joint_system&;
    [[nodiscard]] auto get_joint_system() const -> const Joint_system&;
    // The terrains of this scene (doc/editor/terrain.md); register_node() and unregister_node() report them.
    [[nodiscard]] auto get_terrain_system() -> Terrain_system&;
    [[nodiscard]] auto get_terrain_system() const -> const Terrain_system&;
    // True when a live joint constraint of this scene references rigid_body.
    // Asked at events (drag start), never per frame: a Transform tool drag
    // pulls such a body through physics instead of writing its node transform.
    [[nodiscard]] auto is_jointed_rigid_body(const erhe::physics::IRigid_body* rigid_body) const -> bool;
    // Attached interactive physics drags: update_physics_simulation_fixed_step()
    // calls Physics_drag_constraint::on_fixed_step() on each before stepping
    // the world. attach() registers, detach() unregisters.
    void register_physics_drag  (Physics_drag_constraint* drag);
    void unregister_physics_drag(Physics_drag_constraint* drag);

    void before_physics_simulation_steps     ();
    // Each frame, before the steps and whether or not they run (Node_physics_system).
    void apply_pending_shape_scales          ();
    // Each frame in place of before_physics_simulation_steps() while the scene does not simulate.
    void place_pending_bodies                ();
    // M2, for a play's start and a query of body poses: the bodies of a stopped scene follow this frame's edits now.
    void update_stopped_bodies               ();
    void update_physics_simulation_fixed_step(double dt, const Physics_config& physics);
    void after_physics_simulation_steps      ();

    // Item_flags::no_transform_update means "the physics simulation currently
    // drives this node's world transform". That is only true while this
    // scene's simulation is stepping: pausing the simulation leaves awake
    // bodies active forever (no deactivation events fire), which used to
    // strand the flag on their nodes so hierarchy edits no longer propagated
    // to them. Scene_play calls this where a play starts and ends; an end
    // clears the flag from every body-driven node, a start sets it on those of
    // awake dynamic bodies.
    void set_physics_simulation_running(bool running);
    [[nodiscard]] auto is_physics_simulation_running() const -> bool;

    // Prepare phase (M2), before after_physics_simulation_steps(): applies
    // the body activation changes the simulation steps (M1) queued
    // (Node_physics_system::on_body_activation).
    void apply_queued_body_activations();

    // Held while the overlap phase (M1) writes the physics world
    // (before_physics_simulation_steps(), update_physics_simulation_fixed_step())
    // and by render phase (R) code that reads body state from the world
    // (the physics debug visualization, the drag point body display): M1 of
    // the next frame steps the world while R of the previous frame runs.
    // The prepare phase (M2) never runs at the same time as R and does not
    // take it.
    [[nodiscard]] auto get_physics_step_mutex() -> ERHE_PROFILE_LOCKABLE_BASE(std::mutex)&;

    [[nodiscard]] auto layers            () -> Scene_layers&;
    [[nodiscard]] auto layers            () const -> const Scene_layers&;
    [[nodiscard]] auto has_physics_world () const -> bool;
    [[nodiscard]] auto get_physics_world () -> erhe::physics::IWorld&;

    // Bounded log of recent sensor (trigger) overlap events, appended by the
    // physics world trigger callbacks at the end of update_fixed_step() and
    // shown in the Physics window. Lines are preformatted at event time;
    // the counter keeps counting after old lines fall out of the log.
    [[nodiscard]] auto get_trigger_event_log  () const -> const std::deque<std::string>&;
    [[nodiscard]] auto get_trigger_event_count() const -> uint64_t;
    void clear_trigger_event_log();
    [[nodiscard]] auto get_raytrace_scene() -> erhe::raytrace::IScene&;
    [[nodiscard]] auto get_scene         () -> erhe::scene::Scene&;
    [[nodiscard]] auto get_scene         () const -> const erhe::scene::Scene&;
    // Stable shared_ptr to the Scene item, used to make the Scene selectable and
    // to show it as the top row of the Hierarchy window (issue #240).
    [[nodiscard]] auto get_scene_item    () -> std::shared_ptr<erhe::scene::Scene>;
    [[nodiscard]] auto get_name          () const -> const std::string&;

    // Canonical path of the glTF file the scene was opened/loaded from
    // (Scene_open_operation, open_scene_gltf), or last saved to; empty for
    // scenes not yet associated with a file. Save Scene writes back here
    // without confirmation and reloads every prefab instance when the file
    // is a loaded prefab source.
    [[nodiscard]] auto get_source_path   () const -> const std::filesystem::path&;
    // The format is given with the path because the two always change
    // together: whatever opened or saved the scene knows both.
    void set_source_path(const std::filesystem::path& path, Scene_source_format format);
    [[nodiscard]] auto get_source_format () const -> Scene_source_format;

    // A prepared run (doc/editor/prepared_assets.md "Prepared run"): the
    // scene runs from this prepared asset, which stays open while the scene
    // lives; Save and Export refuse the scene (get_prepared_run_refusal).
    void set_prepared_asset(const std::shared_ptr<Prepared_asset>& prepared_asset);
    [[nodiscard]] auto get_prepared_asset() const -> const std::shared_ptr<Prepared_asset>&;
    [[nodiscard]] auto is_prepared_run   () const -> bool;

    // R2.2: the editor asset the source file records (ERHE_scene editor_asset), absolute; empty for none.
    void set_editor_asset_record(const std::filesystem::path& path);
    [[nodiscard]] auto get_editor_asset_record() const -> const std::filesystem::path&;
    // Prefab sources and material containers the open could not read: the scene lacks their content (R10.8).
    void add_unresolved_source(const std::filesystem::path& path);
    [[nodiscard]] auto get_unresolved_sources() const -> const std::vector<std::filesystem::path>&;

    // The status of the scene's stores, which Prepared_keys marks stale at the
    // change sites and computes on request (doc/editor/prepared_assets.md "Status"). set_prepared_status
    // and mark_prepared_status_pending: a Scene_save_service status job; main thread only.
    void set_prepared_status        (const std::shared_ptr<const Prepared_status_report>& status, const std::string& error);
    void mark_prepared_status_pending();
    [[nodiscard]] auto get_prepared_status        () const -> const std::shared_ptr<const Prepared_status_report>&;
    [[nodiscard]] auto get_prepared_status_error  () const -> const std::string&;
    [[nodiscard]] auto is_prepared_status_pending () const -> bool;
    [[nodiscard]] auto is_prepared_status_stale   () const -> bool;
    [[nodiscard]] auto get_prepared_keys() -> Prepared_keys&;

    // The world-space form of the scene (doc/editor/world_space_bake.md "Two forms").
    [[nodiscard]] auto get_world_space_form() -> World_space_form&;
    [[nodiscard]] auto get_world_space_form() const -> const World_space_form&;
#if defined(ERHE_USE_DETOUR)
    // The scene's navigation mesh and its staleness (doc/editor/navigation.md "Scene state").
    [[nodiscard]] auto get_navigation() -> Scene_navigation&;
    [[nodiscard]] auto get_navigation() const -> const Scene_navigation&;
#endif
    // The installed navigation mesh changed (Scene_navigation: install, flood, paint, clear): the bots plan again.
    void on_navigation_mesh_changed();
    // The change site of every edit of the scene's export settings (Properties, MCP set_scene_settings).
    void on_export_settings_changed();

    // The `DomeLight` prims the opened USD file authored, in file order (see
    // Usd_dome_light_record). Empty for every scene that was not opened from
    // a USD file holding one.
    [[nodiscard]] auto get_usd_dome_lights() const -> const std::vector<Usd_dome_light_record>&;
    void set_usd_dome_lights(std::vector<Usd_dome_light_record>&& dome_lights);

    // The asset paths of the `subLayers` the opened USD file's root layer
    // listed, strongest first. Their content was composed into the scene, and
    // a save writes it back as one layer, so this is only what the save log
    // names. Empty for every scene that was not opened from a sublayered USD
    // file.
    [[nodiscard]] auto get_usd_sublayers() const -> const std::vector<std::string>&;
    void set_usd_sublayers(std::vector<std::string>&& sublayers);

    // The time coordinates the opened USD file authored (see
    // Usd_time_code_record): what turns an xformOp time sample into seconds,
    // and what a save spells back so the file keeps its own rate.
    [[nodiscard]] auto get_usd_time_codes() const -> const Usd_time_code_record&;
    void set_usd_time_codes(const Usd_time_code_record& time_codes);

    // Definition-vs-reference classification for an asset-typed item
    // entering this scene's content library (asset-manager plan, R5
    // sub-plan resolution 2): true = definition (owning entry), false =
    // reference entry (owned elsewhere). Pre-flip the decision derives
    // from item hosting; the R5.6 single-loader flip re-implements
    // exactly this predicate on the Asset_manager (defining container ==
    // this scene's record). Deliberately the ONE site that changes at
    // the flip - do not inline host comparisons for this purpose.
    [[nodiscard]] auto is_asset_definition(const erhe::Item_base& item) const -> bool;

    // Per-scene setting overrides (issue #239). Each field is an optional; a
    // disengaged optional means "use the editor-global default". Effective values
    // are resolved by the helpers in scene/scene_settings_defaults.hpp.
    [[nodiscard]] auto get_scene_settings()       -> Scene_settings&;
    [[nodiscard]] auto get_scene_settings() const -> const Scene_settings&;
    // Recomputes the wind from the effective Wind_config; called where it changes (registration, settings edits).
    void update_wind();

    // M2 (App_scenes::snapshot_render_settings): resolves the overrides the
    // render phase reads into the copy get_render_settings() returns, so
    // the render phase never reads the live optionals the Properties window
    // engages and resets (renderers/render_settings.hpp), and captures the
    // skins' joint poses into the slot frame_index % frames_in_flight
    // (get_render_joint_poses()).
    //
    // The render settings copy and the light set (get_light_set()) are one
    // per frame in flight: this fills the slot frame_index %
    // frames_in_flight, which no other frame in flight reads.
    // wind_time_ns: Time::get_smooth_simulation_time_ns() of the frame.
    void               snapshot_render_settings(
        const Render_settings&        render_settings,
        int64_t                       wind_time_ns,
        uint64_t                      frame_index,
        std::size_t                   frames_in_flight
    );
    // For a root the frame loop never prepares (the preview roots, rendered
    // on the main thread at their own render entry): the render settings
    // copy and the light set (resolved with light_count_limits) of
    // frame_index, as snapshot_render_settings() makes them for the roots
    // of App_scenes. Returns the light set. No joint poses (preview roots
    // hold no skins).
    auto               snapshot_preview_render_settings(
        const Editor_settings_config&                   editor_settings,
        const erhe::scene_renderer::Light_count_limits& light_count_limits,
        std::size_t                                     light_array_capacity,
        uint64_t                                        frame_index,
        std::size_t                                     frames_in_flight
    ) -> const erhe::scene_renderer::Light_set&;
    // The render settings copy of frame_index (the role-keyed
    // Device::get_frame_index(), as for get_light_set()). Verifies that
    // frame made the copy.
    [[nodiscard]] auto get_render_settings(uint64_t frame_index) const -> const Scene_render_settings&;

    // The variant sets this scene's prims carry
    // (doc/erhe/usd_compatibility_design.md X4), filled by the USD parser when the
    // scene is opened or an asset is imported and dying with this scene root.
    [[nodiscard]] auto get_variant_table()       -> Variant_table&;
    [[nodiscard]] auto get_variant_table() const -> const Variant_table&;

    // Switches one variant set of this scene: the selection is recorded in
    // Scene_settings::variant_selections and the chosen variant's material
    // bindings are assigned, all as one undoable compound. Returns an error
    // text, empty on success. `mode` decides whether the switch goes on the
    // undo stack (a user switch) or is applied at once (a scene being opened
    // restoring the selection its file carried).
    enum class Variant_switch_mode : unsigned int {
        undoable  = 0,
        immediate = 1
    };
    auto select_variant(
        App_context&           context,
        const Variant_set_key& key,
        const std::string&     variant_name,
        Variant_switch_mode    mode
    ) -> std::string;

    // Applies every Scene_settings::variant_selections entry that names a set
    // of the table whose selection differs, without touching the undo stack:
    // what a scene being opened does once its variant table is filled. A set a
    // variant block declares is applied after the set carrying that block, so
    // the enclosing selection is standing when the inner one is applied
    // (doc/plans/usd_compatibility.md, "Variant opinions a variant set does
    // not carry").
    void apply_variant_selections(App_context& context);

    // Persistent scene identity (Scene_settings::scene_id, written by every
    // scene save): creation timestamp + random suffix, generated here for
    // scenes that lack one. Side data (the lightmap tile set
    // manifest) is stamped with it and rejected on mismatch, so a scratch
    // scene never adopts another scene's untitled.lightmap set.
    [[nodiscard]] auto get_scene_id() -> const std::string&;

    // The scene's potentially visible set database (doc/plans/pvs.md;
    // erhe::scene::Pvs_database), null when it has none. Saved with the
    // scene as ERHE_pvs and read back by the open. set_pvs_database() and a
    // mark_pvs_stale() that turns a ready database stale queue
    // Pvs_state_changed_message. Any thread. form: what the database was
    // baked on - a bake renders the world-space form (R8.9), a file's
    // database names the file's own nodes (source); PVS culling applies in
    // the views that draw that form (R8.10).
    void set_pvs_database(std::shared_ptr<erhe::scene::Pvs_database> database, Mesh_form form);
    [[nodiscard]] auto get_pvs_database() const -> std::shared_ptr<erhe::scene::Pvs_database>;
    [[nodiscard]] auto get_pvs_form    () const -> Mesh_form;
    // The uid the database's columns name the mesh's entries by (empty:
    // untracked): with a world-space database a render proxy of the form is
    // its source's node and the source is untracked; with a source database
    // the proxies are untracked. Main thread.
    [[nodiscard]] auto get_pvs_identity(const erhe::scene::Mesh& mesh) const -> std::string_view;
    // absent without a database, else the database's state.
    [[nodiscard]] auto get_pvs_state() const -> erhe::scene::Pvs_state;
    // The stale mark of doc/plans/pvs.md D4, routed through the scene root
    // so the state change is announced once.
    void mark_pvs_stale();
    // The scene is closing (Editor::on_close_scene(), before its content is
    // unregistered): the draw lists drop the database and the stale
    // callback, so the teardown's unregistrations mark nothing stale
    // (doc/plans/pvs.md D4 is about edits, not the scene going away). The
    // scene root keeps its database.
    void detach_pvs_consumer();


    auto camera_combo(const char* label, erhe::scene::Camera*& camera, bool nullptr_option = false) const -> bool;
    auto camera_combo(const char* label, std::shared_ptr<erhe::scene::Camera>& selected_camera, bool nullptr_option = false) const -> bool;
    auto camera_combo(const char* label, std::weak_ptr<erhe::scene::Camera>& selected_camera, bool nullptr_option = false) const -> bool;

    [[nodiscard]] auto get_content_library() const -> std::shared_ptr<Content_library>;

    void update_pointer_for_rendertarget_meshes(Scene_view* scene_view);
    void sanity_check();

private:
    void add_trigger_event(bool enter, const erhe::physics::Trigger_event& event);

    // Destructor step: appends the primitive of every mesh primitive slot of
    // every mesh layer (duplicates kept: a reference per slot).
    void collect_mesh_primitives(std::vector<std::shared_ptr<erhe::primitive::Primitive>>& out_primitives);

    // Queues Scene_lighting_changed_message (app_message.hpp): a content
    // mesh or a light entered or left this scene. Any thread (the Scene_host
    // hooks run on worker threads during async loads).
    void notify_lighting_changed();

    // Shape-to-meshes index (doc/erhe/usd_compatibility_design.md, "A load of a
    // stage holding thousands of prims"). For every
    // Primitive a registered mesh of this scene names, the meshes that name
    // it; m_primitives_by_mesh is the reverse list that makes removal exact,
    // so a mesh whose primitive list was replaced leaves the entries of the
    // primitives it USED to name. Maintained only at the three change sites -
    // register_mesh, unregister_mesh and on_mesh_primitives_changed - and
    // never scanned or refreshed per frame.
    //
    // Own mutex rather than item_host_mutex: register_mesh and the
    // primitives-changed hook run on tf::Executor workers during an async
    // load, which item_host_mutex does not cover at every one of those call
    // sites. It is only ever taken as the inner lock (the raytrace commit
    // queries while holding item_host_mutex), never the other way around.
    //
    // The sharer entries are weak so the index never keeps a mesh of a closed
    // scene alive; an expired entry is dropped whenever it is met.
    void index_mesh_primitives   (const std::shared_ptr<erhe::scene::Mesh>& mesh);
    void unindex_mesh_primitives (const erhe::scene::Mesh* mesh);
    void remove_mesh_from_primitive_index(const erhe::scene::Mesh* mesh); // m_mesh_primitive_index_mutex held
    ERHE_PROFILE_MUTEX(std::mutex, m_mesh_primitive_index_mutex);
    std::unordered_map<
        const erhe::primitive::Primitive*,
        std::vector<Mesh_sharer>
    > m_meshes_by_primitive;
    std::unordered_map<
        const erhe::scene::Mesh*,
        std::vector<const erhe::primitive::Primitive*>
    > m_primitives_by_mesh;
    // The primitive list being indexed, cleared at point of use and after
    // use; guarded by m_mesh_primitive_index_mutex like the two maps. A
    // member rather than a local because index_mesh_primitives runs once per
    // mesh refresh of every raytrace commit of a load.
    std::vector<const erhe::primitive::Primitive*> m_index_scratch;

    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;
    void on_items_removed(const Removed_items& removed);

    // Live longest
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_mutex);
    ERHE_PROFILE_MUTEX        (std::mutex, m_rendertarget_meshes_mutex);
    ERHE_PROFILE_MUTEX        (std::mutex, m_display_color_meshes_mutex);
    ERHE_PROFILE_MUTEX        (std::mutex, m_physics_step_mutex);
    std::vector<std::shared_ptr<erhe::scene::Mesh>> m_display_color_meshes;

    // Publisher for Skin_registered_message; nullptr for scenes that do not
    // take part in editor messaging (previews, the tool scene).
    App_message_bus*                                m_app_message_bus{nullptr};
    mutable std::mutex                              m_pvs_mutex;
    std::shared_ptr<erhe::scene::Pvs_database>      m_pvs_database;
    Mesh_form                                       m_pvs_form{Mesh_form::source};
    App_scenes*                                     m_app_scenes{nullptr};
    // Set at registration and kept after unregistration: the destructor
    // hands the mesh payload to it (scene/scene_payload_release.hpp). It
    // outlives every Scene_root (an Editor member declared before the parts).
    Scene_payload_release*                          m_payload_release{nullptr};
    std::shared_ptr<Content_library>                m_content_library;
    bool                                            m_library_materials_changed{true}; // set by register_prim() / unregister_prim()
    std::filesystem::path                           m_source_path;
    Scene_source_format                             m_source_format{Scene_source_format::none};
    std::shared_ptr<Prepared_asset>                 m_prepared_asset;
    std::filesystem::path                           m_editor_asset_record;
    std::vector<std::filesystem::path>              m_unresolved_sources;
    std::unique_ptr<World_space_form>               m_world_space_form;
#if defined(ERHE_USE_DETOUR)
    std::unique_ptr<Scene_navigation>               m_navigation;
#endif
    std::vector<Usd_dome_light_record>              m_usd_dome_lights;
    std::vector<std::string>                        m_usd_sublayers;
    Usd_time_code_record                            m_usd_time_codes;
    bool                                            m_is_registered{false};
    bool                                            m_close_requested{false};
    bool                                            m_closed{false}; // guarded by item_host_mutex
    bool                                            m_save_in_progress{false};
    Saved_point                                     m_saved_point;
    std::vector<std::string>                        m_lost_content;

    // Applies wind forces to wind-receptive dynamic bodies; called once per
    // fixed step from update_physics_simulation_fixed_step() before the world
    // steps (Jolt clears accumulated forces after every step).
    void apply_wind_forces(float dt, const Physics_config& physics);

    // Must live longer than m_scene for example
    bool                                            m_physics_simulation_running{false};
    double                                          m_wind_time{0.0};
    std::unique_ptr<Draw_mode_system>               m_draw_mode_system;
    std::unique_ptr<Rig_system>                     m_rig_system;
    std::unique_ptr<Geometry_graph_mesh_system>     m_geometry_graph_mesh_system;
    std::unique_ptr<Node_physics_system>            m_node_physics_system;
    std::unique_ptr<Scene_play>                     m_scene_play; // outlives m_scene_characters, which records into it
    std::unique_ptr<Scene_animation>                m_scene_animation;
    std::unique_ptr<Scene_characters>               m_scene_characters;
    std::unique_ptr<Scene_exclusivity>              m_scene_exclusivity;
    std::unique_ptr<Foliage_system>                 m_foliage_system;
    std::unique_ptr<Schematic_shown_system>         m_schematic_shown_system;
    std::shared_ptr<Scene_schematic>                m_schematic; // undo entries share it; detached before m_schematic_shown_system goes
    std::unique_ptr<Joint_system>                   m_joint_system;
    std::unique_ptr<Terrain_system>                 m_terrain_system;
    // Own mutex: register_node runs on load workers.
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_navigation_seed_mutex);
    std::vector<std::shared_ptr<erhe::scene::Node>> m_navigation_seed_nodes;
    // Own mutex: register_node runs on load workers, transform updates may too.
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_curves_mutex);
    std::vector<std::shared_ptr<erhe::scene::Curve>> m_curves;
    std::vector<std::shared_ptr<erhe::scene::Curve>> m_changed_curves;
    std::vector<bool>                                m_changed_curve_shapes;
    uint64_t                                         m_curve_change_message_count{0};
    std::unordered_map<std::string, std::weak_ptr<erhe::graphics::Texture>> m_card_textures;
    std::vector<Physics_drag_constraint*>           m_physics_drags;
    std::vector<std::shared_ptr<Rendertarget_mesh>> m_rendertarget_meshes;

    std::unique_ptr<erhe::physics::IWorld>          m_physics_world;
    std::unique_ptr<erhe::raytrace::IScene>         m_raytrace_scene;
    // Declared after m_raytrace_scene: the draw list scene keeps registered
    // meshes alive, and ~Mesh may detach from m_raytrace_scene, so it must be
    // destroyed first (also reset explicitly at the top of ~Scene_root).
    std::unique_ptr<erhe::scene_renderer::Draw_list_scene> m_draw_list_scene;
    // Pins the primitives it traces (Ray_trace_geometry); reset with the draw
    // list scene at the top of ~Scene_root.
    std::unique_ptr<Ray_trace_scene>                       m_ray_trace_scene;
    // The FORWARD set (D0). Destroyed before the draw list scene, so the
    // strong material references it holds are dropped while the meshes that
    // named them are still alive.
    erhe::scene_renderer::Material_set                     m_material_set;
    // One frame's copies of what the render phase reads of the scene
    // (get_render_settings(), get_light_set()), filled by
    // snapshot_render_settings() / snapshot_preview_render_settings().
    class Render_snapshot_slot
    {
    public:
        // The frame the slot was last filled for.
        uint64_t                                         frame_index        {std::numeric_limits<uint64_t>::max()};
        Scene_render_settings                            render_settings    {};
        // Owned through a pointer: Light_set is not movable (its dirty flag
        // is atomic), and the slot vector is sized once.
        std::unique_ptr<erhe::scene_renderer::Light_set> light_set          {};
        // m_light_invalidation_serial at the slot's last resolve.
        uint64_t                                         light_set_serial   {0};
    };
    // Light hook (any thread): the scene's lights changed, so every frame's
    // light set re-resolves its layout at its next resolve.
    void invalidate_light_sets();
    // The slot of frame_index (sizes the slots at the first call).
    [[nodiscard]] auto get_render_snapshot_slot(uint64_t frame_index, std::size_t frames_in_flight) -> Render_snapshot_slot&;
    // Fills out from the live scene and the effective settings (the
    // per-scene overrides of editor_settings).
    void capture_render_settings(int64_t wind_time_ns, Scene_render_settings& out) const;
    // M2: carries the gust and leaf patterns by the wind from the last frame's wind time to wind_time_ns.
    void advance_wind(int64_t wind_time_ns);
    // Resolves slot's light set from the light layer under
    // light_count_limits, re-resolving the layout when the lights were
    // invalidated since the slot's last resolve.
    // light_array_capacity: Light_interface::max_light_count (Light_set::resolve()).
    void resolve_light_set(Render_snapshot_slot& slot, const erhe::scene_renderer::Light_count_limits& light_count_limits, std::size_t light_array_capacity);

    // One slot per frame in flight, indexed by frame index modulo their
    // count; sized at the first snapshot (main thread only).
    std::vector<Render_snapshot_slot>                      m_render_snapshot_slots;
    // Bumped by invalidate_light_sets() from any thread; read by
    // resolve_light_set() on the main thread.
    ERHE_PROFILE_MUTEX(std::mutex,                         m_light_invalidation_mutex);
    uint64_t                                               m_light_invalidation_serial{1};
    // One joint pose capture per frame in flight (sized by the first
    // snapshot_render_settings()).
    class Joint_poses_slot
    {
    public:
        erhe::scene_renderer::Joint_poses poses;
        // The frame the slot was last captured for.
        uint64_t                          frame_index{0};
        bool                              captured   {false};
    };
    std::vector<Joint_poses_slot>                          m_render_joint_poses_slots;

    static constexpr std::size_t s_max_trigger_event_log_entries = 100;
    std::deque<std::string>                         m_trigger_event_log;
    uint64_t                                        m_trigger_event_counter{0};

    std::shared_ptr<erhe::scene::Scene>             m_scene;
    Scene_layers                                    m_layers;
    Scene_settings                                  m_scene_settings;
    // The wind of the scene's Wind_config without its time (update_wind()).
    erhe::scene_renderer::Wind_parameters           m_wind_parameters{};
    // The gust and leaf patterns' advection (advance_wind()), main thread; the wind time it last advanced to.
    erhe::scene_renderer::Wind_advection            m_wind_advection{};
    std::optional<int64_t>                          m_wind_advection_time_ns{};
    Variant_table                                   m_variant_table;

    std::shared_ptr<Item_tree_window>               m_node_tree_window;
    // Wrap with Path (U45): the context menu's nodes and refusal, read once when the menu opens.
    std::vector<std::weak_ptr<erhe::scene::Node>>   m_wrap_menu_nodes;
    std::vector<std::shared_ptr<erhe::scene::Node>> m_wrap_menu_scratch;
    std::string                                     m_wrap_menu_refusal;

    // Last: destroyed first, joining a running key check before the members it reads go.
    std::unique_ptr<Prepared_keys>                  m_prepared_keys;
};

// Cameras offered for user camera selection (the "Scene and Camera" dialog
// combos, default camera picks for new viewport views, persisted-selection
// restore): the scene's own cameras, including cameras brought in by a glTF
// import (they sit under the Item_flags::import_root wrapper as ordinary
// scene content). Cameras inside a prefab instance are skipped, so a scene
// full of instanced assets does not offer every instance's cameras. When the
// scene has no other camera at all, all cameras are offered instead so such
// scenes remain viewable.
[[nodiscard]] auto get_selectable_cameras(const erhe::scene::Scene& scene) -> std::vector<std::shared_ptr<erhe::scene::Camera>>;

// Resolves the Scene_root hosting the given item: a content-library item's
// Item_host is its owning scene (scene items resolve through their scene the
// same way). Returns null when the item is not hosted by a scene - not in
// any library, or a shared prefab template resource (reference entries are
// deliberately non-hosted).
[[nodiscard]] auto get_hosting_scene_root(const erhe::Item_base* item) -> std::shared_ptr<Scene_root>;

// Scene_root::has_physics_world() of the scene `item_host` is; false for an item in no scene.
[[nodiscard]] auto has_physics_world(const erhe::Item_host* item_host) -> bool;

// A navigation seed point: the node's origin in the scene root's space.
[[nodiscard]] auto get_navigation_seed_point(const Scene_root& scene_root, const erhe::scene::Node& node) -> glm::vec3;
// The seed points of the scene's seed nodes, in their list order; clears out_points first.
void get_navigation_seed_points(const Scene_root& scene_root, std::vector<glm::vec3>& out_points);
// Tells the hosting scene of `item` (a node) that its navigation_seed bit may have changed.
void notify_navigation_seed_changed(const std::shared_ptr<erhe::Item_base>& item);

// Empty unless the scene plays; then the one message that refuses a file write `action` of it
// (doc/editor/character_controller.md "Play").
[[nodiscard]] auto get_scene_play_refusal(const Scene_root& scene_root, std::string_view action) -> std::string;
// Empty when the scene may be saved and exported; for a prepared run the
// message that refuses `action` (R11.2).
[[nodiscard]] auto get_prepared_run_refusal(const Scene_root& scene_root, std::string_view action) -> std::string;
// Empty when the scene has export settings; else the message that refuses `action` (R7.3).
[[nodiscard]] auto get_export_settings_refusal(const Scene_root& scene_root, std::string_view action) -> std::string;
// Empty when the scene may be exported; else the message that refuses `action`:
// a prepared run, a USD-backed scene (R1.7), no source file (R2.7), no export settings (R7.3).
[[nodiscard]] auto get_export_refusal(const Scene_root& scene_root, std::string_view action) -> std::string;

}
