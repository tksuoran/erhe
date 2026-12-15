#pragma once

#include "time.hpp"
#include "operations/scene_settings_edit.hpp"
#include "tools/tool.hpp"
#include "tools/tool_window.hpp"
#include "scene/frame_controller.hpp"
#include "scene/headlamp.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_imgui/windows/graph.hpp"
#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_imgui/windows/graph_plotter.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_window/window_event_handler.hpp" // keycode

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <deque>
#include <memory>
#include <random>
#include <vector>

namespace erhe::commands { class Commands; }
namespace erhe::imgui    { class Imgui_windows; }
namespace erhe::scene    { class Camera; }

struct Camera_controls_config;

namespace editor {

class App_message_bus;
class Fly_camera_tool;
class Tools;
class Scene_views;

class Jitter
{
public:
    Jitter();

    void imgui();
    void sleep();

private:
    bool                               m_enabled{false};
    int                                m_min{0};
    int                                m_max{0};
    std::random_device                 m_random_device;
    std::default_random_engine         m_random_engine;
    std::uniform_int_distribution<int> m_distribution;
};

class Fly_camera_turn_command : public erhe::commands::Command
{
public:
    Fly_camera_turn_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    App_context& m_context;
};

class Fly_camera_tumble_command : public erhe::commands::Command
{
public:
    Fly_camera_tumble_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    App_context& m_context;
};

class Fly_camera_track_command : public erhe::commands::Command
{
public:
    Fly_camera_track_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready() override;
    auto try_call () -> bool override;

private:
    App_context& m_context;
};

class Fly_camera_zoom_command : public erhe::commands::Command
{
public:
    Fly_camera_zoom_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    App_context& m_context;
};

class Fly_camera_frame_command : public erhe::commands::Command
{
public:
    Fly_camera_frame_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

// Bound to both the press and the release of a key: the press starts the
// movement, the release stops it.
class Fly_camera_move_command : public erhe::commands::Command
{
public:
    Fly_camera_move_command(
        erhe::commands::Commands&      commands,
        App_context&                   context,
        std::string_view               name,
        Variable                       variable,
        erhe::math::Input_axis_control control
    );

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    App_context&                   m_context;
    Variable                       m_variable;
    erhe::math::Input_axis_control m_control;
};

class Fly_camera_active_axis_float_command : public erhe::commands::Command
{
public:
    Fly_camera_active_axis_float_command(
        erhe::commands::Commands& commands,
        App_context&              context,
        std::string_view          name,
        Variable                  variable,
        float                     scale
    );

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    App_context& m_context;
    Variable     m_variable;
    float        m_scale;
};

class Fly_camera_serialization_command : public erhe::commands::Command
{
public:
    Fly_camera_serialization_command(erhe::commands::Commands& commands, App_context& context, std::string_view name, bool store);

    auto try_call() -> bool override;

private:
    App_context& m_context;
    bool         m_store;
};

class Fly_camera_tool : public Tool
{
public:
    class Config
    {
    public:
        bool  invert_x          {false};
        bool  invert_y          {false};
        float velocity_damp     {0.92f};
        float velocity_max_delta{0.004f};
    };
    Config config;

    static constexpr int c_priority{5};

    Fly_camera_tool(
        const Camera_controls_config& camera_controls_config,
        erhe::commands::Commands&     commands,
        erhe::imgui::Imgui_renderer&  imgui_renderer,
        erhe::imgui::Imgui_windows&   imgui_windows,
        App_context&                  context,
        App_message_bus&              app_message_bus,
        Tools&                        tools
    );

    // Implements tool
    //// void tool_render(const Render_context& context);

    void on_frame_begin       ();
    void on_frame_end         ();
    void update_fixed_step    (const Time_context& time_context);

    [[nodiscard]] auto get_camera() const -> erhe::scene::Camera*;
    [[nodiscard]] auto get_headlamp() -> Headlamp& { return m_headlamp; }
    void set_camera (erhe::scene::Camera* camera, erhe::scene::Node* node = nullptr);
    void translation(int64_t timestamp_ns, int tx, int ty, int tz);
    void rotation   (int64_t timestamp_ns, int rx, int ry, int rz);

    void set_framed_aabb(erhe::math::Aabb& aabb);
    [[nodiscard]] auto get_framed_aabb() const -> const erhe::math::Aabb&;

    // API for commands
    void on_hover_viewport_change();
    void on_camera_controls_changed(); // the controls of a scene, outside this tool's window
    auto try_ready               () -> bool;
    auto try_move                (int64_t timestamp_ns, Variable variable, erhe::math::Input_axis_control item, bool active) -> bool;
    auto adjust                  (int64_t timestamp_ns, Variable variable, float value) -> bool;
    auto set_active_control_value(int64_t timestamp_ns, Variable variable, float value) -> bool;
    auto turn_relative           (int64_t timestamp_ns, float dx, float dy) -> bool;
    auto try_start_tumble        () -> bool;
    auto tumble_relative         (int64_t timestamp_ns, float dx, float dy) -> bool;
    auto try_start_track         () -> bool;
    auto track                   () -> bool;
    auto zoom                    (int64_t timestamp_ns, float delta) -> bool;
    // The orthographic cameras of a four view keep their axis-aligned orientation.
    [[nodiscard]] auto is_rotation_locked() const -> bool;
    void serialize_transform     (bool store);

    void synthesize_input();

    void set_cursor_relative_mode(bool relative_mode_enabled);

    // Game play drives the camera: the tool's motion ends and it writes no camera node until resumed.
    void suspend_camera_control();
    void resume_camera_control ();

    // Unwanted-camera-roll diagnostics. Call immediately before writing the
    // camera node transform directly, so the resulting roll report names the
    // writer. Safe to call when there is no camera controller. Compiles away
    // unless ERHE_CAMERA_ROLL_DIAGNOSTICS is on.
#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    void hint_next_camera_write(const char* source);
#else
    void hint_next_camera_write(const char*) {}
#endif

    void record_translation_sample(int64_t timestamp_ns);
    void record_heading_sample(int64_t timestamp_ns);

private:
    [[nodiscard]] auto is_camera_read_only() const -> bool;
    void update_camera();
    // Adopt the camera-control settings effective for the hovered scene (#239:
    // per-scene override or editor-global default). Called when the hovered scene
    // view changes, so switching scenes adopts that scene's controls while live
    // edits persist within a scene.
    void apply_camera_controls_from_scene();
    // Settings instance that apply_camera_controls_from_scene() will read back:
    // the hovered scene's override when engaged, otherwise the editor-global
    // defaults. Returns nullptr when editor settings are not available.
    [[nodiscard]] auto get_writable_camera_controls() -> Camera_controls_config*;
    void window_imgui();
    void show_input_axis_ui(const char* label, erhe::math::Input_axis& input_axis) const;
#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    // Per-frame roll watchdog: measures the camera node's world orientation and
    // reports when it disagrees with the Frame_controller's own orientation.
    void check_camera_node_roll();
    void camera_roll_imgui();
#endif

    Tool_window                           m_window;
    // Carried by the camera this tool controls (non-OpenXR; Scene Control window).
    Headlamp                              m_headlamp;
    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message>    m_items_removed_subscription;
    Fly_camera_turn_command               m_turn_command;
    Fly_camera_tumble_command             m_tumble_command;
    Fly_camera_track_command              m_track_command;
    Fly_camera_zoom_command               m_zoom_command;
    Fly_camera_frame_command              m_frame_command;
    Fly_camera_move_command               m_move_up_command;
    Fly_camera_move_command               m_move_down_command;
    Fly_camera_move_command               m_move_left_command;
    Fly_camera_move_command               m_move_right_command;
    Fly_camera_move_command               m_move_forward_command;
    Fly_camera_move_command               m_move_backward_command;
    Fly_camera_active_axis_float_command  m_active_translate_x_command;
    Fly_camera_active_axis_float_command  m_active_translate_y_command;
    Fly_camera_active_axis_float_command  m_active_translate_z_command;
    Fly_camera_active_axis_float_command  m_active_rotate_x_command;
    Fly_camera_active_axis_float_command  m_active_rotate_y_command;
    Fly_camera_active_axis_float_command  m_active_rotate_z_command;
    Fly_camera_serialization_command      m_serialize_transform_command;
    Fly_camera_serialization_command      m_deserialize_transform_command;
    // Owned by the tool (D7): the controller is a plain object, not an item
    // attached to the camera, and names the camera node by weak reference.
    std::unique_ptr<Frame_controller>     m_camera_controller;
    float                                 m_rotate_scale_x{4.0f};
    float                                 m_rotate_scale_y{4.0f};
    std::optional<glm::vec3>              m_tumble_pivot;
    std::optional<glm::vec3>              m_track_plane_point;
    std::optional<glm::vec3>              m_track_plane_normal;
    erhe::math::Aabb                      m_framed_aabb{};

    ERHE_PROFILE_MUTEX(std::mutex,    m_mutex);
    float                             m_sensitivity        {1.0f};
    bool                              m_use_viewport_camera{true};
    bool                              m_camera_control_suspended{false};
    erhe::scene::Camera*              m_camera{nullptr};
    erhe::scene::Node*                m_node{nullptr};

    class Event
    {
    public:
        float x;
        std::string text;
    };

    std::size_t                m_max_samples{8000};
    std::size_t                m_sample_count{0};

    bool                       m_recording{false};
    int64_t                    m_recording_start_time_ns{};
    std::vector<Event>         m_events;
    erhe::imgui::Graph<ImVec2> m_tx_graph;
    erhe::imgui::Graph<ImVec2> m_ty_graph;
    erhe::imgui::Graph<ImVec2> m_tz_graph;
    erhe::imgui::Graph<ImVec2> m_px_graph;
    erhe::imgui::Graph<ImVec2> m_py_graph;
    erhe::imgui::Graph<ImVec2> m_pz_graph;
    erhe::imgui::Graph<ImVec2> m_heading_graph;
    erhe::imgui::Graph_plotter m_graph_plotter;

    Scene_settings_edit m_scene_settings_edit; // the window's Speed and Turn Speed

    Jitter m_jitter;
    float  m_synth_distance{1000.0f};
    std::deque<erhe::window::Input_event> m_synthetic_input_events;
    glm::vec3                             m_before_position   {0.0f, 0.0f, 0.0f};
    glm::vec3                             m_after_position    {0.0f, 0.0f, 0.0f};
    glm::quat                             m_before_orientation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::quat                             m_after_orientation {1.0f, 0.0f, 0.0f, 0.0f};

#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    Roll_measurement m_node_roll{};
    float            m_last_reported_node_roll_difference_degrees{0.0f};
    bool             m_show_roll_callstacks{false};
#endif
};

}
