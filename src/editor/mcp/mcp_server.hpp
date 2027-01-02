#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string_view>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include <glm/glm.hpp>

#include "developer/nsight_graphics.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_window/window_event_handler.hpp"
#include "level/level_queries.hpp"
#include "windows/inventory_slot_payload.hpp"
#include "config/generated/connector_snap_orientation.hpp"
#include "config/generated/surface_drag_direction.hpp"

#include <optional>

struct ImGuiContext;

namespace httplib {
    struct Request;
    struct Response;
}

namespace erhe::geometry { enum class Weld_action : unsigned int; }
namespace erhe::commands {
    class Command;
    class Commands;
}

namespace erhe {
    class Hierarchy;
    class Item_base;
}
namespace erhe::graphics {
    class Gpu_timer;
}
namespace erhe::gltf {
    enum class Gltf_texture_export : unsigned int;
}
namespace erhe::imgui {
    class Imgui_host;
}
namespace erhe::primitive {
    class Material;
}
namespace erhe::scene {
    class Mesh;
    class Xformable; using Node = Xformable;
}
namespace erhe::scene_renderer {
    enum class Shader_debug : uint16_t;
}

namespace editor {

class Mcp_http_server;
enum class Normal_command : unsigned int;

enum class Prepare_target : unsigned int; // parsers/gltf.hpp
enum class Prepared_drop : unsigned int; // assets/prepared_status.hpp
enum class Scene_save_job : unsigned int; // scene/scene_save_service.hpp
enum class Scene_save_source_binding : unsigned int; // scene/scene_save_service.hpp
enum class Channel_fill_mode : unsigned int; // tools/channel_paint.hpp
enum class Terrain_region_change : unsigned int; // terrain/terrain_region_operation.hpp

class App_context;
class Brush;
class Kit_item;
enum class Transform_drag_kind : unsigned int;
class Scene_export;
class Scene_id_capture;
class Scene_service_job;
class Scene_image_capture;
class Scene_root;
class Viewport_scene_view;
// Builds the event list of one input gesture (src/editor/mcp/mcp_server_ui.cpp).
class Input_gesture_builder;

// A press that starts a new click is held back while ImGui would chain it to
// the previous click as a double-click (Mcp_server::step_input_gesture).
enum class Mcp_input_event_role : unsigned char { plain = 0, new_click_press };

// What imgui_click / imgui_hover / imgui_scroll do once they have resolved
// their target (doc/agents/mcp_ui_driving.md).
enum class Imgui_pointer_action
{
    click,
    hover,
    scroll
};

// The recorded frame imgui_scroll_to_item is waiting for: the one that finds
// the item, the one in which ImGui scrolls to it, the one that reports it.
enum class Imgui_scroll_to_item_phase
{
    find,
    scroll,
    report
};

// The two MCP requests on a running texture coordinate job (doc/editor/terrain.md "MCP").
enum class Texture_map_job_request : unsigned int
{
    cancel = 0,
    release_hold
};

// Represents a single MCP tool descriptor
struct Mcp_tool_info
{
    std::string      name;
    std::string      description;
    nlohmann::json   input_schema;
};

// MCP (Model Context Protocol) server that exposes editor commands and
// scene/content-library queries over HTTP using JSON-RPC 2.0.
//
// Supported MCP methods:
//   - initialize
//   - tools/list
//   - tools/call
//
// Query tools: list_scenes, get_scene_nodes, get_node_details,
//   get_scene_cameras, get_scene_lights, get_scene_materials,
//   get_material_details, get_selection, get_shadow_fit_debug
//
// The server runs on a background thread and dispatches all requests
// to the main editor thread for thread safety.
class Mcp_server
{
public:
    // Fills m_input_gesture_steps for every gesture tool; needs the private
    // Input_gesture_steps and Input_pointer_state.
    friend class Input_gesture_builder;

    Mcp_server(
        erhe::commands::Commands& commands,
        App_context&              context,
        int                       port = 3743 // "erhe" on a phone keypad; ERHE_MCP_PORT env var overrides
    );
    ~Mcp_server() noexcept;

    Mcp_server(const Mcp_server&)            = delete;
    Mcp_server& operator=(const Mcp_server&) = delete;
    Mcp_server(Mcp_server&&)                 = delete;
    Mcp_server& operator=(Mcp_server&&)      = delete;

    void start();
    void stop(); // for good: a start() after it is refused

    // Called once per frame from the main thread.
    auto process_queued_requests() -> int;

    // Name -> handler dispatch shared by process_queued_requests and
    // action_batch; unknown names fall through to execute_command
    // (registered editor commands are tools too).
    auto dispatch_tool_call(const std::string& tool_name, const nlohmann::json& arguments) -> std::string;

    [[nodiscard]] auto is_running() const -> bool;

private:
    void server_thread_main();
    void setup_routes();

    // JSON-RPC handlers. The id parameter is the request id echoed verbatim
    // (string, number or null) - see make_jsonrpc_response.
    void handle_rpc       (const httplib::Request& req, httplib::Response& res);
    auto handle_initialize(const nlohmann::json& id, const nlohmann::json& params) -> std::string;
    auto handle_tools_list(const nlohmann::json& id) -> std::string;
    auto handle_tools_call(const nlohmann::json& id, const std::string& tool_name, const nlohmann::json& arguments) -> std::string;

    void refresh_tool_list();

    // Name -> handler dispatch table. A table, not an if/else-if chain: MSVC
    // counts each else-if as a nested block and aborts with C1061 ("blocks
    // nested too deeply") once the tool count passes its limit (~120).
    //
    // Nested in the class (rather than file-local in mcp_server.cpp) so that
    // the table's initializer can take the addresses of the private handler
    // members, while refresh_tool_list() in another translation unit can still
    // read the names to check them against config/editor/mcp_tools.json.
    class Tool_dispatch_entry
    {
    public:
        const char* name;
        auto (Mcp_server::*handler)(const nlohmann::json&) -> std::string;
    };
    // A live kit parameter preview ends before a tool that may change a scene (doc/editor/level_tools.md "Parameter changes").
    [[nodiscard]] static auto ends_parameter_preview(const std::string& tool_name) -> bool;
    [[nodiscard]] static auto get_dispatch_table() -> std::span<const Tool_dispatch_entry>;
    // The tools that run while a live edit is open; every name is a dispatched tool.
    [[nodiscard]] static auto get_live_edit_tools() -> std::span<const std::string_view>;
    [[nodiscard]] static auto get_play_tools     () -> std::span<const std::string_view>;
    // Why the tool does not run while a scene plays; empty when it runs or none plays.
    [[nodiscard]] auto get_play_tool_refusal(const std::string& tool_name, const nlohmann::json& arguments) const -> std::string;
    [[nodiscard]] static auto is_allowed_during_live_edit(const std::string& tool_name) -> bool;

    // Logs any disagreement between the advertised static tool list and the
    // dispatch table. Advertising a tool with no handler is not fatal (the
    // call falls through to execute_command() and reports an error), but it
    // means the JSON and the handlers have drifted apart.
    void validate_tool_list_against_dispatch();

    // Query handlers (run on main thread)
    auto find_scene             (const std::string& name) -> Scene_root*;
    auto find_items_by_ids      (Scene_root& sr, const std::set<std::size_t>& target_ids) -> std::vector<std::shared_ptr<erhe::Item_base>>;

    // Selection-driven geometry ops (remesh/decimate/smooth/chamfer/
    // merge_faces/catmull_clark): when args carry explicit node targets
    // (node_ids / node_id / node_name + scene_name), select them, run op,
    // and restore the previous selection (the ops snapshot the selection
    // synchronously). Returns why the target or the operation was refused, empty on success.
    auto run_geometry_op_with_target(const nlohmann::json& args, const std::function<void()>& op) -> std::string;
    // Finds a material by unique item id across every registered scene's
    // material library, then the asset manager's builtins and loaded
    // containers - the id path lets tools address container materials,
    // which live in no scene library (R5.4 verification surface).
    auto find_material_by_id    (std::size_t material_id) -> std::shared_ptr<erhe::primitive::Material>;

    // Shared instance-placement path for place_brush / place_brush_instances /
    // create_shape: resolves material / position / rotation / parent / scale /
    // mass / motion_mode / pose_node from args, places the brush instance and
    // fills result. The parent is any prim (doc/erhe/usd_compatibility_design.md C5);
    // parent_override (from a same-batch placement) takes precedence over
    // parent_node_id / parent_node_name; out_attach_node receives the node later
    // placements may parent under (the pose node when pose_node, else the
    // instance node). Returns an empty string on success, or a complete error
    // response to return to the client.
    auto place_brush_instance   (
        const nlohmann::json&                     args,
        Scene_root&                               scene_root,
        Brush&                                    brush,
        nlohmann::json&                           result,
        const std::shared_ptr<erhe::Hierarchy>&   parent_override = {},
        std::shared_ptr<erhe::scene::Node>*       out_attach_node = nullptr
    ) -> std::string;
    auto action_place_brush_instances(const nlohmann::json& args) -> std::string;
    auto query_list_scenes      (const nlohmann::json& args) -> std::string;
    auto query_scene_nodes      (const nlohmann::json& args) -> std::string;
    auto query_composition_passes(const nlohmann::json& args) -> std::string;
    auto query_node_details     (const nlohmann::json& args) -> std::string;
    auto query_scene_cameras    (const nlohmann::json& args) -> std::string;
    auto query_scene_lights     (const nlohmann::json& args) -> std::string;
    auto query_scene_materials  (const nlohmann::json& args) -> std::string;
    auto query_material_details (const nlohmann::json& args) -> std::string;
    auto query_scene_textures   (const nlohmann::json& args) -> std::string;
    auto query_scene_brushes    (const nlohmann::json& args) -> std::string;
    auto query_brush_geometry_states  (const nlohmann::json& args) -> std::string;
    auto action_request_brush_geometry(const nlohmann::json& args) -> std::string;
    auto query_scene_settings   (const nlohmann::json& args) -> std::string;
    auto query_scene_variants   (const nlohmann::json& args) -> std::string;
    auto query_viewports        (const nlohmann::json& args) -> std::string;
    auto query_viewport_size    (const nlohmann::json& args) -> std::string;
    auto query_overdraw_stats   (const nlohmann::json& args) -> std::string;
    auto query_lod_info         (const nlohmann::json& args) -> std::string;
    auto query_lod_selection    (const nlohmann::json& args) -> std::string;
    auto query_lod_stats        (const nlohmann::json& args) -> std::string;
    auto query_pick_at          (const nlohmann::json& args) -> std::string;
    auto query_server_info      (const nlohmann::json& args) -> std::string;
    auto action_set_window_visibility(const nlohmann::json& args) -> std::string;
    auto action_set_window_layout    (const nlohmann::json& args) -> std::string;
    auto query_frame_pacing_status  (const nlohmann::json& args) -> std::string;
    auto query_gpu_timers           (const nlohmann::json& args) -> std::string;
    auto query_frame_pacing_frames  (const nlohmann::json& args) -> std::string;
    auto query_frame_ticks          (const nlohmann::json& args) -> std::string;
    auto query_executor_status      (const nlohmann::json& args) -> std::string;
    auto query_shader_variants      (const nlohmann::json& args) -> std::string;
    auto action_recalibrate_present        (const nlohmann::json& args) -> std::string;
    auto action_set_frame_pacing_min_vsyncs(const nlohmann::json& args) -> std::string;
    auto action_set_frame_activity_override(const nlohmann::json& args) -> std::string;
    auto action_set_frame_pacing_workload  (const nlohmann::json& args) -> std::string;
    auto action_set_frame_pacing_capture   (const nlohmann::json& args) -> std::string;
    auto query_selection        (const nlohmann::json& args) -> std::string;
    auto query_undo_redo_stack  (const nlohmann::json& args) -> std::string;
    auto action_clear_undo_history(const nlohmann::json& args) -> std::string;
    auto action_undo              (const nlohmann::json& args) -> std::string;
    auto action_redo              (const nlohmann::json& args) -> std::string;
    auto action_request_exit      (const nlohmann::json& args) -> std::string;
    auto action_reset_editor_state(const nlohmann::json& args) -> std::string;
    auto make_reset_result        () -> std::string;
    auto undo_or_redo             (const nlohmann::json& args, bool undo) -> std::string;
    auto query_async_status     (const nlohmann::json& args) -> std::string;
    auto query_transform_update_stats(const nlohmann::json& args) -> std::string;
    auto action_bake_world_space_meshes       (const nlohmann::json& args) -> std::string;
    auto query_world_space_meshes             (const nlohmann::json& args) -> std::string;
    auto action_character_create              (const nlohmann::json& args) -> std::string;
    auto action_character_set_input           (const nlohmann::json& args) -> std::string;
    auto action_character_set_goal            (const nlohmann::json& args) -> std::string;
    auto query_character_state                (const nlohmann::json& args) -> std::string;
    auto action_game_play                     (const nlohmann::json& args) -> std::string;
    auto action_game_stop                     (const nlohmann::json& args) -> std::string;
    auto query_game_state                     (const nlohmann::json& args) -> std::string;
    auto action_physics_play                  (const nlohmann::json& args) -> std::string;
    auto action_physics_stop                  (const nlohmann::json& args) -> std::string;
    auto query_physics_play_state             (const nlohmann::json& args) -> std::string;
    auto action_resolve_physics_conflict      (const nlohmann::json& args) -> std::string;
    auto action_navigation_set_seed           (const nlohmann::json& args) -> std::string;
    auto query_navigation_status              (const nlohmann::json& args) -> std::string;
#if defined(ERHE_USE_RECAST)
    auto action_navigation_build              (const nlohmann::json& args) -> std::string;
#endif
#if defined(ERHE_USE_DETOUR)
    auto action_navigation_clear              (const nlohmann::json& args) -> std::string;
    auto action_navigation_set_visualization  (const nlohmann::json& args) -> std::string;
    auto action_navigation_paint              (const nlohmann::json& args) -> std::string;
    auto query_navigation_mesh                (const nlohmann::json& args) -> std::string;
    auto query_navigation_summary             (const nlohmann::json& args) -> std::string;
    auto query_navigation_find_point          (const nlohmann::json& args) -> std::string;
    auto query_navigation_find_path           (const nlohmann::json& args) -> std::string;
#endif
    // Terrain tools (mcp_server_terrain.cpp, doc/editor/terrain.md "MCP").
    auto action_terrain_create                (const nlohmann::json& args) -> std::string;
    auto query_terrain_get                    (const nlohmann::json& args) -> std::string;
    auto query_terrain_get_height             (const nlohmann::json& args) -> std::string;
    auto query_terrain_get_walkability        (const nlohmann::json& args) -> std::string;
    auto query_terrain_raycast                (const nlohmann::json& args) -> std::string;
    auto action_terrain_add_region            (const nlohmann::json& args) -> std::string;
    auto action_terrain_remove_region         (const nlohmann::json& args) -> std::string;
    auto action_terrain_set_surface           (const nlohmann::json& args) -> std::string;
    auto action_terrain_resample              (const nlohmann::json& args) -> std::string;
    auto action_terrain_generate_texture_coordinates(const nlohmann::json& args) -> std::string;
    auto action_terrain_clear_texture_coordinates   (const nlohmann::json& args) -> std::string;
    auto action_terrain_cancel_texture_coordinates  (const nlohmann::json& args) -> std::string;
    auto action_terrain_release_texture_coordinates_hold(const nlohmann::json& args) -> std::string;
    auto texture_map_job_action                     (const nlohmann::json& args, Texture_map_job_request request) -> std::string;
    auto action_terrain_set_palette           (const nlohmann::json& args) -> std::string;
    auto action_terrain_stroke                (const nlohmann::json& args) -> std::string;
    auto query_terrain_get_tool_settings      (const nlohmann::json& args) -> std::string;
    auto action_terrain_set_tool_settings     (const nlohmann::json& args) -> std::string;
    auto change_terrain_region                (const nlohmann::json& args, Terrain_region_change change) -> std::string;
    // Level kit tools (mcp_server_level.cpp, doc/editor/level_tools.md "MCP").
    auto query_level_kits                     (const nlohmann::json& args) -> std::string;
    auto query_level_kit_thumbnails           (const nlohmann::json& args) -> std::string;
    auto action_level_edit_kit_shape          (const nlohmann::json& args) -> std::string;
    auto action_level_place_pieces            (const nlohmann::json& args) -> std::string;
    auto action_level_group_nodes             (const nlohmann::json& args) -> std::string;
    auto action_level_ungroup                 (const nlohmann::json& args) -> std::string;
    auto action_level_duplicate_group         (const nlohmann::json& args) -> std::string;
    auto action_level_mirror_group            (const nlohmann::json& args) -> std::string;
    auto action_level_create_layout           (const nlohmann::json& args) -> std::string;
    auto action_level_set_layout              (const nlohmann::json& args) -> std::string;
    auto query_level_layouts                  (const nlohmann::json& args) -> std::string;
    auto action_level_set_layout_lock         (const nlohmann::json& args) -> std::string;
    auto action_level_refresh_layout          (const nlohmann::json& args) -> std::string;
    auto action_level_wrap_with_path          (const nlohmann::json& args) -> std::string;
    auto query_level_pieces                   (const nlohmann::json& args) -> std::string;
    auto query_level_foliage                  (const nlohmann::json& args) -> std::string;
    auto action_level_foliage_paint           (const nlohmann::json& args) -> std::string;
    auto action_level_foliage_remove          (const nlohmann::json& args) -> std::string;
    auto query_level_foliage_paint_settings   (const nlohmann::json& args) -> std::string;
    auto action_level_set_foliage_paint_settings(const nlohmann::json& args) -> std::string;
    auto query_level_foliage_brush            (const nlohmann::json& args) -> std::string;
    auto action_level_set_piece_parameters    (const nlohmann::json& args) -> std::string;
    auto action_level_set_piece_material      (const nlohmann::json& args) -> std::string;
    auto query_level_piece_handles            (const nlohmann::json& args) -> std::string;
    auto action_level_set_piece_handle_visualization(const nlohmann::json& args) -> std::string;
    auto action_level_drag_piece_handle       (const nlohmann::json& args) -> std::string;
    auto action_level_replace_pieces          (const nlohmann::json& args) -> std::string;
    auto query_level_connectors               (const nlohmann::json& args) -> std::string;
    auto action_level_connect_pieces          (const nlohmann::json& args) -> std::string;
    auto action_level_set_piece_connectors    (const nlohmann::json& args) -> std::string;
    auto action_level_detach_piece            (const nlohmann::json& args) -> std::string;
    auto action_level_detach_pieces           (const nlohmann::json& args) -> std::string;
    auto action_level_get_connections         (const nlohmann::json& args) -> std::string;
    auto action_level_get_connected_groups    (const nlohmann::json& args) -> std::string;
    auto action_level_remove_connection       (const nlohmann::json& args) -> std::string;
    auto action_level_set_connector_visualization(const nlohmann::json& args) -> std::string;
    auto query_level_connector_indicators     (const nlohmann::json& args) -> std::string;
    auto action_level_set_layout_visualization(const nlohmann::json& args) -> std::string;
    auto query_level_layout_indicators        (const nlohmann::json& args) -> std::string;
    auto action_level_select_region_handle    (const nlohmann::json& args) -> std::string;
    auto query_level_region_handles           (const nlohmann::json& args) -> std::string;
    auto action_level_select_segment_handle   (const nlohmann::json& args) -> std::string;
    auto query_level_segment_handles          (const nlohmann::json& args) -> std::string;
    auto action_level_move_segment            (const nlohmann::json& args) -> std::string;
    auto query_level_flow_report              (const nlohmann::json& args) -> std::string;
    auto query_level_flow_preview             (const nlohmann::json& args) -> std::string;
    // C3.13: the report of the last entry recorded since the recording serial that ran a flow (each such entry replaces the
    // previous one's); null when none did.
    [[nodiscard]] auto make_flow_reply(std::size_t recording_serial) const -> nlohmann::json;
    [[nodiscard]] auto get_recording_serial() const -> std::size_t;
    auto action_level_snap_to_surface         (const nlohmann::json& args) -> std::string;
    auto query_level_region_contents          (const nlohmann::json& args) -> std::string;
    auto query_level_height_map               (const nlohmann::json& args) -> std::string;
    auto query_level_support_report           (const nlohmann::json& args) -> std::string;
    auto query_level_overlap_report           (const nlohmann::json& args) -> std::string;
    auto query_level_check                    (const nlohmann::json& args) -> std::string;
    auto query_level_placement_preview        (const nlohmann::json& args) -> std::string;
    auto query_surface_snap_settings          (const nlohmann::json& args) -> std::string;
    auto action_set_surface_snap_settings     (const nlohmann::json& args) -> std::string;
    auto action_merge_static_subtree(const nlohmann::json& args) -> std::string;
    auto query_shadow_fit_debug (const nlohmann::json& args) -> std::string;
    auto query_raycast          (const nlohmann::json& args) -> std::string;
    auto query_geometry_batch   (const nlohmann::json& args) -> std::string;
    auto action_select_items    (const nlohmann::json& args) -> std::string;
    auto action_set_active_item (const nlohmann::json& args) -> std::string;
    auto action_attach_selection_to_active(const nlohmann::json& args) -> std::string;
    auto action_delete_nodes    (const nlohmann::json& args) -> std::string;
    auto action_delete_selected_scene_items(const nlohmann::json& args) -> std::string;
    auto action_delete_selected_graph_items(const nlohmann::json& args) -> std::string;
    auto action_set_item_flags  (const nlohmann::json& args) -> std::string;
    auto action_lightmap_bake_gbuffer(const nlohmann::json& args) -> std::string;
    auto action_lightmap_bake_direct (const nlohmann::json& args) -> std::string;
    auto action_lightmap_set_baking  (const nlohmann::json& args) -> std::string;
    auto action_lightmap_bake_to_disk(const nlohmann::json& args) -> std::string;
    auto action_lightmap_save_all_tiles(const nlohmann::json& args) -> std::string;
    auto action_lightmap_clear_tiles  (const nlohmann::json& args) -> std::string;
    auto action_lightmap_prepare_tiles(const nlohmann::json& args) -> std::string;
    auto action_lightmap_revert_tiles (const nlohmann::json& args) -> std::string;
    auto action_lightmap_prepare_cancel(const nlohmann::json& args) -> std::string;
    auto action_lightmap_set_render   (const nlohmann::json& args) -> std::string;
    auto action_lightmap_frame_selection(const nlohmann::json& args) -> std::string;
    auto action_frame_scene     (const nlohmann::json& args) -> std::string;
    auto action_lightmap_reorder_charts (const nlohmann::json& args) -> std::string;
    auto query_lightmap_tiles           (const nlohmann::json& args) -> std::string;
    auto action_lightmap_subdivide_tile (const nlohmann::json& args) -> std::string;
    auto action_lightmap_merge_tile     (const nlohmann::json& args) -> std::string;
    auto query_active_scene     (const nlohmann::json& args) -> std::string;
    auto action_set_active_scene(const nlohmann::json& args) -> std::string;
    auto action_transform_selection(const nlohmann::json& args) -> std::string;
    auto action_drag_selection     (const nlohmann::json& args) -> std::string;
    auto action_cancel_transform_drag(const nlohmann::json& args) -> std::string;
    auto query_connector_snap        (const nlohmann::json& args) -> std::string;
    auto action_physics_drag       (const nlohmann::json& args) -> std::string;
    auto action_set_node_transform(const nlohmann::json& args) -> std::string;
    // Curve prims (mcp_server_curves.cpp, doc/editor/curves.md "MCP").
    auto action_create_curve        (const nlohmann::json& args) -> std::string;
    auto query_get_curves           (const nlohmann::json& args) -> std::string;
    auto query_get_curve            (const nlohmann::json& args) -> std::string;
    auto action_set_curve           (const nlohmann::json& args) -> std::string;
    auto action_curve_set_point_kind(const nlohmann::json& args) -> std::string;
    auto query_evaluate_curve       (const nlohmann::json& args) -> std::string;
    auto action_curve_add_point     (const nlohmann::json& args) -> std::string;
    auto action_curve_remove_points (const nlohmann::json& args) -> std::string;
    auto query_get_curve_point_selection(const nlohmann::json& args) -> std::string;
    auto action_select_curve_points (const nlohmann::json& args) -> std::string;
    auto action_ik_drag            (const nlohmann::json& args) -> std::string;
    auto action_select_bones       (const nlohmann::json& args) -> std::string;
    auto action_flip_bone_names    (const nlohmann::json& args) -> std::string;
    auto action_clear_pose         (const nlohmann::json& args) -> std::string;
    auto action_copy_pose          (const nlohmann::json& args) -> std::string;
    auto action_paste_pose         (const nlohmann::json& args) -> std::string;
    auto action_create_bone        (const nlohmann::json& args) -> std::string;
    auto action_extrude_bones      (const nlohmann::json& args) -> std::string;
    auto action_subdivide_bones    (const nlohmann::json& args) -> std::string;
    auto action_delete_bones       (const nlohmann::json& args) -> std::string;
    auto action_symmetrize_bones   (const nlohmann::json& args) -> std::string;
    auto action_recalculate_bone_roll(const nlohmann::json& args) -> std::string;
    auto action_align_bones        (const nlohmann::json& args) -> std::string;
    auto action_bind_mesh_to_bones (const nlohmann::json& args) -> std::string;
    auto action_place_brush     (const nlohmann::json& args) -> std::string;
    auto action_create_shape    (const nlohmann::json& args) -> std::string;
    auto action_create_node     (const nlohmann::json& args) -> std::string;
    auto action_create_light    (const nlohmann::json& args) -> std::string;
    auto action_create_skin     (const nlohmann::json& args) -> std::string;
    auto action_edit_light      (const nlohmann::json& args) -> std::string;
    auto action_edit_camera     (const nlohmann::json& args) -> std::string;
    auto action_advance_time    (const nlohmann::json& args) -> std::string;
    auto action_wait_frames     (const nlohmann::json& args) -> std::string;
    auto action_set_log_levels  (const nlohmann::json& args) -> std::string;
    auto action_create_child_prim(const nlohmann::json& args) -> std::string;
    auto action_reparent_item   (const nlohmann::json& args) -> std::string;
    auto action_create_scope    (const nlohmann::json& args) -> std::string;
    auto action_clipboard_copy_nodes(const nlohmann::json& args) -> std::string;
    auto action_clipboard_paste (const nlohmann::json& args) -> std::string;
    auto action_lock_items      (const nlohmann::json& args) -> std::string;
    auto action_unlock_items    (const nlohmann::json& args) -> std::string;
    auto action_add_tags        (const nlohmann::json& args) -> std::string;
    auto action_remove_tags     (const nlohmann::json& args) -> std::string;
    auto action_batch           (const nlohmann::json& args) -> std::string;
    auto action_edit_material   (const nlohmann::json& args) -> std::string;
    auto action_create_material (const nlohmann::json& args) -> std::string;
    auto action_assign_mesh_material(const nlohmann::json& args) -> std::string;
    auto action_copy_library_item(const nlohmann::json& args) -> std::string;
    auto action_set_scene_settings(const nlohmann::json& args) -> std::string;
    auto action_set_graphics_settings(const nlohmann::json& args) -> std::string;
    auto action_set_graphics_preset  (const nlohmann::json& args) -> std::string;
    auto action_select_variant    (const nlohmann::json& args) -> std::string;
    auto action_save_scene      (const nlohmann::json& args) -> std::string;
    auto action_save_scene_for_quest(const nlohmann::json& args) -> std::string;
    auto action_prepare_scene       (const nlohmann::json& args) -> std::string;
    auto action_get_prepared_status (const nlohmann::json& args) -> std::string;
    auto action_drop_prepared_items (const nlohmann::json& args) -> std::string;
    // Thread-agnostic: reads only the save job table under m_save_jobs_mutex,
    // so handle_tools_call answers it on the HTTP thread, also while a save
    // holds the main thread.
    auto query_save_status      (const nlohmann::json& args) -> std::string;
    auto action_load_scene      (const nlohmann::json& args) -> std::string;
    auto action_open_scene      (const nlohmann::json& args) -> std::string;
    auto action_close_scene     (const nlohmann::json& args) -> std::string;
    auto action_create_scene    (const nlohmann::json& args) -> std::string;
    auto action_export_gltf     (const nlohmann::json& args) -> std::string;
    auto action_import_gltf     (const nlohmann::json& args) -> std::string;
    auto query_scan_gltf        (const nlohmann::json& args) -> std::string;
    auto action_import_usd      (const nlohmann::json& args) -> std::string;
    auto query_describe_usd_file(const nlohmann::json& args) -> std::string;
    auto query_asset_manager    (const nlohmann::json& args) -> std::string;
    auto action_acquire_asset   (const nlohmann::json& args) -> std::string;
    auto action_asset_fetch     (const nlohmann::json& args) -> std::string;
    auto action_cancel_asset_fetch(const nlohmann::json& args) -> std::string;
    auto query_asset_fetch_status(const nlohmann::json& args) -> std::string;
    auto action_release_asset   (const nlohmann::json& args) -> std::string;
    auto action_unload_asset    (const nlohmann::json& args) -> std::string;
    auto action_set_tool_asset  (const nlohmann::json& args) -> std::string;
    auto action_set_inventory_slot(const nlohmann::json& args) -> std::string;
    auto query_inventory_slots  (const nlohmann::json& args) -> std::string;
    auto action_activate_inventory_slot(const nlohmann::json& args) -> std::string;
    // The section argument of the inventory tools: "grid" (the default) or "hotbar"; returns the error.
    auto read_inventory_section (const nlohmann::json& args, Slot_drag_payload::Section& out_section) -> std::string;
    // doc/editor/level_tools.md "Kit slots": the kit_item argument of set_inventory_slot, and a slot's item as reported.
    auto read_kit_item_json     (const nlohmann::json& object, const std::string& scene_name, Kit_item& out_item) -> std::string;
    [[nodiscard]] auto kit_item_json(const Kit_item& item) const -> nlohmann::json;
    auto action_save_container  (const nlohmann::json& args) -> std::string;
    auto action_cancel_save     (const nlohmann::json& args) -> std::string;
    // R7 asset workflow verbs
    auto action_load_asset_file           (const nlohmann::json& args) -> std::string;
    auto action_reference_asset_into_scene(const nlohmann::json& args) -> std::string;
    auto action_make_asset_external       (const nlohmann::json& args) -> std::string;
    auto action_make_asset_internal       (const nlohmann::json& args) -> std::string;
    auto action_instantiate_prefab(const nlohmann::json& args) -> std::string;
    auto action_reload_prefab   (const nlohmann::json& args) -> std::string;
    auto action_set_prefab_template_property(const nlohmann::json& args) -> std::string;
    auto query_prefabs          (const nlohmann::json& args) -> std::string;
    auto action_wake_physics_bodies(const nlohmann::json& args) -> std::string;
    auto action_apply_physics_force(const nlohmann::json& args) -> std::string;
    auto query_physics_items    (const nlohmann::json& args) -> std::string;
    auto query_draw_lists       (const nlohmann::json& args) -> std::string;
    auto action_set_draw_lists_enabled(const nlohmann::json& args) -> std::string;
    auto action_set_culling_classification(const nlohmann::json& args) -> std::string;
    auto action_set_shadow_maps_frozen    (const nlohmann::json& args) -> std::string;
    auto action_set_shadow_map_cache_enabled(const nlohmann::json& args) -> std::string;
    auto action_set_shadow_fit_cache_enabled(const nlohmann::json& args) -> std::string;
    auto query_cull_classification_check  (const nlohmann::json& args) -> std::string;
    auto action_set_occlusion_culling     (const nlohmann::json& args) -> std::string;
    auto action_set_pvs_streaming         (const nlohmann::json& args) -> std::string;
    auto make_pvs_streaming_json          (Scene_root& scene_root) -> nlohmann::json;
    auto action_set_pvs_culling           (const nlohmann::json& args) -> std::string;
    auto action_set_content_draws         (const nlohmann::json& args) -> std::string;
    auto action_set_viewport_style        (const nlohmann::json& args) -> std::string;
    auto action_set_viewport_mesh_form    (const nlohmann::json& args) -> std::string;
    auto action_set_headset_scene         (const nlohmann::json& args) -> std::string;
    auto action_set_headlamp              (const nlohmann::json& args) -> std::string;
    auto query_occlusion_check            (const nlohmann::json& args) -> std::string;
    auto query_fragment_invocations       (const nlohmann::json& args) -> std::string;
    auto action_load_shader_analytics     (const nlohmann::json& args) -> std::string;
    auto action_analyze_shader_programs   (const nlohmann::json& args) -> std::string;
    auto query_pvs_status                 (const nlohmann::json& args) -> std::string;
    // The PVS bake tools (mcp_server_pvs.cpp; doc/plans/pvs.md "Editor").
    auto action_pvs_bake                  (const nlohmann::json& args) -> std::string;
    auto action_pvs_debug_face            (const nlohmann::json& args) -> std::string;
    auto query_pvs_bake_status            (const nlohmann::json& args) -> std::string;
    auto action_pvs_cancel                (const nlohmann::json& args) -> std::string;
    auto action_pvs_clear                 (const nlohmann::json& args) -> std::string;
    auto query_pvs_cell                   (const nlohmann::json& args) -> std::string;
    auto action_set_light_cluster_binning (const nlohmann::json& args) -> std::string;
    auto query_light_cluster_stats        (const nlohmann::json& args) -> std::string;
    auto query_light_cluster_check        (const nlohmann::json& args) -> std::string;
    auto action_start_nsight              (const nlohmann::json& args, Nsight_graphics::Activity activity) -> std::string;
    auto action_start_nsight_gpu_trace    (const nlohmann::json& args) -> std::string;
    auto action_start_nsight_graphics_capture(const nlohmann::json& args) -> std::string;
    auto query_nsight_status              (const nlohmann::json& args) -> std::string;
    auto action_reset_composition_pass_stats(const nlohmann::json& args) -> std::string;
    auto query_get_physics_state(const nlohmann::json& args) -> std::string;
    auto query_physics_raycast  (const nlohmann::json& args) -> std::string;
    auto action_create_physics_body(const nlohmann::json& args) -> std::string;
    auto action_edit_physics_body  (const nlohmann::json& args) -> std::string;
    auto action_create_joint(const nlohmann::json& args) -> std::string;
    auto action_edit_joint  (const nlohmann::json& args) -> std::string;
    auto action_create_physics_material(const nlohmann::json& args) -> std::string;
    auto action_edit_physics_material  (const nlohmann::json& args) -> std::string;
    auto action_create_collision_filter(const nlohmann::json& args) -> std::string;
    auto action_edit_collision_filter  (const nlohmann::json& args) -> std::string;
    auto action_create_physics_joint_settings(const nlohmann::json& args) -> std::string;
    auto action_edit_physics_joint_settings  (const nlohmann::json& args) -> std::string;
    auto action_set_joint_constraint_visualization(const nlohmann::json& args) -> std::string;
    auto query_joint_constraint_state             (const nlohmann::json& args) -> std::string;
    auto action_capture_screenshot           (const nlohmann::json& args) -> std::string;
    auto action_render_scene_image           (const nlohmann::json& args) -> std::string;
    // Destroys the capture of a render_scene_image request that was dropped
    // (expired), once no recorded GPU copy of it is still in flight.
    void release_abandoned_scene_image_capture();
    // get_visible_entries: the whole-image id capture of an explicit camera
    // pose (Scene_id_capture), deferred until its readback has retired.
    auto action_get_visible_entries          (const nlohmann::json& args) -> std::string;
    // Destroys the capture of a get_visible_entries request that was dropped
    // (expired), once no recorded GPU copy of it is still in flight.
    void release_abandoned_scene_id_capture();
    auto action_request_renderdoc_capture    (const nlohmann::json& args) -> std::string;
    auto action_push_shader_debug             (const nlohmann::json& args) -> std::string;
    auto action_pop_shader_debug              (const nlohmann::json& args) -> std::string;
    auto action_set_overdraw_visualization    (const nlohmann::json& args) -> std::string;
    auto action_generate_lods                 (const nlohmann::json& args) -> std::string;
    auto action_set_mesh_component_mode       (const nlohmann::json& args) -> std::string;
    auto action_select_mesh_components        (const nlohmann::json& args) -> std::string;
    auto action_grow_mesh_selection           (const nlohmann::json& args) -> std::string;
    auto action_shrink_mesh_selection         (const nlohmann::json& args) -> std::string;
    auto action_select_all_mesh_components    (const nlohmann::json& args) -> std::string;
    auto action_invert_mesh_selection         (const nlohmann::json& args) -> std::string;
    auto action_select_mesh_outline           (const nlohmann::json& args) -> std::string;
    auto action_select_linked_mesh_components (const nlohmann::json& args) -> std::string;
    auto action_select_mesh_loop              (const nlohmann::json& args) -> std::string;
    auto query_mesh_component_selection       (const nlohmann::json& args) -> std::string;
    auto query_id_range_mapping               (const nlohmann::json& args) -> std::string;
    auto action_debug_region_select           (const nlohmann::json& args) -> std::string;
    auto query_mesh_geometry_info             (const nlohmann::json& args) -> std::string;
    auto query_mesh_attribute_values          (const nlohmann::json& args) -> std::string;
    auto action_set_mesh_attribute_values     (const nlohmann::json& args) -> std::string;
    auto query_mesh_corner_frames             (const nlohmann::json& args) -> std::string;
    auto action_set_mesh_corner_frames        (const nlohmann::json& args) -> std::string;
    auto action_paint_vertex_channel          (const nlohmann::json& args) -> std::string;
    auto action_fill_vertex_channel           (const nlohmann::json& args) -> std::string;
    auto action_invert_vertex_channel         (const nlohmann::json& args) -> std::string;
    auto fill_or_invert_vertex_channel        (const nlohmann::json& args, Channel_fill_mode mode) -> std::string;
    auto query_paint_brush_settings           (const nlohmann::json& args) -> std::string;
    auto action_set_paint_brush_settings      (const nlohmann::json& args) -> std::string;
    auto query_mesh_buffer_info               (const nlohmann::json& args) -> std::string;
    auto query_mesh_buffer_data               (const nlohmann::json& args) -> std::string;
    auto action_clear_mesh_component_selection(const nlohmann::json& args) -> std::string;
    auto action_set_edge_sharpness            (const nlohmann::json& args) -> std::string;
    auto action_catmull_clark                 (const nlohmann::json& args) -> std::string;
    auto action_align_components              (const nlohmann::json& args) -> std::string;
    auto action_add_joint                     (const nlohmann::json& args) -> std::string;
    auto action_flip_joint                    (const nlohmann::json& args) -> std::string;
    auto action_remesh                        (const nlohmann::json& args) -> std::string;
    auto action_decimate                      (const nlohmann::json& args) -> std::string;
    auto action_smooth                        (const nlohmann::json& args) -> std::string;
    auto action_chamfer3                      (const nlohmann::json& args) -> std::string;
    auto action_csg                           (const nlohmann::json& args) -> std::string;
    auto action_lattice_deform                (const nlohmann::json& args) -> std::string;
    auto action_project_texcoords             (const nlohmann::json& args) -> std::string;
    auto action_merge_faces                   (const nlohmann::json& args) -> std::string;
    auto action_delete_mesh_components        (const nlohmann::json& args) -> std::string;
    auto action_dissolve_mesh_components      (const nlohmann::json& args) -> std::string;
    auto action_dissolve_limited              (const nlohmann::json& args) -> std::string;
    auto action_merge_mesh_vertices           (const nlohmann::json& args) -> std::string;
    auto action_merge_mesh_by_distance        (const nlohmann::json& args) -> std::string;
    auto action_subdivide_mesh_edges          (const nlohmann::json& args) -> std::string;
    auto action_generate_texture_coordinates  (const nlohmann::json& args) -> std::string;
    auto action_set_transform_reference_mode  (const nlohmann::json& args) -> std::string;
    auto action_set_transform_mode            (const nlohmann::json& args) -> std::string;
    auto action_set_item_placement_mode       (const nlohmann::json& args) -> std::string;
    auto action_slide_mesh_components         (const nlohmann::json& args) -> std::string;
    auto action_cancel_component_edit         (const nlohmann::json& args) -> std::string;
    auto action_loop_cut_mesh                 (const nlohmann::json& args) -> std::string;
    auto action_inset_mesh_faces              (const nlohmann::json& args) -> std::string;
    auto action_bevel_mesh_edges              (const nlohmann::json& args) -> std::string;
    auto action_knife_cut_mesh                (const nlohmann::json& args) -> std::string;
    auto action_split_mesh_components         (const nlohmann::json& args) -> std::string;
    auto action_rip_mesh_vertices             (const nlohmann::json& args) -> std::string;
    auto action_separate_mesh_selection       (const nlohmann::json& args) -> std::string;
    auto action_fill_mesh_selection           (const nlohmann::json& args) -> std::string;
    auto action_connect_mesh_vertices         (const nlohmann::json& args) -> std::string;
    auto action_bridge_mesh_loops             (const nlohmann::json& args) -> std::string;
    auto action_flip_mesh_facets              (const nlohmann::json& args) -> std::string;
    auto action_recalculate_mesh_normals      (const nlohmann::json& args) -> std::string;
    auto action_smooth_mesh_vertices          (const nlohmann::json& args) -> std::string;
    auto action_weld_mesh_normals             (const nlohmann::json& args) -> std::string;
    auto action_unweld_mesh_normals           (const nlohmann::json& args) -> std::string;
    auto weld_mesh_normals                    (erhe::geometry::Weld_action action) -> std::string;
    auto action_reset_mesh_normals_smooth     (const nlohmann::json& args) -> std::string;
    auto action_reset_mesh_normals_flat       (const nlohmann::json& args) -> std::string;
    auto action_reset_mesh_normals_by_angle   (const nlohmann::json& args) -> std::string;
    auto action_flatten_mesh_normals          (const nlohmann::json& args) -> std::string;
    auto action_align_mesh_normals            (const nlohmann::json& args) -> std::string;
    auto action_copy_mesh_frame               (const nlohmann::json& args) -> std::string;
    auto action_paste_mesh_normal             (const nlohmann::json& args) -> std::string;
    auto action_paste_mesh_frame              (const nlohmann::json& args) -> std::string;
    auto action_flip_mesh_handedness          (const nlohmann::json& args) -> std::string;
    auto action_regenerate_mesh_tangents      (const nlohmann::json& args) -> std::string;
    auto run_normal_command                   (Normal_command command, const nlohmann::json& args) -> std::string;
    auto query_mesh_weld_state                (const nlohmann::json& args) -> std::string;
    auto query_mesh_frame_vectors             (const nlohmann::json& args) -> std::string;
    auto action_set_mesh_frame_vector_display (const nlohmann::json& args) -> std::string;
    auto action_set_gizmo_visibility          (const nlohmann::json& args) -> std::string;
    auto query_transform_state                (const nlohmann::json& args) -> std::string;

    // doc/editor/import_undo_reference_clearing.md
    auto query_editor_references              (const nlohmann::json& args) -> std::string;
    auto query_memory_usage                   (const nlohmann::json& args) -> std::string;

    // doc/erhe/property_system.md D13
    auto query_item_properties                (const nlohmann::json& args) -> std::string;
    auto query_addable_item_properties        (const nlohmann::json& args) -> std::string;
    auto action_set_item_property             (const nlohmann::json& args) -> std::string;
    auto action_set_item_style                (const nlohmann::json& args) -> std::string;
    auto action_create_style                  (const nlohmann::json& args) -> std::string;
    auto action_clear_item_style              (const nlohmann::json& args) -> std::string;
    auto action_free_undone_loads             (const nlohmann::json& args) -> std::string;
    auto action_debug_set_item_tree_hover     (const nlohmann::json& args) -> std::string;
    auto action_debug_set_transform_hover     (const nlohmann::json& args) -> std::string;

    // Input gestures, doc/agents/mcp_ui_driving.md (src/editor/mcp/mcp_server_ui.cpp).
    // Every one of these builds its event list through Input_gesture_builder
    // and then hands it to step_input_gesture(), so there is one gesture
    // builder and one stepping path.
    auto action_inject_input_events           (const nlohmann::json& args) -> std::string;
    auto action_set_automated_test_mode       (const nlohmann::json& args) -> std::string;
    auto action_mouse_click                   (const nlohmann::json& args) -> std::string;
    auto action_mouse_drag                    (const nlohmann::json& args) -> std::string;
    auto action_mouse_release                 (const nlohmann::json& args) -> std::string;
    auto action_mouse_wheel                   (const nlohmann::json& args) -> std::string;
    auto action_key_press                     (const nlohmann::json& args) -> std::string;
    auto action_type_text                     (const nlohmann::json& args) -> std::string;
    auto query_input_state                    (const nlohmann::json& args) -> std::string;
    auto action_set_active_tool               (const nlohmann::json& args) -> std::string;

    // Input binding overrides (src/editor/mcp/mcp_server_input_bindings.cpp).
    auto query_input_bindings                 (const nlohmann::json& args) -> std::string;
    auto action_set_command_bindings          (const nlohmann::json& args) -> std::string;
    auto action_reset_command_bindings        (const nlohmann::json& args) -> std::string;
    auto query_transform_handles              (const nlohmann::json& args) -> std::string;
    auto query_transform_rotation             (const nlohmann::json& args) -> std::string;
    // Geometry Spreadsheet window state (src/editor/mcp/mcp_server_ui.cpp).
    auto query_geometry_spreadsheet           (const nlohmann::json& args) -> std::string;

    // ImGui introspection, doc/agents/mcp_ui_driving.md (src/editor/mcp/mcp_server_ui.cpp).
    // get_imgui_items and get_imgui_item_rect need a recorded frame, so they
    // request one on their first pass and defer; get_imgui_hosts and
    // get_imgui_windows read live ImGui state and answer at once.
    auto query_imgui_hosts                    (const nlohmann::json& args) -> std::string;
    auto query_imgui_windows                  (const nlohmann::json& args) -> std::string;
    auto query_imgui_items                    (const nlohmann::json& args) -> std::string;
    auto query_imgui_item_rect                (const nlohmann::json& args) -> std::string;

    // The part A pointer actions: they resolve their target with the resolver
    // get_imgui_item_rect uses, then record a part B gesture at its center.
    auto action_imgui_click                   (const nlohmann::json& args) -> std::string;
    auto action_imgui_hover                   (const nlohmann::json& args) -> std::string;
    auto action_imgui_scroll                  (const nlohmann::json& args) -> std::string;
    auto run_imgui_pointer_action(const nlohmann::json& args, Imgui_pointer_action action) -> std::string;

    // imgui_scroll_to_item: has Dear ImGui scroll an item (clipped or not)
    // into view, over three recorded frames - find, scroll, report.
    auto action_imgui_scroll_to_item          (const nlohmann::json& args) -> std::string;

    // The desktop host for a pointer action, refusing any other host (A6).
    auto resolve_imgui_pointer_host(const nlohmann::json& args, std::string& out_error) -> erhe::imgui::Imgui_host*;

    // capture_screenshot.annotate_imgui_items: collect_imgui_annotations fills
    // m_imgui_annotations from the host's recorded frame and returns the
    // number -> item table for the result; draw_imgui_annotations draws the
    // numbered rectangles into the captured RGBA8 pixels before they are
    // written.
    auto collect_imgui_annotations(erhe::imgui::Imgui_host& host, const nlohmann::json& args) -> nlohmann::json;
    void draw_imgui_annotations   (int width, int height, std::span<std::byte> pixels) const;

    // Arms item recording on the host and defers, or reports that the
    // requested frame has been recorded. Returns true when the caller must
    // return an empty string (the request is deferred); out_error holds a
    // message when the host cannot record.
    auto request_recorded_imgui_frame(erhe::imgui::Imgui_host& host, std::string& out_error) -> bool;

    // The host the args name ("host"), or the desktop host when they name
    // none. Returns nullptr with out_error filled.
    auto resolve_imgui_host(const nlohmann::json& args, std::string& out_error) -> erhe::imgui::Imgui_host*;

    // The three stages every gesture tool shares.
    //
    // input_gesture_preamble() answers with the string the handler must
    // return when this pass is a continuation of its own deferred request (the
    // gesture is already recorded and only needs stepping), when another
    // gesture is stepping, or when there is no window to inject into; an empty
    // optional means "record your events now".
    // commit_input_gesture() closes the recorded list and steps its first
    // frame; step_input_gesture() injects the events of the current frame,
    // defers, and produces the result after the tail frame (R4).
    [[nodiscard]] auto input_gesture_preamble() -> std::optional<std::string>;
    [[nodiscard]] auto commit_input_gesture  () -> std::string;
    [[nodiscard]] auto step_input_gesture    () -> std::string;
    [[nodiscard]] auto would_chain_as_double_click(const erhe::window::Input_event& press) const -> bool;
    [[nodiscard]] auto desktop_imgui_context      () const -> const ImGuiContext*;
    void follow_imgui_pointer(); // m_input_pointer_state forgets a position that ImGui no longer has
    [[nodiscard]] auto desktop_imgui_time         () const -> double;
    auto action_open_four_view                (const nlohmann::json& args) -> std::string;
    auto query_four_views                     (const nlohmann::json& args) -> std::string;
    auto query_geometry_graph                 (const nlohmann::json& args) -> std::string;
    auto query_geometry_graph_memory          (const nlohmann::json& args) -> std::string;
    auto query_geometry_graph_palette         (const nlohmann::json& args) -> std::string;
    auto action_set_geometry_graph_target     (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_add_node       (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_add_group      (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_clipboard      (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_embed_group    (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_group          (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_group_selected (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_ungroup        (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_save_group_file(const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_remove_node    (const nlohmann::json& args) -> std::string;
    auto action_debug_fail_geometry_graph_node(const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_parameter  (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_display_flags(const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_node_previews(const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_connect        (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_disconnect     (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_link_mid_points(const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_link_curve (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_view       (const nlohmann::json& args) -> std::string;
    auto query_schematic                      (const nlohmann::json& args) -> std::string;
    auto action_schematic_add_node            (const nlohmann::json& args) -> std::string;
    auto action_schematic_remove_node         (const nlohmann::json& args) -> std::string;
    auto action_schematic_set_parameter       (const nlohmann::json& args) -> std::string;
    auto action_schematic_connect             (const nlohmann::json& args) -> std::string;
    auto action_schematic_disconnect          (const nlohmann::json& args) -> std::string;
    auto action_schematic_set_node_layout     (const nlohmann::json& args) -> std::string;
    auto action_open_schematic_window         (const nlohmann::json& args) -> std::string;
    auto action_schematic_select_nodes        (const nlohmann::json& args) -> std::string;
    auto action_schematic_set_view            (const nlohmann::json& args) -> std::string;
    auto action_schematic_delete_selected     (const nlohmann::json& args) -> std::string;
    auto action_schematic_clipboard           (const nlohmann::json& args) -> std::string;
    auto query_schematic_handles              (const nlohmann::json& args) -> std::string;
    auto action_schematic_drag_handle         (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_set_view        (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_add_all         (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_select_nodes   (const nlohmann::json& args) -> std::string;
    auto action_geometry_graph_set_node_layout(const nlohmann::json& args) -> std::string;
    auto action_create_graph_texture          (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_import_material_maker(const nlohmann::json& args) -> std::string;
    auto action_set_material_texture_source    (const nlohmann::json& args) -> std::string;
    auto query_graph_textures                 (const nlohmann::json& args) -> std::string;
    auto query_scene_node_graphs              (const nlohmann::json& args) -> std::string;
    auto action_create_graph_mesh             (const nlohmann::json& args) -> std::string;
    auto action_set_node_graph_mesh           (const nlohmann::json& args) -> std::string;
    auto query_graph_meshes                   (const nlohmann::json& args) -> std::string;
    auto query_texture_graph                  (const nlohmann::json& args) -> std::string;
    auto action_set_texture_graph_target      (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_add_node        (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_remove_node     (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_set_parameter   (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_set_arity       (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_set_expression  (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_ungroup         (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_connect         (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_disconnect      (const nlohmann::json& args) -> std::string;
    auto query_texture_graph_list_node_types  (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_export_png      (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_export_material (const nlohmann::json& args) -> std::string;
    auto query_texture_graph_memory           (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_bake_profile    (const nlohmann::json& args) -> std::string;
    auto action_compress_graph_texture        (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_select_nodes    (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_clipboard       (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_set_node_layout (const nlohmann::json& args) -> std::string;
    auto action_texture_graph_group_asset     (const nlohmann::json& args) -> std::string;
    auto action_open_geometry_graph_window    (const nlohmann::json& args) -> std::string;
    auto action_open_texture_graph_window     (const nlohmann::json& args) -> std::string;
    auto action_open_properties_window        (const nlohmann::json& args) -> std::string;
    auto query_scene_animations               (const nlohmann::json& args) -> std::string;
    auto action_set_animation_target          (const nlohmann::json& args) -> std::string;
    auto action_animation_playback            (const nlohmann::json& args) -> std::string;
    auto action_animation_edit_keyframe       (const nlohmann::json& args) -> std::string;
    auto action_animation_set_interpolation   (const nlohmann::json& args) -> std::string;
    auto action_animation_set_tangents        (const nlohmann::json& args) -> std::string;
    auto action_animation_create_key          (const nlohmann::json& args) -> std::string;
    auto action_animation_delete_key          (const nlohmann::json& args) -> std::string;
    auto query_scene_sequence                 (const nlohmann::json& args) -> std::string;
    auto action_sequence_edit                 (const nlohmann::json& args) -> std::string;
    auto action_set_ray_trace                 (const nlohmann::json& args) -> std::string;
    // set_ray_trace save_path, once the readback completed: sRGB-encodes the
    // pixels, writes the PNG and completes the reply.
    auto write_ray_trace_output(
        const std::string&    save_path,
        std::vector<uint8_t>& pixels,
        int                   width,
        int                   height,
        nlohmann::json        result
    ) -> std::string;
    auto action_set_ddgi                      (const nlohmann::json& args) -> std::string;
    auto action_set_indirect_diffuse          (const nlohmann::json& args) -> std::string;
    auto action_set_radiance_cascades         (const nlohmann::json& args) -> std::string;
    auto query_indirect_diffuse_stats         (const nlohmann::json& args) -> std::string;
    auto query_radiance_cascades_texels       (const nlohmann::json& args) -> std::string;
    auto query_sample_indirect_diffuse        (const nlohmann::json& args) -> std::string;
    auto query_reference_indirect_diffuse     (const nlohmann::json& args) -> std::string;
    auto execute_command        (const std::string& tool_name) -> std::string;

    erhe::commands::Commands& m_commands;
    App_context&              m_context;
    int                       m_port;

    // Lifecycle (start/stop, server creation/destruction, thread join).
    // Serializes start() / stop() against each other and against
    // ~Mcp_server so the m_http_server / m_server_thread pair cannot
    // be observed in a half-torn-down state.
    std::mutex                       m_lifecycle_mutex;
    std::unique_ptr<Mcp_http_server> m_http_server;
    std::thread                      m_server_thread;
    std::atomic<bool>                m_running{false};

    // Empty when no token file is configured; otherwise every /mcp request presents it (load_auth_token()).
    std::string                      m_auth_token;
    // Why the configured token file cannot be used; start() then refuses.
    std::string                      m_auth_token_error;

    // Maximum HTTP payload size (in bytes) accepted by httplib's POST
    // parser. Requests larger than this are rejected by httplib with
    // 413 before any handler runs.
    static constexpr std::size_t     k_max_payload_bytes = 1 * 1024 * 1024;

    // Maximum queue depth. Beyond this, handle_tools_call returns
    // JSON-RPC -32000 "server busy" instead of enqueuing.
    static constexpr std::size_t     k_max_queue_depth = 64;

    // How long a queued request may go without progress before
    // process_queued_requests drops it without mutating editor state, and
    // handle_tools_call answers its client "Request timed out". Both decide
    // on the request's Request_progress under its mutex, so they agree.
    // 5 s; on the deterministic clock 10 min, a guard against a hang: a check does not depend on the machine's speed.
    [[nodiscard]] static auto get_request_timeout() -> std::chrono::seconds;

    // Tool info cache
    std::mutex                  m_tools_mutex;
    std::vector<Mcp_tool_info>  m_tool_infos;

    // A request expires get_request_timeout() after its last progress (doc/agents/mcp_ui_driving.md
    // "Standing rules"); shared by the main thread and the HTTP thread that waits for it.
    class Request_progress
    {
    public:
        std::mutex                            mutex;
        std::chrono::steady_clock::time_point last_progress_at{std::chrono::steady_clock::now()};
        bool                                  abandoned{false}; // the client was answered "timed out"
        bool                                  running  {false}; // its handler runs on the main thread: it does not expire
    };

    // Request queue (populated by HTTP thread, drained by main thread)
    struct Queued_request
    {
        std::string                                   tool_name;
        nlohmann::json                                arguments;
        std::promise<std::string>                     result_promise;
        std::chrono::steady_clock::time_point         enqueued_at{std::chrono::steady_clock::now()};
        std::shared_ptr<Request_progress>             progress{std::make_shared<Request_progress>()};
        int                                           wait_frames_remaining{-1}; // wait_frames, main thread only; -1 before its first pass
    };
    // True (and the request marked abandoned) when it has gone get_request_timeout() without progress.
    [[nodiscard]] static auto expire_if_stalled(Request_progress& progress, std::chrono::steady_clock::time_point now) -> bool;
    // As expire_if_stalled; a request that has not expired is marked running until end_running.
    [[nodiscard]] static auto start_unless_stalled(Request_progress& progress, std::chrono::steady_clock::time_point now) -> bool;
    static void end_running(Request_progress& progress);
    void mark_current_request_progress();
    // Ends what the request left behind for its later passes; for a request that gets no further pass.
    void abandon_request(const Queued_request& request);
    // Drops the remaining events and releases the buttons and keys the gesture holds.
    void end_input_gesture_early();
    // Injects one event and follows it in m_input_pointer_state.
    void inject_tracked_input_event(const erhe::window::Input_event& event);
    // Answers a request that waits or steps without running it.
    void refuse_request (Queued_request& request, const std::string& reason);
    // stop(): answers every request nothing processes any more.
    void settle_all_requests();
    std::mutex                                       m_queue_mutex;
    std::vector<std::unique_ptr<Queued_request>>     m_request_queue;
    // True once process_queued_requests() has run: the main loop is
    // draining the queue, so a tools/call can be answered inside
    // get_request_timeout(). GET /health reports 200 only then (503
    // "starting" before), because the HTTP thread is up seconds before
    // the first frame and a client that treats "listening" as "ready"
    // has its first calls expire. Guarded by m_queue_mutex.
    bool                                             m_serving{false};
    // Set by stop(): no request is queued any more. Guarded by m_queue_mutex.
    bool                                             m_stopping{false};

    // One-frame request deferral (main thread only, no lock needed). A
    // handler that needs the editor to render a frame before it can produce
    // its result (capture_screenshot in the windowed build: it arms a
    // swapchain capture that the upcoming frame records) sets
    // m_defer_current_request instead of returning a result;
    // process_queued_requests then parks the request in m_deferred_requests
    // and re-runs it on the next frame's pass, ahead of newly queued
    // requests. The get_request_timeout() expiry check bounds repeated deferral
    // (e.g. a minimized window that never renders).
    bool                                             m_defer_current_request{false};
    std::vector<std::unique_ptr<Queued_request>>     m_deferred_requests;
    // The request being dispatched (main thread only): lets a deferring
    // handler tell its own re-run from a new call of the same tool.
    Queued_request*                                  m_current_request{nullptr};

    // drag_selection: one scripted Transform tool drag stepping one frame per
    // pass of its deferred request (main thread only).
    class Selection_drag_steps
    {
    public:
        const Queued_request* request        {nullptr};
        Transform_drag_kind   kind           {};
        glm::vec3             translation    {0.0f};
        glm::vec3             rotation_axis  {0.0f, 1.0f, 0.0f};
        float                 rotation_angle {0.0f}; // radians
        glm::vec3             center         {0.0f}; // rotate / scale
        glm::vec3             scale          {1.0f};
        int                   frame_count    {1};
        int                   frame          {0};
        bool                  release        {true};
        Surface_options       surface        {}; // translate drags only (D4.6)
        Surface_drag_direction surface_direction_mode{Surface_drag_direction::explicit_vector}; // U51
        float                 connector_snap_distance{0.0f}; // every kind (D3.13)
        Connector_snap_orientation connector_snap_orientation{Connector_snap_orientation::off}; // every drag kind (U50)
    };
    std::optional<Selection_drag_steps>              m_selection_drag_steps;
    // The deltas of the held drag_selection drag (release=false), which
    // action 'move' retargets and action 'release' ends.
    std::optional<Selection_drag_steps>              m_held_selection_drag;

    // physics_drag: one scripted Physics tool drag stepping one frame per
    // pass of its deferred request (main thread only).
    class Physics_drag_steps
    {
    public:
        const Queued_request* request    {nullptr};
        glm::vec3             start_goal {0.0f}; // grab point at drag start
        glm::vec3             end_goal   {0.0f}; // grab point goal after the last step
        int                   frame_count{1};
        int                   frame      {0};
        bool                  release    {true};
    };
    std::optional<Physics_drag_steps>                m_physics_drag_steps;

    // inject_input_events: one scripted input gesture, injecting the events of
    // one frame offset per pass of its deferred request (main thread only).
    // doc/agents/mcp_ui_driving.md: one gesture runs at a time, a second call
    // while this one steps is refused. The vectors are persistent scratch
    // a finished gesture clears them and keeps their capacity, so a
    // repeated gesture of the same size allocates nothing.
    class Input_gesture_steps
    {
    public:
        // Nothing is stepping when this is nullptr; it also tells this
        // request's own re-run from a new call of the tool.
        const Queued_request*                  request    {nullptr};
        std::vector<erhe::window::Input_event> events;       // injection order
        std::vector<int>                       event_frames; // frame offset of events[i]
        std::vector<Mcp_input_event_role>      event_roles;  // role of events[i]
        int                                    held_frames{0}; // frames a new click press was held back
        double                                 held_imgui_time{-1.0}; // ImGui time at the last held frame
        std::size_t                            next_event {0};
        int                                    frame      {0}; // frame offset of this pass
        int                                    last_frame {0}; // frame offset of the last event
        int                                    injected   {0};
        // The last event has been injected and the extra frame R4 promises is
        // being waited out.
        bool                                   tail_frame {false};

        void clear()
        {
            request = nullptr;
            events.clear();       // capacity kept
            event_frames.clear(); // capacity kept
            event_roles.clear();  // capacity kept
            held_frames = 0;
            held_imgui_time = -1.0;
            next_event = 0;
            frame      = 0;
            last_frame = 0;
            injected   = 0;
            tail_frame = false;
        }
    };
    Input_gesture_steps                              m_input_gesture_steps;

    // The pointer / modifier state the injected events have built up
    // (doc/agents/mcp_ui_driving.md). null_window reports no cursor position
    // and no modifiers of its own, so this is the only record of where an
    // injected pointer is; get_input_state reports it.
    class Input_pointer_state
    {
    public:
        float    x             {0.0f};
        float    y             {0.0f};
        bool     position_known{false};
        uint32_t button_mask   {0};
        uint32_t modifier_mask {0};
        // cursor_enter + window_focus have been injected once.
        bool     entered       {false};
    };
    Input_pointer_state                              m_input_pointer_state;

    // get_imgui_items / get_imgui_item_rect: the request that asked the host
    // for a recorded frame and is deferring until that frame is done (main
    // thread only). doc/agents/mcp_ui_driving.md.
    const Queued_request*                            m_imgui_recording_request{nullptr};

    // imgui_scroll_to_item: the request stepping through its three recorded
    // frames (identified by pointer and enqueue time, as a later request may
    // reuse the address), the phase it is in, the item's id and its entry
    // before the scroll.
    const Queued_request*                            m_imgui_scroll_to_item_request{nullptr};
    Imgui_scroll_to_item_phase                       m_imgui_scroll_to_item_phase  {Imgui_scroll_to_item_phase::find};
    uint32_t                                         m_imgui_scroll_to_item_id     {0}; // ImGuiID
    std::chrono::steady_clock::time_point            m_imgui_scroll_to_item_enqueued_at{};
    nlohmann::json                                   m_imgui_scroll_to_item_before;

    // What a gesture tool resolved before it recorded its events (the item
    // rectangle an imgui_* action aimed at). step_input_gesture() merges it
    // into the result of the gesture it belongs to.
    nlohmann::json                                   m_input_gesture_extra{nlohmann::json::object()};

    // capture_screenshot with annotate_imgui_items: one numbered rectangle,
    // in the ImGui host's pixels. Persistent scratch, cleared with capacity
    // kept.
    class Imgui_annotation
    {
    public:
        float x0    {0.0f};
        float y0    {0.0f};
        float x1    {0.0f};
        float y1    {0.0f};
        int   number{0};
    };
    std::vector<Imgui_annotation>                    m_imgui_annotations;
    float                                            m_imgui_annotation_display_width {0.0f};
    float                                            m_imgui_annotation_display_height{0.0f};
    // The capture_screenshot request whose annotations have been collected, so
    // a windowed capture (which defers again to read the pixels back) does not
    // ask for a second recorded frame.
    const Queued_request*                            m_screenshot_annotation_request{nullptr};
    // The number -> item table of that collection, reported in the result.
    nlohmann::json                                   m_screenshot_annotations{nlohmann::json::array()};

    // reset_editor_state has queued the close of every open scene and is
    // deferring itself until the scene list is empty (main thread only).
    bool                                             m_reset_pending{false};
    nlohmann::json                                   m_reset_counts;

    // Saved per-view shader debug modes for push_shader_debug /
    // pop_shader_debug (LIFO). Views that disappear between push and pop
    // (weak_ptr expired) are skipped on restore.
    class Saved_shader_debug
    {
    public:
        std::weak_ptr<Viewport_scene_view> scene_view;
        erhe::scene_renderer::Shader_debug shader_debug;
        float                              shader_debug_range;
    };
    std::vector<std::vector<Saved_shader_debug>>     m_shader_debug_stack;

    // sample_indirect_diffuse: the request whose irradiance query is queued
    // or in flight in Ddgi_renderer, deferring until the readback completes
    // (main thread only). enqueued_at tells its own re-run from a new request
    // allocated at the same address. The header holds the result fields
    // decided on the first pass.
    // set_ray_trace save_path: the request waiting for the render phase's
    // output readback, and the reply it completes.
    const Queued_request*                            m_ray_trace_save_request{nullptr};
    std::chrono::steady_clock::time_point            m_ray_trace_save_enqueued_at{};
    std::string                                      m_ray_trace_save_path;
    nlohmann::json                                   m_ray_trace_save_result;
    // get_cull_classification_check in flight (main thread only): the
    // request whose re-runs poll the scene's check, and its scene.
    const Queued_request*                            m_cull_check_request{nullptr};
    std::chrono::steady_clock::time_point            m_cull_check_enqueued_at{};
    std::string                                      m_cull_check_scene_name;
    // get_lod_selection in flight (main thread only), as above.
    const Queued_request*                            m_lod_selection_request{nullptr};
    std::chrono::steady_clock::time_point            m_lod_selection_enqueued_at{};
    std::string                                      m_lod_selection_scene_name;
    // get_lod_info in flight (main thread only), as above: the reply
    // without the drawn levels, the mesh, and the frame the first request
    // for its drawn levels (Lod_drawn_levels) was made in and the first
    // frame that served it (renewed every pass: every later frame has it).
    const Queued_request*                            m_lod_info_request{nullptr};
    std::chrono::steady_clock::time_point            m_lod_info_enqueued_at{};
    nlohmann::json                                   m_lod_info_reply;
    std::weak_ptr<erhe::scene::Mesh>                 m_lod_info_mesh;
    uint64_t                                         m_lod_info_mesh_id{0};
    std::weak_ptr<Scene_root>                        m_lod_info_scene_root;
    uint64_t                                         m_lod_info_request_frame{0};
    std::optional<uint64_t>                          m_lod_info_first_served{};
    // get_occlusion_check in flight (main thread only), as above.
    const Queued_request*                            m_occlusion_check_request{nullptr};
    // capture_fragment_invocations (doc/plans/shader_cost.md A2), as the occlusion check.
    const Queued_request*                            m_fragment_capture_request{nullptr};
    std::chrono::steady_clock::time_point            m_fragment_capture_enqueued_at{};
    std::chrono::steady_clock::time_point            m_occlusion_check_enqueued_at{};
    std::string                                      m_occlusion_check_scene_name;
    // get_light_cluster_check in flight (main thread only): the request
    // whose re-runs poll the GPU binner's check.
    const Queued_request*                            m_light_cluster_check_request{nullptr};
    std::chrono::steady_clock::time_point            m_light_cluster_check_enqueued_at{};
    const Queued_request*                            m_irradiance_query_request{nullptr};
    std::chrono::steady_clock::time_point            m_irradiance_query_enqueued_at{};
    nlohmann::json                                   m_irradiance_query_header;

    // reference_indirect_diffuse: same request tracking for the reference
    // irradiance query, which traces over several frames.
    const Queued_request*                            m_reference_query_request{nullptr};
    std::chrono::steady_clock::time_point            m_reference_query_enqueued_at{};
    nlohmann::json                                   m_reference_query_header;

    // get_radiance_cascades_texels: the request waiting for the raw atlas
    // readback of Radiance_cascades_renderer (main thread only), identified
    // like the irradiance query above; the texel list is validated on the
    // first pass and again against the layout the copy was made with.
    const Queued_request*                            m_rc_texels_request{nullptr};
    std::chrono::steady_clock::time_point            m_rc_texels_enqueued_at{};
    nlohmann::json                                   m_rc_texels_args;
    nlohmann::json                                   m_rc_field_texels_args;

    // render_scene_image: the offscreen capture chain of the pending request
    // (doc/editor/rendergraph.md "Scene image capture"), existing only while
    // that request defers until its readback completes (main thread only).
    // Same request identification as the irradiance query above; the header
    // holds the result fields decided on the first pass. When the request is
    // dropped (expired) m_scene_image_request is cleared and the capture is
    // released by release_abandoned_scene_image_capture() as soon as its
    // recorded copy has retired. batch refuses the tool up front.
    std::unique_ptr<Scene_image_capture>             m_scene_image_capture;
    const Queued_request*                            m_scene_image_request{nullptr};
    std::chrono::steady_clock::time_point            m_scene_image_enqueued_at{};
    nlohmann::json                                   m_scene_image_header;
    // lod_nodes: the scene whose draw lists capture the rendered frame's LOD
    // levels, and the requested nodes by Draw_list_object_id::index.
    std::shared_ptr<Scene_root>                      m_scene_image_lod_scene;
    std::vector<std::pair<uint32_t, std::string>>    m_scene_image_lod_nodes;
    // Explicit-range timer of every render_scene_image forward pass
    // ("render_scene_image forward pass"), created on the first request. It
    // outlives each capture: its result lands frames after the capture's
    // readback, and get_gpu_timers reads it.
    std::unique_ptr<erhe::graphics::Gpu_timer>       m_scene_image_forward_timer;

    // get_visible_entries: the id capture of the pending request, identified
    // and released like the render_scene_image capture above (main thread
    // only); the header holds the reply fields decided on the first pass.
    std::unique_ptr<Scene_id_capture>                m_scene_id_capture;
    const Queued_request*                            m_scene_id_request{nullptr};
    std::chrono::steady_clock::time_point            m_scene_id_enqueued_at{};
    nlohmann::json                                   m_scene_id_header;

    // Asynchronous scene saves (save_scene, prepare_scene,
    // save_scene_for_quest; doc/agents/mcp_server_usage.md "Saving scenes").
    // The tool hands the save to Scene_save_service and returns the job id
    // at once; the service's callbacks update the job, get_save_status reads it.
    // Returns the job's status object (state "pending").
    void set_save_request_id (std::uint64_t job_id, std::uint64_t request_id);
    auto queue_save          (Scene_save_job job, const char* tool, const std::shared_ptr<Scene_root>& scene_root, const std::filesystem::path& path, Scene_save_source_binding source_binding, Prepare_target target = Prepare_target{}) -> nlohmann::json;
    auto queue_prepare       (const nlohmann::json& args, Prepare_target target, const char* tool) -> std::string;
    void update_save_job     (std::uint64_t job_id, const nlohmann::json& fields);
    // get_prepared_status / drop_prepared_items: a status job reported like a save job.
    auto queue_prepared_status(const nlohmann::json& args, Prepared_drop drop, const char* tool) -> std::string;
    // Status of the most recent jobs (oldest dropped beyond
    // k_max_save_jobs); every access holds m_save_jobs_mutex.
    static constexpr std::size_t                     k_max_save_jobs{64};
    std::mutex                                       m_save_jobs_mutex;
    std::deque<nlohmann::json>                       m_save_jobs;
    // The running Export of a job, for its progress (R9.7).
    std::map<std::uint64_t, std::shared_ptr<const Scene_export>> m_running_exports;
    // The running store job of a job that runs no Scene_export (navigation_build), for its progress.
    std::map<std::uint64_t, std::shared_ptr<const Scene_service_job>> m_running_service_jobs;
    std::uint64_t                                    m_next_save_job_id{1};
    // Main thread: the Scene_save_service request of each kept job.
    std::map<std::uint64_t, std::uint64_t>           m_save_request_ids;
};

} // namespace editor
