#pragma once

#include "texture_graph/material_maker_import.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace erhe        { class Item_base; }
namespace erhe::scene { class Curve; }
namespace erhe::scene { class Mesh; }
namespace erhe::scene { class Xformable; using Node = Xformable; }
namespace erhe::scene { class Skin; }

struct Graphics_preset_entry;

namespace editor {

class Geometry_graph_window;
class Graph_mesh;
class Group_node;
class Kit_shape_definition;
class Kit_shape_renames;
class Prepared_open;
class Scene_root;
class Scene_view;

class Selection_change
{
public:
    std::vector<std::shared_ptr<erhe::Item_base>> no_longer_selected{};
    std::vector<std::shared_ptr<erhe::Item_base>> newly_selected    {};
};

struct Hover_scene_view_message
{
    // The scene view now under the pointer (nullptr when the pointer left all
    // viewports).
    Scene_view* scene_view{nullptr};

    // When non-null, this specific Scene_view is being destroyed (its viewport
    // was closed). Handlers that keep a persistent "last hovered" Scene_view*
    // must drop that cache if it matches, because a plain scene_view == nullptr
    // (pointer merely left all viewports) deliberately does NOT clear the
    // last-hover cache -- that cache is what lets File > Save Scene still find
    // the target scene while the pointer is over the menu. Without this, the
    // cache dangles and dereferencing it (get_target_scene_root / get_scene_root)
    // is a use-after-free (#256).
    Scene_view* destroyed_scene_view{nullptr};
};

struct Hover_mesh_message
{
};

struct Hover_tree_node_message
{
    std::shared_ptr<erhe::Item_base> item{};
};

struct Hover_scene_item_tree_message
{
    std::shared_ptr<Scene_root> scene_root{};
};

struct Selection_message
{
    Selection_change selection_change{};
};

class Active_scene_changed_message
{
public:
    enum class Cause { activation, hover_fallback };
    std::shared_ptr<Scene_root> scene_root{};
    Cause cause{Cause::activation};
};

// Published when the active item changes (doc/editor/active_item.md D4). The
// active item is the one item of the selection that is the reference item
// for commands; it can be outside the selection, and either pointer is
// empty when there was / is none.
class Active_item_changed_message
{
public:
    std::weak_ptr<erhe::Item_base> old_item{};
    std::weak_ptr<erhe::Item_base> new_item{};
};

// What made the preset in effect change.
enum class Graphics_preset_change : int {
    startup_selection, // select_active_graphics_preset() at init
    edit               // apply_preset(): a Settings window or MCP edit or selection
};

// Whether the change touched a preset field that enters erhe::scene_renderer::Color_pass_environment.
enum class Graphics_preset_environment_change : int {
    unchanged,
    changed
};

struct Graphics_settings_message
{
    Graphics_preset_entry*             graphics_preset{nullptr};
    Graphics_preset_change             change{Graphics_preset_change::edit};
    Graphics_preset_environment_change environment{Graphics_preset_environment_change::changed};
};

enum class Node_touch_source : int {
    operation_stack,
    navigation_gizmo
};

struct Node_touched_message
{
    Node_touch_source  source{Node_touch_source::operation_stack};
    erhe::scene::Node* node  {nullptr};
};

// Announced whenever an editor operation replaces a mesh's primitives via
// Mesh::set_primitives() (a geometry swap). Subscribers that cache anything
// keyed on a mesh's Geometry (currently Mesh_component_selection) reconcile on
// receipt. Sent by the operations that perform the swap (erhe::scene has no
// message bus), mirroring how Node_touched_message is sent by operations, and
// by the geometry graph when it gives a node its output.
struct Mesh_geometry_changed_message
{
    std::shared_ptr<erhe::scene::Mesh> mesh{};
};

// A Mesh_material_assign_operation (execute or undo) gave the mesh's primitives other materials. Sent by the operation,
// as Mesh_geometry_changed_message is; a kit piece's supplied material changes with it (K9.2).
class Mesh_materials_changed_message
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh{};
};

// Stored corner frames of a Geometry changed in place: a step of a live edit, which swaps no primitive.
class Corner_frames_edited_message
{
};

// What changed the Brush tool's kit values without the Level Kit window's rows (doc/editor/level_tools.md).
enum class Kit_values_change : unsigned int {
    next_seed = 0, // the tool took the next seed after a placed piece ("New Seed Per Piece")
    kit_item       // a kit slot was activated: the shape, the values and the slot materials are the slot's ("Kit slots")
};

// Brush_tool::get_kit_values() and get_kit_slot_materials() hold the changed state.
class Kit_values_changed_message
{
public:
    Kit_values_change change{Kit_values_change::next_seed};
};

// A kit shape is made anew from its file (doc/plans/level_kit_graph_shapes.md D6): each holder of old_shape takes
// new_shape, and with it values of its parameters. They are the same object when the mesh alone may differ. A null
// new_shape: the shape was deleted.
class Kit_shape_changed_message
{
public:
    const Kit_shape_definition* old_shape{nullptr};
    const Kit_shape_definition* new_shape{nullptr};
    const Kit_shape_renames*    renames  {nullptr}; // from old_shape to new_shape; null: none
};

// Why the graph or the file of a kit shape is not in use is another text now (Kit_shape_edits::get_file_problems()).
class Kit_shape_problems_changed_message
{
};

// A Kit_layout value of a node was written by an operation (execute, undo, redo; App_context::on_item_property_changed()).
class Kit_layout_changed_message
{
public:
    uint64_t node_id{0}; // the node's id, not a reference: the message is queued
};

// A Kit_piece connector switch of a node was written (App_context::on_item_property_changed()): the Connect rows read
// the piece's enabled connectors again.
class Kit_piece_connectors_changed_message
{
};

// A terrain's region set changed: a Terrain_region_operation execute, undo or redo (doc/editor/terrain.md "Properties").
class Terrain_regions_changed_message
{
public:
    std::size_t terrain_id{0};
};

// A curve's path or world transform changed (doc/editor/curves.md "Change notification"): sent once per
// curve per frame in which it changed, by App_scenes::flush_curve_changes().
class Curve_changed_message
{
public:
    std::shared_ptr<Scene_root>         scene_root{};
    std::shared_ptr<erhe::scene::Curve> curve{};
    uint64_t                            revision{0};  // Curve::get_revision() when sent
    bool                                shape{false}; // the path changed, not only the transform
};

// A COMMITTED change of a scene's light transport: a content-layer mesh or
// a light entered or left the scene (Scene_root::register_mesh() and
// friends), a Node_transform_operation moved content or a light (execute,
// undo, redo; also the end of its transform animation), or a property
// operation edited a light or a material (App_context::
// on_item_property_changed()). Only these commit sites send it; a live,
// uncommitted change - a gizmo or transform tool drag, a slider being
// dragged, a frame of a transform animation - arrives as
// Node_touched_message or a property change callback and never as this
// message, so the indirect diffuse producers (Ddgi_renderer,
// Radiance_cascades_renderer), which reset their temporal history on this
// message only, keep blending through a drag and reset once at its commit
// (doc/editor/ddgi.md "History reset"). Queued, because the Scene_host
// hooks may run on any thread; delivered on the main thread by
// App_message_bus::update().
class Scene_lighting_changed_message
{
public:
    const Scene_root* scene_root{nullptr};
};

// The state of a scene's potentially visible set database changed
// (doc/plans/pvs.md D4): Scene_root::set_pvs_database() installed or
// cleared one, or Scene_root::mark_pvs_stale() turned a ready database
// stale. Subscribers read the state from the scene root
// (Scene_root::get_pvs_state()). Queued, because the stale mark may come
// from any thread; delivered on the main thread by App_message_bus::update().
class Pvs_state_changed_message
{
public:
    const Scene_root* scene_root{nullptr};
};

// A geometry-graph binding, designation or node set changed (doc/editor/geometry_graph_mesh.md).
class Graph_mesh_binding_changed_message
{
};

// The tree a Graph_mesh publishes under the name of an sdf_function_output node became another
// object or none (doc/editor/geometry_nodes.md "SDF"); read it with Graph_mesh::get_sdf_function_output().
class Graph_mesh_sdf_function_message
{
public:
    std::weak_ptr<Graph_mesh> graph_mesh;
    std::string               name;
};

// A lit program, caster form or pipeline variant a raymarched SDF draw requested failed to build
// (doc/editor/geometry_nodes.md "Viewport preview"). Queued: the build runs on a worker.
class Sdf_raymarch_draw_failed_message
{
public:
    std::uint64_t source_hash{0};
};

// Published when a scene_root is first created and registered -- by the
// scene.create startup command, or by loading a scene file. Global editor tools
// that must live inside a scene (Hud, Hotbar, the OpenXR Headset_view) build
// their scene content the first time this fires, since no scene exists at init.
struct Scene_created_message
{
    std::shared_ptr<Scene_root> scene_root{};
};

// Sent on the main thread when a scene's content became ready (a scene opened or loaded, a glTF imported into it),
// before its first draw; the editor runs the need walk over it (doc/editor/prewarm.md "Scene walk").
class Scene_content_ready_message
{
public:
    std::shared_ptr<Scene_root> scene_root{};
};

// Queued on the render thread when a scene whose content library Library_prewarm has not collected yet made its
// draw-list pipelines; the main thread collects the library then (doc/editor/prewarm.md "Library walk").
class Library_prewarm_collect_message
{
};

struct Load_scene_file_message
{
    std::filesystem::path          path{};
    std::shared_ptr<Prepared_open> prepared_open{}; // a .erhe_prepared open already checked (MCP load_scene)
};

// Sent by Asset_manager::tick() when it reaps a failed load task: the
// outcome outlives the task's handle (doc/editor/async_asset_loading.md "Failed loads").
class Asset_load_failed_message
{
public:
    std::filesystem::path path{};
    std::string           error{};
};

// Published after a scene bundle (#241) has been written to disk, by both the
// File > Save Scene path (Operations::save_scene_to_bundle) and the MCP
// save_scene tool. The Asset_browser subscribes and rescans so the freshly
// saved bundle appears without a manual Scan (#256). The path is the saved
// bundle directory.
struct Scene_saved_message
{
    std::filesystem::path path{};
};

// Queued by the scene.create_new_scene command; handled by Scene_commands.
// Queue-only so the scene (and its ImGui windows) is created by the message
// bus pump, outside ImGui window iteration -- the command fires from a menu,
// which runs inside Imgui_windows::begin_frame() where registering new
// windows is forbidden.
struct Create_scene_message
{
};

// Queued by the scene.add_default_scene command; handled by Editor, which runs
// config/editor/commands_default_scene.json on the active scene.
struct Add_default_scene_message
{
};

// Queued by the Scene row's "Close" context menu entry; handled by Editor.
// Queue-only so the teardown (which destroys the scene's viewport and browser
// ImGui windows) runs from the message bus pump, outside ImGui iteration.
struct Close_scene_message
{
    std::shared_ptr<Scene_root> scene_root{};
};

// A scene started or ended its physics play (doc/editor/physics.md "Play"), or left the editor while it played.
// Sent synchronously by play_scene() / stop_scene(); the scene's Scene_play holds the state.
class Scene_play_message
{
public:
    std::shared_ptr<Scene_root> scene_root{};
};

// The scene's animated and physics-bound nodes may have changed (Scene_exclusivity): queued once until it is delivered,
// so every change of a frame costs one scan.
class Scene_exclusivity_message
{
public:
    std::weak_ptr<Scene_root> scene_root{};
};

// Homes the global tools (Hud, Hotbar, OpenXR Headset_view) in scene_root:
// the headset then shows that scene (MCP set_headset_scene, the headset's
// scene combo). Handled by Editor::home_tools(). Queue-only because the move
// destroys and creates the tools' rendertarget ImGui hosts, which must not
// happen inside ImGui window iteration.
class Home_tools_message
{
public:
    std::shared_ptr<Scene_root> scene_root{};
};

// Queued when scene_root left the editor's scene list without a close (undo
// of a scene open). Handled by Editor: tools homed in it move to the most
// recently opened remaining scene. Queue-only, as Home_tools_message.
class Release_tools_message
{
public:
    std::shared_ptr<Scene_root> scene_root{};
};

struct Tool_select_message
{
};

// Published by Scene_root::register_skin / unregister_skin (a skinned mesh
// entered or left the scene). Queue-only on purpose: registration fires from
// inside node-attach traversal (e.g. while a glTF load walks the hierarchy),
// where a sync subscriber that attaches its own nodes - Bone_visualization
// creating bone proxies under the joints - would mutate child lists mid-walk.
// The shared_ptrs keep both alive until the pump, so a scene closed in between
// cannot dangle. scene_root is null when the skin (un)registers from inside
// ~Scene_root (scene close teardown, where no owning shared_ptr exists);
// handlers must skip work that needs the scene in that case.
struct Skin_registered_message
{
    std::shared_ptr<Scene_root>        scene_root{};
    std::shared_ptr<erhe::scene::Skin> skin      {};
    bool                               registered{true};
};

// Queued by Rig_system (the per-scene node system of the bone values,
// rig/rig_system.hpp) when a node's bone display may have changed: the node
// entered or left its scene while carrying Item_flags::bone, its bone flag
// changed, or its Rig.tail or a Rig.display_* value changed. Queued rather than sent because node
// systems are called in the middle of node attach traversals (and a proxy
// node must not be attached there). Weak references: the node may be gone by
// delivery. `parent` is the node's parent at the change - the parent's
// default tail follows its first bone child (rig/bone_tail.hpp).
class Bone_changed_message
{
public:
    std::weak_ptr<erhe::Item_base> node  {};
    std::weak_ptr<erhe::Item_base> parent{};
};

// Queued by Scene_root::on_mesh_flags_changed() when a mesh's foliage animation flag changed, by any writer;
// Level_kits gives the piece its wind response or takes it away (doc/editor/level_tools.md "Foliage animation").
class Foliage_animation_changed_message
{
public:
    std::weak_ptr<erhe::Item_base> mesh{};
};

// Queued by Lightmap_partitioner::release_dynamic_source() at the first release since the last relayout; its handler
// packs the remaining pieces once for every source released in the same pump (doc/editor/lightmap_baking.md).
class Lightmap_partition_released_message
{
};

// Published by Mesh_component_selection::set_mode() when the mode actually
// changes. Carries no payload (the enum lives in mesh_component_selection.hpp,
// which includes this header); the mode is already updated when this fires, so
// subscribers read it back via App_context::mesh_component_selection.
struct Mesh_component_mode_changed_message
{
};

// Queued by Mesh_component_selection when the selected components change (any
// Component_set write, clear_all, prune): at most one per message bus update.
// Carries no payload; subscribers read the selection back via
// App_context::mesh_component_selection.
struct Mesh_component_selection_changed_message
{
};

struct Render_scene_view_message
{
    Scene_view* scene_view{nullptr};
};

struct Animation_update_message
{
};

// The tracks, the clips or a property of the sequence a scene names changed, by an edit, an undo or a redo.
class Animation_sequence_edited_message
{
};

// Payload of Items_removed_message. Shared, because Message_bus::send_message
// takes the message by value and undoing a large import announces thousands of
// items at once.
struct Removed_items
{
    std::unordered_set<const erhe::Item_base*>    lookup; // membership test
    std::vector<std::shared_ptr<erhe::Item_base>> owners; // keeps them alive for the dispatch
};

// Published once per frame for content taken out of the editor without a scene
// closing: undoing a glTF import removes every imported asset from the content
// library and every imported node from the scene. Same contract as close_scene
// (doc/editor/coding_rules.md "Scene-hosted references in editor parts") - a part that caches a
// reference to editor content must drop it when this message names that item,
// or the item survives as an undeclared user in the exclusivity check of
// Asset_manager::unload_record. Handlers do a lookup against the set ONLY: no
// manager lookups and no linear scans, because the batch can be large.
struct Items_removed_message
{
    std::shared_ptr<const Removed_items> removed;
};

enum class Texture_group_file_action : unsigned int
{
    open    = 0,
    save_as = 1
};

// A file chosen in the texture graph window's native dialog (the dialog's callback may run on another thread).
class Texture_group_file_chosen_message
{
public:
    std::filesystem::path     path{};
    Texture_group_file_action action{Texture_group_file_action::open};
};

// The file "Save As..." of an entered geometry group was answered with (the dialog's callback may run on another thread).
class Geometry_group_file_chosen_message
{
public:
    const Geometry_graph_window* window{nullptr}; // the one that asked; compared, never read
    std::weak_ptr<Group_node>    group{};
    std::filesystem::path        path{};
};

// Whether the import creates a Material that the graph's material_output node drives
// (doc/plans/material_maker_asset_browser.md D5).
enum class Material_maker_import_material : unsigned int {
    none = 0,
    create
};

// A .ptex to import: from the native dialog (its callback may run on another thread), the Asset Browser's context
// menu or a drop. The handler imports it in the message bus pump.
class Material_maker_import_message
{
public:
    std::filesystem::path              path{};
    std::shared_ptr<Scene_root>        scene_root{};      // null: the active scene
    Material_maker_import_material     material{Material_maker_import_material::none};
    Material_maker_group_mode          groups{Material_maker_group_mode::keep};
    std::shared_ptr<erhe::scene::Mesh> assign_mesh{};     // null: no assignment
    std::optional<std::size_t>         assign_primitive{}; // empty: all primitives
};

}
