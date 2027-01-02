#pragma once

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_commands/command.hpp"
#include "app_message.hpp"
#include "assets/asset_fetch.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include "scene/scene_builder.hpp"
#include "operations/mesh_operation.hpp"
#include "operations/normal_commands.hpp"
#include "operations/normal_weld.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/bridge_loops.hpp"
#include "erhe_geometry/operation/flip_facets.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/operation/lattice_deform.hpp"
#include "erhe_geometry/operation/merge_vertices.hpp"
#include "erhe_geometry/operation/project_texcoords.hpp"
#include "erhe_geometry/operation/smooth_vertices.hpp"
#include "erhe_geometry/operation/split_components.hpp"
#include "erhe_geometry/operation/subdivide_edges.hpp"
#include "windows/property_editor.hpp"

#include <imgui/imgui.h>

namespace erhe::imgui { class Imgui_windows; }
namespace erhe::commands { class Command; }

struct Scene_config;
struct Operation_params; // codegen struct (config/generated/operation_params.hpp)

namespace editor {

enum class Prepare_target : unsigned int; // parsers/gltf.hpp

struct Tool_slot
{
    // OpenXR trigger (both left and right hand):
    // - click and drag are using the same slot for now

    //                                                                     FlyCam | Select | Tr. | Ro. | Brush | Paint | Phys | HotBar  .
    static constexpr std::size_t slot_mouse_move                   =  0; //        |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_mouse_left_click             =  1; //        |   EH   |     |     |       |       |      |         .
    static constexpr std::size_t slot_mouse_left_drag              =  2; //    X   |        | EH  | EH  |       |       |      |         .
    static constexpr std::size_t slot_mouse_middle_click           =  3; //        |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_mouse_middle_drag            =  4; //        |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_mouse_right_click            =  5; //        |        |     |     |  H    |       |      |         .
    static constexpr std::size_t slot_mouse_right_drag             =  6; //        |        |     |     |       |  AH   |  AH  |         .
    static constexpr std::size_t slot_openxr_trigger_left          =  7; //    -   |    -   |  -  |     |  -    |  -    |  -   |    -    .
    static constexpr std::size_t slot_openxr_trigger_right         =  8; //    -   |   EHC  | EHD | EHD |  EC   |  ACD  |  AD  |    X    .
    static constexpr std::size_t slot_openxr_trackpad_touch        =  9; //    -   |        | ESD | ESD |       |       |      |         .
    static constexpr std::size_t slot_openxr_trackpad_click        = 10; //    -   |        |     |     |       |       |      |    X    .
    static constexpr std::size_t slot_openxr_trackpad_click_center = 11; //    -   |        |     |     |       |       |      |    X    .
    static constexpr std::size_t slot_openxr_trackpad_click_left   = 12; //    -   |        |     |     |       |       |      |    X    .
    static constexpr std::size_t slot_openxr_trackpad_click_right  = 13; //    -   |        |     |     |       |       |      |    X    .
    static constexpr std::size_t slot_openxr_trackpad_click_up     = 14; //    -   |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_openxr_trackpad_click_down   = 15; //    -   |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_openxr_menu_click            = 16; //    -   |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_space_mouse                  = 17; //    X   |        | ES  | ES  |       |       |      |         .
    static constexpr std::size_t slot_space_mouse_left             = 18; //        |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_space_mouse_right            = 19; //        |        |     |     |       |       |      |         .
    static constexpr std::size_t slot_count                        = 20; //        |        |     |     |       |       |      |         .

    static constexpr const char* c_strings[] =
    {
        "Mouse Move",
        "Mouse Left Click",
        "Mouse Left Drag",
        "Mouse Middle Click",
        "Mouse Middle Drag",
        "Mouse Right Click",
        "Mouse Right Drag",
        "OpenXR Trigger Left",
        "OpenXR Trigger Right",
        "OpenXR Trackpad Touch",
        "OpenXR Trackpad Click",
        "OpenXR Menu Click",
        "Space Mouse Mode",
        "Space Mouse Left Button",
        "Space Mouse Right Button",
    };
};

class App_context;
class App_message_bus;
class Scene_root;
class Separate_selection_operation;

// Obstacles the Add Joint initial-orientation search treats as blocking when
// looking for a non-intersecting placement.
enum class After_save : unsigned int {
    keep_open = 0,
    close,
    exit // the next scene of continue_exit()
};

enum class Add_joint_avoidance : unsigned int {
    joint_pair  = 0, // only the other body being joined
    whole_world = 1  // every other body in the physics world
};

// What the active item means to an operation (doc/editor/active_item.md D6).
// operands_only: the operation has operands and no target, so the active item
// only orders them - an unselected active item stays out. active_is_target:
// the operation has one target (the merge survivor, the CSG target), which is
// the active mesh, added to the items when it is not selected.
enum class Operation_reference
{
    operands_only,
    active_is_target
};

// A mesh component command sharing a key with a graph editor action (Delete, Ctrl+X): the key reaches it only
// while the edit focus is the scene, the menu always (doc/editor/selection.md "Edit focus").
class Scene_focus_key_command : public erhe::commands::Lambda_command
{
public:
    enum class Action { delete_selection, dissolve_selection };
    Scene_focus_key_command(
        erhe::commands::Commands& commands,
        App_context&              context,
        std::string_view          name,
        Action                    action,
        std::function<bool()>     callback
    );
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    App_context& m_context;
    Action       m_action;
};

class Operations : public erhe::imgui::Imgui_window
{
public:
    Operations(
        const Scene_config&          scene_config,
        erhe::commands::Commands&    commands,
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 context,
        App_message_bus&             app_message_bus
    );

    // Implements Window
    void imgui() override;

    // Invoke an operation that was captured into an inventory slot: dispatches to
    // the matching parameterized operation method using the frozen params snapshot,
    // operating on the current selection. No-op when command is not a recognised
    // draggable operation. Called by Inventory_window when a command slot is clicked.
    void run_operation(erhe::commands::Command* command, const Operation_params& params);

    void merge();

    // Operations "Attach" (doc/editor/active_item.md D6, Blender Ctrl-P): parent
    // every node of the command target selection other than the active node
    // under the active node, as one undoable Compound_operation. Nodes that are
    // ancestors of the active node are skipped (a parent cannot be reparented
    // under its own descendant) and reported once per invocation.
    void attach_selection_to_active();
    auto align_selection(bool apply_scale) -> bool;
    // Compound: align the two selected components, then create a physics joint
    // between the two nodes' rigid bodies (ball for vertex, hinge about the edge
    // for edge, hinge about the common normal for face). Aborts with a warning if
    // either node lacks a rigid body.
    auto add_joint() -> bool;
    auto add_joint(Add_joint_avoidance avoidance) -> bool;
    // Flips the selected rigid-body party of a hinge joint 180 degrees about an axis
    // perpendicular to the hinge (through the joint pivot), as if the hinge edge's
    // endpoints were swapped. Only the selected body moves; the other party is left
    // untouched. The same collision-avoidance roll search as Add Joint is applied and
    // the operation is rejected (not created) when no non-intersecting orientation is
    // found. The selected body's joint frame is re-pinned and the constraint rebuilt
    // so the hinge stays valid in the flipped pose.
    auto flip_joint() -> bool;
    auto flip_joint(Add_joint_avoidance avoidance) -> bool;
    void triangulate();
    void normalize();
    void bake_transform();
    void center_transform();
    // Sets the selected nodes' local transforms to the identity (channel locks kept).
    void reset_transform();
    void reverse();
    void repair();
    void weld();

    // Remesh
    void remesh();
    void remesh(unsigned int target_point_count, bool regenerate_attributes);
    void anisotropic_remesh();
    void anisotropic_remesh(unsigned int target_point_count, float anisotropy, bool regenerate_attributes);
    void decimate();
    void decimate(float ratio); // the share of the triangles to keep, as the ratio of the decimate node
    void smooth();
    void smooth(unsigned int iterations, float strength, bool regenerate_attributes);

    // Texturing
    void make_atlas();
    void make_atlas(std::size_t usage_index, float hard_angles_threshold, int parameterizer, int packer);

    // CSG
    void difference();
    void intersection();
    void union_();

    // Free-form deformation (no UI button; driven via MCP lattice_deform)
    void lattice_deform(erhe::geometry::operation::Lattice_deform_parameters&& parameters, bool auto_fit_cage);

    // Parametric UV projection (no UI button; driven via MCP project_texcoords)
    void project_texcoords(erhe::geometry::operation::Project_texcoords_parameters parameters);

    // Subdivision
    void catmull_clark();
    void catmull_clark(bool generate_facet_texcoords);
    void sqrt3();
    void sqrt3(bool generate_facet_texcoords);

    // Conway operations
    void dual();
    void join();
    void kis();
    void kis(float height);
    void meta();
    void ortho();
    void ambo();
    void truncate();
    void truncate(float ratio);
    void gyro();
    void gyro(float ratio);
    void chamfer3();
    void chamfer3(float bevel_ratio);
    void merge_faces();

    // Delete and dissolve on the mesh-component selection (doc/plans/mesh_modeling.md
    // section 4.3). Each needs a live selection in the component mode its context /
    // kind reads (vertices: vertex mode, edges / only_edges_and_faces: edge mode,
    // faces / only_faces: face mode); returns false, queueing nothing, otherwise.
    auto delete_components(erhe::geometry::Delete_context delete_context) -> bool;
    auto dissolve_faces   (erhe::geometry::operation::Dissolve_faces_options    options) -> bool;
    auto dissolve_edges   (erhe::geometry::operation::Dissolve_edges_options    options) -> bool;
    auto dissolve_vertices(erhe::geometry::operation::Dissolve_vertices_options options) -> bool;
    // The mode-dispatching forms behind the Delete key and Ctrl+X: the context /
    // kind follows the current component mode; dissolve uses the window's options.
    auto delete_selected_components  () -> bool;
    auto dissolve_selected_components() -> bool;
    // Limited dissolve on the component selection when one is active, else on
    // the whole of every mesh of the object selection. Returns false when there
    // is nothing to act on.
    auto dissolve_limited(erhe::geometry::operation::Dissolve_limited_options options) -> bool;
    // The context a delete takes in the current component mode (vertex mode:
    // vertices, edge mode: edges, face mode: faces); std::nullopt outside the
    // mesh component modes.
    [[nodiscard]] auto get_mode_delete_context() const -> std::optional<erhe::geometry::Delete_context>;

    // Merge on the mesh-component selection (doc/plans/mesh_modeling.md section
    // 4.4). Needs a live selection in a vertex, edge or face mode (the library
    // merges the vertices of that set); returns false, queueing nothing,
    // otherwise. The Merge_type form uses the window's UVs option; at_position
    // (Geometry.Merge.AtCursor) takes the component tool's last hovered content
    // point and returns false when there is none. The options form takes
    // world_position for at_position, or options.position in mesh-local space
    // when world_position is empty.
    auto merge_vertices(erhe::geometry::operation::Merge_type type) -> bool;
    auto merge_vertices(erhe::geometry::operation::Merge_vertices_options options, std::optional<glm::vec3> world_position) -> bool;
    // Merge by distance on the component selection when one is active, else on
    // the whole of every mesh of the object selection. The no-argument form uses
    // the window's options. Returns false when there is nothing to act on.
    auto merge_by_distance() -> bool;
    auto merge_by_distance(erhe::geometry::operation::Merge_by_distance_options options) -> bool;
    // Subdivide edges (doc/plans/mesh_modeling.md section 4.5) on the
    // mesh-component selection: needs a live selection in a vertex, edge or
    // face mode (the library derives the edges from that set); returns false,
    // queueing nothing, otherwise. The no-argument form uses the window's
    // cuts / smoothness / only-quads options.
    auto subdivide_edges() -> bool;
    auto subdivide_edges(erhe::geometry::operation::Subdivide_edges_options options) -> bool;
    // Inset (doc/editor/mesh_modeling.md) with the window's options: the
    // numeric form of Mesh_component_selection_tool::inset() on the live face
    // selection. False when refused (logged).
    auto inset_faces() -> bool;
    // Bevel (doc/editor/mesh_modeling.md) with the window's amount, offset
    // type, loop slide, segments and profile: the numeric form of
    // Mesh_component_selection_tool::bevel() on the live edge (vertex)
    // selection. False when refused (logged).
    auto bevel_edges() -> bool;
    // Split (Y), rip (V) and separate (P) of doc/plans/mesh_modeling.md catalog
    // M9 on the mesh-component selection; each returns false (separate: an
    // empty pointer), queueing nothing, without a live selection in a mode it
    // reads. Split reads vertex, edge and face mode (Split_components_operation);
    // rip vertex and edge mode, the no-argument form ripping toward the
    // component tool's last hovered content point (Rip_options::direction
    // zero when there is none), the options form taking world_position or,
    // without it, options.direction in mesh-local space; separate reads
    // vertex, edge and face mode and returns the queued operation (its
    // get_separated_meshes() names the new meshes).
    auto split_components() -> bool;
    auto rip_vertices() -> bool;
    auto rip_vertices(erhe::geometry::operation::Rip_options options, std::optional<glm::vec3> world_position) -> bool;
    auto separate_selection() -> std::shared_ptr<Separate_selection_operation>;
    // Fill (F, catalog M15, Fill_operation) on a vertex, edge or face mode
    // selection and connect vertex path (J, catalog M16,
    // Connect_vertices_operation) on a vertex or edge mode selection. Each
    // returns false, queueing nothing, without a live selection in a mode it
    // reads or while a modal component edit (slide, loop cut, inset, bevel,
    // knife) runs, so their keys fall through.
    auto fill_selection() -> bool;
    auto connect_vertex_path() -> bool;
    // Bridge edge loops (catalog M14, Bridge_loops_operation) on a vertex,
    // edge or face mode selection, with the window's options (the MCP tool
    // passes its own). Returns false, queueing nothing, without a live
    // selection or while a modal component edit runs.
    auto bridge_loops() -> bool;
    auto bridge_loops(erhe::geometry::operation::Bridge_loops_options options) -> bool;
    // Flip (Flip_facets_operation, catalog M10) on the facets of a vertex,
    // edge or face mode selection. Returns false, queueing nothing, without
    // a live selection or while a modal component edit runs.
    auto flip_normals() -> bool;
    // Recalculate normals (Recalculate_normals_operation, catalog M10): in a
    // mesh component mode on the facets of the live selection (declining as
    // flip_normals() does), in object mode on every facet of the selected
    // meshes (declining without a selected mesh).
    auto recalculate_normals(erhe::geometry::operation::Normal_side side) -> bool;
    // Smooth vertices (catalog M10) on the vertices of a vertex, edge or face
    // mode selection: computes the positions on the calling thread and
    // queues one Move_mesh_vertices_operation "Smooth Vertices" per affected
    // primitive (one Compound_operation for several), so the Geometry and
    // the selection survive. The no-argument form uses the window's factor
    // and repeat. Declines as flip_normals() does.
    auto smooth_vertices() -> bool;
    auto smooth_vertices(erhe::geometry::operation::Smooth_vertices_options options) -> bool;

    // Welds or unwelds the normals of the component selection's corners (doc/editor/operations.md "Weld and unweld").
    auto weld_normals(erhe::geometry::Weld_action action) -> Normal_weld_result;

    // Runs a normal command on the component selection and queues its undo entry.
    auto run_normal_command(Normal_command command, const Normal_command_options& options) -> Normal_command_result;
    auto run_normal_command(Normal_command command) -> Normal_command_result; // with the window's options
    auto try_normal_command(Normal_command command) -> bool;                  // true when it queued or copied

    // Runs `operation`, a call of an operation above, and returns why resolve_operation_items() refused it; empty when it did not.
    auto run_reporting_refusal(const std::function<void()>& operation) -> std::string;

    // Blender Select More / Select Less for the active mesh-component selection.
    // Not geometry edits and not undoable - they only change the selection set
    // (see Mesh_component_selection::grow / shrink).
    void grow_component_selection();
    void shrink_component_selection();

    void generate_tangents();
    void generate_frame_field_tangents();
    void generate_frame_field_tangents(float sharp_angle_deg);
    void make_geometry();
    void make_raytrace();

    void export_gltf();
    void export_callback(const char* const* filelist, int filter);
    void export_gltf_to (const std::filesystem::path& path);

    // File > Save glTF (erhe): a scene opened/loaded from a glTF file saves
    // back to its own source file (when that file is a loaded prefab, every
    // instance in every scene refreshes); a scene with no source file saves
    // to res/editor/scenes/<scene name>.glb, confirming overwrite.
    void save_scene();
    // Closes the scene, after a question when it has unsaved changes (imgui_modal_dialogs()).
    void close_scene(const std::shared_ptr<Scene_root>& scene_root);
    // Ends the editor, after a question when a scene has unsaved changes.
    void request_exit();
    // File > Export (Quest) / Export (PC): an Export of the target scene into its
    // editor asset and the target's prepared asset at the default location
    // (doc/editor/prepared_assets.md). The scene's source binding is unchanged.
    void export_scene(Prepare_target target);
    // Mesh > Bake World-Space Meshes: the bake job of the target scene (doc/editor/world_space_bake.md).
    void bake_world_space_meshes();
#if defined(ERHE_USE_RECAST)
    // Mesh > Build Navigation Mesh: the navigation job of the target scene (doc/editor/navigation.md "Job").
    void build_navigation_mesh();
#endif
    // Renders pending modal confirmation dialogs (the File > Save glTF (erhe)
    // overwrite prompt, the questions before a scene closes and before the editor ends). Called once per frame from App_windows::viewport_menu
    // -- the imgui-host begin callback -- so the modal shows regardless of the
    // Operations window's own visibility.
    void imgui_modal_dialogs();
    void load_scene();
    void load_scene_callback(const char* const* filelist, int filter);

    void create_material();
    void create_brush();
    void create_physics_material();
    void create_collision_filter();
    void create_joint_settings();

    // Cached reference, for the MCP get_editor_references query
    // (doc/editor/import_undo_reference_clearing.md).
    [[nodiscard]] auto get_make_mesh_material() const -> const std::shared_ptr<erhe::primitive::Material>&;
private:
    // Saves the scene as a single erhe-authored glTF file (shared by
    // save_scene and the overwrite-confirmation modal).
    void save_scene_to_file(Scene_root& scene_root, const std::filesystem::path& path, After_save after_save);
    void save_scene(const std::shared_ptr<Scene_root>& scene_root, After_save after_save);
    void save_confirm_dialog();
    void close_confirm_dialog();
    void exit_confirm_dialog();
    // For scenes whose file cannot hold everything (Scene_root::get_lost_content()).
    void close_lost_content_dialog();
    void exit_lost_content_dialog();
    // Saves the next scene of m_exit_scenes; after the last one the editor ends.
    void continue_exit();
    void cancel_exit();
    [[nodiscard]] auto get_save_refusal(const Scene_root& scene_root) const -> std::string;

    void async_for_selected_nodes_with_mesh(std::function<void(Mesh_operation_parameters&&)> op, bool selection_aware = false);

    // Snapshot the live operation-parameter slider values into an Operation_params,
    // for an operation dragged out of the Operations window into an inventory slot.
    [[nodiscard]] auto current_params() const -> Operation_params;

    // Emit an ImGui drag-drop source for the operation button just drawn, carrying
    // the command plus current_params(). Call immediately after make_button() for
    // each operation backed by a registered command; only fires while that button
    // item is being dragged.
    void operation_drag_source(erhe::commands::Command* command, const char* label);

    // make_button() for an operation plus its operation_drag_source(): draws the
    // button, registers the drag source, and returns true when the button was
    // pressed this frame. Use in place of make_button() for any draggable operation.
    auto operation_button(const char* label, erhe::commands::Command* command, erhe::imgui::Item_mode mode, ImVec2 size) -> bool;

    [[nodiscard]] auto count_selected_meshes() const -> size_t;

    // True when a mesh-component selection (vertex / edge / face mode) is active and
    // non-empty. Geometry operations that are not selection-aware are unavailable in
    // this state; a selection-aware operation (Catmull-Clark) acts on the selection.
    [[nodiscard]] auto is_component_selection_active() const -> bool;

    // Decide which items a geometry operation runs on. Returns false (operation
    // skipped, the reason logged and kept for run_reporting_refusal()) when a
    // component selection is active but the operation is not
    // selection-aware. Otherwise fills out_items with the component-selected nodes
    // (when a component selection is active and the operation is selection-aware) or
    // the object selection.
    [[nodiscard]] auto resolve_operation_items(
        bool                                           selection_aware,
        Operation_reference                            reference,
        std::vector<std::shared_ptr<erhe::Item_base>>& out_items
    ) -> bool;
    auto refuse(std::string reason) -> bool; // logs and keeps the reason; false

    // True when exactly two components of the active mesh-component mode
    // (vertex / edge / face) are selected on two distinct nodes, i.e. when
    // align_selection() has a well-defined pair to act on. Used to gate the
    // toolbar button; deliberately allocation-free (runs per frame).
    [[nodiscard]] auto can_align() const -> bool;

    // Per-frame gate for the Attach button: there is an active node (the
    // reference, doc/editor/active_item.md D6) and at least one other node in the
    // command target selection. Allocation-free.
    [[nodiscard]] auto can_attach_to_active() const -> bool;

    // Cheap per-frame gate for the Flip Joint button: a single node is selected and
    // it has a nearest rigid body. The authoritative hinge-joint lookup (and the
    // reject-on-no-orientation) happens in flip_joint() on invocation.
    [[nodiscard]] auto can_flip_joint() const -> bool;

    [[nodiscard]] auto mesh_context() -> Mesh_operation_parameters;

    // The active scene root (Selection::get_active_scene_root), which falls
    // back to the last hovered scene view's scene, then to the sole scene
    // when exactly one exists.
    [[nodiscard]] auto get_target_scene_root() -> std::shared_ptr<Scene_root>;

    template<typename T> void async_mesh_operation(bool selection_aware = false, Operation_reference reference = Operation_reference::operands_only);

    // Scene close: drop a pending save-overwrite confirmation targeting the
    // closing scene - the modal's shared_ptr would pin the scene, and
    // confirming would save an already-closed scene.
    void on_close_scene(const std::shared_ptr<Scene_root>& scene_root);
    // Content removed without a scene closing (undo of a glTF import).
    void on_items_removed(const Removed_items& removed);

    // UI wiring for a freshly opened scene (browser window, viewport,
    // Scene_created_message). Shared by the blocking open and the
    // asynchronous Gltf_load_task completion callback.
    void on_scene_opened(const std::shared_ptr<Scene_root>& scene_root);

    // Per-load progress + cancel for asynchronous asset loads (plan 3 step 8).
    void imgui_asset_loads();

    erhe::message_bus::Subscription<Load_scene_file_message>  m_load_scene_file_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message>    m_items_removed_subscription;
    App_context& m_context;

    // Maps each draggable operation's registered command to a thunk that runs that
    // operation with an explicit Operation_params snapshot. Built in the constructor
    // alongside the Lambda_commands; its key set is exactly the set of operations
    // that expose a drag source / can be invoked from an inventory slot.
    std::unordered_map<const erhe::commands::Command*, std::function<void(const Operation_params&)>> m_param_invokers;

    erhe::commands::Lambda_command m_merge_command;
    erhe::commands::Lambda_command m_align_command;
    erhe::commands::Lambda_command m_align_with_scale_command;
    erhe::commands::Lambda_command m_add_joint_command;
    erhe::commands::Lambda_command m_flip_joint_command;
    erhe::commands::Lambda_command m_triangulate_command;
    erhe::commands::Lambda_command m_normalize_command;
    erhe::commands::Lambda_command m_bake_transform_command;
    erhe::commands::Lambda_command m_center_transform_command;
    erhe::commands::Lambda_command m_reset_transform_command;
    erhe::commands::Lambda_command m_reverse_command;
    erhe::commands::Lambda_command m_repair_command;
    erhe::commands::Lambda_command m_weld_command;

    // Remesh
    erhe::commands::Lambda_command m_remesh_command;
    erhe::commands::Lambda_command m_anisotropic_remesh_command;
    erhe::commands::Lambda_command m_decimate_command;
    erhe::commands::Lambda_command m_smooth_command;

    // Texturing
    erhe::commands::Lambda_command m_make_atlas_command;

    erhe::commands::Lambda_command m_difference_command;
    erhe::commands::Lambda_command m_intersection_command;
    erhe::commands::Lambda_command m_union_command;

    // Subdivision
    erhe::commands::Lambda_command m_catmull_clark_command;
    erhe::commands::Lambda_command m_sqrt3_command;

    // Conway operations
    erhe::commands::Lambda_command m_dual_command;
    erhe::commands::Lambda_command m_join_command;
    erhe::commands::Lambda_command m_kis_command;
    erhe::commands::Lambda_command m_meta_command;
    erhe::commands::Lambda_command m_ortho_command;
    erhe::commands::Lambda_command m_ambo_command;
    erhe::commands::Lambda_command m_truncate_command;
    erhe::commands::Lambda_command m_gyro_command;
    erhe::commands::Lambda_command m_chamfer3_command;

    // Mesh component delete / dissolve
    erhe::commands::Lambda_command m_delete_vertices_command;
    erhe::commands::Lambda_command m_delete_edges_command;
    erhe::commands::Lambda_command m_delete_faces_command;
    erhe::commands::Lambda_command m_delete_only_edges_and_faces_command;
    erhe::commands::Lambda_command m_delete_only_faces_command;
    Scene_focus_key_command        m_delete_selected_command;
    erhe::commands::Lambda_command m_dissolve_faces_command;
    erhe::commands::Lambda_command m_dissolve_edges_command;
    erhe::commands::Lambda_command m_dissolve_vertices_command;
    erhe::commands::Lambda_command m_dissolve_limited_command;
    Scene_focus_key_command        m_dissolve_selected_command;
    erhe::commands::Lambda_command m_merge_at_center_command;
    erhe::commands::Lambda_command m_merge_at_cursor_command;
    erhe::commands::Lambda_command m_merge_at_first_command;
    erhe::commands::Lambda_command m_merge_at_last_command;
    erhe::commands::Lambda_command m_merge_collapse_command;
    erhe::commands::Lambda_command m_merge_by_distance_command;
    erhe::commands::Lambda_command m_subdivide_edges_command;
    erhe::commands::Lambda_command m_split_selected_command;
    erhe::commands::Lambda_command m_rip_selected_command;
    erhe::commands::Lambda_command m_separate_selection_command;
    erhe::commands::Lambda_command m_fill_selected_command;
    erhe::commands::Lambda_command m_connect_selected_command;
    erhe::commands::Lambda_command m_bridge_loops_command;
    erhe::commands::Lambda_command m_flip_normals_command;
    erhe::commands::Lambda_command m_recalculate_normals_outside_command;
    erhe::commands::Lambda_command m_recalculate_normals_inside_command;
    erhe::commands::Lambda_command m_weld_normals_command;
    erhe::commands::Lambda_command m_unweld_normals_command;
    erhe::commands::Lambda_command m_normals_reset_smooth_command;
    erhe::commands::Lambda_command m_normals_reset_flat_command;
    erhe::commands::Lambda_command m_normals_reset_by_angle_command;
    erhe::commands::Lambda_command m_normals_flatten_command;
    erhe::commands::Lambda_command m_normals_align_command;
    erhe::commands::Lambda_command m_normals_copy_command;
    erhe::commands::Lambda_command m_normals_paste_normal_command;
    erhe::commands::Lambda_command m_normals_paste_frame_command;
    erhe::commands::Lambda_command m_normals_flip_handedness_command;
    erhe::commands::Lambda_command m_normals_regenerate_tangents_command;

    Normal_command_options                      m_normal_command_options{};
    std::optional<erhe::geometry::Corner_frame> m_copied_frame{}; // world space values, no scene reference
    erhe::commands::Lambda_command m_smooth_vertices_command;

    // Dissolve options edited in the Operations window "Components" section and
    // read by the dissolve commands (the MCP tools take their own arguments).
    erhe::geometry::operation::Dissolve_faces_options    m_dissolve_faces_options{};
    erhe::geometry::operation::Dissolve_edges_options    m_dissolve_edges_options{};
    erhe::geometry::operation::Dissolve_vertices_options m_dissolve_vertices_options{};
    erhe::geometry::operation::Dissolve_limited_options  m_dissolve_limited_options{};

    // Merge options edited in the "Components" section and read by the merge
    // commands (the MCP tools take their own arguments).
    bool                                                 m_merge_uvs{false};
    erhe::geometry::operation::Merge_by_distance_options m_merge_by_distance_options{};

    // Subdivide edges options edited in the "Components" section and read by
    // Geometry.Subdivide.Edges (the MCP tool takes its own arguments).
    erhe::geometry::operation::Subdivide_edges_options   m_subdivide_edges_options{};

    // Inset options edited in the "Components" section (the MCP tool takes
    // its own arguments).
    erhe::geometry::operation::Inset_faces_options       m_inset_options{.thickness = 0.1f};

    // Bevel options edited in the "Components" section (the MCP tool takes its
    // own arguments).
    erhe::geometry::operation::Bevel_edges_options       m_bevel_options{.amount = 0.1f, .shading = erhe::geometry::operation::Bevel_shading::smooth};

    // Bridge edge loops options edited in the "Components" section and read by
    // Geometry.Bridge.Loops (the MCP tool takes its own arguments).
    erhe::geometry::operation::Bridge_loops_options      m_bridge_loops_options{};

    // Smooth vertices factor and repeat edited in the "Components" section
    // and read by Geometry.Smooth.Vertices (the MCP tool takes its own
    // arguments).
    erhe::geometry::operation::Smooth_vertices_options   m_smooth_vertices_options{};

    // Shared by the subdivision operations (Catmull-Clark, Sqrt3): when on, their
    // post-processing regenerates facet texture coordinates
    // (process_flag_generate_facet_texture_coordinates); when off the source
    // texture coordinates are carried through by interpolation instead.
    bool  m_subdivision_generate_texcoords{true};

    float m_bevel_ratio{0.5f};
    float m_truncate_ratio{1.0f / 3.0f};
    float m_gyro_ratio{1.0f / 3.0f};
    float m_kis_height{0.0f};

    // What the Add Joint initial-orientation search avoids intersecting.
    Add_joint_avoidance m_add_joint_avoidance{Add_joint_avoidance::joint_pair};

    // Remesh parameters. m_remesh_target_vertex_count is shared by isotropic
    // and anisotropic remesh (maps to Geogram's nb_points).
    int   m_remesh_target_vertex_count{2000};
    float m_decimate_ratio{0.5f};
    float m_anisotropy{0.04f};
    int   m_smooth_iterations{5};
    float m_smooth_strength{0.5f};
    // Shared by the remesh operations and Smooth: when on, process() regenerates smooth
    // vertex normals and facet texture coordinates; when off they are left as-is
    // (Smooth keeps the original UVs/attributes; Remesh produces none).
    bool  m_remesh_regenerate_attributes{true};

    // Make Atlas (Geogram mesh_make_atlas) parameters. m_atlas_texcoord_slot is the
    // target corner texcoord channel (0 or 1) that the generated UVs overwrite;
    // m_atlas_parameterizer / m_atlas_packer index the Atlas_parameterizer /
    // Atlas_packer enums (defaults ABF + XAtlas, matching Geogram's defaults).
    int   m_atlas_texcoord_slot  {0};
    float m_atlas_hard_angles_deg{45.0f};
    int   m_atlas_parameterizer  {3};
    int   m_atlas_packer         {2};

    // Generate Frame Field Tangents: dihedral angle (degrees) above which an edge is
    // treated as a sharp feature the Geogram cross field aligns to.
    float m_frame_field_sharp_angle_deg{45.0f};

    erhe::commands::Lambda_command m_generate_tangents_command;
    erhe::commands::Lambda_command m_generate_frame_field_tangents_command;
    erhe::commands::Lambda_command m_make_geometry_command;
    erhe::commands::Lambda_command m_make_raytrace_command;

    erhe::commands::Lambda_command m_export_gltf_command;
    erhe::commands::Lambda_command m_save_scene_command;
    erhe::commands::Lambda_command m_export_scene_quest_command;
    erhe::commands::Lambda_command m_export_scene_pc_command;
    erhe::commands::Lambda_command m_bake_world_space_meshes_command;
#if defined(ERHE_USE_RECAST)
    erhe::commands::Lambda_command m_build_navigation_mesh_command;
#endif
    erhe::commands::Lambda_command m_load_scene_command;

    erhe::commands::Lambda_command m_create_material;
    erhe::commands::Lambda_command m_create_brush;
    erhe::commands::Lambda_command m_create_physics_material;
    erhe::commands::Lambda_command m_create_collision_filter;
    erhe::commands::Lambda_command m_create_joint_settings;

    // Pending File > Save glTF (erhe) overwrite confirmation (imgui_modal_dialogs):
    // set by save_scene() when the target file already exists; the scene_root
    // being non-null is what marks the confirmation as pending. The ImGui
    // context pointer pins the modal to the imgui host that opened it, since
    // viewport_menu (and thus imgui_modal_dialogs) can run for several hosts.
    std::shared_ptr<Scene_root>    m_save_confirm_scene_root{};
    std::filesystem::path          m_save_confirm_path{};
    ImGuiContext*                  m_save_confirm_imgui_context{nullptr};
    After_save                     m_save_confirm_after_save{After_save::keep_open};

    // The scene whose close waits for an answer; pinned to one imgui host like the overwrite confirmation.
    std::shared_ptr<Scene_root>    m_close_confirm_scene_root{};
    ImGuiContext*                  m_close_confirm_imgui_context{nullptr};

    enum class Lost_content_answer : unsigned int {
        none = 0, // the question stands
        go_on,
        keep_open
    };
    // One frame of the question; opens it when `imgui_context` is null.
    [[nodiscard]] static auto ask_about_lost_content(
        const char*                                  title,
        const char*                                  go_on_label,
        std::span<const std::shared_ptr<Scene_root>> scenes,
        ImGuiContext*&                               imgui_context
    ) -> Lost_content_answer;
    // Closes the scene, after the question when its file cannot hold everything.
    void close_scene_without_save(const std::shared_ptr<Scene_root>& scene_root);
    // Ends the editor, after the question when the file of a scene cannot hold everything.
    void exit_without_save();
    [[nodiscard]] auto get_scenes_with_lost_content() const -> std::vector<std::shared_ptr<Scene_root>>;
    std::vector<std::shared_ptr<Scene_root>> m_close_lost_content_scenes; // that wait to close; the first is asked about
    ImGuiContext*                            m_close_lost_content_imgui_context{nullptr};

    enum class Exit_state : unsigned int {
        none = 0,
        asking,
        saving,
        asking_lost_content
    };
    Exit_state                              m_exit_state{Exit_state::none};
    std::vector<std::weak_ptr<Scene_root>>  m_exit_scenes; // changed ones, not saved yet
    ImGuiContext*                           m_exit_confirm_imgui_context{nullptr}; // of either question of Exit

    Make_mesh_config m_make_mesh_config{};
    Asset_fetch_source m_bistro_fetch_source        {get_bistro_fetch_source()};
    Asset_fetch_source m_intel_sponza_fetch_source  {get_intel_sponza_fetch_source()};
    Asset_fetch_source m_khronos_sponza_fetch_source{get_khronos_sponza_fetch_source()};
    Property_editor  m_property_editor{};

    // Operations-window search box. When non-empty, the collapsing section headers
    // are bypassed and a flat list of operations whose label passes the filter is
    // shown instead (see Operations::imgui()).
    ImGuiTextFilter  m_filter{};

    std::string m_operation_refusal{}; // of the operation run_reporting_refusal() runs
};

}
