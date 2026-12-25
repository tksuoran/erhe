#pragma once

#if defined(ERHE_XR_LIBRARY_OPENXR)
#include "app_message.hpp"
#include "renderers/programs.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "scene/headlamp.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_render_state.hpp"
#include "windows/status_line.hpp"
#include "xr/hand_tracker.hpp"
#include "xr/controller_visualization.hpp"
#include "xr/headset_view_resources.hpp"
#include "benchmark_driver.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_math/input_axis.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_rendergraph/rendergraph_node.hpp"
#include "erhe_renderer/view.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/content_wide_line_feed.hpp"
#include "erhe_scene_renderer/draw_list.hpp"
#include "erhe_scene_renderer/overdraw_counter.hpp"
#include "erhe_scene_renderer/joint_poses.hpp"
#include "erhe_xr/headset.hpp"

#include <array>
#include <chrono>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Gpu_timer;
    class Swapchain;
}
namespace erhe::imgui {
    class Imgui_host;
    class Imgui_windows;
}
namespace erhe::renderer {
    class Line_renderer_set;
    class Text_renderer;
}
namespace erhe::scene {
    class Camera;
    class Xformable; using Node = Xformable;
}
namespace erhe::scene_renderer {
    class Draw_list_scene;
    class Forward_renderer;
    class Mesh_memory;
    class Shadow_renderer;
}
namespace erhe::window {
    class Context_window;
}

struct Viewport_config_data;
struct Graphics_preset_entry;

namespace editor {

class App_context;
class Xr_perf_metric_plot;
class App_message_bus;
class App_rendering;
class App_settings;
class Composition_pass_views;
class Fly_camera_tool;
class Init_status_display;
class Headset_overdraw_visualization;
class Hud;
class Quad_view;
class Rendertarget_view;
class Scene_builder;
class Scene_root;
class Time;
class Time_context;
class Tools;

enum class Update_actions_result : unsigned int
{
    ok = 0,
    no_scene,
    unusable
};

class Controller_input
{;
public:
    glm::vec3 position     {0.0f, 0.0f, 0.0f};
    glm::vec3 direction    {0.0f, 0.0f, 0.0f};
    float     trigger_value{0.0f};
};

class Headset_view_node : public erhe::rendergraph::Rendergraph_node
{
public:
    Headset_view_node(erhe::rendergraph::Rendergraph& rendergraph, Headset_view& headset_view);
    ~Headset_view_node() override;

    // Implements Rendergraph_node
    // Adds the headset color passes' culling view of the frame
    // (Headset_view::add_render_cull_view()) before the frame's culling
    // classification.
    void pre_execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer) override;
    void execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer) override;

    // The XR fan-out ends + submits the frame cb mid-execution and
    // continues in fresh cbs (Xr_session::render_frame /
    // render_view_multiview), so this node's debug-label region must be
    // queue-level, not cb-level.
    auto submits_command_buffer() const -> bool override { return true; }

private:
    Headset_view& m_headset_view;
};

class Headset_camera_offset_move_command : public erhe::commands::Command
{
public:
    Headset_camera_offset_move_command(erhe::commands::Commands& commands, erhe::math::Input_axis& variable, char axis);

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    erhe::math::Input_axis& m_variable;
    char                    m_axis;
};

class Headset_view;

// Left thumbstick locomotion: forwards the stick value to
// Headset_view::set_locomotion_input(); the fixed step moves the camera root.
class Headset_locomotion_command : public erhe::commands::Command
{
public:
    Headset_locomotion_command(erhe::commands::Commands& commands, Headset_view& headset_view);

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Headset_view& m_headset_view;
};

class Headset_ray_mode_toggle_command : public erhe::commands::Command
{
public:
    Headset_ray_mode_toggle_command(erhe::commands::Commands& commands, Headset_view& headset_view);

    auto try_call() -> bool override;

private:
    Headset_view& m_headset_view;
};

// Logs the controller ray / head state on squeeze press and release.
// Bound to the analog squeeze_value action (Quest Touch has no
// squeeze/click), so press/release edges are recovered here with a
// 0.6 / 0.4 hysteresis. One instance per hand.
class Headset_ray_log_command : public erhe::commands::Command
{
public:
    Headset_ray_log_command(erhe::commands::Commands& commands, Headset_view& headset_view, const char* name, const char* hand);

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Headset_view& m_headset_view;
    const char*   m_hand;
    bool          m_is_active{false};
};

class Headset_view
    : public std::enable_shared_from_this<Headset_view>
    , public Scene_view
    , public Renderable
{
public:
    Headset_view(
        const Viewport_config_data&     viewport_config_data,
        erhe::commands::Commands&       commands,
        erhe::graphics::Device&         graphics_device,
        erhe::rendergraph::Rendergraph& rendergraph,
        erhe::window::Context_window&   context_window,
#if defined(ERHE_XR_LIBRARY_OPENXR)
        erhe::xr::Headset*              headset,
#endif
        App_context&                    context,
        App_rendering&                  app_rendering,
        App_settings&                   app_settings
    );
    // Defined out-of-line so the unique_ptr<Xr_perf_metric_plot> deleter
    // can see the full plot definition (instead of forcing every TU that
    // includes this header to also include xr_perf_metric_plot.hpp).
    ~Headset_view() override;

    // Homes the headset in a scene: the root camera, the pointer pick camera
    // and the controller visualization become content of scene_root, and the
    // headset renders that scene. The Editor homes the headset together with
    // the Hud and the Hotbar (Editor::home_tools(), doc/editor/tools.md
    // "Headset scene").
    void attach_to_scene(std::shared_ptr<Scene_root> scene_root, erhe::scene_renderer::Mesh_memory& mesh_memory);
    // The reverse of attach_to_scene(): takes the headset's own nodes and
    // the controller materials out of the scene and leaves the headset
    // sceneless (update_actions() idles, nothing renders) until the next
    // attach_to_scene(). M2. The eye cameras are owned by the render phase;
    // they follow the scene of the frame's render view
    // (Headset_view_resources::update()).
    void detach_from_scene();

    // Public API
    // Frame phases (doc/editor/render_thread.md section 2.2): wait_frame()
    // runs in M1, poll_events() and update_actions() in M2, begin_frame(),
    // render_headset() and end_frame() in R. wait_frame() waits only when
    // the previous M2's poll_events() succeeded (the session state it
    // applied is one frame old in M1). It returns the timing instead of
    // storing it, so the timing reaches R through the frame packet;
    // begin_frame() stores it as render-phase state, read by
    // render_headset().
    [[nodiscard]] auto wait_frame    () -> erhe::xr::Frame_timing;
    auto begin_frame   (const erhe::xr::Frame_timing& frame_timing) -> bool;
    auto poll_events   () -> bool;
    // Requires a waited frame (frame_timing.wait_ok), not a begun one:
    // xrSyncActions and the view pose use the wait's predicted display time.
    // ok: the frame renders the headset scene; no_scene: the session is
    // fine but the headset is not homed in a scene yet (the frame renders
    // the loading screen or nothing - not a reason to throttle the loop);
    // unusable: the frame cannot be used (events, wait or actions failed).
    auto update_actions(const erhe::xr::Frame_timing& frame_timing) -> Update_actions_result;
    // M2, after the fixed steps (which move the camera root: locomotion,
    // travel) and before the commands tick: poses everything that hangs off
    // this frame's world_from_stage - the root camera (with the eye frustum,
    // cull planes and PVS query box), the controller hover ray and the
    // controller visualization - so they agree with the eye cameras the
    // render phase poses from the same offset. Nothing on frames
    // update_actions() did not accept.
    void update_poses();
    // M2, every frame under OpenXR, after the message bus pump and the
    // scenes' render settings snapshot (whether or not the frame was waited,
    // the headset is attached to a scene or the head pose located): copies
    // this frame's Render_view (scene root and root camera, which
    // update_poses() posed). The render phase reads it: the headset's
    // Shadow_render_node, which the rendergraph runs every frame, and
    // render_headset(), which renders its scene root. Without a scene there
    // is no root camera; the copy then carries no scene root and no camera,
    // and the shadow node renders nothing.
    void prepare_render_view();
    // M2 of a rendered frame, after prepare_render_view(): announces the hovered view, and records the tools whose state the
    // ImGui windows change beside the render phase (doc/editor/render_thread.md section 2.2).
    void prepare_tools();
    // Prepare phase, after the frame's composition was prepared (the last M2
    // step: transforms, hover and selection final, draw lists flushed): the
    // frame's edge-line feed of the wide-line passes
    // (App_rendering::prepare_wide_line_feed()) into the frame's slot, which
    // render_headset() queues. The feed reads the meshes, the main thread's
    // state (their LOD variants and levels), so it is made here rather than
    // in the render phase.
    void prepare_wide_line_feed(uint64_t frame_index, std::size_t frames_in_flight, int64_t host_system_time_ns);
    auto render_headset(erhe::graphics::Command_buffer& command_buffer) -> bool;
    // Render phase, the rendergraph node's pre-execute hook (before the
    // frame's culling classification): adds the culling view of the
    // headset's color passes - the planes M2 built for this frame
    // (prepare_cull_planes()) - to the view set of the headset scene's draw
    // list scene, for render_headset()'s contexts
    // (Render_context::immediate_cull_view; doc/plans/culling.md "Headset
    // passes"). Adds nothing (the passes draw unculled) when the frame does
    // not render, the Render_settings::headset_culling session switch is
    // off, the draw lists are off, or M2 built no planes for the frame.
    void add_render_cull_view();

    void end_frame                ();
    void request_renderdoc_capture();

    // Controller ray modes: aim mode (default) starts the ray at the
    // controller aim pose; head-attached mode starts it at a fixed point in
    // head space (6.5 cm above the right eye), while the ray direction
    // still follows the controller orientation. Toggled by thumbstick /
    // trackpad click on either controller.
    void toggle_controller_ray_mode();
    [[nodiscard]] auto is_head_attached_ray_mode() const -> bool;

    // Diagnostic dump of the head pose, eye poses, control ray, and hover /
    // gizmo ray-stop state, triggered by squeeze press and release (see
    // Headset_ray_log_command) so a problematic configuration can be
    // captured from inside the headset.
    void log_controller_ray_state(const char* hand, const char* edge);

    // M2, once per fixed step: applies the camera offset input axes and the
    // left thumbstick locomotion to the camera root.
    void update_fixed_step(const Time_context& time_context);

    // Camera root: where the XR stage space sits in the headset scene's
    // world. world_from_stage = translate(position). Every
    // stage-space XR pose (head, eyes, controllers) is mapped to world
    // through it; the quad composition layers map back with its inverse.
    [[nodiscard]] auto get_world_from_stage() const -> glm::mat4;
    [[nodiscard]] auto get_stage_from_world() const -> glm::mat4;
    // The only write of the camera root position (locomotion, travel, the
    // Y / X buttons): re-poses the registered quad composition layers.
    void translate_camera_root(const glm::vec3& world_delta);
    // World-space point on the camera root's floor (stage y = 0) under the
    // head; empty while the head pose is not located.
    [[nodiscard]] auto get_user_floor_position_in_world() const -> std::optional<glm::vec3>;
    // Left thumbstick value (x = strafe right, y = forward), from
    // Headset_locomotion_command.
    void set_locomotion_input(const glm::vec2& value);

    // Benchmark mode (doc/plans/quest_performance.md "Benchmark mode"; main
    // thread, before the frame loop). From then on the controllers do not
    // affect the frame: no controller pointer hover, no quad layer hover, no
    // ID pick pass, no controller ray, no XR input events injected, and the
    // controller visualization is hidden. xrSyncActions still runs.
    // display_refresh_rate_hz, when set, is requested through
    // XR_FB_display_refresh_rate once the session runs. passthrough replaces
    // the per-frame passthrough reconcile's sky / passthrough_fb decision
    // for the whole run.
    void enable_benchmark_mode(std::optional<float> display_refresh_rate_hz, Benchmark_passthrough passthrough);
    // Main thread, M1 before wait_frame(): the head pose the frame renders
    // from (stage space; erhe::xr::Headset::set_head_pose_override()).
    void set_benchmark_head_pose(const glm::vec3& position, const glm::quat& orientation);
    // Main thread, end of the frame: whether this frame's update_actions()
    // succeeded (the frame can render), whether the benchmark's refresh rate
    // request was refused, and the XR performance levels applied so far with
    // the number of thermal step-downs (XR_EXT_performance_settings level
    // values; -1 unset, -2 never applied).
    [[nodiscard]] auto is_update_actions_ok                   () const -> bool;
    // Why the benchmark's refresh rate request failed (not offered by the
    // runtime, or refused), empty when it did not fail.
    [[nodiscard]] auto get_benchmark_display_refresh_rate_failure() const -> const std::string&;
    [[nodiscard]] auto get_applied_cpu_performance_level      () const -> int;
    [[nodiscard]] auto get_applied_gpu_performance_level      () const -> int;
    [[nodiscard]] auto get_thermal_step_down_count            () const -> int;

    // Implements Scene_view
    auto get_shader_debug      () const -> erhe::scene_renderer::Shader_debug override;
    void set_shader_debug      (erhe::scene_renderer::Shader_debug shader_debug) override;
    auto get_shader_debug_range() const -> float override;
    void set_shader_debug_range(float range) override;
    // Overdraw visualization of the headset (doc/plans/overdraw_visualization.md
    // "Headset"): the multiview path's content passes count, and a heat map
    // pass covers the eye images before the overlay passes. Main thread; the
    // prepare phase copies mode and max count into the frame's slot
    // (prepare_render_view()), the render phase reads the slot.
    auto get_overdraw_mode     () const -> Overdraw_mode override;
    auto is_overdraw_supported () const -> bool override;
    void queue_overdraw_mode   (Overdraw_mode mode) override;
    auto get_overdraw_max_count() const -> uint32_t override;
    void set_overdraw_max_count(uint32_t max_count) override;
    void set_overdraw_mode     (Overdraw_mode mode);


    // Main thread, end of editor init: the init screen becomes the loading
    // screen. While the headset has no scene (the startup scene loads) the
    // render phase renders it (Init_status_display::render_xr_multiview())
    // instead of an empty frame; homing the headset in a scene
    // (attach_to_scene()) releases it once the frames in flight completed.
    // file_name names the scene being loaded; a failed load of it
    // (Asset_load_failed_message), or no load in flight and still no scene,
    // turns the screen into the could-not-load report.
    void set_loading_screen    (std::unique_ptr<Init_status_display> loading_screen, std::string_view file_name, App_message_bus& app_message_bus);
    // Any thread: the newest retired counted frame's statistics; height is
    // the views' rows together (view count x eye image height).
    [[nodiscard]] auto get_overdraw_statistics() const -> erhe::scene_renderer::Overdraw_statistics override;
    auto get_camera            () const -> std::shared_ptr<erhe::scene::Camera> override;
    // The head-space rectangle on the plane z = -depth that every eye sees
    // (left / right in x, up / down in y, meters); false before the eye views are located.
    auto get_binocular_extents_at_depth(float depth, erhe::scene::Projection::Fov_sides& out_extents) const -> bool;
    auto get_projection_scale (float view_distance) const -> float                                override;
    auto get_shadow_render_node() const -> Shadow_render_node*                  override;
    auto get_rendergraph_node  () -> erhe::rendergraph::Rendergraph_node*       override;

    // The headset's part of the Scene Control window (OpenXR only).
    void scene_control_imgui(erhe::imgui::Imgui_host* imgui_host);
    [[nodiscard]] auto get_headlamp_cast_shadow() const -> bool { return m_headlamp.get_cast_shadow(); }
    [[nodiscard]] auto get_headlamp() -> Headlamp& { return m_headlamp; }

    void add_finger_input(const Finger_point& finger_point);

    [[nodiscard]] auto finger_to_viewport_distance_threshold() const -> float;
    [[nodiscard]] auto get_headset                          () const -> erhe::xr::Headset*;
    [[nodiscard]] auto get_root_node                        () const -> std::shared_ptr<erhe::scene::Node>;
    [[nodiscard]] auto is_active                            () const -> bool;

    // Mode-dependent world-space ray origin for the given controller aim
    // pose: the aim pose position (aim mode) or the head-lamp point above
    // the headset (head-lamp mode). Camera offset is already applied.
    // Public so quad-based UI (Rendertarget_imgui_host's OpenXR pointer)
    // intersects with the same ray the user sees.
    [[nodiscard]] auto get_controller_ray_origin(const erhe::xr::Xr_action_pose& pose) const -> glm::vec3;
    // World-space direction of the controller ray (the aim pose's -Z).
    [[nodiscard]] auto get_controller_ray_direction(const erhe::xr::Xr_action_pose& pose) const -> glm::vec3;

    // World-space transform of the physical controller aim pose (right hand
    // when located, else left; camera offset applied) - explicitly
    // independent of the controller ray mode, unlike get_world_from_control().
    // Rigid drags (e.g. the Hud grab) follow this so pushing / pulling the
    // controller moves the dragged object even in head-attached ray mode,
    // where the control-ray origin only moves with the head.
    [[nodiscard]] auto get_world_from_controller() const -> std::optional<glm::mat4>;

    // Path-B quad composition layers (Quad_view) have no scene mesh, so the
    // raytrace / ID-render pickers can never produce a rendertarget hover
    // for them. Registered quad views are ray-tested analytically each frame
    // (update_quad_layer_hover) and merged into the rendertarget hover slot.
    // Quad_view registers itself only when it uses a composition layer.
    void register_quad_view  (Quad_view* quad_view);
    void unregister_quad_view(Quad_view* quad_view);
    // The control ray belongs to something else than this quad: a nearer quad, a nearer gizmo handle, or a held drag.
    [[nodiscard]] auto is_quad_view_covered(const Rendertarget_view& quad_view) const -> bool;

    void render(const Render_context&) override;

private:
    [[nodiscard]] auto get_headset_view_resources(erhe::xr::Render_view& render_view, const std::shared_ptr<erhe::scene::Node>& scene_root_node) -> std::shared_ptr<Headset_view_resources>;
    // Multiview path uses one Headset_view_resources per view slot. The
    // per-eye fallback path matches by color_texture, but on the
    // multiview path every Render_view has color_texture = nullptr (the
    // shared layered swapchain is exposed via Render_views_frame::shared_*),
    // so a color-texture lookup would collapse all eyes onto the same
    // resources object and both eyes would share one Camera/Node.
    [[nodiscard]] auto get_multiview_view_resources(erhe::xr::Render_view& render_view, const std::shared_ptr<erhe::scene::Node>& scene_root_node) -> std::shared_ptr<Headset_view_resources>;

    // The persisted headset scene (editor_settings.json, "Headset" scene
    // view) names the scene to home the global tools in once it is open:
    // queues a Home_tools_message instead of pointing this view at the scene
    // alone, so the headset's nodes and the Hud / Hotbar always share the
    // scene the headset renders.
    auto resolve_pending_scene_and_camera() -> bool override;
    void setup_root_camera();
    // Prepare phase: the loading screen's progress line from the startup
    // load's live handle.
    void update_loading_screen();
    void show_loading_failure(const std::string& reason);
    void setup_pointer_pick_camera();
    void update_camera_node();
    void update_pointer_context_from_controller();

    // Merge control-ray hits on registered quad composition layers into the
    // rendertarget hover slot (mesh-less Hover_entry: valid + position +
    // normal only). Runs from update_pointer_context_from_controller() after
    // the raytrace / grid hover passes.
    void update_quad_layer_hover();
    // A long press of the right A logs what the control ray meets (doc/editor/tools.md "Pointer trace").
    void update_pointer_trace();
    [[nodiscard]] auto get_ui_quad_distance() const -> std::optional<float> override;
    void set_clip_quads      (std::span<erhe::renderer::View> views, const glm::mat4& world_from_head) const;
    void log_pointer_trace   () const;
    // A long press of the left trigger asks the PC for an image of the headset (doc/editor/tools.md "Headset capture").
    void update_capture_request();
    void log_quad_layers       () const;

    // Combined stereo frustum - the single union-of-eye-views implementation.
    // OpenXR has no API for a single frustum bounding both eyes, so the
    // headset builds one from the per-eye views: update_camera_node() locates
    // the current frame's views early (Headset::locate_views, valid after
    // begin_frame() and before the rendergraph runs),
    // cache_combined_eye_frustum() reduces them to the union of the eye
    // frusta's angular extents in head space (each eye's corner rays rotated
    // by inverse(head_orientation) * eye orientation, so canted eye views are
    // covered), and update_root_camera_projection() applies that to
    // m_root_camera as a perspective_xr projection. This is the same frame
    // the shadow node fits, with no latency. If a locate fails, the last
    // good frustum is kept (m_combined_eye_fov_valid stays set).
    //
    // The union is published to clients ONLY through Scene_view::get_camera()
    // (m_root_camera): the shadow fit, the hotbar placement and the transform
    // tool's off-screen indicator all consume it there. Do not add another
    // per-eye reduction; extend this one if a client needs more. It also keeps
    // the eye frusta in head space for get_binocular_extents_at_depth().
    void cache_combined_eye_frustum(
        std::span<const erhe::xr::Render_view> views,
        const glm::vec3&                       head_position,
        const glm::quat&                       head_orientation
    );
    void update_root_camera_projection();
    // M2, after update_root_camera_projection(): the world-space planes of
    // the headset color passes' culling view of the prepared frame, from the
    // combined eye frustum about the head pose world_from_head, padded by
    // the angular and positional margins in headset_view.cpp (the R-side
    // re-locate of the eye views must never see an entry this view
    // rejects), into the frame's slot of m_cull_planes_slots. Writes nothing
    // before the first combined frustum; add_render_cull_view() then adds
    // no view for the frame.
    void prepare_cull_planes(const glm::mat4& world_from_head);
    // Prepare phase, after prepare_cull_planes() in a frame whose eye views
    // were located: the culling view's PVS query box (the located eye
    // positions, world_from_root placing them, grown by the query margin)
    // into the frame's planes slot, registered with the headset scene's
    // draw lists for page streaming. Multiview path only.
    void prepare_pvs_query(const glm::mat4& world_from_root);

    // VR skinned-mesh picking. The raytrace BVH used by
    // update_hover_with_raytrace() is rest-pose only, so it cannot pick the
    // GPU-skinned (posed) surface the user sees. update_id_render() drives
    // the Id_renderer once per frame from a dedicated single-view camera
    // placed at the controller aim pose (looking down the control ray);
    // update_hover_with_id_render() reads the resulting ID buffer at the
    // ray (the framebuffer centre) and merges the hit into the matching
    // hover slot. Mirrors the desktop hybrid picker in Viewport_scene_view.
    void update_id_render(erhe::graphics::Command_buffer& command_buffer);
    void update_hover_with_id_render();
    [[nodiscard]] auto get_pick_position_in_world(float depth) const -> std::optional<glm::vec3>;

    // Per-frame scratch of render_headset(), cleared at use so the capacity
    // is kept: one camera view input and one debug renderer view per eye.
    std::vector<erhe::scene::Camera_snapshot>            m_view_camera_snapshots; // per eye, captured in the render phase (the headset owns its eye cameras)
    std::vector<erhe::scene_renderer::Camera_view_input> m_view_inputs;
    std::vector<erhe::renderer::View>                    m_debug_views;
    // prepare_wide_line_feed(): one per frame in flight, sized once.
    class Wide_line_feed_slot
    {
    public:
        uint64_t                                     frame_index{0};
        erhe::scene_renderer::Content_wide_line_feed feed;
    };
    std::vector<Wide_line_feed_slot>                     m_wide_line_feed_slots;
    erhe::math::Input_axis                               m_translate_x;
    erhe::math::Input_axis                               m_translate_y;
    erhe::math::Input_axis                               m_translate_z;
    glm::vec3                                            m_camera_offset{0.0f, 0.0f, 0.0f}; // camera root position in world
    glm::vec2                                            m_locomotion_input{0.0f, 0.0f};
    Headset_locomotion_command                           m_locomotion_command;
    Headset_camera_offset_move_command                   m_offset_x_command;
    Headset_camera_offset_move_command                   m_offset_y_command;
    Headset_camera_offset_move_command                   m_offset_z_command;
    Headset_ray_mode_toggle_command                      m_ray_mode_toggle_command;
    Headset_ray_log_command                              m_ray_log_left_command;
    Headset_ray_log_command                              m_ray_log_right_command;
    bool                                                 m_head_attached_ray_mode{false};
    // Set once by enable_benchmark_mode() before the frame loop; read by M2
    // and R afterwards.
    bool                                                 m_benchmark_mode{false};
    std::optional<float>                                 m_benchmark_display_refresh_rate_hz{};
    Benchmark_passthrough                                m_benchmark_passthrough{Benchmark_passthrough::off};
    bool                                                 m_benchmark_display_refresh_rate_requested{false};
    std::string                                          m_benchmark_display_refresh_rate_failure;

    // Quad composition layers to hover-test (see register_quad_view()).
    std::vector<Quad_view*>                              m_quad_views;
    std::optional<std::chrono::steady_clock::time_point> m_next_pointer_trace; // while A is held
    std::optional<std::chrono::steady_clock::time_point> m_capture_hold_start; // while the left trigger is held
    bool                                                 m_capture_requested{false}; // by this hold
    int                                                  m_capture_serial{0};
    std::vector<erhe::renderer::View>                    m_prepare_debug_views; // scratch of prepare_tools(), capacity kept
    std::optional<float>                                 m_quad_ray_distance; // to the nearest quad on the control ray, seen or not
    Quad_view*                                           m_hovered_quad_view{nullptr}; // the nearest one on the control ray

    App_context&                                         m_app_context;
    erhe::window::Context_window&                        m_context_window;
    std::shared_ptr<Headset_view_node>                   m_rendergraph_node;
    std::shared_ptr<Shadow_render_node>                  m_shadow_render_node;
#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::xr::Headset*                                   m_headset;
#endif
    std::unique_ptr<erhe::graphics::Render_pass>         m_mirror_mode_window_render_pass;
    // GPU time of the multiview color pass (the pass object is per frame,
    // so the timer is an explicit range around it) and of the wide-line /
    // debug-line compute dispatches before it.
    std::unique_ptr<erhe::graphics::Gpu_timer>           m_multiview_gpu_timer;
    std::unique_ptr<erhe::graphics::Gpu_timer>           m_multiview_compute_gpu_timer;
    // Overdraw (main thread: mode, max count; one slot per frame in flight
    // written by prepare_render_view(); render phase: the count buffer and
    // the heat map pass, created on first use).
    class Frame_settings_slot
    {
    public:
        uint64_t      frame_index       {0};
        Overdraw_mode mode              {Overdraw_mode::off};
        uint32_t      max_count         {8};
        bool          scene_object_hits {true};
        std::optional<std::size_t> tools_frame_slot; // of the Debug_renderer, recorded by prepare_tools()
    };
    // Controller ray hit testing time (doc/editor/tools.md "Headset
    // controller ray"): accumulated per frame, logged every 10 s while the
    // scene object hits are on. One instance per thread: the prepare phase
    // hit tests, the render phase records the ID pick pass.
    class Hit_test_timing
    {
    public:
        void add  (double microseconds);
        void reset();
        // Logs and restarts the window when 10 s have passed.
        void log_if_due(const char* what);

        double                                total_us    {0.0};
        double                                max_us      {0.0};
        uint64_t                              frame_count {0};
        std::chrono::steady_clock::time_point window_start{};
        bool                                  started     {false};
    };
    Overdraw_mode                                        m_overdraw_mode{Overdraw_mode::off};
    uint32_t                                             m_overdraw_max_count{8};
    std::vector<Frame_settings_slot>                     m_frame_settings_slots;
    // Main thread: whether the controller ray hit tests 3D scene objects
    // (content raytrace + skinned ID pick); the Scene Control window's checkbox.
    bool                                                 m_controller_scene_object_hits{true};
    // Loading screen (set_loading_screen()): rendered by the render phase
    // while the headset has no scene; released by the prepare phase at
    // m_loading_screen_release_frame.
    Status_line                                          m_status_line; // top of the Scene Control window
    std::unique_ptr<Init_status_display>                 m_loading_screen;
    std::optional<uint64_t>                              m_loading_screen_release_frame;
    std::string                                          m_loading_file_name;
    bool                                                 m_loading_failed_shown{false};
    uint64_t                                             m_loading_screen_frame_count{0}; // prepare phases since set_loading_screen()
    std::string                                          m_loading_status_line;           // the status line shown, to set it on change only
    erhe::message_bus::Subscription<Asset_load_failed_message> m_asset_load_failed_subscription; // while the loading screen is up
    // Carried by the root camera (head space), 15 cm above the eye midpoint.
    Headlamp                                             m_headlamp{m_app_context};
    Hit_test_timing                                      m_hit_test_timing;      // prepare phase
    Hit_test_timing                                      m_id_pick_timing;       // render phase
    erhe::scene_renderer::Overdraw_view_state            m_overdraw_view_state;
    std::unique_ptr<Headset_overdraw_visualization>      m_overdraw_visualization;
    std::shared_ptr<erhe::scene::Node>                   m_root_node; // scene root node
    // The headset's own prim: a Camera is an Xformable (C5), so the headset
    // pose is set on the camera itself.
    std::shared_ptr<erhe::scene::Camera>                 m_root_camera;
    // Combined eye frustum cache (see cache_combined_eye_frustum). Filled from
    // the located per-eye Render_views during render, applied to m_root_camera
    // at the next frame's update_camera_node(). Until the first eye views are
    // located, m_combined_eye_fov_valid is false and m_root_camera keeps the
    // setup_root_camera() default.
    erhe::scene::Projection::Fov_sides                   m_combined_eye_fov_sides{-0.6f, 0.6f, 0.6f, -0.6f};
    float                                                m_combined_eye_z_near{0.03f};
    // The largest per-eye projection scale of the located eye views (eye
    // height / (tan(up) - tan(down))), 0 before one is known
    // (cache_combined_eye_frustum()); the culling view's Lod_view scale.
    float                                                m_combined_eye_projection_scale{0.0f};
    float                                                m_combined_eye_z_far {200.0f};
    bool                                                 m_combined_eye_fov_valid{false};
    std::size_t                                          m_combined_eye_view_count{0};
    // The located eye frusta in head space (cache_combined_eye_frustum()).
    class Head_space_eye_frustum
    {
    public:
        glm::vec3                position;
        std::array<glm::vec3, 4> corner_directions; // left-up, right-up, left-down, right-down
    };
    static constexpr std::size_t                         s_max_head_space_eye_frusta{4};
    std::array<Head_space_eye_frustum, s_max_head_space_eye_frusta> m_head_space_eye_frusta{};
    std::size_t                                          m_head_space_eye_frustum_count{0};
    // Reused scratch for the early per-frame view locate (cleared + refilled by
    // Headset::locate_views; persists only to keep its capacity across frames).
    std::vector<erhe::xr::Render_view>                   m_located_eye_views;
    // The headset color passes' culling planes of one frame
    // (prepare_cull_planes()): the four padded side planes of the union eye
    // frustum, inward facing, world space (n . x + w >= 0 inside). No near
    // or far plane: the side planes are the ones that cull. The occlusion
    // test's near plane (same convention): beyond every eye's near plane
    // wherever that eye sees (Draw_list_scene::add_occlusion_view()); none
    // when a padded side is too wide to bound the eyes' near regions.
    // view_count: the located eye views.
    class Cull_planes
    {
    public:
        uint64_t                 frame_index{std::numeric_limits<uint64_t>::max()};
        uint32_t                 plane_count{0};
        std::array<glm::vec4, 4> planes     {};
        std::optional<glm::vec4> occlusion_near_plane{};
        std::size_t              view_count {0};
        // PVS query box (prepare_pvs_query()); min > max is no query.
        glm::vec3                pvs_query_min{ 0.0f};
        glm::vec3                pvs_query_max{-1.0f};
        // The level of detail selection inputs of the culling view
        // (doc/plans/lod_gpu_selection.md section 7): the head origin and
        // the per-eye projection scale, so both eyes select the same level;
        // none before an eye projection scale is known.
        std::optional<erhe::scene_renderer::Lod_view> lod_view{};
    };
    // One per frame in flight, indexed by frame index modulo their count:
    // M2 of frame N fills slot N, R of frame N reads it
    // (add_render_cull_view()); sized at construction.
    std::vector<Cull_planes>                             m_cull_planes_slots;
    // Render-phase state: the culling view add_render_cull_view() added for
    // m_render_cull_frame_index, in m_render_cull_draw_list_scene's view set
    // (none: unculled), read by render_headset() in the same frame.
    uint64_t                                             m_render_cull_frame_index{std::numeric_limits<uint64_t>::max()};
    const erhe::scene_renderer::Draw_list_scene*         m_render_cull_draw_list_scene{nullptr};
    erhe::scene_renderer::Cull_view                      m_render_cull_view{erhe::scene_renderer::Cull_view::none};
    // Render-phase state of the same frame: the multiview color passes'
    // per-pass culling views, GPU command selections and occlusion view
    // (App_rendering::add_immediate_composer_cull_views(), in
    // add_render_cull_view()), indexed like the composer's passes; empty
    // when the frame has no culling view. Capacity kept.
    std::vector<Composition_pass_views>                  m_render_pass_views;
    // Single-view camera positioned at the controller aim pose each frame,
    // used solely to drive the Id_renderer for skinned-mesh picking (see
    // update_id_render). Not flagged visible / show_in_ui -- it is never
    // composited, only used as a projection source.
    std::shared_ptr<erhe::scene::Camera>                 m_pointer_pick_camera;
    // The scene's posed joints as this view captured them after its own
    // update_node_transforms() in the render phase (the headset still
    // records against poses located in R; doc/editor/render_thread.md section 2.2).
    erhe::scene_renderer::Joint_poses                    m_render_joint_poses;
    // update_id_render(): the scene's SDF draws, cleared after each use (capacity kept).
    std::vector<Sdf_raymarch_draw>                       m_sdf_id_draws;
    std::vector<std::shared_ptr<Headset_view_resources>> m_view_resources;
    // Indexed by Render_view::slot; entries are created lazily on first
    // use. Disjoint from m_view_resources so the per-eye fallback path
    // and the multiview path do not stomp on each other if a session
    // switches modes (e.g. during shader reloads).
    std::vector<std::shared_ptr<Headset_view_resources>> m_multiview_view_resources;
    std::unique_ptr<Controller_visualization>            m_controller_visualization;
    // One-shot XR_FB_render_model fetch: set once load_render_models() has
    // run (needs a running session + the frame command buffer).
    bool                                                 m_controller_render_models_loaded{false};
    std::vector<Finger_point>                            m_finger_inputs;

    // TODO Shader_debug selection
    //Shader_stages_variant                                m_shader_stages_variant{Shader_stages_variant::not_set};    
    int                                                  m_selected_shader_debug{0};
    float                                                m_shader_debug_range{1.0f};

    float                                                m_finger_to_viewport_distance_threshold{0.1f};

    bool                                                 m_poll_events_ok{true};  // true until the first M2 poll: the init pump already polled, so frame 1's xrWaitFrame runs
    bool                                                 m_update_actions_ok{false};
    bool                                                 m_request_renderdoc_capture{false};
    bool                                                 m_renderdoc_capture_started{false};
    // Latched at construction from Xr_session::is_multiview_enabled().
    // When true, render_headset() drives Xr_session::render_frame_multiview()
    // (single shared layered swapchain, single render pass with view_mask =
    // 0b11) instead of the per-eye render_frame() loop. The multiview
    // callback drives forward composition, content wide lines, and
    // debug lines through the multiview pipeline pair so all three
    // appear in both eyes from one render pass; mirror mode is still gated
    // to the per-eye path. The ID pick pass (update_id_render) is single-
    // view and runs once per frame regardless of this flag.
    bool                                                 m_use_multiview{false};
    // Render-phase state: written by begin_frame() and reset by
    // render_headset(), both in R.
    erhe::xr::Frame_timing                               m_frame_timing{};
    uint64_t                                             m_frame_number{0};

    // Last XR_PERF_SETTINGS_LEVEL_*_EXT value (or -1 for unset) actually
    // sent to xrPerfSettingsSetPerformanceLevelEXT. Tracked here so the
    // editor only re-applies when the configured level changes.
    int                                                  m_applied_cpu_level{-2};
    int                                                  m_applied_gpu_level{-2};
    int                                                  m_thermal_step_down_count{0};

    // One Plot per XR_FB_performance_metrics counter the runtime exposed.
    // Allocated lazily after the session is up; registered with the
    // Performance window. Unregistered + destroyed in ~Headset_view.
    std::vector<std::unique_ptr<Xr_perf_metric_plot>>    m_xr_perf_metric_plots;
    bool                                                 m_xr_perf_plots_registered{false};
};

}
#else
#   include "xr/null_headset_view.hpp"
#endif
