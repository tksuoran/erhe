#include "xr/headset_view.hpp"
#include "windows/scene_control_window.hpp"
#include "editor_item_bits.hpp"
#include "erhe_graphics/surface.hpp"

#include "config/generated/editor_settings_config.hpp"
#include "erhe_xr/generated/headset_config.hpp"
#include "erhe_xr/generated/perf_settings_level.hpp"
#include "config/generated/viewport_config_data.hpp"
#include "app_context.hpp"
#include "renderers/render_settings.hpp"
#include "app_settings.hpp"
#include "erhe_imgui/windows/performance_window.hpp"
#include "xr/xr_perf_metric_plot.hpp"
#include "app_message_bus.hpp"
#include "app_rendering.hpp"
#include "app_scenes.hpp"
#include "quad_view.hpp"
#include "rendertarget_imgui_host.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "renderers/id_renderer.hpp"
#include "erhe_scene_renderer/cull_frame_registry.hpp"
#include "erhe_scene_renderer/content_wide_line_renderer.hpp"
#include "erhe_scene_renderer/draw_list_key.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/joint_buffer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "renderers/composer.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/render_context.hpp"
#include "renderers/render_style.hpp"
#include "renderers/sky_renderer.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "time.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "xr/headset_overdraw_visualization.hpp"
#include "init_status_display.hpp"
#include "app_settings.hpp"
#include "config/generated/graphics_preset_entry.hpp"
#include "config/generated/light_shading_mode.hpp"
#include "erhe_scene_renderer/cull_classification.hpp"
#include "assets/asset_load_task.hpp"
#include "assets/asset_manager.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "tools/hud.hpp"
#include "tools/tools.hpp"
#include "transform/transform_tool.hpp"
#include "xr/controller_visualization.hpp"
#include "xr/hand_tracker.hpp"

#include "erhe_utility/bit_helpers.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/texture.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_log/log_glm.hpp"
#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/view.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_graphics/device.hpp"

#include <fmt/format.h>
#include <glm/gtx/matrix_operation.hpp>
#include "erhe_xr/headset.hpp"
#include "erhe_xr/xr_instance.hpp"
#include "erhe_xr/xr_log.hpp"
#include "erhe_xr/xr_session.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <limits>

namespace editor {

using erhe::graphics::Color_blend_state;

namespace {

// Map the user-facing Perf_settings_level enum to the OpenXR
// XR_PERF_SETTINGS_LEVEL_*_EXT integer value, or -1 for "skip the call".
auto perf_settings_level_to_xr(Perf_settings_level level) -> int
{
#if defined(ERHE_XR_LIBRARY_OPENXR)
    switch (level) {
        case Perf_settings_level::e_unset:          return -1;
        case Perf_settings_level::e_power_savings:  return XR_PERF_SETTINGS_LEVEL_POWER_SAVINGS_EXT;
        case Perf_settings_level::e_sustained_low:  return XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT;
        case Perf_settings_level::e_sustained_high: return XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT;
        case Perf_settings_level::e_boost:          return XR_PERF_SETTINGS_LEVEL_BOOST_EXT;
    }
#else
    static_cast<void>(level);
#endif
    return -1;
}

// Step a current XR_PERF_SETTINGS_LEVEL_*_EXT down by one notch
// (BOOST -> SUSTAINED_HIGH -> SUSTAINED_LOW -> POWER_SAVINGS). If the level
// is already at the bottom or unset, returns the same value unchanged.
#if defined(ERHE_XR_LIBRARY_OPENXR)
auto step_down_perf_level(int level) -> int
{
    if (level == XR_PERF_SETTINGS_LEVEL_BOOST_EXT)          return XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT;
    if (level == XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT) return XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT;
    if (level == XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT)  return XR_PERF_SETTINGS_LEVEL_POWER_SAVINGS_EXT;
    return level;
}
#endif

} // anonymous namespace

#pragma region Headset_camera_offset_move_command
Headset_camera_offset_move_command::Headset_camera_offset_move_command(erhe::commands::Commands& commands, erhe::math::Input_axis& variable, char axis)
    : Command   {commands, fmt::format("Headset.camera_offset_{}", axis)}
    , m_variable{variable}
    , m_axis    {axis}
{
}

auto Headset_camera_offset_move_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    m_variable.adjust(input.variant.float_value);
    return true;
}

#pragma endregion Fly_camera_variable_float_command

Headset_locomotion_command::Headset_locomotion_command(erhe::commands::Commands& commands, Headset_view& headset_view)
    : Command       {commands, "Headset.locomotion"}
    , m_headset_view{headset_view}
{
}

auto Headset_locomotion_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    m_headset_view.set_locomotion_input(input.variant.vector2.absolute_value);
    return true;
}

Headset_ray_mode_toggle_command::Headset_ray_mode_toggle_command(erhe::commands::Commands& commands, Headset_view& headset_view)
    : Command       {commands, "Headset.toggle_controller_ray_mode"}
    , m_headset_view{headset_view}
{
}

auto Headset_ray_mode_toggle_command::try_call() -> bool
{
    m_headset_view.toggle_controller_ray_mode();
    return true;
}

Headset_ray_log_command::Headset_ray_log_command(erhe::commands::Commands& commands, Headset_view& headset_view, const char* name, const char* hand)
    : Command       {commands, name}
    , m_headset_view{headset_view}
    , m_hand        {hand}
{
}

auto Headset_ray_log_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    const float value = input.variant.float_value;
    if (!m_is_active && (value >= 0.6f)) {
        m_is_active = true;
        m_headset_view.log_controller_ray_state(m_hand, "squeeze press");
    } else if (m_is_active && (value <= 0.4f)) {
        m_is_active = false;
        m_headset_view.log_controller_ray_state(m_hand, "squeeze release");
    }
    return false; // observe only - never consume the squeeze input
}

Headset_view_node::Headset_view_node(erhe::rendergraph::Rendergraph& rendergraph, Headset_view& headset_view)
    : erhe::rendergraph::Rendergraph_node{rendergraph, "Headset"}
    , m_headset_view                     {headset_view}
{
    register_input("shadow_maps",          erhe::rendergraph::Rendergraph_node_key::shadow_maps);
    register_input("rendertarget texture", erhe::rendergraph::Rendergraph_node_key::rendertarget_texture);
}

Headset_view_node::~Headset_view_node()
{
}

void Headset_view_node::pre_execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();

    static_cast<void>(command_buffer);
    m_headset_view.add_render_cull_view();
}

void Headset_view_node::execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();

    m_headset_view.render_headset(command_buffer);
}

Headset_view::Headset_view(
    const Viewport_config_data&     viewport_config_data,
    erhe::commands::Commands&       commands,
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    erhe::window::Context_window&   context_window,
#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::xr::Headset*              headset,
#endif
    App_context&                    app_context,
    App_rendering&                  app_rendering,
    App_settings&                   app_settings
)
    : Scene_view{
        app_context,
        &app_settings.settings_store(),
        "Headset",
        make_viewport_config(viewport_config_data)
    }
    , m_translate_x            {}
    , m_translate_y            {}
    , m_translate_z            {}
    , m_locomotion_command     {commands, *this}
    , m_offset_x_command       {commands, m_translate_x, 'x'}
    , m_offset_y_command       {commands, m_translate_y, 'y'}
    , m_offset_z_command       {commands, m_translate_z, 'z'}
    , m_ray_mode_toggle_command{commands, *this}
    , m_ray_log_left_command   {commands, *this, "Headset.log_ray_state_left",  "left"}
    , m_ray_log_right_command  {commands, *this, "Headset.log_ray_state_right", "right"}
    , m_app_context            {app_context}
    , m_context_window         {context_window}
    , m_headset                {headset}
{
    ERHE_PROFILE_FUNCTION();
    // One culling plane slot per frame in flight (prepare_cull_planes()).
    m_cull_planes_slots.resize(graphics_device.get_number_of_frames_in_flight());
    // One overdraw slot per frame in flight (prepare_render_view()).
    m_frame_settings_slots.resize(graphics_device.get_number_of_frames_in_flight());
    if (headset == nullptr) {
        return;
    }

    // Latch the multiview capability flag once at startup. Xr_session
    // already considered the device cap, view count, and matching extents;
    // we just thread it through to choose the render path each frame.
    if (m_headset->get_xr_session() != nullptr) {
        m_use_multiview = m_headset->get_xr_session()->is_multiview_enabled();
        if (m_use_multiview) {
            log_xr->info("Headset_view: multiview render path enabled");
        }
    }
    app_rendering.add(this);

    commands.register_command(&m_offset_x_command);
    commands.register_command(&m_offset_y_command);
    commands.register_command(&m_offset_z_command);
    commands.bind_command_to_controller_axis(&m_offset_x_command, 0);
    commands.bind_command_to_controller_axis(&m_offset_y_command, 2);
    commands.bind_command_to_controller_axis(&m_offset_z_command, 1);
    m_translate_x.set_damp     (0.92f);
    m_translate_y.set_damp     (0.92f);
    m_translate_z.set_damp     (0.92f);
    m_translate_x.set_max_delta(0.004f);
    m_translate_y.set_max_delta(0.004f);
    m_translate_z.set_max_delta(0.004f);

    // Ray mode toggle on thumbstick / trackpad click, either hand. Quest
    // Touch controllers only expose the thumbstick; the trackpad bindings
    // cover interaction profiles that have one instead.
    // Left thumbstick: move the camera root (the right thumbstick belongs to
    // the Hotbar).
    commands.register_command(&m_locomotion_command);
    erhe::xr::Xr_actions* const left_actions = headset->get_actions_left();
    if ((left_actions != nullptr) && (left_actions->thumbstick != nullptr)) {
        commands.bind_command_to_xr_vector2f_action(&m_locomotion_command, left_actions->thumbstick);
    }

    commands.register_command(&m_ray_mode_toggle_command);
    commands.register_command(&m_ray_log_left_command);
    commands.register_command(&m_ray_log_right_command);
    for (erhe::xr::Xr_actions* actions : { headset->get_actions_left(), headset->get_actions_right() }) {
        if (actions == nullptr) {
            continue;
        }
        if (actions->thumbstick_click != nullptr) {
            commands.bind_command_to_xr_boolean_action(&m_ray_mode_toggle_command, actions->thumbstick_click, erhe::commands::Button_trigger::Button_pressed);
        }
        if (actions->trackpad_click != nullptr) {
            commands.bind_command_to_xr_boolean_action(&m_ray_mode_toggle_command, actions->trackpad_click, erhe::commands::Button_trigger::Button_pressed);
        }
        // Ray state diagnostics on squeeze press / release (analog action;
        // the command recovers the edges with hysteresis). Disabled by
        // default - every grip squeeze (incl. HUD drags) would dump to the
        // log; flip on when hunting a ray presentation issue.
        constexpr bool enable_ray_state_logging = false;
        if (enable_ray_state_logging) {
            Headset_ray_log_command& log_command = (actions == headset->get_actions_left()) ? m_ray_log_left_command : m_ray_log_right_command;
            if (actions->squeeze_value != nullptr) {
                commands.bind_command_to_xr_float_action(&log_command, actions->squeeze_value);
            }
        }
    }

    m_rendergraph_node = erhe::rendergraph::make_rendergraph_node<Headset_view_node>(rendergraph, *this);

    m_shadow_render_node = app_rendering.create_shadow_node_for_scene_view(graphics_device, rendergraph, app_settings, *this);
    m_multiview_gpu_timer         = std::make_unique<erhe::graphics::Gpu_timer>(graphics_device, "XR multiview");
    m_multiview_compute_gpu_timer = std::make_unique<erhe::graphics::Gpu_timer>(graphics_device, "XR multiview line compute");
    rendergraph.connect(erhe::rendergraph::Rendergraph_node_key::shadow_maps, m_shadow_render_node.get(), m_rendergraph_node.get());

    if (m_context.OpenXR_mirror) {
        erhe::graphics::Render_pass_descriptor render_pass_descriptor;
        render_pass_descriptor.swapchain = graphics_device.get_surface()->get_swapchain();
        render_pass_descriptor.color_attachments[0].load_action  = erhe::graphics::Load_action::Clear;
        render_pass_descriptor.color_attachments[0].usage_after  = erhe::graphics::Image_usage_flag_bit_mask::present;
        render_pass_descriptor.color_attachments[0].layout_after = erhe::graphics::Image_layout::present_src;
        render_pass_descriptor.depth_attachment    .load_action  = erhe::graphics::Load_action::Clear;
        render_pass_descriptor.stencil_attachment  .load_action = erhe::graphics::Load_action::Clear;
        render_pass_descriptor.render_target_width  = context_window.get_width();
        render_pass_descriptor.render_target_height = context_window.get_height();
        render_pass_descriptor.debug_label          = "OpenXR mirror window Render_pass";
        m_mirror_mode_window_render_pass = std::make_unique<erhe::graphics::Render_pass>(graphics_device, render_pass_descriptor);
    }
}

Headset_view::~Headset_view()
{
    // Unregister and destroy any XR perf-metric plots before the
    // unique_ptrs are released. The Performance window is owned by the
    // editor and outlives Headset_view in normal shutdown order.
    if ((m_app_context.performance_window != nullptr) && m_xr_perf_plots_registered) {
        for (std::unique_ptr<Xr_perf_metric_plot>& plot : m_xr_perf_metric_plots) {
            m_app_context.performance_window->unregister_plot(plot.get());
        }
    }
    m_xr_perf_metric_plots.clear();
}

void Headset_view::attach_to_scene(std::shared_ptr<Scene_root> scene_root, erhe::scene_renderer::Mesh_memory& mesh_memory)
{
    m_scene_root = scene_root;
    update_terrain_walkability_view();

    setup_root_camera();

    {
        ERHE_PROFILE_SCOPE("make Controller_visualization");

        m_controller_visualization = std::make_unique<Controller_visualization>(
            m_root_node.get(),
            mesh_memory,
            *get_scene_root().get()
        );
        if (m_benchmark_mode) {
            m_controller_visualization->hide();
        }
    }

    // The headlamp follows the headset into the scene it is homed in.
    m_headlamp.attach(m_root_camera, glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.15f, 0.0f}));


    // The loading screen is done: released once no frame in flight renders
    // it (prepare_render_view()).
    if (m_loading_screen && !m_loading_screen_release_frame.has_value()) {
        m_loading_screen_release_frame =
            m_app_context.graphics_device->get_frame_index() +
            m_app_context.graphics_device->get_number_of_frames_in_flight() + 1;
    }
}

void Headset_view::update_loading_screen()
{
    if (!m_loading_screen || m_loading_screen_release_frame.has_value() || m_loading_failed_shown) {
        return;
    }
    ++m_loading_screen_frame_count;

    // The startup load's live handle; a failed load is reported by
    // Asset_load_failed_message, as its handle is gone once reaped.
    std::shared_ptr<Asset_load_handle> handle;
    if (m_app_context.asset_manager != nullptr) {
        for (const std::shared_ptr<Asset_load_handle>& candidate : m_app_context.asset_manager->get_load_handles()) {
            if (candidate && (candidate->get_path().filename().string() == m_loading_file_name)) {
                handle = candidate;
            }
        }
    }

    // No load in flight and still no scene for the headset (the open failed
    // after the load, or the load never started): the open is queued in the
    // first frames, so this waits 30 frames.
    if (!get_scene_root() && (m_loading_screen_frame_count > 30) && !m_app_context.is_scene_load_in_flight()) {
        show_loading_failure("no scene was opened; see the editor log");
        return;
    }

    std::string status_line;
    if (handle && !handle->is_settled()) {
        const std::string status = handle->get_status();
        status_line = fmt::format("{} ({:.0f} %)", status.empty() ? std::string{"Loading"} : status, 100.0f * handle->get_progress());
    } else if (handle) {
        status_line = "Opening the scene";
    }
    if (status_line != m_loading_status_line) {
        m_loading_status_line = status_line;
        m_loading_screen->set_line(1, status_line);
    }
}

void Headset_view::show_loading_failure(const std::string& reason)
{
    m_loading_failed_shown = true;
    m_asset_load_failed_subscription = {};
    m_loading_screen->set_line(0, fmt::format("Could not load \"{}\"", m_loading_file_name));
    m_loading_screen->set_line(1, reason);
    m_loading_screen->set_line(2, "");
    log_xr->warn("Headset loading screen: could not load '{}': {}", m_loading_file_name, reason);
}

void Headset_view::set_loading_screen(
    std::unique_ptr<Init_status_display> loading_screen,
    const std::string_view               file_name,
    App_message_bus&                     app_message_bus
)
{
    m_loading_screen = std::move(loading_screen);
    m_loading_screen_release_frame.reset();
    m_loading_file_name    = std::string{file_name};
    m_loading_failed_shown = false;
    m_loading_screen_frame_count = 0;
    m_asset_load_failed_subscription = app_message_bus.asset_load_failed.subscribe(
        [this](Asset_load_failed_message& message) {
            if (!m_loading_screen || m_loading_screen_release_frame.has_value() || m_loading_failed_shown) {
                return;
            }
            if (message.path.filename().string() == m_loading_file_name) {
                show_loading_failure(message.error);
            }
        }
    );
}

auto Headset_view::resolve_pending_scene_and_camera() -> bool
{
    const std::string& scene_name = m_pending_scene_and_camera.scene_name;
    if (scene_name.empty()) {
        return true;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_context.app_scenes->get_scene_roots()) {
        if (scene_root->get_name() != scene_name) {
            continue;
        }
        if (scene_root != get_scene_root()) {
            m_app_context.app_message_bus->home_tools.queue_message(Home_tools_message{.scene_root = scene_root});
        }
        return true;
    }
    return false; // the named scene is not open yet; retried on a later frame
}

void Headset_view::detach_from_scene()
{
    // The visualization's destructor takes its hand nodes and the materials
    // it added out of the scene; the render models are fetched again for the
    // next scene.
    m_controller_visualization.reset();
    m_controller_render_models_loaded = false;
    // The headlamp leaves with the headset; attach_to_scene() puts it into
    // the next scene when it is enabled.
    m_headlamp.detach();
    // The cameras stay alive (the render phase of a frame in flight may
    // still read the pointer pick camera); they leave the scene and
    // setup_root_camera() parents them into the next one.
    if (m_root_camera) {
        m_root_camera->set_parent(std::shared_ptr<erhe::scene::Node>{});
    }
    if (m_pointer_pick_camera) {
        m_pointer_pick_camera->set_parent(std::shared_ptr<erhe::scene::Node>{});
    }
    m_root_node.reset();
    // Hover entries name meshes of the scene being left.
    reset_hover();
    set_scene_root(std::shared_ptr<Scene_root>{});
    // This frame's update_actions() ran for the scene being left; the frame
    // renders no scene (render_headset() ends it with no layers), also when
    // attach_to_scene() re-homes the headset in the same pump.
    m_update_actions_ok = false;
}

void Headset_view::enable_benchmark_mode(const std::optional<float> display_refresh_rate_hz, const Benchmark_passthrough passthrough)
{
    m_benchmark_mode                    = true;
    m_benchmark_display_refresh_rate_hz = display_refresh_rate_hz;
    m_benchmark_passthrough             = passthrough;
    reset_hover();
    if (m_controller_visualization) {
        m_controller_visualization->hide();
    }
}

auto Headset_view::is_update_actions_ok() const -> bool
{
    return m_update_actions_ok;
}

auto Headset_view::get_benchmark_display_refresh_rate_failure() const -> const std::string&
{
    return m_benchmark_display_refresh_rate_failure;
}

auto Headset_view::get_applied_cpu_performance_level() const -> int
{
    return m_applied_cpu_level;
}

auto Headset_view::get_applied_gpu_performance_level() const -> int
{
    return m_applied_gpu_level;
}

auto Headset_view::get_thermal_step_down_count() const -> int
{
    return m_thermal_step_down_count;
}

void Headset_view::set_benchmark_head_pose(const glm::vec3& position, const glm::quat& orientation)
{
    if (m_headset == nullptr) {
        return;
    }
    m_headset->set_head_pose_override(erhe::xr::Pose{.orientation = orientation, .position = position});
}

void Headset_view::update_fixed_step(const Time_context& time_context)
{
    m_translate_x.update();
    m_translate_y.update();
    m_translate_z.update();
    const float tx =  m_translate_x.current_value();
    const float ty = -m_translate_y.current_value();
    const float tz =  m_translate_z.current_value();
    if ((tx != 0.0f) || (ty != 0.0f) || (tz != 0.0f)) {
        const glm::vec3 translation{tx, ty, tz};
        translate_camera_root(translation);
    }

    // Left thumbstick locomotion: forward / back along the horizontal head
    // direction, left / right across it. The stick is 0 while no input
    // arrives (benchmark mode injects none).
    constexpr float dead_zone   = 0.15f;
    constexpr float max_speed_m_per_s = 3.0f;
    const float stick_length = glm::length(m_locomotion_input);
    if ((stick_length > dead_zone) && (m_headset != nullptr)) {
        glm::vec3 head_position{};
        glm::quat head_orientation{};
        if (m_headset->get_headset_pose(head_position, head_orientation)) {
            const glm::vec3 head_forward = head_orientation * glm::vec3{0.0f, 0.0f, -1.0f};
            const glm::vec3 forward_flat{head_forward.x, 0.0f, head_forward.z};
            const float     forward_flat_length = glm::length(forward_flat);
            if (forward_flat_length > 0.001f) {
                const glm::vec3 forward = forward_flat / forward_flat_length;
                const glm::vec3 right   = glm::vec3{-forward.z, 0.0f, forward.x};
                // Rescale past the dead zone so speed ramps from 0.
                const float     magnitude = std::min(1.0f, (stick_length - dead_zone) / (1.0f - dead_zone));
                const glm::vec2 stick     = (m_locomotion_input / stick_length) * magnitude;
                const glm::vec3 velocity  = max_speed_m_per_s * ((stick.y * forward) + (stick.x * right));
                translate_camera_root(time_context.simulation_dt_s * velocity);
            }
        }
    }

    // Left controller Y / X buttons: up / down along world +Y while held.
    // Read from the action state (updated by update_actions() earlier in
    // M2), not from input events.
    if (!m_benchmark_mode && (m_headset != nullptr)) {
        constexpr float vertical_speed_m_per_s = 2.0f;
        const erhe::xr::Xr_actions* const left_actions = m_headset->get_actions_left();
        const auto is_held = [](const erhe::xr::Xr_action_boolean* action) -> bool {
            return (action != nullptr) && (action->state.isActive == XR_TRUE) && (action->state.currentState == XR_TRUE);
        };
        const bool up   = (left_actions != nullptr) && is_held(left_actions->y_click);
        const bool down = (left_actions != nullptr) && is_held(left_actions->x_click);
        if (up != down) {
            translate_camera_root(glm::vec3{0.0f, (up ? 1.0f : -1.0f) * vertical_speed_m_per_s * time_context.simulation_dt_s, 0.0f});
        }
    }
}

auto Headset_view::get_world_from_stage() const -> glm::mat4
{
    return glm::translate(glm::mat4{1.0f}, m_camera_offset);
}

auto Headset_view::get_stage_from_world() const -> glm::mat4
{
    return glm::translate(glm::mat4{1.0f}, -m_camera_offset);
}

void Headset_view::translate_camera_root(const glm::vec3& world_delta)
{
    if (world_delta == glm::vec3{0.0f}) {
        return;
    }
    m_camera_offset += world_delta;
    // The quad composition layers are posed in stage space: a moved stage
    // re-poses them so they stay where they are in world.
    for (Quad_view* quad_view : m_quad_views) {
        quad_view->on_world_from_stage_changed();
    }
}

auto Headset_view::get_user_floor_position_in_world() const -> std::optional<glm::vec3>
{
    if (m_headset == nullptr) {
        return {};
    }
    glm::vec3 head_position{};
    glm::quat head_orientation{};
    if (!m_headset->get_headset_pose(head_position, head_orientation)) {
        return {};
    }
    return glm::vec3{get_world_from_stage() * glm::vec4{head_position.x, 0.0f, head_position.z, 1.0f}};
}

void Headset_view::set_locomotion_input(const glm::vec2& value)
{
    m_locomotion_input = value;
}

void Headset_view::scene_control_imgui(erhe::imgui::Imgui_host* const imgui_host)
{
    // The editor window's status line (frame time, async operations,
    // geogram progress): the headset shows no editor window.
    m_status_line.imgui(m_app_context);
    ImGui::NewLine();

    // Scene selection: re-homes the headset together with the Hud and the
    // Hotbar (Editor::home_tools(), from the message bus pump).
    std::shared_ptr<Scene_root> scene_root = get_scene_root();
    const bool combo_used = m_app_context.app_scenes->scene_combo("##Scene", scene_root, false);
    if (combo_used && scene_root && (scene_root != get_scene_root())) {
        m_app_context.app_message_bus->home_tools.queue_message(Home_tools_message{.scene_root = scene_root});
    }


    // The scene view toolbar (Scene_view::viewport_toolbar(); the shader
    // debug combo is on it).
    viewport_toolbar();

    // Read by the next prepare phase's hit testing and copied into the
    // frame's slot for the render phase's ID pick pass.
    m_headlamp.imgui("A spot light 15 cm above the eyes, aimed where you look (range 30 m); the first spot light of the scene");

    ImGui::Checkbox("Controller Ray Scene Object Hits", &m_controller_scene_object_hits);
    ImGui::SetItemTooltip(
        "The controller ray hit tests 3D scene objects (content raytrace and the deformed mesh ID pick pass). "
        "Off: it still hits the Hud, Hotbar, tool gizmos, brushes and the grid. "
        "While on, the hit testing time is logged every 10 s."
    );

    if (imgui_host != nullptr) {
        const glm::vec2 mouse_position = imgui_host->get_mouse_position();
        ImGui::Text("Mouse position x = %f, y = %f", mouse_position.x, mouse_position.y);
    }
}

void Headset_view::render(const Render_context& render_context)
{
    ERHE_PROFILE_FUNCTION();

    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return;
    }

    // Benchmark mode: no controller ray (the controllers do not affect the
    // frame).
    if (m_benchmark_mode) {
        return;
    }

    // Stencil reference 5: the debug buckets layer first-wins per pixel by
    // stencil reference, and the gizmo layers front-to-back as arrows (4),
    // plane quads (3), rings (2) - see handle_visualizations.cpp. The
    // controller ray must layer over all of them - in head-attached mode it
    // runs from the eye straight through the gizmo, so at a lower / equal
    // reference the handles mask long stretches of the ray.
    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 5, true, true});

    constexpr glm::vec4 red   {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr glm::vec4 green {0.0f, 1.0f, 0.0f, 1.0f};
    constexpr glm::vec4 blue  {0.0f, 0.0f, 1.0f, 1.0f};
    constexpr glm::vec4 cyan  {0.0f, 1.0f, 0.0f, 1.0f};
    constexpr glm::vec4 orange{1.0f, 0.8f, 0.5f, 0.5f};

    line_renderer.set_thickness(4.0f);
    for (const auto& finger_input : m_finger_inputs) {
        const glm::vec4 color = green;
        line_renderer.set_line_color(color);
        line_renderer.add_lines({{finger_input.finger_point, finger_input.point}});
    }

    // No ray while the Hud is grab-dragged: hover picking is inhibited (see
    // update_pointer_context_from_controller), so the ray would only draw a
    // stale or meaningless line through the quad being moved. The controller
    // visualization mesh stays.
    if ((m_context.hud != nullptr) && m_context.hud->is_dragging()) {
        return;
    }

    erhe::xr::Xr_actions*     left_actions   = m_headset->get_actions_left();
    erhe::xr::Xr_actions*     right_actions  = m_headset->get_actions_right();
    erhe::xr::Xr_action_pose* left_aim_pose  = (left_actions  != nullptr) ? left_actions ->aim_pose : nullptr;
    erhe::xr::Xr_action_pose* right_aim_pose = (right_actions != nullptr) ? right_actions->aim_pose : nullptr;
    const bool can_use_left  = (left_aim_pose  != nullptr) && (left_aim_pose ->location.locationFlags != 0);
    const bool can_use_right = (right_aim_pose != nullptr) && (right_aim_pose->location.locationFlags != 0);
    erhe::xr::Xr_action_pose* pose = can_use_right ? right_aim_pose : can_use_left ? left_aim_pose : nullptr;

    if (pose != nullptr) {
        erhe::xr::Xr_action_float*   trigger_value_action = (pose == right_aim_pose) ? right_actions->trigger_value : left_actions->trigger_value;
        erhe::xr::Xr_action_boolean* click_action         = (pose == right_aim_pose) ? right_actions->a_click       : left_actions->x_click;
        const float trigger_value = (trigger_value_action != nullptr) ? trigger_value_action->state.currentState : 0.0f;
        const bool click = (click_action != nullptr) && (click_action->state.currentState == XR_TRUE);

        const auto* nearest = get_nearest_hover(Hover_entry::all_bits);
        bool use_hover = 
            (nearest != nullptr) &&
            nearest->position.has_value() &&
            get_control_ray_origin_in_world().has_value() &&
            get_control_ray_direction_in_world().has_value();

        const auto position = use_hover
            ? get_control_ray_origin_in_world().value()
            : get_controller_ray_origin(*pose);

        const glm::vec3 direction = use_hover
            ? get_control_ray_direction_in_world().value() 
            : get_controller_ray_direction(*pose);

        const auto tip = use_hover
            ? nearest->position.value() 
            : position + trigger_value * direction;

        using namespace erhe::utility;

        // Tool / rendertarget hover terminates the ray: one solid line from
        // the controller to the hit, nothing drawn past it. "Tool" is the
        // tool_slot hover. The transform gizmo's own tool_slot entry is
        // replaced by Transform_tool::get_hover_handle_position_in_world(),
        // whose stop rule is richer than a Hover_entry: the arcball region
        // and box faces do not stop the ray, the rotation sphere exit does.
        // When several of these are hovered at once, the nearest along the
        // ray wins. Content / grid / empty hovers keep the two-segment
        // presentation below (bright to the hit, dim continuation past it).
        struct Ray_stop {
            float     t;
            glm::vec4 color;
            glm::vec3 position;
            int       kind;
        };
        constexpr glm::vec4 tool_ray_color        {0.8f, 0.8f, 0.8f, 1.0f}; // light gray
        constexpr glm::vec4 rendertarget_ray_color{0.6f, 0.8f, 1.0f, 1.0f}; // light blue
        std::optional<Ray_stop> ray_stop;
        const auto consider_ray_stop = [&](const std::optional<glm::vec3>& stop_position, const glm::vec4& color, const int kind) {
            if (!stop_position.has_value()) {
                return;
            }
            const float t = glm::dot(stop_position.value() - position, direction);
            if (t <= 0.0f) {
                return;
            }
            if (!ray_stop.has_value() || (t < ray_stop->t)) {
                ray_stop = Ray_stop{t, color, stop_position.value(), kind};
            }
        };
        const Hover_entry& tool_entry         = get_hover(Hover_entry::tool_slot);
        const Hover_entry& rendertarget_entry = get_hover(Hover_entry::rendertarget_slot);
        const bool tool_entry_is_gizmo =
            (m_context.transform_tool != nullptr) &&
            (tool_entry.analytic_provider == m_context.transform_tool);
        if (tool_entry.valid && !tool_entry_is_gizmo) {
            consider_ray_stop(tool_entry.position, tool_ray_color, 0);
        }
        if (m_context.transform_tool != nullptr) {
            consider_ray_stop(m_context.transform_tool->get_hover_handle_position_in_world(), tool_ray_color, 1);
        }
        if (rendertarget_entry.valid) {
            consider_ray_stop(rendertarget_entry.position, rendertarget_ray_color, 2);
        }

        if (ray_stop.has_value()) {
            // X-ray bucket: the ray to a tool handle / rendertarget must stay
            // light all the way to the stop point. The regular bucket's
            // hidden pass dims the occluded portion, which reads as the ray
            // "turning dark at the mesh surface" when the handle is behind
            // scene geometry (rotate rings wrap around the object).
            erhe::renderer::Primitive_renderer xray_line_renderer = render_context.get(
                erhe::renderer::Debug_renderer_config{
                    .primitive_type    = erhe::graphics::Primitive_type::line,
                    .stencil_reference = 7, // over gizmo rings (2), planes (3), arrows (6), see above
                    .draw_visible      = true,
                    .draw_hidden       = true,
                    .xray              = true,
                    // The Hud / Hotbar quad layers are depth tested against the
                    // projection depth: the ray must be in it to show in front.
                    .write_depth       = true
                }
            );
            xray_line_renderer.set_thickness(4.0f);

            // Inside the rotation sphere the ray turns cyan from the entry
            // point (whether the stop is the sphere exit or a handle hit
            // beyond the entry), and darkens to dark cyan after crossing
            // the first gizmo axis plane (shared by the translate planes
            // and the rotate rings).
            constexpr glm::vec4 sphere_ray_color     {0.0f, 1.0f, 1.0f, 1.0f}; // cyan
            constexpr glm::vec4 crossed_plane_color  {0.0f, 0.5f, 0.5f, 1.0f}; // dark cyan
            const std::optional<glm::vec3> sphere_entry = (m_context.transform_tool != nullptr)
                ? m_context.transform_tool->get_ray_sphere_entry_position_in_world()
                : std::nullopt;
            const std::optional<glm::vec3> plane_crossing = (m_context.transform_tool != nullptr)
                ? m_context.transform_tool->get_ray_sphere_plane_crossing_position_in_world()
                : std::nullopt;
            const float entry_t = sphere_entry.has_value()
                ? glm::dot(sphere_entry.value() - position, direction)
                : std::numeric_limits<float>::max();
            if (sphere_entry.has_value() && (entry_t >= 0.0f) && (entry_t < ray_stop->t)) {
                xray_line_renderer.add_line(
                    ray_stop->color, 0.0f, position,
                    ray_stop->color, 2.0f, sphere_entry.value()
                );
                const float crossing_t = plane_crossing.has_value()
                    ? glm::dot(plane_crossing.value() - position, direction)
                    : std::numeric_limits<float>::max();
                if (plane_crossing.has_value() && (crossing_t > entry_t) && (crossing_t < ray_stop->t)) {
                    xray_line_renderer.add_line(
                        sphere_ray_color, 2.0f, sphere_entry.value(),
                        sphere_ray_color, 2.0f, plane_crossing.value()
                    );
                    xray_line_renderer.add_line(
                        crossed_plane_color, 2.0f, plane_crossing.value(),
                        crossed_plane_color, 2.0f, ray_stop->position
                    );
                } else {
                    xray_line_renderer.add_line(
                        sphere_ray_color, 2.0f, sphere_entry.value(),
                        sphere_ray_color, 2.0f, ray_stop->position
                    );
                }
            } else if (ray_stop->kind == 2) {
                // Rendertarget hit: narrow back to zero width before the quad and
                // stop short of it, keeping the ImGui cursor at the hit visible.
                constexpr float rendertarget_gap   = 0.03f; // meters left free before the quad
                constexpr float rendertarget_taper = 0.12f; // meters over which the width returns to zero
                const float end_t   = std::max(ray_stop->t - rendertarget_gap, 0.0f);
                const float taper_t = std::max(end_t - rendertarget_taper, 0.5f * end_t);
                const glm::vec3 taper_start = position + taper_t * direction;
                const glm::vec3 end         = position + end_t   * direction;
                xray_line_renderer.add_line(
                    ray_stop->color, 0.0f, position,
                    ray_stop->color, 2.0f, taper_start
                );
                xray_line_renderer.add_line(
                    ray_stop->color, 2.0f, taper_start,
                    ray_stop->color, 0.0f, end
                );
            } else {
                xray_line_renderer.add_line(
                    ray_stop->color, 0.0f, position,
                    ray_stop->color, 2.0f, ray_stop->position
                );
            }
            return;
        }

        bool is_content      = (nearest != nullptr) && test_bit_set(nearest->mask, Hover_entry::content_bit);
        bool is_tool         = (nearest != nullptr) && test_bit_set(nearest->mask, Hover_entry::tool_bit);
        bool is_rendertarget = (nearest != nullptr) && test_bit_set(nearest->mask, Hover_entry::rendertarget_bit);
        // The no-hover default color tells the active ray mode apart:
        // neutral gray for the aim-pose ray, warm amber for the head-attached ray.
        const glm::vec4 default_ray_color = m_head_attached_ray_mode
            ? glm::vec4{0.9f, 0.7f, 0.25f, 1.0f}
            : glm::vec4{0.4f, 0.4f, 0.4f, 1.0f};
        glm::vec4 type_color =
            is_content      ? glm::vec4{0.8f, 0.5f, 0.3f, 1.0f} :
            is_tool         ? glm::vec4{1.0f, 0.0f, 1.0f, 1.0f} :
            is_rendertarget ? glm::vec4{0.6f, 0.6f, 0.6f, 1.0f} :
                              default_ray_color;
        glm::vec4 near_color = click ? glm::vec4{1.0f, 1.0f, 1.0f, 1.0f} : type_color;
        glm::vec4 far_color  = glm::vec4{type_color.x, type_color.y, type_color.z, 0.4f};
        line_renderer.add_line(
            near_color, 0.0f, position,
            near_color, 2.0f, tip
        );
        if ((trigger_value < 1.0f) && !is_rendertarget) {
            line_renderer.add_line(
                far_color, 2.0f, tip,
                far_color, 8.0f, position + 100.0f * direction
            );
        }
    }
}

auto Headset_view::get_headset_view_resources(erhe::xr::Render_view& render_view, const std::shared_ptr<erhe::scene::Node>& scene_root_node) -> std::shared_ptr<Headset_view_resources>
{
    ERHE_PROFILE_FUNCTION();

    auto match_color_texture = [&render_view](const auto& i) {
        return i->get_color_texture() == render_view.color_texture;
    };

    const auto i = std::find_if(m_view_resources.begin(), m_view_resources.end(), match_color_texture);
    if (i == m_view_resources.end()) {
        auto resource = std::make_shared<Headset_view_resources>(
            *m_context.graphics_device,
            render_view,                                // erhe::xr::Render_view& render_view,
            *this,                                      // Headset_view&          headset_view,
            static_cast<std::size_t>(render_view.slot), // const std::size_t      slot
            scene_root_node
        );
        //const std::string label = fmt::format(
        //    "Headset Viewport_scene_view slot {} color texture {}",
        //    render_view.slot,
        //    render_view.color_texture
        //);
        m_view_resources.push_back(resource);
        return resource;
    }
    return *i;
}

auto Headset_view::get_multiview_view_resources(erhe::xr::Render_view& render_view, const std::shared_ptr<erhe::scene::Node>& scene_root_node) -> std::shared_ptr<Headset_view_resources>
{
    ERHE_PROFILE_FUNCTION();

    const std::size_t slot = static_cast<std::size_t>(render_view.slot);
    if (m_multiview_view_resources.size() <= slot) {
        m_multiview_view_resources.resize(slot + 1);
    }
    std::shared_ptr<Headset_view_resources>& entry = m_multiview_view_resources[slot];
    if (!entry) {
        entry = std::make_shared<Headset_view_resources>(
            *m_context.graphics_device,
            render_view,
            *this,
            slot,
            scene_root_node
        );
    }
    return entry;
}

static constexpr std::string_view c_id_headset_clear{"HS clear"};
static constexpr std::string_view c_id_headset_render_content{"HS render content"};

void Headset_view::update_pointer_context_from_controller()
{
    ERHE_PROFILE_FUNCTION();

    m_hovered_quad_view = nullptr;
    m_quad_ray_distance.reset();

    erhe::xr::Xr_actions*     left_actions   = m_headset->get_actions_left();
    erhe::xr::Xr_actions*     right_actions  = m_headset->get_actions_right();
    erhe::xr::Xr_action_pose* left_aim_pose  = (left_actions  != nullptr) ? left_actions ->aim_pose : nullptr;
    erhe::xr::Xr_action_pose* right_aim_pose = (right_actions != nullptr) ? right_actions->aim_pose : nullptr;
    erhe::xr::Xr_action_pose* pose =
        (
            (right_aim_pose != nullptr) &&
            (right_aim_pose->location.locationFlags != 0)
        )
            ? right_aim_pose
            : left_aim_pose;

    if (pose == nullptr) {
        return;
    }

    // While the Hud is grab-dragged the controller is a grab handle, not a
    // pointer: skip all hover picking and clear stale hover entries so no
    // tool acts on hits from before the drag. The drag itself does not use
    // the control ray (it follows get_world_from_controller()).
    if ((m_context.hud != nullptr) && m_context.hud->is_dragging()) {
        reset_hover();
        return;
    }

    // TODO optimize this transform computation
    // The control ray origin depends on the ray mode (controller aim pose
    // or head attached); the orientation always comes from the controller.
    const glm::mat4 world_from_stage = get_world_from_stage();
    glm::mat4 m = world_from_stage * glm::mat4_cast(pose->orientation);
    m[3] = glm::vec4{get_controller_ray_origin(*pose), 1.0f};

    this->Scene_view::set_world_from_control(m);

    // The Scene Control window's "Controller ray scene object hits" off: the ray
    // still hits rendertargets, tools, brushes and the grid, but no content
    // (or bone proxy) mesh and no deformed mesh (the ID pick).
    const bool scene_object_hits = m_controller_scene_object_hits;
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    this->Scene_view::update_hover_with_raytrace(
        scene_object_hits
            ? Hover_entry::all_bits
            : (Hover_entry::all_bits & ~(Hover_entry::content_bit | Hover_entry::bone_bit))
    );
    // Hybrid picker: raytrace (above) owns static meshes; the ID renderer
    // covers deformed meshes (its rest-pose BVH cannot). This reads the ID
    // buffer rendered from the controller-aligned pick camera in the
    // previous frame's update_id_render() and merges any closer hit.
    if (scene_object_hits) {
        update_hover_with_id_render();
    }
    update_quad_layer_hover(); // before the analytic tools, which a nearer quad covers
    this->Scene_view::update_hover_with_analytic_tools();
    this->Scene_view::update_grid_hover();
    update_pointer_trace();
    update_capture_request();
    if (scene_object_hits) {
        m_hit_test_timing.add(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start_time).count());
        m_hit_test_timing.log_if_due("hit testing (prepare phase: raytrace, ID pick readback, tools, grid, quads)");
    } else {
        m_hit_test_timing.reset();
    }
}

void Headset_view::update_quad_layer_hover()
{
    const std::optional<glm::vec3> origin_opt    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> direction_opt = get_control_ray_direction_in_world();
    if (!origin_opt.has_value() || !direction_opt.has_value()) {
        return;
    }
    // A quad is depth tested, so nearer content hides it. What the gizmo draws ends at the quad also there.
    const std::optional<float> content_distance = get_front_distance(get_hover(Hover_entry::content_slot));
    float nearest_distance = content_distance.value_or(std::numeric_limits<float>::max());
    for (Quad_view* quad_view : m_quad_views) {
        if ((quad_view == nullptr) || !quad_view->is_quad_visible()) {
            continue;
        }
        const std::optional<glm::vec3> hit_position = quad_view->intersect_ray(origin_opt.value(), direction_opt.value());
        if (!hit_position.has_value()) {
            continue;
        }
        const float distance = glm::dot(hit_position.value() - origin_opt.value(), direction_opt.value());
        m_quad_ray_distance  = std::min(distance, m_quad_ray_distance.value_or(distance));
        if (distance >= nearest_distance) {
            continue;
        }
        nearest_distance    = distance;
        m_hovered_quad_view = quad_view;
        // Mesh-less entry: the quad layer is not a scene mesh. Consumers of
        // the rendertarget slot null-check scene_mesh_weak; the ones that
        // matter here (Hotbar thumbstick yield, controller ray stop,
        // selection suppression) only read valid / position.
        Hover_entry entry{
            .slot     = Hover_entry::rendertarget_slot,
            .mask     = Hover_entry::raytrace_slot_masks[Hover_entry::rendertarget_slot],
            .valid    = true,
            .position = hit_position.value(),
            .normal   = quad_view->get_plane_world_normal()
        };
        merge_hover(Hover_entry::rendertarget_slot, entry);
    }
}

void Headset_view::set_clip_quads(const std::span<erhe::renderer::View> views, const glm::mat4& world_from_head) const
{
    for (erhe::renderer::View& view : views) {
        view.clip_quad_count = 0;
        for (const Quad_view* const quad_view : m_quad_views) {
            if (!quad_view->is_quad_visible()) {
                continue;
            }
            ERHE_VERIFY(view.clip_quad_count < erhe::renderer::View::max_clip_quad_count);
            view.world_from_clip_quads[view.clip_quad_count++] = glm::scale(
                quad_view->get_world_from_quad(world_from_head),
                glm::vec3{0.5f * quad_view->get_local_width(), 0.5f * quad_view->get_local_height(), 1.0f}
            );
        }
    }
}

auto Headset_view::get_ui_quad_distance() const -> std::optional<float>
{
    return m_quad_ray_distance.has_value() ? m_quad_ray_distance : Scene_view::get_ui_quad_distance();
}

void Headset_view::update_pointer_trace()
{
    constexpr std::chrono::milliseconds c_hold    {600};
    constexpr std::chrono::milliseconds c_interval{500};

    const erhe::xr::Xr_actions* const        right   = m_headset->get_actions_right();
    const erhe::xr::Xr_action_boolean* const a_click = (right != nullptr) ? right->a_click : nullptr;
    if ((a_click == nullptr) || (a_click->state.currentState != XR_TRUE)) {
        m_next_pointer_trace.reset();
        return;
    }
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (!m_next_pointer_trace.has_value()) {
        m_next_pointer_trace = now + c_hold;
    } else if (now >= m_next_pointer_trace.value()) {
        m_next_pointer_trace = now + c_interval;
        log_pointer_trace();
    }
}

void Headset_view::update_capture_request()
{
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

    const erhe::xr::Xr_actions* const        left    = m_headset->get_actions_left();
    const erhe::xr::Xr_action_float* const trigger = (left != nullptr) ? left->trigger_value : nullptr; // the Touch controllers have no trigger click
    if ((trigger == nullptr) || (trigger->state.isActive != XR_TRUE) || (trigger->state.currentState < 0.5f)) {
        m_capture_hold_start.reset();
        m_capture_requested = false;
        return;
    }
    if (!m_capture_hold_start.has_value()) {
        m_capture_hold_start = now;
    } else if (!m_capture_requested && ((now - m_capture_hold_start.value()) >= 600ms)) {
        m_capture_requested = true;
        ++m_capture_serial;
        log_xr->info("Headset capture {}: requested", m_capture_serial);
        log_quad_layers();
        log_pointer_trace();
    }
}

void Headset_view::log_quad_layers() const
{
    const glm::mat4 world_from_head = m_root_camera ? m_root_camera->world_from_node() : glm::mat4{1.0f};
    const glm::mat4 head_from_world = glm::inverse(world_from_head);
    log_xr->info("  head position {} forward {} up {}", glm::vec3{world_from_head[3]}, -glm::vec3{world_from_head[2]}, glm::vec3{world_from_head[1]});
    for (const Quad_view* const quad_view : m_quad_views) {
        const float     x               = 0.5f * quad_view->get_local_width();
        const float     y               = 0.5f * quad_view->get_local_height();
        const glm::mat4 head_from_layer = head_from_world * quad_view->get_world_from_quad();
        const auto      get_point       = [](const glm::mat4& m, const float px, const float py) -> glm::vec3 { return glm::vec3{m * glm::vec4{px, py, 0.0f, 1.0f}}; };
        log_xr->info(
            "  quad {} visible {} {} x {} in head space: bottom left {} top right {}",
            static_cast<const void*>(quad_view), quad_view->is_quad_visible(), quad_view->get_width(), quad_view->get_height(),
            get_point(head_from_layer, -x, -y), get_point(head_from_layer, x, y)
        );
    }
}

void Headset_view::log_pointer_trace() const
{
    const std::optional<glm::vec3> origin    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> direction = get_control_ray_direction_in_world();
    if (!origin.has_value() || !direction.has_value()) {
        log_xr->info("Pointer trace: no control ray");
        return;
    }
    const glm::vec3 head = m_root_camera ? glm::vec3{m_root_camera->position_in_world()} : glm::vec3{0.0f};
    log_xr->info("Pointer trace: ray {} direction {} head {} drag held {}", origin.value(), direction.value(), head, is_analytic_drag_held());
    for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot) {
        const Hover_entry& entry = get_hover(static_cast<uint32_t>(slot));
        if (entry.valid && entry.position.has_value()) {
            log_xr->info(
                "  hover {}: '{}' at {:.4f}, front {:.4f}",
                Hover_entry::slot_names[slot],
                (entry.analytic_provider != nullptr) ? entry.analytic_provider->get_analytic_hover_name() : entry.get_name(),
                glm::dot(entry.position.value() - origin.value(), direction.value()),
                get_front_distance(entry).value_or(0.0f)
            );
        }
    }
    for (const Quad_view* const quad_view : m_quad_views) {
        const std::optional<glm::vec3> hit = quad_view->is_quad_visible() ? quad_view->intersect_ray(origin.value(), direction.value()) : std::nullopt;
        log_xr->info(
            "  quad {}: visible {} hit at {:.4f} hovered {} covered {} center {}",
            static_cast<const void*>(quad_view),
            quad_view->is_quad_visible(),
            hit.has_value() ? glm::dot(hit.value() - origin.value(), direction.value()) : -1.0f,
            quad_view == m_hovered_quad_view,
            is_quad_view_covered(*quad_view),
            glm::vec3{quad_view->get_world_from_quad()[3]}
        );
    }
    const Handle_visualizations* const gizmo = m_context.transform_tool->shared.get_visualizations();
    if (gizmo != nullptr) {
        const std::optional<Handle_pick> pick = gizmo->pick(m_root_camera ? gizmo->get_eye(*m_root_camera) : origin.value(), origin.value(), direction.value());
        log_xr->info(
            "  gizmo: hovered {} active {} under the ray {} at {:.4f} front {:.4f} scale {:.4f} anchor {}",
            c_str(m_context.transform_tool->get_hover_handle()),
            c_str(m_context.transform_tool->get_active_handle()),
            pick.has_value() ? c_str(pick->handle) : "none",
            pick.has_value() ? pick->t : -1.0f,
            pick.has_value() ? pick->front_t : -1.0f,
            gizmo->get_view_scale(),
            m_context.transform_tool->shared.world_from_anchor.get_translation()
        );
    }
}

void Headset_view::register_quad_view(Quad_view* quad_view)
{
    m_quad_views.push_back(quad_view);
}

void Headset_view::unregister_quad_view(Quad_view* quad_view)
{
    m_quad_views.erase(
        std::remove(m_quad_views.begin(), m_quad_views.end(), quad_view),
        m_quad_views.end()
    );
    if (m_hovered_quad_view == quad_view) {
        m_hovered_quad_view = nullptr;
    }
}

auto Headset_view::is_quad_view_covered(const Rendertarget_view& quad_view) const -> bool
{
    if (is_analytic_drag_held()) {
        return true;
    }
    if (m_hovered_quad_view != &quad_view) {
        // A view that is a scene mesh is not registered: the raytrace finds it.
        return std::any_of(
            m_quad_views.begin(), m_quad_views.end(),
            [&quad_view](const Rendertarget_view* const registered) -> bool { return registered == &quad_view; }
        );
    }
    // update_hover_with_analytic_tools() has left out what is behind the quad.
    const Hover_entry& tool = get_hover(Hover_entry::tool_slot);
    return tool.valid && (tool.analytic_provider != nullptr);
}

void Headset_view::update_id_render(erhe::graphics::Command_buffer& command_buffer)
{
    if ((m_context.id_renderer == nullptr) || !m_pointer_pick_camera) {
        return;
    }
    const std::optional<glm::mat4> world_from_control = get_world_from_control();
    if (!world_from_control.has_value()) {
        return;
    }
    // The scene this frame renders (render phase; see render_headset()).
    const std::shared_ptr<Scene_root> scene_root = get_render_scene_root();
    if (!scene_root) {
        return;
    }
    // Place the pick camera at the controller aim pose. world_from_control
    // already looks down -Z along the control ray (see
    // get_control_ray_direction_in_world), which matches the camera's own
    // -Z view direction, so it can be used directly as the node transform.
    m_pointer_pick_camera->set_parent_from_node(world_from_control.value());

    // Node world transforms (incl. the pick camera) and the joint matrices
    // the ID skinning variant samples must be current before the pass runs.
    scene_root->get_scene().update_node_transforms();

    // Joint UBO/SSBO, exactly as App_rendering::render_id: bind the same
    // Joint_buffer Forward_renderer uses so the ID skinning branch reads
    // posed joint matrices. Static-only scenes leave it null.
    erhe::scene_renderer::Joint_buffer* joint_buffer{nullptr};
    m_render_joint_poses.capture(scene_root->get_scene().get_skins());
    const std::span<const erhe::scene_renderer::Joint_pose> joint_poses = m_render_joint_poses.get_poses();
    if ((m_context.forward_renderer != nullptr) && !joint_poses.empty()) {
        joint_buffer = &m_context.forward_renderer->get_joint_buffer();
    }

    const int                  extent = Id_renderer::get_extent();
    const erhe::math::Viewport viewport{.x = 0, .y = 0, .width = extent, .height = extent};

    const auto& layers = scene_root->layers();

    const erhe::scene::Camera_snapshot pick_camera{*m_pointer_pick_camera};
    const std::span<const std::shared_ptr<erhe::scene::Mesh>> mesh_spans[] = {
        layers.content()->meshes,
        layers.rendertarget()->meshes
    };
    // The SDFs through the same path as the desktop id pass (App_rendering::prepare_id()).
    Sdf_raymarch_renderer* const sdf_renderer = m_context.sdf_raymarch_renderer;
    m_sdf_id_draws.clear();
    if (sdf_renderer != nullptr) {
        scene_root->get_geometry_graph_mesh_system().collect_sdf_id_draws(*sdf_renderer, m_sdf_id_draws);
    }
    // The headset prepares its pick pass where it renders it, in the render
    // phase (doc/editor/render_thread.md section 2.2 lists its live reads).
    m_context.id_renderer->render_immediate(
        Id_renderer::Prepare_parameters{
            .mesh_spans      = mesh_spans,
            .material_set    = &scene_root->get_material_set(),
            // Same repurposing of id_renderer.enabled as the desktop path:
            // false -> ID pass covers deformed meshes only (raytrace covers
            // static), true -> ID pass covers everything.
            .mesh_filter     = m_context.id_renderer->covers_all_meshes()
                ? Id_renderer::Mesh_filter::all
                : Id_renderer::Mesh_filter::deformed_only,
            .sdf_draws       = m_sdf_id_draws,
            .sdf_renderer    = sdf_renderer
        },
        Id_renderer::Render_parameters{
            .command_buffer     = command_buffer,
            .viewport           = viewport,
            .camera             = pick_camera,
            .x                  = extent / 2,
            .y                  = extent / 2,
            .reverse_depth      = get_reverse_depth(),
            .depth_range        = get_depth_range(),
            .conventions        = get_conventions(),
            .wind_parameters    = scene_root->get_render_settings(m_context.graphics_device->get_frame_index()).wind_parameters,
            .joint_buffer       = joint_buffer,
            .joint_poses        = joint_poses
        }
    );
    m_sdf_id_draws.clear();
}

auto Headset_view::get_pick_position_in_world(const float depth) const -> std::optional<glm::vec3>
{
    if (!m_pointer_pick_camera) {
        return {};
    }
    const int                  extent = Id_renderer::get_extent();
    const erhe::math::Viewport viewport{.x = 0, .y = 0, .width = extent, .height = extent};
    const erhe::scene::Camera_projection_transforms projection_transforms =
        m_pointer_pick_camera->projection_transforms(viewport, get_reverse_depth(), get_depth_range(), get_conventions());
    const glm::mat4 world_from_clip = projection_transforms.clip_from_world.get_inverse_matrix();

    // The pick is read at the framebuffer centre (the control ray); unproject
    // that window position at the sampled depth back into world space.
    return erhe::math::unproject<float>(
        world_from_clip,
        glm::vec3{static_cast<float>(extent) * 0.5f, static_cast<float>(extent) * 0.5f, depth},
        0.0f,
        1.0f,
        0.0f,
        0.0f,
        static_cast<float>(extent),
        static_cast<float>(extent),
        get_conventions()
    );
}

void Headset_view::update_hover_with_id_render()
{
    if (m_context.id_renderer == nullptr) {
        return;
    }
    const int extent = Id_renderer::get_extent();
    const Id_renderer::Id_query_result id_query = m_context.id_renderer->get(extent / 2, extent / 2);
    if (!id_query.valid) {
        return;
    }

    if (id_query.node) {
        // A raymarched SDF: a content entry naming its node, its normal from the CPU form of the function; no mesh or facet.
        Hover_entry sdf_entry{
            .valid     = true,
            .item_weak = id_query.node,
            .position  = get_pick_position_in_world(id_query.depth)
        };
        Geometry_graph_mesh_system* const mesh_system = find_geometry_graph_mesh_system(*id_query.node);
        if ((mesh_system != nullptr) && sdf_entry.position.has_value()) {
            sdf_entry.normal = mesh_system->get_sdf_hit_normal(*id_query.node, sdf_entry.position.value());
        }
        merge_hover(Hover_entry::content_slot, sdf_entry);
        return;
    }

    Hover_entry entry{
        .valid                      = id_query.valid,
        .scene_mesh_weak            = id_query.mesh,
        .scene_mesh_primitive_index = id_query.index_of_gltf_primitive_in_mesh,
        .position                   = get_pick_position_in_world(id_query.depth)
        // The GPU id pass yields a GEO facet id (not a triangle); entry.facet is
        // set from id_query.facet_id below.
    };

    std::shared_ptr<erhe::scene::Mesh> scene_mesh = entry.scene_mesh_weak.lock();
    if (scene_mesh) {
        const erhe::scene::Node* node = scene_mesh.get();
        ERHE_VERIFY(node != nullptr);
        const erhe::scene::Mesh_primitive& mesh_primitive = scene_mesh->get_primitives()[entry.scene_mesh_primitive_index];
        const erhe::primitive::Primitive&  primitive      = *mesh_primitive.primitive.get();
        const std::shared_ptr<erhe::primitive::Primitive_shape> shape = primitive.get_shape_for_raytrace();
        if (shape) {
            // Non-blocking, see doc/erhe/primitive_shape_locking.md.
            entry.geometry = shape->get_geometry_const();
            if (entry.geometry) {
                const GEO::Mesh& geo_mesh = entry.geometry->get_mesh();
                // The id pass emits the GEO facet index per vertex, so id_query.facet_id
                // is the facet directly. Guard against an out-of-range value.
                const GEO::index_t facet_count   = static_cast<GEO::index_t>(geo_mesh.facets.nb());
                const GEO::index_t hovered_facet = static_cast<GEO::index_t>(id_query.facet_id);
                entry.facet = (hovered_facet < facet_count) ? hovered_facet : GEO::NO_INDEX;
                if (entry.facet != GEO::NO_INDEX) {
                    const bool       negative_determinant   = (node->get_flag_bits() & erhe::Item_flags::negative_determinant) == erhe::Item_flags::negative_determinant;
                    const GEO::vec3f facet_normal           = erhe::geometry::mesh_facet_normalf(geo_mesh, entry.facet);
                    const glm::vec3  local_normal           = erhe::geometry::to_glm_vec3(facet_normal);
                    const glm::mat4  world_from_node        = node->world_from_node();
                    const glm::mat4  normal_world_from_node = glm::transpose(glm::adjugate(world_from_node));
                    const glm::vec3  normal_in_world        = glm::vec3{normal_world_from_node * glm::vec4{local_normal, 0.0f}};
                    const glm::vec3  unit_normal            = glm::normalize(normal_in_world);
                    entry.normal = negative_determinant ? -unit_normal : unit_normal;
                }
            }
        }
    }

    using namespace erhe::utility;
    const uint64_t flags = (id_query.mesh != nullptr) && scene_mesh ? scene_mesh->get_flag_bits() : 0;
    const bool hover_content      = id_query.mesh && test_bit_set(flags, erhe::Item_flags::content     );
    const bool hover_tool         = id_query.mesh && test_bit_set(flags, editor::Editor_item_flags::tool        );
    const bool hover_brush        = id_query.mesh && test_bit_set(flags, editor::Editor_item_flags::brush       );
    const bool hover_rendertarget = id_query.mesh && test_bit_set(flags, editor::Editor_item_flags::rendertarget);

    // Merge into the slot the mesh's role flag matches; merge_hover only
    // overrides a raytrace result when this candidate is closer along the
    // control ray. Mirrors Viewport_scene_view::update_hover_with_id_render.
    if (hover_content     ) { merge_hover(Hover_entry::content_slot     , entry); }
    if (hover_tool        ) { merge_hover(Hover_entry::tool_slot        , entry); }
    if (hover_brush       ) { merge_hover(Hover_entry::brush_slot       , entry); }
    if (hover_rendertarget) { merge_hover(Hover_entry::rendertarget_slot, entry); }
}

auto Headset_view::wait_frame() -> erhe::xr::Frame_timing
{
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return erhe::xr::Frame_timing{};
    }

    if (!is_active()) {
        return erhe::xr::Frame_timing{};
    }

    // m_poll_events_ok is main-thread state from the previous prepare phase
    // (M2); xrWaitFrame is not called after a failed event poll.
    if (!m_poll_events_ok) {
        return erhe::xr::Frame_timing{};
    }

    return m_headset->wait_frame();
}

auto Headset_view::begin_frame(const erhe::xr::Frame_timing& frame_timing) -> bool
{
    m_frame_timing = frame_timing;
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return false;
    }

    m_frame_timing.begin_ok = m_headset->begin_frame(m_frame_timing);
    if (m_frame_timing.wait_ok && !m_frame_timing.begin_ok) {
        // xrBeginFrame failed: there is no frame to render or end.
        m_frame_timing.should_render = false;
    }
    return m_frame_timing.begin_ok;
}

auto Headset_view::render_headset(erhe::graphics::Command_buffer& command_buffer) -> bool
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return false;
    }

    if (!m_frame_timing.begin_ok) {
        return false;
    }
    // The node's pre-execute hook ran for this frame
    // (add_render_cull_view()); the headset's color passes draw with its view.
    ERHE_VERIFY(m_render_cull_frame_index == m_app_context.graphics_device->get_frame_index());
    // The frame began, so it must end in this frame too: an unpaired
    // xrBeginFrame makes the next one return XR_FRAME_DISCARDED. A frame
    // that cannot be used (events or actions failed this frame) is ended
    // with no layers.
    // No scene yet (the startup scene loads): the loading screen's frame,
    // when there is one, instead of an empty frame.
    if (
        m_poll_events_ok &&
        m_loading_screen &&
        !m_loading_screen_release_frame.has_value() &&
        !get_render_scene_root() &&
        m_frame_timing.should_render &&
        m_use_multiview
    ) {
        m_loading_screen->take_render_lines();
        const bool rendered = m_headset->render_multiview(
            command_buffer,
            [this](const erhe::xr::Render_views_frame& frame, erhe::graphics::Command_buffer& views_cb) -> bool {
                return m_loading_screen->render_xr_multiview(frame, views_cb);
            }
        );
        m_headset->end_frame(rendered);
        m_frame_timing = erhe::xr::Frame_timing{};
        return rendered;
    }
    if (!m_poll_events_ok || !m_update_actions_ok) {
        m_headset->end_frame(false);
        m_frame_timing = erhe::xr::Frame_timing{};
        return false;
    }

    // The scene this frame renders: the render view copy
    // prepare_render_view() took in this frame's M2, after update_actions()
    // found the headset homed. A later M2 may re-home the headset
    // (Editor::home_tools()) while this frame renders.
    const std::shared_ptr<Scene_root> frame_scene_root = get_render_scene_root();
    ERHE_VERIFY(frame_scene_root);
    const std::shared_ptr<erhe::scene::Node> frame_scene_root_node = frame_scene_root->get_scene().get_root_node();

    // Reconcile the passthrough state with what the scene needs this frame:
    // keep passthrough running when the sky is disabled (the scene clears its
    // background to transparent, so the room shows around the scene content)
    // or when the passthrough_fb config keeps it on for the whole session;
    // pause it otherwise (the opaque sky covers the background anyway).
    // set_passthrough_active() is a no-op when the state already matches or
    // passthrough is unavailable, and pausing/resuming also restores or
    // re-suppresses the boundary visibility (see Xr_session). Gated on
    // should_render so a non-rendered frame (headset off-head, including
    // across the init boundary) leaves passthrough untouched. This also
    // handles the init -> scene hand-off: the init status screen always runs
    // with passthrough, and the first rendered scene frame settles it to the
    // state the Settings imply. In benchmark mode the benchmark file's
    // passthrough value decides instead, for the whole run.
    if (m_frame_timing.should_render && m_benchmark_mode) {
        m_headset->set_passthrough_active(m_benchmark_passthrough == Benchmark_passthrough::on);
    } else if (m_frame_timing.should_render) {
        // Sky enable resolved per scene (#239): a scene may override the sky off,
        // which enables passthrough for this headset view.
        const std::shared_ptr<Scene_root> sky_scene_root = frame_scene_root;
        const bool sky_enabled = (sky_scene_root != nullptr)
            ? sky_scene_root->get_render_settings(m_app_context.graphics_device->get_frame_index()).sky.enabled
            : m_app_context.render_settings->sky.enabled;
        const bool want_passthrough =
            m_headset->get_configuration().passthrough_fb ||
            !sky_enabled;
        m_headset->set_passthrough_active(want_passthrough);
    }

    if (m_request_renderdoc_capture) {
        m_app_context.graphics_device->start_frame_capture();
        m_renderdoc_capture_started = true;
        m_request_renderdoc_capture = false;
    }

    // Deformed-mesh pick. Rendered once per frame (NOT per view) from the
    // controller-aligned pick camera into the Id_renderer's own offscreen
    // 2D target, before the eye / multiview passes are recorded. The result
    // is read back next frame in update_hover_with_id_render(). Independent
    // of the multiview vs per-eye choice below: the ID pass is single-view
    // and writes its own framebuffer.
    {
        // The Scene Control window's scene object hits switch of this frame
        // (prepare_render_view()); off skips the ID pick pass.
        const uint64_t             frame_index = m_app_context.graphics_device->get_frame_index();
        const Frame_settings_slot& slot        = m_frame_settings_slots[frame_index % m_frame_settings_slots.size()];
        const bool scene_object_hits = (slot.frame_index != frame_index) || slot.scene_object_hits;
        if (m_frame_timing.should_render && !m_benchmark_mode && scene_object_hits) {
            const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
            update_id_render(command_buffer);
            m_id_pick_timing.add(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start_time).count());
            m_id_pick_timing.log_if_due("ID pick pass recording (render phase, CPU)");
        } else {
            m_id_pick_timing.reset();
        }
    }

    // Multiview render path. Acquires the shared layered swapchain,
    // opens a single Render_pass with view_mask = (1 << view_count) -
    // 1, builds per-view Camera_view_inputs, and drives composer.render
    // once. The pipelines handed to Forward_renderer on this path must
    // carry the multiview-compiled shader_stages so gl_ViewIndex
    // resolves and each eye reads its own camera entry from
    // cameras[gl_ViewIndex]. Content_wide_line_renderer and
    // Debug_renderer feed the same multiview pass via per-view-strided
    // compute (see doc/erhe/debug_renderer_multiview.md). Mirror mode is still
    // skipped under multiview; the ID pick pass runs once above,
    // independent of this path.
    if (m_frame_timing.should_render && m_use_multiview) {
        auto multiview_callback = [this, &frame_scene_root, &frame_scene_root_node](const erhe::xr::Render_views_frame& frame_in, erhe::graphics::Command_buffer& views_cb) -> bool {
            erhe::graphics::Texture* color_texture         = frame_in.shared_color_texture;
            erhe::graphics::Texture* depth_stencil_texture = frame_in.shared_depth_stencil_texture;
            ERHE_VERIFY(color_texture != nullptr);

            // Update each per-eye Headset_view_resources from the
            // matching Render_view so the Camera nodes / projections
            // are current. update() also writes back near/far_depth
            // into the Render_view, which Xr_session reads for
            // composition_layer_depth_infos. Cast away const on the
            // frame views to allow the back-write -- the frame is
            // owned by Xr_session and the callback is the documented
            // place to update it.
            erhe::xr::Render_views_frame& frame = const_cast<erhe::xr::Render_views_frame&>(frame_in);
            std::vector<erhe::scene_renderer::Camera_view_input>& view_inputs = m_view_inputs;
            view_inputs.clear();
            m_view_camera_snapshots.clear();
            const erhe::math::Viewport viewport_xy{
                .x      = 0,
                .y      = 0,
                .width  = static_cast<int>(frame.width),
                .height = static_cast<int>(frame.height)
            };
            erhe::scene::Camera* primary_camera = nullptr;
            for (erhe::xr::Render_view& render_view : frame.views) {
                const std::shared_ptr<Headset_view_resources>& view_resources = get_multiview_view_resources(render_view, frame_scene_root_node);
                if (!view_resources->is_valid()) {
                    return false;
                }
                const erhe::scene::Projection::Fov_sides fov_sides{render_view.fov_left, render_view.fov_right, render_view.fov_up, render_view.fov_down};
                view_resources->update(render_view, fov_sides, frame_scene_root_node);
                erhe::scene::Camera* camera = view_resources->get_camera();
                if (primary_camera == nullptr) {
                    primary_camera = camera;
                }
                // The eye camera as the copy the renderers read (the headset
                // owns and updates its eye cameras in the render phase).
                m_view_camera_snapshots.emplace_back(*camera);
            }
            for (const erhe::scene::Camera_snapshot& camera_snapshot : m_view_camera_snapshots) {
                view_inputs.push_back(erhe::scene_renderer::Camera_view_input{
                    .camera     = &camera_snapshot,
                    .viewport   = viewport_xy
                });
            }

            // Update scene transforms once per frame (not per view).
            const std::shared_ptr<Scene_root>& scene_root = frame_scene_root;
            scene_root->get_scene().update_node_transforms();
            m_app_context.app_message_bus->render_scene_view.send_message(Render_scene_view_message{.scene_view = this});

            // Debug_renderer multi-camera setup (Phase 3 of the
            // multiview port). Build one erhe::renderer::View per eye
            // so Debug_renderer's compute can fan world-space line
            // submissions out to a per-eye triangle slab and the
            // multiview vertex shader can pick the right slab via
            // gl_ViewIndex inside the multiview render pass below.
            // Tool / Renderable submissions push lines via
            // Primitive_renderer once -- the lines are world-space and
            // identical across views.
            std::vector<erhe::renderer::View>& debug_views = m_debug_views;
            debug_views.clear();
            for (const erhe::scene_renderer::Camera_view_input& view_input : view_inputs) {
                ERHE_VERIFY(view_input.camera != nullptr);
                const erhe::scene::Projection& projection      = view_input.camera->projection();
                const erhe::scene::Transform clip_from_camera = projection.clip_from_node_transform(
                    view_input.viewport, get_reverse_depth(), get_depth_range(), get_conventions()
                );
                const glm::mat4              clip_from_world = clip_from_camera.get_matrix() * view_input.camera->node_from_world();
                const glm::mat4              world_from_node = view_input.camera->world_from_node();
                const erhe::scene::Projection::Fov_sides fov  = projection.get_fov_sides(view_input.viewport);
                debug_views.push_back(erhe::renderer::View{
                    .clip_from_world = clip_from_world,
                    .viewport        = glm::vec4{
                        static_cast<float>(viewport_xy.x),
                        static_cast<float>(viewport_xy.y),
                        static_cast<float>(viewport_xy.width),
                        static_cast<float>(viewport_xy.height)
                    },
                    .fov_sides = glm::vec4{fov.left, fov.right, fov.up, fov.down},
                    .view_position_in_world = glm::vec4{world_from_node[3]}
                });
            }
            // The tools draw nothing behind the Hud and Hotbar, which the compositor draws.
            glm::mat4 world_from_head = primary_camera->world_from_node();
            world_from_head[3] = 0.5f * (debug_views.front().view_position_in_world + debug_views.back().view_position_in_world);
            set_clip_quads(debug_views, world_from_head);
            const std::size_t debug_frame_slot = m_app_context.debug_renderer->begin_frame(
                viewport_xy,
                std::span<const erhe::renderer::View>{debug_views}
            );
            m_app_context.text_renderer->set_frame_slot(debug_frame_slot);
            const uint64_t                   tools_frame_index = m_app_context.graphics_device->get_frame_index();
            const Frame_settings_slot&       tools_slot        = m_frame_settings_slots[tools_frame_index % m_frame_settings_slots.size()];
            const std::optional<std::size_t> tools_frame_slot  = (tools_slot.frame_index == tools_frame_index) ? tools_slot.tools_frame_slot : std::nullopt;
            if (tools_frame_slot.has_value()) {
                m_app_context.debug_renderer->set_slot_views(tools_frame_slot.value(), std::span<const erhe::renderer::View>{debug_views});
            }

            // Render_context of the tool / renderable submission that
            // follows the wide-line feed. Encoder is nullptr at this point;
            // the tool / renderable submission stage does not need the
            // encoder for line accumulation. multiview_views is set so renderables
            // that are multiview-aware (Forward_renderer's compositor
            // path, Debug_renderer) pick the multiview shader stages.
            Render_context cpu_render_context {
                .command_buffer      = &views_cb,
                .encoder             = nullptr,
                .render_pass         = nullptr,
                .app_context         = m_app_context,
                .scene_view          = *this,
                .viewport_config     = m_viewport_config,
                .camera              = primary_camera,
                .camera_snapshot     = view_inputs.empty() ? nullptr : view_inputs.front().camera,
                .viewport_scene_view = nullptr,
                .scene_root          = frame_scene_root,
                .viewport            = viewport_xy,
                .views               = std::span<const erhe::scene_renderer::Camera_view_input>{view_inputs}
            };

            // Content wide-line compute path. Mirror viewport_scene_view's
            // setup but feed every view's clip_from_world to the renderer
            // via Camera_view_inputs so the compute shader writes one
            // triangle slab per eye to a single SSBO. The multiview
            // vertex shader then picks the per-eye slab via gl_ViewIndex
            // inside the layered render pass below.
            // The levels of detail the headset's culling view draws for the
            // meshes requested in the frame's prepare phase (the LOD window,
            // MCP get_lod_info), for the main thread.
            {
                const uint64_t                                     frame_index          = m_app_context.graphics_device->get_frame_index();
                const erhe::scene_renderer::Draw_list_scene* const frame_draw_list_scene = frame_scene_root->get_draw_list_scene();
                if ((frame_draw_list_scene != nullptr) && (m_app_context.app_rendering != nullptr)) {
                    const bool cull_view_valid =
                        (m_render_cull_frame_index == frame_index) &&
                        (m_render_cull_draw_list_scene == frame_draw_list_scene);
                    m_app_context.app_rendering->get_lod_drawn_levels().record_view(
                        frame_index,
                        *this,
                        *frame_draw_list_scene,
                        cull_view_valid ? m_render_cull_view : erhe::scene_renderer::Cull_view::none
                    );
                }
            }

            erhe::scene_renderer::Content_wide_line_renderer* content_wide_line_renderer = m_app_context.content_wide_line_renderer;
            const bool drive_wide_lines = (content_wide_line_renderer != nullptr) && content_wide_line_renderer->is_enabled();
            if (drive_wide_lines) {
                // The editor-global edge-line config (method + bias) reaches
                // the renderer as the frame's Render_settings copy (set_view_params()).
                content_wide_line_renderer->begin_frame();

                // The frame's feed, prepared in M2 (prepare_wide_line_feed()):
                // the render phase reads no mesh.
                const uint64_t frame_index = m_app_context.graphics_device->get_frame_index();
                if (!m_wide_line_feed_slots.empty()) {
                    const Wide_line_feed_slot& slot = m_wide_line_feed_slots[frame_index % m_wide_line_feed_slots.size()];
                    if (slot.frame_index == frame_index) {
                        erhe::graphics::Scoped_debug_group content_wide_line_renderer_debug_group{
                            views_cb,
                            "content_wide_line_renderer (multiview)"
                        };
                        // The levels of detail the headset's culling view
                        // selects (add_render_cull_view(), this frame); the
                        // prepared levels without one.
                        const erhe::scene_renderer::Draw_list_scene* const feed_draw_list_scene = frame_scene_root->get_draw_list_scene();
                        const bool cull_view_valid =
                            (m_render_cull_frame_index == frame_index) &&
                            (m_render_cull_draw_list_scene == feed_draw_list_scene);
                        content_wide_line_renderer->add_feed(
                            slot.feed,
                            erhe::scene_renderer::Content_wide_line_lod_view{
                                .draw_list_scene = feed_draw_list_scene,
                                .frame_index     = frame_index,
                                .cull_view       = cull_view_valid ? m_render_cull_view : erhe::scene_renderer::Cull_view::none
                            }
                        );
                    }
                }
            }

            m_app_context.tools        ->render_viewport_tools(cpu_render_context);
            m_app_context.app_rendering->render_viewport_renderables(cpu_render_context);

            // Combined compute pass for both renderers. Either one (or
            // both) may have queued work; the barrier below covers SSBO
            // and vertex-attribute readers downstream regardless of
            // which compute ran.
            {
                erhe::graphics::Scoped_gpu_timer scoped_compute_gpu_timer{*m_multiview_compute_gpu_timer, views_cb};
                {
                    erhe::graphics::Compute_command_encoder compute_encoder = m_app_context.graphics_device->make_compute_command_encoder(views_cb);
                    if (drive_wide_lines) {
                        content_wide_line_renderer->set_view_params(
                            std::span<const erhe::scene_renderer::Camera_view_input>{view_inputs},
                            get_reverse_depth(),
                            get_depth_range(),
                            m_app_context.render_settings->edge_line_bias_margin,
                            get_conventions()
                        );
                        // The wind the forward pass sways the fills with, so swaying edge lines follow them.
                        content_wide_line_renderer->set_wind_parameters(
                            scene_root->get_render_settings(m_app_context.graphics_device->get_frame_index()).wind_parameters
                        );
                        // The joint range the skinned ribbon vertex shader
                        // poses edge lines with (bind pose without it);
                        // disjoint from Forward_renderer's render() range.
                        if (m_app_context.forward_renderer != nullptr) {
                            m_render_joint_poses.capture(scene_root->get_scene().get_skins());
                            erhe::scene_renderer::Joint_buffer& joint_buffer = m_app_context.forward_renderer->get_joint_buffer();
                            erhe::graphics::Ring_buffer_range joint_buffer_range = joint_buffer.update(
                                glm::uvec4{0xffffffffu, 0u, 0u, 0u}, {}, m_render_joint_poses.get_poses()
                            );
                            content_wide_line_renderer->set_joint_buffer(&joint_buffer, std::move(joint_buffer_range));
                        }
                    }
                    m_app_context.debug_renderer->compute(compute_encoder);
                }
                // Compute -> vertex barrier. The single-view per-eye
                // path reads the triangle buffer via the input
                // assembler (vertex_attrib_array_barrier_bit). The
                // multiview path's vertex shader reads it as a
                // read-only SSBO instead (shader_storage_barrier_bit)
                // so the multiview vertex stage can index the per-eye
                // slab via gl_ViewIndex. Issue both bits because
                // multiview content rendering, multiview Debug_renderer,
                // and (single-view) tool / mirror dispatches share
                // this command buffer.
                // Must be emitted after the compute encoder scope ends;
                // on Metal the cb cannot be split while a compute
                // encoder is open.
                views_cb.memory_barrier(
                    erhe::graphics::Memory_barrier_mask::vertex_attrib_array_barrier_bit |
                    erhe::graphics::Memory_barrier_mask::shader_storage_barrier_bit
                );
            }

            erhe::graphics::Render_pass_descriptor render_pass_descriptor{};
            render_pass_descriptor.color_attachments[0].texture       = color_texture;
            render_pass_descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
            render_pass_descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
            render_pass_descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::color_attachment;
            render_pass_descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::color_attachment_optimal;
            render_pass_descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::color_attachment;
            render_pass_descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::color_attachment_optimal;
            // Transparent clear: with the sky enabled the fullscreen sky pass
            // covers every background pixel (sky.frag writes alpha 1.0), so
            // this value is never visible. With the sky disabled the alpha-0
            // background lets the camera passthrough layer (submitted under
            // this projection layer) show through -- mixed reality editing.
            // Without passthrough the compositor composites against black.
            render_pass_descriptor.color_attachments[0].clear_value   = {0.0, 0.0, 0.0, 0.0};
            if (depth_stencil_texture != nullptr) {
                render_pass_descriptor.depth_attachment.texture       = depth_stencil_texture;
                render_pass_descriptor.depth_attachment.load_action   = erhe::graphics::Load_action::Clear;
                // Clear to the convention's far value (reverse-Z 0.0, forward-Z 1.0).
                // Without this it defaults to 0.0, which under forward-Z is the near
                // plane, so every fragment fails the depth test and only the clear
                // color shows (no 3D scene).
                render_pass_descriptor.depth_attachment.clear_value[0] = get_reverse_depth() ? 0.0 : 1.0;
                render_pass_descriptor.depth_attachment.store_action  = erhe::graphics::Store_action::Store;
                render_pass_descriptor.depth_attachment.usage_before  = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
                render_pass_descriptor.depth_attachment.layout_before = erhe::graphics::Image_layout::depth_stencil_attachment_optimal;
                render_pass_descriptor.depth_attachment.usage_after   = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
                render_pass_descriptor.depth_attachment.layout_after  = erhe::graphics::Image_layout::depth_stencil_attachment_optimal;
                // When the depth swapchain format carries a stencil aspect (d24_s8,
                // d32_s8), declare the stencil attachment so stencilLoadOp = CLEAR
                // and the per-frame stencil starts at 0. Without this the Vulkan
                // render pass leaves stencilLoadOp = DONT_CARE and stencil contents
                // leak across frames, breaking the selection-outline scheme that
                // tests bit 7 written by polygon_fill_standard_selected. The
                // per-eye path mirrors this in headset_view_resources.cpp.
                if (erhe::dataformat::get_stencil_size_bits(depth_stencil_texture->get_pixelformat()) > 0) {
                    render_pass_descriptor.stencil_attachment.texture       = depth_stencil_texture;
                    render_pass_descriptor.stencil_attachment.load_action   = erhe::graphics::Load_action::Clear;
                    render_pass_descriptor.stencil_attachment.store_action  = erhe::graphics::Store_action::Dont_care;
                    render_pass_descriptor.stencil_attachment.usage_before  = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
                    render_pass_descriptor.stencil_attachment.layout_before = erhe::graphics::Image_layout::depth_stencil_attachment_optimal;
                    render_pass_descriptor.stencil_attachment.usage_after   = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
                    render_pass_descriptor.stencil_attachment.layout_after  = erhe::graphics::Image_layout::depth_stencil_attachment_optimal;
                }
            }
            render_pass_descriptor.render_target_width  = static_cast<int>(frame.width);
            render_pass_descriptor.render_target_height = static_cast<int>(frame.height);
            render_pass_descriptor.view_mask            = frame.view_mask;
            // Fixed foveated rendering: attach the shared (2D-array) fragment
            // density map when present (nullptr otherwise; ignored on non-Vulkan).
            render_pass_descriptor.fragment_density_map_texture = frame.shared_fragment_density_map_texture;
            render_pass_descriptor.debug_label          = erhe::utility::Debug_label{"XR multiview"};

            // Generate the atmosphere LUTs once before the render pass (compute
            // dispatches + barriers cannot run inside a render pass). Sky mode is
            // resolved per scene (#239).
            const std::shared_ptr<Scene_root> sky_scene_root = frame_scene_root;
            const int sky_mode = (sky_scene_root != nullptr)
                ? sky_scene_root->get_render_settings(m_app_context.graphics_device->get_frame_index()).sky.mode
                : m_app_context.render_settings->sky.mode;
            if ((m_app_context.sky_renderer != nullptr) && (sky_mode == 1)) {
                m_app_context.sky_renderer->ensure_luts(*m_app_context.graphics_device, views_cb);
            }

            // Overdraw (doc/plans/overdraw_visualization.md "Headset"): the
            // slot prepare_render_view() wrote for this frame. Counting clears
            // the count buffer here, outside the render pass; the content
            // passes count in a first pass, and a second pass (loading the
            // attachments) draws the heat map, then the overlay passes and
            // the debug lines on top. Off: one pass, as without overdraw.
            const uint64_t             overdraw_frame_index = m_app_context.graphics_device->get_frame_index();
            const Frame_settings_slot& overdraw_slot        = m_frame_settings_slots[overdraw_frame_index % m_frame_settings_slots.size()];
            const Overdraw_mode        overdraw_mode        = (overdraw_slot.frame_index == overdraw_frame_index) ? overdraw_slot.mode : Overdraw_mode::off;
            const uint32_t             overdraw_view_count  = static_cast<uint32_t>(view_inputs.size());
            const bool                 count_overdraw       =
                (overdraw_mode != Overdraw_mode::off) &&
                is_overdraw_supported() &&
                (overdraw_view_count > 0);
            if (count_overdraw) {
                m_overdraw_view_state.begin_frame(
                    *m_app_context.graphics_device,
                    views_cb,
                    overdraw_frame_index,
                    to_overdraw_count(overdraw_mode),
                    static_cast<uint32_t>(frame.width),
                    static_cast<uint32_t>(frame.height) * overdraw_view_count
                );
                if (!m_overdraw_visualization) {
                    m_overdraw_visualization = std::make_unique<Headset_overdraw_visualization>(*m_app_context.graphics_device, overdraw_view_count);
                }
            } else if (overdraw_mode == Overdraw_mode::off) {
                m_overdraw_view_state.release();
            }

            const auto record_pass = [&](erhe::graphics::Render_pass& render_pass, const bool include_content, const bool include_overlay, const bool draw_overdraw)
            {
                erhe::graphics::Render_command_encoder encoder = m_app_context.graphics_device->make_render_command_encoder(views_cb);
                erhe::graphics::Scoped_render_pass scoped_render_pass{render_pass, views_cb};

                Render_context render_context {
                    .command_buffer      = &views_cb,
                    .encoder             = &encoder,
                    .render_pass         = &render_pass,
                    .app_context         = m_app_context,
                    .scene_view          = *this,
                    .viewport_config     = m_viewport_config,
                    .camera              = primary_camera,
                    .camera_snapshot     = view_inputs.empty() ? nullptr : view_inputs.front().camera,
                    .viewport_scene_view = nullptr,
                    .scene_root          = frame_scene_root,
                    .host_system_time_ns = m_app_context.render_phase_host_system_time_ns,
                    .indirect_light      = m_app_context.render_phase_indirect_light,
                    .viewport            = viewport_xy,
                    .shader_debug        = static_cast<erhe::scene_renderer::Shader_debug>(m_selected_shader_debug),
                    .shader_debug_range  = m_shader_debug_range,
                    .views               = std::span<const erhe::scene_renderer::Camera_view_input>{view_inputs},
                    .overdraw              = count_overdraw ? to_overdraw_count(overdraw_slot.mode) : erhe::scene_renderer::Overdraw_count::off,
                    .overdraw_count_buffer = count_overdraw ? m_overdraw_view_state.get_count_buffer(overdraw_frame_index) : nullptr,
                    // The union eye frustum's culling view and the passes'
                    // views (add_render_cull_view()).
                    .immediate_cull_draw_list_scene = m_render_cull_draw_list_scene,
                    .immediate_cull_view            = m_render_cull_view,
                    .immediate_pass_views           = std::span<const Composition_pass_views>{m_render_pass_views}
                };

                if (draw_overdraw) {
                    m_overdraw_visualization->draw(
                        encoder,
                        render_pass,
                        *m_app_context.mesh_memory,
                        *m_overdraw_view_state.get_count_buffer(overdraw_frame_index),
                        static_cast<uint32_t>(frame.width),
                        static_cast<uint32_t>(frame.height),
                        overdraw_slot.max_count,
                        get_overdraw_ramp(overdraw_slot.mode)
                    );
                }
                // No post-processing in VR: render content + overlay (tool /
                // rendertarget) in one pass. Tool / rendertarget passes still
                // ignore camera exposure (issue #230).
                if (include_content || include_overlay) {
                    m_app_context.app_rendering->render_composer(render_context, include_content, include_overlay);
                }

                if (include_overlay) {
                    // Debug_renderer multiview render. Inside the multiview
                    // render pass so gl_ViewIndex resolves to the right
                    // layer for each draw fanned out by the compute stage
                    // above. multiview = true picks the multiview-compiled
                    // shader stages and the multiview bind group layout.
                    if (tools_frame_slot.has_value()) {
                        m_app_context.debug_renderer->render(encoder, render_pass, viewport_xy, /*multiview=*/true, tools_frame_slot.value());
                    }
                    m_app_context.debug_renderer->render(
                        encoder, render_pass, viewport_xy, /*multiview=*/true, debug_frame_slot
                    );
                }
            };

            {
                // Outside the render pass: a timestamp written inside a
                // multiview render pass instance takes one query per view.
                erhe::graphics::Scoped_gpu_timer scoped_gpu_timer{*m_multiview_gpu_timer, views_cb};
                if (!count_overdraw) {
                    erhe::graphics::Render_pass multiview_render_pass{*m_app_context.graphics_device, render_pass_descriptor};
                    record_pass(multiview_render_pass, true, true, false);
                } else {
                    // The second pass loads what the first stored: keep the
                    // stencil (the selection outline tests it) too.
                    if (render_pass_descriptor.stencil_attachment.texture != nullptr) {
                        render_pass_descriptor.stencil_attachment.store_action = erhe::graphics::Store_action::Store;
                    }
                    render_pass_descriptor.debug_label = erhe::utility::Debug_label{"XR multiview content (overdraw)"};
                    erhe::graphics::Render_pass content_render_pass{*m_app_context.graphics_device, render_pass_descriptor};
                    record_pass(content_render_pass, true, false, false);

                    // The counting draws' atomics -> the heat map's reads.
                    views_cb.buffer_barrier(
                        *m_overdraw_view_state.get_count_buffer(overdraw_frame_index),
                        erhe::graphics::Buffer_usage_flag_bit_mask::storage_read | erhe::graphics::Buffer_usage_flag_bit_mask::storage_write | erhe::graphics::Buffer_usage_flag_bit_mask::fragment_shader,
                        erhe::graphics::Buffer_usage_flag_bit_mask::storage_read | erhe::graphics::Buffer_usage_flag_bit_mask::fragment_shader,
                        erhe::graphics::Barrier_scope::command_buffer
                    );

                    render_pass_descriptor.color_attachments[0].load_action = erhe::graphics::Load_action::Load;
                    if (render_pass_descriptor.depth_attachment.texture != nullptr) {
                        render_pass_descriptor.depth_attachment.load_action = erhe::graphics::Load_action::Load;
                    }
                    if (render_pass_descriptor.stencil_attachment.texture != nullptr) {
                        render_pass_descriptor.stencil_attachment.load_action  = erhe::graphics::Load_action::Load;
                        render_pass_descriptor.stencil_attachment.store_action = erhe::graphics::Store_action::Dont_care;
                    }
                    render_pass_descriptor.debug_label = erhe::utility::Debug_label{"XR multiview overdraw + overlay"};
                    erhe::graphics::Render_pass overlay_render_pass{*m_app_context.graphics_device, render_pass_descriptor};
                    record_pass(overlay_render_pass, false, true, true);
                }
            }
            if (count_overdraw) {
                m_app_context.overdraw_counter->reduce(views_cb, m_overdraw_view_state, overdraw_frame_index);
            }
            if (drive_wide_lines) {
                content_wide_line_renderer->end_frame();
            }
            // views_cb is the frame's last command buffer: Xr_session ends
            // and submits it (and submitted the frame command buffer before
            // it began), so the frame's occlusion words are ordered for the
            // host here, after this pass's occlusion test
            // (doc/plans/occlusion_culling.md "Headset").
            if (m_app_context.cull_frame_registry != nullptr) {
                m_app_context.cull_frame_registry->record_frame_end(views_cb);
            }
            // The frame slot's buffers are released by the editor at the
            // end of the render phase (Debug_renderer::release_frames).
            return true;
        };
        m_headset->render_multiview(command_buffer, multiview_callback);
        ++m_frame_number;
        if (m_renderdoc_capture_started) {
            m_app_context.graphics_device->end_frame_capture();
            m_renderdoc_capture_started = false;
        }
        m_headset->end_frame(m_frame_timing.should_render);
        // As on the per-view path below: this frame's timing is consumed.
        m_frame_timing = erhe::xr::Frame_timing{};
        return true;
    }

    if (m_frame_timing.should_render) {
        bool first_view = true;
        auto callback = [this, &first_view, &frame_scene_root, &frame_scene_root_node](erhe::xr::Render_view& render_view, erhe::graphics::Command_buffer& view_cb) -> bool {
            const std::shared_ptr<Headset_view_resources>& view_resources = get_headset_view_resources(render_view, frame_scene_root_node);
            if (!view_resources->is_valid()) {
                return false;
            }

            erhe::scene::Projection::Fov_sides fov_sides{render_view.fov_left, render_view.fov_right, render_view.fov_up, render_view.fov_down};
            if (m_context.OpenXR_mirror && first_view) {
                erhe::window::Context_window* window = m_context.context_window;
                //constexpr float near_value = 1.0f;
                float left_over_near  = std::tan(render_view.fov_left );
                float right_over_near = std::tan(render_view.fov_right);
                float up_over_near    = std::tan(render_view.fov_up   );
                float down_over_near  = std::tan(render_view.fov_down );
                float left            = /* near_value * */ left_over_near;
                float right           = /* near_value * */ right_over_near;
                float up              = /* near_value * */ up_over_near;
                float down            = /* near_value * */ down_over_near;
                float desired_aspect  = static_cast<float>(window->get_width()) / static_cast<float>(window->get_height());
                // (expansion + right - left) / (up - down) = desired_aspect   || * (up - down)
                // expansion + right - left = desired_aspect * (up - down)     || -right +left
                // expansion = desired_aspect * (up - donw) - right + left
                float expansion       = desired_aspect * (up - down) - right + left;
                float expanded_left   = left - 0.5f * expansion;
                float expanded_right  = right + 0.5f * expansion;
                erhe::scene::Projection::Fov_sides expanded_fov_sides{
                    std::atan(expanded_left),
                    std::atan(expanded_right),
                    render_view.fov_up,
                    render_view.fov_down
                };
                view_resources->update(render_view, expanded_fov_sides, frame_scene_root_node);
            } else {
                view_resources->update(render_view, fov_sides, frame_scene_root_node);
            }

            // Update scene node transforms
            // TODO can we do most of this only once per frame, not for each view?
            {
#if 1
                std::shared_ptr<Scene_root> scene_root = frame_scene_root;
                ERHE_VERIFY(scene_root);
                scene_root->get_scene().update_node_transforms();
#endif

                // TODO Consider multiple scene view being able to be (hover) active
                //      (viewport window and headset view).
                m_context.app_message_bus->hover_scene_view.send_message(
                    Hover_scene_view_message{.scene_view = this}
                );
                m_context.app_message_bus->render_scene_view.send_message(
                    Render_scene_view_message{.scene_view = this}
                );
            }

            auto& graphics_device = *m_context.graphics_device;
            erhe::graphics::Render_pass* mirror_render_pass = m_mirror_mode_window_render_pass.get();
            erhe::graphics::Render_pass* view_render_pass   = view_resources->get_render_pass();
            erhe::graphics::Render_pass* render_pass        = view_render_pass;
            erhe::math::Viewport viewport{
                .x      = 0,
                .y      = 0,
                .width  = static_cast<int>(render_view.width),
                .height = static_cast<int>(render_view.height)
            };

            erhe::scene::Camera* view_camera = view_resources->get_camera();
            // The eye camera as the copy the renderers read (the headset owns
            // and updates its eye cameras in the render phase).
            const erhe::scene::Camera_snapshot view_camera_snapshot{*view_camera};
            const erhe::scene_renderer::Camera_view_input single_view_input{
                .camera     = &view_camera_snapshot,
                .viewport   = viewport
            };
            Render_context render_context {
                .command_buffer      = &view_cb,
                .encoder             = nullptr, // filled in later once we start render pass
                .app_context         = m_context,
                .scene_view          = *this,
                .viewport_config     = m_viewport_config,
                .camera              = view_camera,
                .camera_snapshot     = &view_camera_snapshot,
                .viewport_scene_view = nullptr,
                .scene_root          = frame_scene_root,
                .host_system_time_ns = m_context.render_phase_host_system_time_ns,
                .indirect_light      = m_context.render_phase_indirect_light,
                .viewport            = viewport,
                .shader_debug        = static_cast<erhe::scene_renderer::Shader_debug>(m_selected_shader_debug),
                .shader_debug_range  = m_shader_debug_range,
                .views               = std::span<const erhe::scene_renderer::Camera_view_input>(&single_view_input, 1),
                // Both eyes draw with the union eye frustum's culling view
                // (add_render_cull_view()).
                .immediate_cull_draw_list_scene = m_render_cull_draw_list_scene,
                .immediate_cull_view            = m_render_cull_view
            };
            // A headset eye has no display scale: one logical pixel is one
            // framebuffer pixel.
            const erhe::renderer::View debug_view = erhe::renderer::Debug_renderer::view_from_camera(
                *render_context.camera,
                render_context.viewport,
                1.0f,
                m_context.graphics_device->get_info().coordinate_conventions
            );
            const std::size_t debug_frame_slot = m_context.debug_renderer->begin_frame(
                render_context.viewport,
                std::span<const erhe::renderer::View>(&debug_view, 1)
            );
            m_context.text_renderer->set_frame_slot(debug_frame_slot);
            m_context.tools         ->render_viewport_tools(render_context);
            m_context.app_rendering ->render_viewport_renderables(render_context);

            {
                {
                    erhe::graphics::Compute_command_encoder compute_encoder = graphics_device.make_compute_command_encoder(view_cb);
                    m_context.debug_renderer->compute(compute_encoder);
                }
                // Compute -> vertex barrier. The unified debug-line
                // vertex shader reads pre-transformed triangles via SSBO
                // (shader_storage_barrier_bit); legacy debug-line paths
                // may still consume the vertex buffer through the input
                // assembler (vertex_attrib_array_barrier_bit). Must be
                // emitted after the compute encoder scope ends.
                view_cb.memory_barrier(
                    erhe::graphics::Memory_barrier_mask::vertex_attrib_array_barrier_bit |
                    erhe::graphics::Memory_barrier_mask::shader_storage_barrier_bit
                );
            }

            // Generate the atmosphere LUTs once before the render pass. Sky mode is
            // resolved per scene (#239).
            const std::shared_ptr<Scene_root> sky_scene_root = frame_scene_root;
            const int sky_mode = (sky_scene_root != nullptr)
                ? sky_scene_root->get_render_settings(m_app_context.graphics_device->get_frame_index()).sky.mode
                : m_app_context.render_settings->sky.mode;
            if ((m_app_context.sky_renderer != nullptr) && (sky_mode == 1)) {
                m_app_context.sky_renderer->ensure_luts(graphics_device, view_cb);
            }

            {
                erhe::graphics::Render_command_encoder encoder = graphics_device.make_render_command_encoder(view_cb);
                erhe::graphics::Scoped_render_pass scoped_render_pass{*render_pass, view_cb};
                render_context.encoder     = &encoder;
                render_context.render_pass = render_pass;
                ERHE_VERIFY(render_view.width  == static_cast<uint32_t>(render_pass->get_render_target_width()));
                ERHE_VERIFY(render_view.height == static_cast<uint32_t>(render_pass->get_render_target_height()));

                // TODO This conflicts with hud grab - proper command for this?
                //
                // const auto* squeeze_click = m_headset->get_actions_right().squeeze_click;
                // const auto* squeeze_value = m_headset->get_actions_right().squeeze_value;
                // if (
                //     ((squeeze_click != nullptr) && (squeeze_click->state.currentState == XR_TRUE)) ||
                //     ((squeeze_value != nullptr) && (squeeze_value->state.currentState >= 0.5f))
                // ) {
                //     gl::clear_color(0.0f, 0.0f, 0.0f, 0.0f);
                //     gl::clear(gl::Clear_buffer_mask::color_buffer_bit);
                //     render = false;
                // }

                // When in mirror mode, speed up rendering by only rendering first view
                if (!m_context.OpenXR_mirror || first_view) {
                    m_context.app_rendering ->render_composer(render_context, true, true);
                    m_context.debug_renderer->render(encoder, *render_pass, render_context.viewport, false, debug_frame_slot);
                }
            } // end of render encoder scope - end of render pass
            // The frame slot's buffers are released by the editor at the end
            // of the render phase (Debug_renderer::release_frames).

            if (m_context.OpenXR_mirror && first_view) {
                // Copy from OpenXR to default framebuffer (window)
                int src_width  = view_resources->get_width();
                int src_height = view_resources->get_height();
                int dst_width  = m_context.context_window->get_width();
                int dst_height = m_context.context_window->get_height();

                // - fit all one to one if possible
                // - pad if not enough in src
                // - crop if too much in src
                int width_diff = std::abs(src_width - dst_width);
                int src_x0 = (src_width > dst_width ) ? width_diff / 2     : 0;
                //int src_x1 = (src_width > dst_width ) ? src_x0 + dst_width : src_width;
                int dst_x0 = (src_width > dst_width ) ? 0                  : width_diff / 2;
                //int dst_x1 = (src_width > dst_width ) ? dst_width          : dst_x0 + src_width;

                int height_diff = std::abs(src_height - dst_height);
                int src_y0 = (src_height > dst_height) ? height_diff / 2     : 0;
                //int src_y1 = (src_height > dst_height) ? src_y0 + dst_height : src_height;
                int dst_y0 = (src_height > dst_height) ? 0                   : height_diff / 2;
                //int dst_y1 = (src_height > dst_height) ? dst_height          : src_y0 + src_height;

                {
                    erhe::graphics::Blit_command_encoder blit_encoder = graphics_device.make_blit_command_encoder(view_cb);
                    blit_encoder.blit_framebuffer(
                        *view_render_pass,
                        glm::ivec2{src_x0, src_y0},
                        glm::ivec2{src_width, src_height},
                        *mirror_render_pass,
                        glm::ivec2{dst_x0, dst_y0}
                    );
                }

                /// const GLint src_fbo = view_render_pass->gl_name();
                /// const GLint dst_fbo = mirror_render_pass->gl_name();
                /// 
                /// auto get = [&mirror_render_pass](gl::Framebuffer_attachment_parameter_name parameter) -> GLint {
                ///     GLint value{0};
                ///     gl::get_named_framebuffer_attachment_parameter_iv(
                ///         mirror_render_pass->gl_name(),
                ///         gl::Framebuffer_attachment::back_left,
                ///         parameter,
                ///         &value
                ///     );
                ///     return value;
                /// };
                /// 
                /// gl::bind_framebuffer(gl::Framebuffer_target::read_framebuffer, src_fbo);
                /// gl::named_framebuffer_read_buffer(src_fbo, gl::Color_buffer::color_attachment0);
                /// gl::bind_framebuffer(gl::Framebuffer_target::draw_framebuffer, dst_fbo);
                /// const gl::Color_buffer draw_buffer = gl::Color_buffer::back;
                /// gl::named_framebuffer_draw_buffers(dst_fbo, 1, &draw_buffer);
                /// 
                /// gl::blit_framebuffer(
                ///     src_x0, src_y0, src_x1, src_y1,
                ///     dst_x0, dst_y0, dst_x1, dst_y1,
                ///     gl::Clear_buffer_mask::color_buffer_bit, gl::Blit_framebuffer_filter::nearest
                /// );
#if defined(ERHE_GRAPHICS_API_OPENGL)
                m_context_window.swap_buffers();
#endif // TODO
            }
            first_view = false;

            return true;
        };
        m_headset->render(command_buffer, callback);
        ++m_frame_number;
    }

    if (m_renderdoc_capture_started) {
        m_app_context.graphics_device->end_frame_capture();
        m_renderdoc_capture_started = false;
    }

    m_headset->end_frame(m_frame_timing.should_render);

    // This frame's timing is consumed; begin_frame() of the next frame
    // stores the next one.
    m_frame_timing = erhe::xr::Frame_timing{};

    return true;
}

void Headset_view::setup_root_camera()
{
    ERHE_PROFILE_FUNCTION();

    const glm::mat4 m = erhe::math::create_look_at(
        glm::vec3{0.0f, 0.0f,  0.0f}, // eye
        glm::vec3{0.0f, 0.0f, -1.0f}, // look at
        glm::vec3{0.0f, 1.0f,  0.0f}  // up
    );

    m_root_node = get_scene_root()->get_scene().get_root_node();
    // Re-homing (detach_from_scene() + attach_to_scene()) keeps the cameras
    // and moves them into the new scene.
    if (!m_root_camera) {
        m_root_camera = std::make_shared<erhe::scene::Camera>("Root Camera");
        m_root_camera->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        m_root_camera->set_fov_y             (glm::radians(35.0f));
        m_root_camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
        m_root_camera->set_perspective_z_near(0.03f);
        m_root_camera->set_perspective_z_far (200.0f);
    }
    m_root_camera->set_parent(m_root_node);

    setup_pointer_pick_camera();
}

void Headset_view::setup_pointer_pick_camera()
{
    // Dedicated single-view camera used only as a projection source for the
    // Id_renderer deformed-mesh pick (see update_id_render). It is placed at
    // the controller aim pose each frame and looks down the control ray
    // (-Z). A narrow vertical fov concentrates angular resolution around the
    // ray so the centre texel samples the surface the controller points at.
    // No content flag and hidden: it must never be composited or listed.
    if (!m_pointer_pick_camera) {
        m_pointer_pick_camera = std::make_shared<erhe::scene::Camera>("Pointer Pick Camera");
        m_pointer_pick_camera->hide();
        m_pointer_pick_camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
        m_pointer_pick_camera->set_fov_y             (glm::radians(10.0f));
        m_pointer_pick_camera->set_perspective_z_near(0.03f);
        m_pointer_pick_camera->set_perspective_z_far (200.0f);
    }
    m_pointer_pick_camera->set_parent(m_root_node);
}

void Headset_view::update_camera_node()
{
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return;
    }

    glm::vec3 position{};
    glm::quat orientation{};
    if (!m_headset->get_headset_pose(position, orientation)) {
        return;
    }
    const glm::mat4 m_orientation   = glm::mat4_cast(orientation);
    const glm::mat4 m_translation   = glm::translate(glm::mat4{1}, position);
    const glm::mat4 world_from_view = get_world_from_stage() * m_translation * m_orientation;
    m_root_camera->set_world_from_node(world_from_view);
    m_root_camera->update_transform(0); // TODO

    // Drive the root camera's projection from a frustum that bounds both stereo
    // eyes, so the shadow fit (Shadow_render_node, run during the rendergraph
    // later this frame) fits the actual rendered view rather than the
    // placeholder 35-degree projection from setup_root_camera(). The eye views
    // are located here (before the rendergraph) via Headset::locate_views; on
    // failure the previous frustum is kept.
    const bool eye_views_located = (m_headset != nullptr) && m_headset->locate_views(m_located_eye_views);
    if (eye_views_located) {
        cache_combined_eye_frustum(m_located_eye_views, position, orientation);
    }
    update_root_camera_projection();

    // The eye cameras are children of the scene root node, posed at the
    // located eye poses through the same camera root
    // (Headset_view_resources::update()), so the head frame their union is
    // taken about is this one.
    const glm::mat4 world_from_root = m_root_node ? m_root_node->world_from_node() : glm::mat4{1.0f};
    prepare_cull_planes(world_from_root * world_from_view);
    if (eye_views_located) {
        prepare_pvs_query(world_from_root);
    }
}

void Headset_view::prepare_render_view()
{
    // The root camera as the copy the shadow render node fits to
    // (Scene_view::get_render_camera()), and the scene root the render
    // phase renders (get_render_scene_root()); no camera while the headset
    // is not homed in a scene.
    snapshot_render_view(m_root_node ? m_root_camera.get() : nullptr);

    // The frame's overdraw mode and max count, read by render_headset().
    const uint64_t       frame_index = m_app_context.graphics_device->get_frame_index();
    if (m_loading_screen_release_frame.has_value() && (frame_index >= m_loading_screen_release_frame.value())) {
        m_loading_screen.reset();
        m_loading_screen_release_frame.reset();
        m_asset_load_failed_subscription = {};
        log_xr->info("Headset loading screen released");
    }
    update_loading_screen();
    Frame_settings_slot& slot        = m_frame_settings_slots[frame_index % m_frame_settings_slots.size()];
    slot.frame_index = frame_index;
    slot.mode        = is_overdraw_supported() ? m_overdraw_mode : Overdraw_mode::off;
    slot.max_count   = m_overdraw_max_count;
    slot.scene_object_hits = m_controller_scene_object_hits;
    slot.tools_frame_slot.reset();
}

void Headset_view::prepare_tools()
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    // The per-eye path announces and draws in its render phase alone.
    const std::shared_ptr<Scene_root> scene_root = get_render_scene_root();
    if (!m_use_multiview || !scene_root || !m_root_camera || m_located_eye_views.empty()) {
        return;
    }
    m_app_context.app_message_bus->hover_scene_view.send_message(Hover_scene_view_message{.scene_view = this});
    if (m_benchmark_mode) {
        return;
    }

    const erhe::math::Viewport viewport{
        .x      = 0,
        .y      = 0,
        .width  = static_cast<int>(m_located_eye_views.front().width),
        .height = static_cast<int>(m_located_eye_views.front().height)
    };
    // The head's view for every eye until the render phase has located them.
    m_prepare_debug_views.assign(
        m_located_eye_views.size(),
        erhe::renderer::Debug_renderer::view_from_camera(*m_root_camera, viewport, 1.0f, get_conventions())
    );
    const uint64_t       frame_index = m_app_context.graphics_device->get_frame_index();
    Frame_settings_slot& slot        = m_frame_settings_slots[frame_index % m_frame_settings_slots.size()];
    slot.tools_frame_slot = m_app_context.debug_renderer->begin_frame(viewport, std::span<const erhe::renderer::View>{m_prepare_debug_views});
    const Render_context context{
        .app_context     = m_app_context,
        .scene_view      = *this,
        .viewport_config = m_viewport_config,
        .camera          = m_root_camera.get(),
        .scene_root      = scene_root,
        .viewport        = viewport
    };
    m_app_context.mesh_component_selection_tool->render_components(context);
}

void Headset_view::Hit_test_timing::add(const double microseconds)
{
    if (!started) {
        started      = true;
        window_start = std::chrono::steady_clock::now();
    }
    total_us += microseconds;
    max_us    = std::max(max_us, microseconds);
    ++frame_count;
}

void Headset_view::Hit_test_timing::reset()
{
    total_us    = 0.0;
    max_us      = 0.0;
    frame_count = 0;
    started     = false;
}

void Headset_view::Hit_test_timing::log_if_due(const char* what)
{
    if (!started || (frame_count == 0)) {
        return;
    }
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const double window_s = std::chrono::duration<double>(now - window_start).count();
    if (window_s < 10.0) {
        return;
    }
    log_xr->info(
        "Controller ray {}: average {:.1f} us/frame, max {:.1f} us over {} frames ({:.1f} s)",
        what, total_us / static_cast<double>(frame_count), max_us, frame_count, window_s
    );
    reset();
}

void Headset_view::prepare_wide_line_feed(const uint64_t frame_index, const std::size_t frames_in_flight, const int64_t host_system_time_ns)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    ERHE_VERIFY(frames_in_flight > 0);

    if (m_wide_line_feed_slots.empty()) {
        m_wide_line_feed_slots.resize(frames_in_flight);
    }
    ERHE_VERIFY(m_wide_line_feed_slots.size() == frames_in_flight);
    Wide_line_feed_slot& slot = m_wide_line_feed_slots[frame_index % frames_in_flight];
    slot.frame_index = frame_index;
    slot.feed.clear();

    // The scene the render phase renders this frame (prepare_render_view()).
    const std::shared_ptr<Scene_root> scene_root = get_render_scene_root();
    if (!scene_root) {
        return;
    }
    // A prepare-phase context: what the passes' gating and primitive
    // settings read (the view's config and scene); nothing is recorded.
    const Render_context context{
        .command_buffer      = nullptr,
        .encoder             = nullptr,
        .render_pass         = nullptr,
        .app_context         = m_app_context,
        .scene_view          = *this,
        .viewport_config     = m_viewport_config,
        .camera              = nullptr,
        .camera_snapshot     = get_render_camera(),
        .viewport_scene_view = nullptr,
        .scene_root          = scene_root
    };
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{scene_root->item_host_mutex};
    m_app_context.app_rendering->prepare_wide_line_feed(context, host_system_time_ns, slot.feed);
}

void Headset_view::cache_combined_eye_frustum(
    std::span<const erhe::xr::Render_view> views,
    const glm::vec3&                       head_position,
    const glm::quat&                       head_orientation
)
{
    if (views.empty()) {
        return; // nothing located this frame; keep the previous frustum
    }

    // Union of the eye frusta's angular extents in head space (-Z forward,
    // +X right, +Y up). Each eye frustum is the cone spanned by its four
    // corner rays (tan of the fov sides at z = -1 in eye space); rotated into
    // head space by inverse(head_orientation) * eye_orientation, the cone lies
    // inside a head-space side plane exactly when its four corner rays do, so
    // the min / max horizontal (atan2(x, -z)) and vertical (atan2(y, -z))
    // angles over all corners bound every eye, canted or not. fov_left /
    // fov_down are negative angles, fov_right / fov_up positive. Taken about
    // the head origin; the IPD positional offset is covered by the culling
    // view's positional margin (prepare_cull_planes()).
    const glm::quat head_from_world = glm::inverse(head_orientation);
    float fov_left  =  std::numeric_limits<float>::max();
    float fov_right = -std::numeric_limits<float>::max();
    float fov_up    = -std::numeric_limits<float>::max();
    float fov_down  =  std::numeric_limits<float>::max();
    float z_near    =  std::numeric_limits<float>::max();
    float z_far     = -std::numeric_limits<float>::max();
    float projection_scale = 0.0f;
    m_head_space_eye_frustum_count = 0;
    for (const erhe::xr::Render_view& view : views) {
        const glm::quat head_from_eye = head_from_world * view.view_pose.orientation;
        const float     tan_left      = std::tan(view.fov_left );
        const float     tan_right     = std::tan(view.fov_right);
        const float     tan_up        = std::tan(view.fov_up   );
        const float     tan_down      = std::tan(view.fov_down );
        const std::array<glm::vec3, 4> eye_corners{
            glm::vec3{tan_left,  tan_up,   -1.0f},
            glm::vec3{tan_right, tan_up,   -1.0f},
            glm::vec3{tan_left,  tan_down, -1.0f},
            glm::vec3{tan_right, tan_down, -1.0f}
        };
        Head_space_eye_frustum* head_space_eye = nullptr;
        if (m_head_space_eye_frustum_count < s_max_head_space_eye_frusta) {
            head_space_eye = &m_head_space_eye_frusta[m_head_space_eye_frustum_count++];
            head_space_eye->position = head_from_world * (view.view_pose.position - head_position);
        }
        for (std::size_t corner_index = 0; corner_index < eye_corners.size(); ++corner_index) {
            const glm::vec3 d          = head_from_eye * eye_corners[corner_index];
            if (head_space_eye != nullptr) {
                head_space_eye->corner_directions[corner_index] = d;
            }
            const float     horizontal = std::atan2(d.x, -d.z);
            const float     vertical   = std::atan2(d.y, -d.z);
            fov_left  = std::min(fov_left,  horizontal);
            fov_right = std::max(fov_right, horizontal);
            fov_up    = std::max(fov_up,    vertical);
            fov_down  = std::min(fov_down,  vertical);
        }
        z_near = std::min(z_near, view.near_depth);
        z_far  = std::max(z_far,  view.far_depth );
        // The eye's level of detail projection scale (doc/plans/
        // lod_gpu_selection.md section 7): its viewport height over the
        // tangent span of its vertical fov sides.
        const float tan_span = tan_up - tan_down;
        if ((view.height > 0) && (tan_span > 0.0f)) {
            projection_scale = std::max(projection_scale, static_cast<float>(view.height) / tan_span);
        }
    }
    if (projection_scale > 0.0f) {
        m_combined_eye_projection_scale = projection_scale;
    }

    // locate_views leaves near/far at 0 (only the fovs are meaningful there);
    // fall back to the per-eye render range so the projection stays well formed.
    if (!(z_far > z_near)) {
        z_near = 0.03f;
        z_far  = 200.0f;
    }

    m_combined_eye_fov_sides = erhe::scene::Projection::Fov_sides{fov_left, fov_right, fov_up, fov_down};
    m_combined_eye_view_count = views.size();
    m_combined_eye_z_near    = z_near;
    m_combined_eye_z_far     = z_far;
    m_combined_eye_fov_valid = true;
}

namespace {

// Margins of the headset color passes' culling view (prepare_cull_planes();
// doc/plans/culling.md "Headset passes"). The view is built in M2 from the
// eye views located there; R re-locates the views at the same predicted
// display time and renders from those, so the view must keep every entry
// the R-side eyes can see.
//
// Angular: each side of the union eye frustum opens by 2 degrees. The union
// is computed from the located eye orientations and fovs
// (cache_combined_eye_frustum(), no parallel-eye assumption), so the margin
// covers only the drift of the R-side re-locate: a prediction that moved
// between the two locates (head rotation of up to 2 degrees at the same
// display time).
constexpr float c_cull_angle_margin    = 0.034906585f; // 2 degrees in radians
// Positional: every side plane moves outward by 0.1 m. The union is taken
// about the head origin while each eye frustum's apex is the eye, half the
// IPD from it (about 0.032 m; at most 0.036 m at the Quest 3's widest IPD
// setting). A plane moved outward by d keeps every frustum whose apex lies
// within d of the head origin and whose directions lie inside the union;
// the remaining 0.06 m covers a re-located head position.
constexpr float c_cull_position_margin = 0.1f;
// A padded side this far or farther from the view axis bounds nothing
// useful; it gets no plane (keeps more, never less).
constexpr float c_cull_max_side_angle  = 1.5533430f; // 89 degrees in radians
// The occlusion test's near plane (prepare_cull_planes()) lies this much
// beyond the farthest point of any eye's near region it must exclude.
constexpr float c_occlusion_near_margin = 0.02f;

}

void Headset_view::prepare_cull_planes(const glm::mat4& world_from_head)
{
    ERHE_PROFILE_FUNCTION();

    if (!m_combined_eye_fov_valid) {
        return; // before the first located eye views: no planes, unculled
    }
    ERHE_VERIFY(!m_cull_planes_slots.empty()); // sized at construction
    const uint64_t frame_index = m_app_context.graphics_device->get_frame_index();
    Cull_planes&   slot        = m_cull_planes_slots[frame_index % m_cull_planes_slots.size()];
    slot.frame_index   = frame_index;
    slot.plane_count   = 0;
    slot.pvs_query_min = glm::vec3{ 0.0f}; // empty until prepare_pvs_query()
    slot.pvs_query_max = glm::vec3{-1.0f};
    // The level of detail selection origin is the head (the centre eye),
    // so the multiview pass and both eyes select the same level.
    slot.lod_view.reset();
    if (m_combined_eye_projection_scale > 0.0f) {
        slot.lod_view = erhe::scene_renderer::Lod_view{
            .origin           = glm::vec3{world_from_head[3]},
            .projection_scale = m_combined_eye_projection_scale,
            .projection       = erhe::scene_renderer::Lod_projection::perspective,
            .lod_key          = get_serial_id() // the scene view, as Composer::add_cull_views() keys a viewport
        };
    }

    // Head space: -Z forward, +X right, +Y up. fov_left / fov_down are
    // negative angles, fov_right / fov_up positive. Each side plane passes
    // through the head origin with the inward unit normal written below; w
    // is the positional margin.
    const float left  = m_combined_eye_fov_sides.left  - c_cull_angle_margin;
    const float right = m_combined_eye_fov_sides.right + c_cull_angle_margin;
    const float up    = m_combined_eye_fov_sides.up    + c_cull_angle_margin;
    const float down  = m_combined_eye_fov_sides.down  - c_cull_angle_margin;
    // Planes transform from head to world space by the inverse transpose of
    // world_from_head: p_world . x_world = p_head . x_head.
    const glm::mat4 plane_world_from_head = glm::transpose(glm::inverse(world_from_head));
    const auto add_plane = [&slot, &plane_world_from_head](const float angle, const glm::vec4& head_plane) {
        if (std::abs(angle) >= c_cull_max_side_angle) {
            return;
        }
        slot.planes[slot.plane_count] = plane_world_from_head * head_plane;
        ++slot.plane_count;
    };
    // x >= -z tan(left)
    add_plane(left,  glm::vec4{ std::cos(left),  0.0f,            std::sin(left),  c_cull_position_margin});
    // x <= -z tan(right)
    add_plane(right, glm::vec4{-std::cos(right), 0.0f,           -std::sin(right), c_cull_position_margin});
    // y <= -z tan(up)
    add_plane(up,    glm::vec4{ 0.0f,           -std::cos(up),   -std::sin(up),    c_cull_position_margin});
    // y >= -z tan(down)
    add_plane(down,  glm::vec4{ 0.0f,            std::cos(down),  std::sin(down),  c_cull_position_margin});

    // The occlusion test tests only entries whose grown box lies wholly
    // beyond its near plane: a box an eye is inside, or one crossing an
    // eye's near plane where that eye sees, has no front faces to rasterize
    // there and must stay visible untested. Inside an eye's frustum the
    // points before its near plane lie within near_reach of the eye (the
    // distance to the near plane's farthest corner, bounded with the padded
    // union sides), and every eye lies within the positional margin of the
    // head origin, so the head-space plane -z = d with d beyond both bounds
    // them all, canted eyes included.
    slot.view_count = m_combined_eye_view_count;
    slot.occlusion_near_plane.reset();
    const float horizontal = std::max(-left, right);
    const float vertical   = std::max(up, -down);
    if ((horizontal < c_cull_max_side_angle) && (vertical < c_cull_max_side_angle)) {
        const float tan_horizontal = std::tan(horizontal);
        const float tan_vertical   = std::tan(vertical);
        const float near_reach     = m_combined_eye_z_near * std::sqrt(1.0f + (tan_horizontal * tan_horizontal) + (tan_vertical * tan_vertical));
        const float distance       = c_cull_position_margin + near_reach + c_occlusion_near_margin;
        // -z - distance >= 0 beyond the plane.
        slot.occlusion_near_plane = plane_world_from_head * glm::vec4{0.0f, 0.0f, -1.0f, -distance};
    }
}

void Headset_view::prepare_pvs_query(const glm::mat4& world_from_root)
{
    // The PVS query box of the headset color passes' culling view
    // (doc/plans/pvs.md step 8): the box around the eye positions located
    // in this prepare phase, grown by Render_settings::pvs_query_margin,
    // registered with the headset scene's draw lists as the residency
    // policy's change site (as Composer::prepare_pvs_query() does for a
    // viewport). Only the multiview pass consumes it; the per-eye path
    // registers none, as for occlusion. Written into this frame's slot,
    // which prepare_cull_planes() stamped; without planes this frame there
    // is no culling view to carry the box.
    if (!m_use_multiview || m_located_eye_views.empty()) {
        return;
    }
    ERHE_VERIFY(!m_cull_planes_slots.empty()); // sized at construction
    const uint64_t frame_index = m_app_context.graphics_device->get_frame_index();
    Cull_planes&   slot        = m_cull_planes_slots[frame_index % m_cull_planes_slots.size()];
    if ((slot.frame_index != frame_index) || (slot.plane_count == 0)) {
        return;
    }
    // The eye cameras are posed at the located eye positions through the
    // camera root, under the scene root node (update_camera_node()).
    const glm::mat4 world_from_stage = get_world_from_stage();
    glm::vec3 eye_min{ std::numeric_limits<float>::max()};
    glm::vec3 eye_max{-std::numeric_limits<float>::max()};
    for (const erhe::xr::Render_view& view : m_located_eye_views) {
        const glm::vec3 eye_in_world = glm::vec3{world_from_root * world_from_stage * glm::vec4{view.view_pose.position, 1.0f}};
        eye_min = glm::min(eye_min, eye_in_world);
        eye_max = glm::max(eye_max, eye_in_world);
    }
    const std::shared_ptr<Scene_root> scene_root = get_scene_root();
    if (!scene_root) {
        return;
    }
    // The headset draws the source form: a database baked on the world-space form culls nothing here (R8.10).
    if (scene_root->get_pvs_form() != Mesh_form::source) {
        slot.pvs_query_min = glm::vec3{ 0.0f};
        slot.pvs_query_max = glm::vec3{-1.0f};
        return;
    }
    const float margin = m_app_context.render_settings->pvs_query_margin;
    slot.pvs_query_min = eye_min - glm::vec3{margin};
    slot.pvs_query_max = eye_max + glm::vec3{margin};

    erhe::scene_renderer::Draw_list_scene* const draw_list_scene = scene_root->get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        return;
    }
    draw_list_scene->register_pvs_view(get_pvs_view_key(*this), frame_index, slot.pvs_query_min, slot.pvs_query_max);
}

void Headset_view::add_render_cull_view()
{
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    const uint64_t frame_index = m_app_context.graphics_device->get_frame_index();
    m_render_cull_frame_index     = frame_index;
    m_render_cull_draw_list_scene = nullptr;
    m_render_cull_view            = erhe::scene_renderer::Cull_view::none;
    m_render_pass_views.clear();

    // The gates render_headset() renders the scene under. m_frame_timing is
    // R-side state here: begin_frame() stores the timing at the start of this
    // render phase. The scene root is this frame's render view copy, the
    // same render_headset() renders later in it; nothing else here reads M2
    // state except the planes slot M2 wrote for this frame.
    if (!m_context.OpenXR || (m_headset == nullptr) || !m_frame_timing.begin_ok || !m_frame_timing.should_render) {
        return;
    }
    if (!m_app_context.render_settings->headset_culling || !m_app_context.render_settings->use_draw_lists) {
        return;
    }
    const Cull_planes& slot = m_cull_planes_slots[frame_index % m_cull_planes_slots.size()];
    // M2 of this frame located no head pose (or no eye views yet): unculled.
    if ((slot.frame_index != frame_index) || (slot.plane_count == 0)) {
        return;
    }
    // The scene root render_headset() renders (this frame's render view).
    const std::shared_ptr<Scene_root> scene_root = get_render_scene_root();
    if (!scene_root) {
        return;
    }
    erhe::scene_renderer::Draw_list_scene* const draw_list_scene = scene_root->get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        return;
    }
    // The PVS query box M2 wrote (prepare_pvs_query()); empty (min > max)
    // on the per-eye path and while no eye views were located.
    m_render_cull_view = draw_list_scene->add_cull_view(
        frame_index,
        erhe::scene_renderer::Draw_purpose::color,
        std::span<const glm::vec4>{slot.planes.data(), slot.plane_count},
        slot.pvs_query_min,
        slot.pvs_query_max,
        slot.lod_view
    );
    m_render_cull_draw_list_scene = draw_list_scene;

    // The multiview pass's per-pass views: GPU command selections of its
    // draw-list passes, and its occlusion test's view (the eyes share the
    // union view, so one bit; doc/plans/occlusion_culling.md "Headset").
    // The gating context matches the one render_headset() renders with in
    // what the passes' gating reads (settings, viewport config, scene root,
    // shader debug, the culling view).
    if (!m_use_multiview) {
        return;
    }
    const Render_context gating_context{
        .app_context                    = m_app_context,
        .scene_view                     = *this,
        .viewport_config                = m_viewport_config,
        .scene_root                     = scene_root,
        .host_system_time_ns            = m_app_context.render_phase_host_system_time_ns,
        .shader_debug                   = static_cast<erhe::scene_renderer::Shader_debug>(m_selected_shader_debug),
        .shader_debug_range             = m_shader_debug_range,
        .views                          = {},
        .immediate_cull_draw_list_scene = m_render_cull_draw_list_scene,
        .immediate_cull_view            = m_render_cull_view
    };
    // Without an occlusion near plane this frame: a plane nothing lies
    // beyond, so the occlusion test tests no entry and all stay visible.
    const glm::vec4 no_test_near_plane{0.0f, 0.0f, 0.0f, -1.0f};
    m_app_context.app_rendering->add_immediate_composer_cull_views(
        gating_context,
        *draw_list_scene,
        m_render_cull_view,
        slot.occlusion_near_plane.value_or(no_test_near_plane),
        slot.view_count,
        m_render_pass_views
    );
}

void Headset_view::update_root_camera_projection()
{
    if (!m_combined_eye_fov_valid || !m_root_camera) {
        return; // before the first successful locate: keep setup_root_camera()'s default
    }
    // Unchanged values are early-outs in the property store, so the
    // per-frame call costs nothing while the eye fov stays the same.
    m_root_camera->set_projection(
        erhe::scene::Projection{
            .projection_type    = erhe::scene::Projection::Type::perspective_xr,
            .perspective_z_near = m_combined_eye_z_near,
            .perspective_z_far  = m_combined_eye_z_far,
            .fov_left           = m_combined_eye_fov_sides.left,
            .fov_right          = m_combined_eye_fov_sides.right,
            .fov_up             = m_combined_eye_fov_sides.up,
            .fov_down           = m_combined_eye_fov_sides.down
        }
    );
}

void Headset_view::toggle_controller_ray_mode()
{
    m_head_attached_ray_mode = !m_head_attached_ray_mode;
    log_xr->info("Controller ray mode: {}", m_head_attached_ray_mode ? "head attached" : "aim");
}

auto Headset_view::is_head_attached_ray_mode() const -> bool
{
    return m_head_attached_ray_mode;
}

void Headset_view::log_controller_ray_state(const char* hand, const char* edge)
{
    log_xr->info("=== Ray state ({} {}) ===", hand, edge);
    log_xr->info("  ray mode = {}", m_head_attached_ray_mode ? "head attached" : "aim");
    log_xr->info("  camera offset = ({:.4f}, {:.4f}, {:.4f})", m_camera_offset.x, m_camera_offset.y, m_camera_offset.z);

    glm::vec3 head_position{};
    glm::quat head_orientation{};
    if ((m_headset != nullptr) && m_headset->get_headset_pose(head_position, head_orientation)) {
        const glm::vec3 up      = head_orientation * glm::vec3{0.0f, 1.0f,  0.0f};
        const glm::vec3 forward = head_orientation * glm::vec3{0.0f, 0.0f, -1.0f};
        log_xr->info(
            "  head pose: position = ({:.4f}, {:.4f}, {:.4f}) orientation = ({:.4f}, {:.4f}, {:.4f}, {:.4f}) up = ({:.3f}, {:.3f}, {:.3f}) forward = ({:.3f}, {:.3f}, {:.3f})",
            head_position.x, head_position.y, head_position.z,
            head_orientation.w, head_orientation.x, head_orientation.y, head_orientation.z,
            up.x, up.y, up.z, forward.x, forward.y, forward.z
        );
    } else {
        log_xr->info("  head pose: not available");
    }

    for (const erhe::xr::Render_view& view : m_located_eye_views) {
        log_xr->info(
            "  eye view slot {}: position = ({:.4f}, {:.4f}, {:.4f})",
            view.slot, view.view_pose.position.x, view.view_pose.position.y, view.view_pose.position.z
        );
    }

    if (m_headset != nullptr) {
        const struct { const char* name; erhe::xr::Xr_actions* actions; } hands[] = {
            { "left",  m_headset->get_actions_left()  },
            { "right", m_headset->get_actions_right() }
        };
        for (const auto& entry : hands) {
            erhe::xr::Xr_action_pose* aim_pose = (entry.actions != nullptr) ? entry.actions->aim_pose : nullptr;
            if (aim_pose == nullptr) {
                log_xr->info("  {} aim pose: no action", entry.name);
                continue;
            }
            log_xr->info(
                "  {} aim pose: locationFlags = {:#x} position = ({:.4f}, {:.4f}, {:.4f}) orientation = ({:.4f}, {:.4f}, {:.4f}, {:.4f})",
                entry.name,
                aim_pose->location.locationFlags,
                aim_pose->position.x, aim_pose->position.y, aim_pose->position.z,
                aim_pose->orientation.w, aim_pose->orientation.x, aim_pose->orientation.y, aim_pose->orientation.z
            );
        }
    }

    const std::optional<glm::vec3> ray_origin    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = get_control_ray_direction_in_world();
    if (ray_origin.has_value() && ray_direction.has_value()) {
        log_xr->info(
            "  control ray: origin = ({:.4f}, {:.4f}, {:.4f}) direction = ({:.4f}, {:.4f}, {:.4f})",
            ray_origin->x, ray_origin->y, ray_origin->z,
            ray_direction->x, ray_direction->y, ray_direction->z
        );
    } else {
        log_xr->info("  control ray: not available");
    }

    const struct { const char* name; uint32_t slot; } slots[] = {
        { "content",      Hover_entry::content_slot      },
        { "tool",         Hover_entry::tool_slot         },
        { "brush",        Hover_entry::brush_slot        },
        { "rendertarget", Hover_entry::rendertarget_slot },
        { "grid",         Hover_entry::grid_slot         }
    };
    for (const auto& slot : slots) {
        const Hover_entry& entry = get_hover(slot.slot);
        if (!entry.valid || !entry.position.has_value()) {
            continue;
        }
        const glm::vec3 p = entry.position.value();
        const float     t = (ray_origin.has_value() && ray_direction.has_value())
            ? glm::dot(p - ray_origin.value(), ray_direction.value())
            : 0.0f;
        log_xr->info(
            "  hover[{}]: '{}' position = ({:.4f}, {:.4f}, {:.4f}) t = {:.4f}",
            slot.name, entry.get_name(), p.x, p.y, p.z, t
        );
    }

    if (m_context.transform_tool != nullptr) {
        Transform_tool& transform_tool = *m_context.transform_tool;
        log_xr->info("  gizmo hover handle = {}", c_str(transform_tool.get_hover_handle()));
        const struct { const char* name; std::optional<glm::vec3> p; } gizmo_points[] = {
            { "handle stop",    transform_tool.get_hover_handle_position_in_world()          },
            { "sphere entry",   transform_tool.get_ray_sphere_entry_position_in_world()      },
            { "plane crossing", transform_tool.get_ray_sphere_plane_crossing_position_in_world() }
        };
        for (const auto& point : gizmo_points) {
            if (!point.p.has_value()) {
                continue;
            }
            const float t = (ray_origin.has_value() && ray_direction.has_value())
                ? glm::dot(point.p.value() - ray_origin.value(), ray_direction.value())
                : 0.0f;
            log_xr->info(
                "  gizmo {}: position = ({:.4f}, {:.4f}, {:.4f}) t = {:.4f}",
                point.name, point.p->x, point.p->y, point.p->z, t
            );
        }
    }
}

auto Headset_view::get_controller_ray_origin(const erhe::xr::Xr_action_pose& pose) const -> glm::vec3
{
    if (m_head_attached_ray_mode && (m_headset != nullptr)) {
        glm::vec3 head_position{};
        glm::quat head_orientation{};
        if (m_headset->get_headset_pose(head_position, head_orientation)) {
            // The head-attached origin sits 6.5 cm above the right eye, in
            // head space (so it rides head roll/pitch). Use the located right
            // eye view (slot 1) when this frame has one; otherwise
            // approximate the right eye from the head pose with a half-IPD
            // offset.
            constexpr float origin_height = 0.065f;
            constexpr float half_ipd      = 0.032f;
            glm::vec3 right_eye_position = head_position + head_orientation * glm::vec3{half_ipd, 0.0f, 0.0f};
            for (const erhe::xr::Render_view& view : m_located_eye_views) {
                if (view.slot == 1) {
                    right_eye_position = view.view_pose.position;
                }
            }
            const glm::vec3 origin_in_stage = right_eye_position + head_orientation * glm::vec3{0.0f, origin_height, 0.0f};
            return glm::vec3{get_world_from_stage() * glm::vec4{origin_in_stage, 1.0f}};
        }
    }
    return glm::vec3{get_world_from_stage() * glm::vec4{pose.position, 1.0f}};
}

auto Headset_view::get_controller_ray_direction(const erhe::xr::Xr_action_pose& pose) const -> glm::vec3
{
    const glm::mat3 world_from_stage_rotation{get_world_from_stage()};
    return world_from_stage_rotation * (pose.orientation * glm::vec3{0.0f, 0.0f, -1.0f});
}

auto Headset_view::get_world_from_controller() const -> std::optional<glm::mat4>
{
    if (m_headset == nullptr) {
        return {};
    }
    erhe::xr::Xr_actions*     left_actions   = m_headset->get_actions_left();
    erhe::xr::Xr_actions*     right_actions  = m_headset->get_actions_right();
    erhe::xr::Xr_action_pose* left_aim_pose  = (left_actions  != nullptr) ? left_actions ->aim_pose : nullptr;
    erhe::xr::Xr_action_pose* right_aim_pose = (right_actions != nullptr) ? right_actions->aim_pose : nullptr;
    erhe::xr::Xr_action_pose* pose =
        (
            (right_aim_pose != nullptr) &&
            (right_aim_pose->location.locationFlags != 0)
        )
            ? right_aim_pose
            : left_aim_pose;
    if (pose == nullptr) {
        return {};
    }
    const glm::mat4 orientation = glm::mat4_cast(pose->orientation);
    const glm::mat4 translation = glm::translate(glm::mat4{1}, pose->position);
    return get_world_from_stage() * translation * orientation;
}

auto Headset_view::get_shader_debug() const -> erhe::scene_renderer::Shader_debug
{
    return static_cast<erhe::scene_renderer::Shader_debug>(m_selected_shader_debug);
}

void Headset_view::set_shader_debug(const erhe::scene_renderer::Shader_debug shader_debug)
{
    m_selected_shader_debug = static_cast<int>(shader_debug);
    update_terrain_walkability_view();
}

auto Headset_view::get_shader_debug_range() const -> float
{
    return m_shader_debug_range;
}

void Headset_view::set_shader_debug_range(const float range)
{
    if (erhe::scene_renderer::is_valid_shader_debug_range(range)) {
        m_shader_debug_range = range;
    }
}

auto Headset_view::get_overdraw_mode() const -> Overdraw_mode
{
    return m_overdraw_mode;
}

auto Headset_view::is_overdraw_supported() const -> bool
{
    // The multiview path only: the per-eye path has no heat map pass.
    return
        m_use_multiview &&
        (m_app_context.overdraw_counter != nullptr) &&
        m_app_context.overdraw_counter->is_supported();
}

void Headset_view::queue_overdraw_mode(const Overdraw_mode mode)
{
    m_app_context.imgui_windows->queue(
        [this, mode]() {
            set_overdraw_mode(mode);
        }
    );
}

void Headset_view::set_overdraw_mode(const Overdraw_mode mode)
{
    m_overdraw_mode = mode;
}

auto Headset_view::get_overdraw_max_count() const -> uint32_t
{
    return m_overdraw_max_count;
}

void Headset_view::set_overdraw_max_count(const uint32_t max_count)
{
    m_overdraw_max_count = std::max(max_count, 1u);
}

auto Headset_view::get_overdraw_statistics() const -> erhe::scene_renderer::Overdraw_statistics
{
    return m_overdraw_view_state.get_statistics();
}

auto Headset_view::get_root_node() const -> std::shared_ptr<erhe::scene::Node>
{
    ERHE_VERIFY(get_scene_root());
    return m_root_node;
}

auto Headset_view::is_active() const -> bool
{
    return (m_headset != nullptr) ? m_headset->is_active() : false;
}

auto Headset_view::get_camera() const -> std::shared_ptr<erhe::scene::Camera>
{
    return m_root_camera;
}

auto Headset_view::get_binocular_extents_at_depth(const float depth, erhe::scene::Projection::Fov_sides& out_extents) const -> bool
{
    if (m_head_space_eye_frustum_count == 0) {
        return false;
    }
    float left  = -std::numeric_limits<float>::max();
    float right =  std::numeric_limits<float>::max();
    float up    =  std::numeric_limits<float>::max();
    float down  = -std::numeric_limits<float>::max();
    for (std::size_t eye_index = 0; eye_index < m_head_space_eye_frustum_count; ++eye_index) {
        const Head_space_eye_frustum& eye = m_head_space_eye_frusta[eye_index];
        // Each corner ray meets the plane; the inner bound of each side's two
        // corners keeps a canted eye's quadrilateral cross-section conservative.
        std::array<glm::vec2, 4> points{};
        for (std::size_t corner_index = 0; corner_index < points.size(); ++corner_index) {
            const glm::vec3& direction = eye.corner_directions[corner_index];
            if (direction.z >= 0.0f) {
                return false; // the ray does not reach a plane in front of the head
            }
            const float t = (-depth - eye.position.z) / direction.z;
            points[corner_index] = glm::vec2{eye.position + (t * direction)};
        }
        left  = std::max(left,  std::max(points[0].x, points[2].x));
        right = std::min(right, std::min(points[1].x, points[3].x));
        up    = std::min(up,    std::min(points[0].y, points[1].y));
        down  = std::max(down,  std::max(points[2].y, points[3].y));
    }
    if ((right <= left) || (up <= down)) {
        return false;
    }
    out_extents = erhe::scene::Projection::Fov_sides{left, right, up, down};
    return true;
}

auto Headset_view::get_projection_scale(const float view_distance) const -> float
{
    return view_distance; // TODO
}

auto Headset_view::get_rendergraph_node() -> erhe::rendergraph::Rendergraph_node*
{
    return m_rendergraph_node.get();
}

auto Headset_view::get_shadow_render_node() const -> Shadow_render_node*
{
    return m_shadow_render_node.get();
}

void Headset_view::add_finger_input(const Finger_point& finger_input)
{
    m_finger_inputs.push_back(finger_input);
}

auto Headset_view::finger_to_viewport_distance_threshold() const -> float
{
    return m_finger_to_viewport_distance_threshold;
}

auto Headset_view::get_headset() const -> erhe::xr::Headset*
{
    return m_headset;
}

auto Headset_view::poll_events() -> bool
{
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return false;
    }
    m_poll_events_ok = m_headset->poll_events();
    return m_poll_events_ok;
}

auto Headset_view::update_actions(const erhe::xr::Frame_timing& frame_timing) -> Update_actions_result
{
    ERHE_PROFILE_FUNCTION();

    m_update_actions_ok = false;
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return Update_actions_result::unusable;
    }

    if (!m_poll_events_ok) {
        return Update_actions_result::unusable;
    }

    m_finger_inputs.clear();

    if (!frame_timing.wait_ok) {
        return Update_actions_result::unusable;
    }

    if (!m_headset->update_actions()) {
        return Update_actions_result::unusable;
    }

    // Scene attachment is deferred: the default scene is created from a
    // scene.create command, and a saved scene arrives via scene.load_scene -
    // both run after init (from the startup script or a file dialog), so the
    // first ticks can execute before on_scene_created() -> attach_to_scene()
    // has homed the headset (setup_root_camera() sets m_root_node). The same
    // holds after detach_from_scene() while no scene is open.
    // The scene-relative posing (update_poses()) and the action handling
    // below require a scene, so idle until the headset is attached to one.
    // Returning early also keeps m_update_actions_ok false, so
    // render_headset() skips the frame too. Mirrors
    // Scene_view::update_transforms()'s no-scene-root guard. The XR session
    // stays healthy because poll_events()/wait_frame()/xrSyncActions have
    // already run for this frame above (begin_frame() runs in the render
    // phase).
    if (!m_root_node) {
        return Update_actions_result::no_scene;
    }

    erhe::xr::Xr_instance* instance = m_headset->get_xr_instance();
    if (instance == nullptr) {
        return Update_actions_result::unusable;
    }
    erhe::xr::Xr_session* session = m_headset->get_xr_session();
    if (session == nullptr) {
        return Update_actions_result::unusable;
    }
    const XrSession xr_session = session->get_xr_session();

    // Lazy: once the session has enumerated XR_FB_performance_metrics
    // counters, build one Plot per counter and hand them to the
    // Performance window. Done once per Headset_view lifetime.
    if (!m_xr_perf_plots_registered &&
        (m_app_context.performance_window != nullptr) &&
        instance->extensions.META_performance_metrics)
    {
        const std::vector<erhe::xr::Xr_perf_counter>& counters = session->get_perf_counters();
        if (!counters.empty()) {
            m_xr_perf_metric_plots.reserve(counters.size());
            for (const erhe::xr::Xr_perf_counter& c : counters) {
                auto plot = std::make_unique<Xr_perf_metric_plot>(&c);
                m_app_context.performance_window->register_plot(plot.get());
                m_xr_perf_metric_plots.push_back(std::move(plot));
            }
            m_xr_perf_plots_registered = true;
        }
    }

    // Apply the user-configured CPU/GPU performance level (idempotent: only
    // re-issues the call when the configured level differs from the last
    // applied one). Then drain any thermal-warning event the runtime sent
    // since the last tick and step the level down if requested.
    if (m_app_context.editor_settings != nullptr) {
        const Headset_config& cfg = m_app_context.editor_settings->headset;
        int cpu_level = perf_settings_level_to_xr(cfg.cpu_performance_level);
        int gpu_level = perf_settings_level_to_xr(cfg.gpu_performance_level);

        if ((cpu_level != m_applied_cpu_level) || (gpu_level != m_applied_gpu_level)) {
            instance->apply_performance_level(xr_session, cpu_level, gpu_level);
            m_applied_cpu_level = cpu_level;
            m_applied_gpu_level = gpu_level;
        }

        std::optional<XrEventDataPerfSettingsEXT> warning = instance->take_latest_thermal_warning();
        if (warning.has_value() && cfg.boost_on_thermal_warning) {
            // Step down the affected domain only.
            int new_cpu = m_applied_cpu_level;
            int new_gpu = m_applied_gpu_level;
            if (warning->domain == XR_PERF_SETTINGS_DOMAIN_CPU_EXT && (m_applied_cpu_level >= 0)) {
                new_cpu = step_down_perf_level(m_applied_cpu_level);
            } else if (warning->domain == XR_PERF_SETTINGS_DOMAIN_GPU_EXT && (m_applied_gpu_level >= 0)) {
                new_gpu = step_down_perf_level(m_applied_gpu_level);
            }
            if ((new_cpu != m_applied_cpu_level) || (new_gpu != m_applied_gpu_level)) {
                instance->apply_performance_level(xr_session, new_cpu, new_gpu);
                m_applied_cpu_level = new_cpu;
                m_applied_gpu_level = new_gpu;
                ++m_thermal_step_down_count;
            }
        }
    }

    // Benchmark run at a requested display refresh rate: asked once, when
    // the session first runs (the run exits at its end, nothing restores
    // the previous rate).
    if (m_benchmark_mode && m_benchmark_display_refresh_rate_hz.has_value() &&
        !m_benchmark_display_refresh_rate_requested && session->is_session_running()) {
        m_benchmark_display_refresh_rate_requested = true;
        const float                requested_hz = m_benchmark_display_refresh_rate_hz.value();
        const std::vector<float>&  offered      = session->get_display_refresh_rates();
        const bool is_offered = std::any_of(
            offered.begin(), offered.end(),
            [requested_hz](const float rate) { return std::abs(rate - requested_hz) <= 0.5f; }
        );
        if (!is_offered) {
            std::string offered_text;
            for (const float rate : offered) {
                offered_text += fmt::format("{}{:.2f}", offered_text.empty() ? "" : ", ", rate);
            }
            m_benchmark_display_refresh_rate_failure = fmt::format(
                "display refresh rate {:.2f} not offered by the runtime (offered: {})",
                requested_hz, offered_text.empty() ? std::string{"none"} : offered_text
            );
        } else if (!session->request_display_refresh_rate(requested_hz)) {
            m_benchmark_display_refresh_rate_failure = "display refresh rate request refused";
        }
    }

    // Benchmark mode: the controllers do not affect the frame. xrSyncActions
    // has run (Headset::update_actions() above); no XR input event is
    // injected and the controller visualization stays hidden.
    if (m_benchmark_mode) {
        m_update_actions_ok = true;
        return Update_actions_result::ok;
    }

    // Inject XR input events
    std::vector<erhe::window::Input_event>& input_events = m_context.context_window->get_input_events();
    for (erhe::xr::Xr_action_boolean& action : instance->get_boolean_actions()) {
        action.get(xr_session);
        if (action.state.changedSinceLastSync == XR_TRUE) {
            log_xr->debug(
                "XR input inject: boolean '{}' -> {}",
                action.name,
                (action.state.currentState == XR_TRUE)
            );
            input_events.push_back(
                erhe::window::Input_event{
                    .type = erhe::window::Input_event_type::xr_boolean_event,
                    .timestamp_ns = 0, // TODO
                    .u = {
                        .xr_boolean_event = {
                            .action = &action,
                            .value  = action.state.currentState == XR_TRUE
                        }
                    }
                }
            );
        }
    }
    for (erhe::xr::Xr_action_float& action : instance->get_float_actions()) {
        action.get(xr_session);
        if (action.state.changedSinceLastSync == XR_TRUE) {
            input_events.push_back(
                erhe::window::Input_event{
                    .type = erhe::window::Input_event_type::xr_float_event,
                    .timestamp_ns = 0, // TODO
                    .u = {
                        .xr_float_event = {
                            .action = &action,
                            .value  = action.state.currentState
                        }
                    }
                }
            );
        }
    }
    for (erhe::xr::Xr_action_vector2f& action : instance->get_vector2f_actions()) {
        action.get(xr_session);
        if (action.state.changedSinceLastSync == XR_TRUE) {
            input_events.push_back(
                erhe::window::Input_event{
                    .type = erhe::window::Input_event_type::xr_vector2f_event,
                    .timestamp_ns = 0, // TODO
                    .u = {
                        .xr_vector2f_event = {
                            .action = &action,
                            .x = action.state.currentState.x,
                            .y = action.state.currentState.y
                        }
                    }
                }
            );
        }
    }

    //if (m_hand_tracker)
    //{
    //    m_hand_tracker->update_hands(*m_headset.get());
    //}
    m_update_actions_ok = true;
    return Update_actions_result::ok;
}

void Headset_view::update_poses()
{
    ERHE_PROFILE_FUNCTION();

    // Only for a frame update_actions() accepted: that guarantees the
    // headset, the session and a scene (m_root_node).
    if (!m_update_actions_ok) {
        return;
    }

    update_camera_node();

    // Benchmark mode: no controller pointer hover (the ray trace and ID pick
    // hover merges and the quad layer hover all run from here) and no
    // controller visualization.
    if (m_benchmark_mode) {
        return;
    }
    update_pointer_context_from_controller();

    if (m_controller_visualization) {
        erhe::xr::Xr_session* session = m_headset->get_xr_session();
        // One-shot fetch of the runtime controller render models
        // (XR_FB_render_model): needs a running session and the frame's
        // command buffer (Image_transfer); until both are available the
        // attempt is retried on later frames.
        if (!m_controller_render_models_loaded && (session != nullptr) && session->is_session_running() && (m_app_context.current_command_buffer != nullptr)) {
            m_controller_visualization->load_render_models(m_app_context, *session);
            m_controller_render_models_loaded = true;
        }
        const glm::mat4 world_from_stage = get_world_from_stage();
        for (const bool right_hand : { false, true }) {
            erhe::xr::Xr_actions*     actions = right_hand ? m_headset->get_actions_right() : m_headset->get_actions_left();
            erhe::xr::Xr_action_pose* grip    = (actions != nullptr) ? actions->grip_pose : nullptr;
            erhe::xr::Xr_action_pose* aim     = (actions != nullptr) ? actions->aim_pose  : nullptr;
            m_controller_visualization->update_hand(right_hand, grip, aim, world_from_stage);
            m_controller_visualization->update_hand_controls(right_hand, actions);
        }
    }
}

void Headset_view::request_renderdoc_capture()
{
    m_request_renderdoc_capture = true;
}

void Headset_view::end_frame()
{
    if (!m_context.OpenXR || (m_headset == nullptr)) {
        return;
    }

    m_finger_inputs.clear();

    // TODO These should be done when session state changes so that polling no longer happens
    erhe::xr::Xr_instance* instance = m_headset->get_xr_instance();
    if (instance == nullptr) {
        return;
    }
    for (erhe::xr::Xr_action_boolean& action : instance->get_boolean_actions()) {
        action.state.changedSinceLastSync = XR_FALSE;
    }
    for (erhe::xr::Xr_action_float& action : instance->get_float_actions()) {
        action.state.changedSinceLastSync = XR_FALSE;
    }
    for (erhe::xr::Xr_action_vector2f& action : instance->get_vector2f_actions()) {
        action.state.changedSinceLastSync = XR_FALSE;
    }
}

}
