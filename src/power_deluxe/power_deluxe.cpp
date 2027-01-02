#include "power_deluxe.hpp"
#if defined(ERHE_WINDOW_LIBRARY_SDL) && defined(ERHE_OS_LINUX)
#   include <SDL3/SDL_hints.h>
#   include <SDL3/SDL_video.h>
#endif
#include "erhe_graphics/surface.hpp"
#include "core_log.hpp"
#include "power_deluxe_log.hpp"
#include "power_deluxe_settings.hpp"

#include "erhe_window/clipboard.hpp"
#include "erhe_window/start_failure.hpp"
#include "erhe_verify/verify.hpp"

#include "map_editor/map_editor.hpp"
#include "map_window.hpp"
#include "memory_log.hpp"
#include "menu_window.hpp"
#include "program_clock.hpp"
#include "internet_port.hpp"
#include "script/input_script.hpp"
#include "session_log.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "android_activity.hpp"
#include "settings_window.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "frame_demand.hpp"

#include "erhe_codegen/config_io.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_commands/commands_log.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_file/program_directories.hpp"
#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_gl/gl_log.hpp"
#endif
#include "erhe_graph/graph_log.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/generated/graphics_config_serialization.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_graphics/swapchain.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_imgui/windows/log_window.hpp"
#include "erhe_imgui/windows/performance_window.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"
#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_log/log.hpp"
#include "erhe_renderer/renderer_log.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_rendergraph/rendergraph_log.hpp"
#include "erhe_window/window_log.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"
#include "erhe_ui/ui_log.hpp"
#include "erhe_version/version.hpp"

#include <fmt/format.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#if defined(ERHE_OS_LINUX)
#   include <unistd.h>
#   include <limits.h>
#endif

namespace power_deluxe {

namespace {

[[nodiscard]] auto get_window_name() -> std::string
{
    return std::string{"erhe Power Deluxe "} + erhe::version::get_project_version() + " by Timo Suoranta";
}

[[nodiscard]] auto get_run_kind(const Run_options& options) -> Run_kind
{
    const bool is_automated = (options.window_mode == erhe::window::Window_mode::headless) || !options.script_path.empty() || (options.frame_count > 0);
    return is_automated ? Run_kind::automated : Run_kind::by_a_person;
}

[[nodiscard]] auto to_nanoseconds(const Program_clock::Time_point time) -> int64_t
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
}

// How often the window is drawn (doc/power_deluxe.md "Frame rate and power saving")
enum class Frame_activity : unsigned int {
    active = 0, // at the rate of the display
    unfocused,  // seldom
    hidden,     // not at all, but the game goes on
    paused      // the same, in the background of Android, where there is no surface to draw to
};

enum class Frame_result : unsigned int {
    drawn = 0,
    skipped // there was no surface, or no image of the swapchain
};

constexpr float unfocused_frame_time_s = 1.0f / 30.0f;
constexpr float hidden_update_time_s   = 1.0f / 30.0f; // a bot of this computer gives at most one command in each update
constexpr float idle_update_time_s     = 1.0f;         // without a game, when nothing is drawn

[[nodiscard]] auto c_str(const Frame_activity activity) -> const char*
{
    switch (activity) {
        case Frame_activity::active:    return "active";
        case Frame_activity::unfocused: return "unfocused";
        case Frame_activity::hidden:    return "hidden";
        case Frame_activity::paused:    return "paused";
        default:                        return "?";
    }
}

[[nodiscard]] auto get_wait_time(const Frame_activity activity) -> float
{
    switch (activity) {
        case Frame_activity::unfocused: return unfocused_frame_time_s;
        case Frame_activity::hidden:    return hidden_update_time_s;
        default:                        return 0.0f; // the display gives the pace, and SDL waits 0.1 s for each poll while paused
    }
}

}

class Power_deluxe : public erhe::window::Input_event_handler
{
public:
    Power_deluxe(const Run_options& options, Tiles& tiles)
        : m_options{options}
        , m_graphics_config{
            erhe::codegen::load_config<Graphics_config>("config/power_deluxe/erhe_graphics.json")
        }
        // TODO m_window_config etc.
        , m_window{
            erhe::window::Window_configuration{
                .mode                     = options.window_mode,
                .device_input             = options.script_path.empty() ? erhe::window::Device_input::accept : erhe::window::Device_input::ignore,
                .touch_input              = options.touch_input,
                .background_polling       = erhe::window::Background_polling::running, // the connections of a game stay alive
                .screen_orientation       = erhe::window::Screen_orientation::any,
                .size                     = glm::ivec2{1920, 1080}, // of a scripted run, which has the same on every display
                .display_fraction         = options.script_path.empty() ? 0.9f : 0.0f,
                .emulated_screen          = options.tablet,
                .title                    = get_window_name(),
                .initialize_frame_capture = m_graphics_config.renderdoc_capture_support
            }
        }
        , m_gesture_recognizer{erhe::window::Gesture_settings{.pixels_per_dp = m_window.get_scale_factor()}}
        , m_commands{}

        , m_graphics_device{
            erhe::graphics::Surface_create_info{
                .context_window            = &m_window,
                .prefer_low_bandwidth      = false,
                .prefer_high_dynamic_range = false
            },
            m_graphics_config,
            [](erhe::graphics::Message_severity severity, const std::string& error_message, const std::string& callstack) {
                if (severity == erhe::graphics::Message_severity::error) {
                    std::string clipboard_text = error_message + "\n=== Callstack ===\n" + callstack;
                    erhe::window::copy_to_clipboard(clipboard_text);
                    ERHE_FATAL("Device error (copied to clipboard): %s", error_message.c_str());
                }
            }
        }

        , m_shader_error_callback_set{(
            m_graphics_device.set_shader_error_callback(
                [](const std::string& error_log, const std::string& shader_source, const std::string& callstack) {
                    std::string clipboard_text = "=== Shader Error ===\n" + error_log + "\n=== Shader Source ===\n" + shader_source + "\n=== Callstack ===\n" + callstack;
                    erhe::window::copy_to_clipboard(clipboard_text);
                    ERHE_FATAL("Shader compilation/linking failed (error and source copied to clipboard)");
                }
            ),
            m_graphics_device.set_trace_callback(
                [](const std::string& message) {
                    erhe::window::copy_to_clipboard(message);
                }
            ),
        true)}

        // Init-time command buffer. The constructor records all
        // construction-time GPU work (Tile_renderer index buffer upload,
        // tileset texture composition, Imgui_renderer font texture upload,
        // Text_renderer font texture upload) into this single cb. The
        // constructor body ends + submits the cb and wait_idles before
        // returning so every uploaded resource is GPU-ready by the time
        // the main loop starts.
        , m_init_command_buffer{[this]() -> erhe::graphics::Command_buffer& {
            const bool init_wait_frame_ok = m_graphics_device.wait_frame();
            ERHE_VERIFY(init_wait_frame_ok);
            erhe::graphics::Command_buffer& cb = m_graphics_device.get_command_buffer(0);
            cb.begin();
            return cb;
        }()}

        , m_text_renderer       {m_graphics_device, m_init_command_buffer, true, get_map_text_font_size()}
        , m_rendergraph         {m_graphics_device}
        , m_imgui_renderer      {m_graphics_device, m_init_command_buffer, m_settings.imgui}
        , m_imgui_windows       {m_imgui_renderer, m_graphics_device, m_rendergraph, &m_window, "config/power_deluxe/", (get_ui_mode() == Ui_mode::touch) ? erhe::imgui::Window_state_source::none : erhe::imgui::Window_state_source::persistent}
        , m_logs                {m_commands, m_imgui_renderer, "config/power_deluxe/logging.json"}
        , m_log_settings_window {m_imgui_renderer, m_imgui_windows, m_logs}
        , m_tail_log_window     {m_imgui_renderer, m_imgui_windows, m_logs}
        , m_frame_log_window    {m_imgui_renderer, m_imgui_windows, m_logs}
        , m_performance_window  {m_imgui_renderer, m_imgui_windows}
        , m_tile_renderer       {m_graphics_device, m_init_command_buffer, m_imgui_renderer}
        , m_map_window          {m_commands, m_graphics_device, m_imgui_renderer, m_imgui_windows, m_text_renderer, m_tile_renderer, m_window, (options.touch_input == erhe::window::Touch_input::mouse) ? Map_pointer::mouse : Map_pointer::fingers, m_init_command_buffer}
        , m_menu_window         {m_commands, m_imgui_renderer, m_imgui_windows, *this, m_map_window, tiles, m_tile_renderer, m_settings, options.sound_device, make_router_settings(get_run_kind(options)), m_touch_ui, m_clock, get_run_kind(options)}
    {
        m_settings.style              = &m_imgui_windows.get_window_imgui_host()->get_imgui_context()->Style;
        m_menu_window.get_game().set_turn_features(options.messaging, options.turn_dialog);
        m_menu_window.get_game().set_player_naming(options.player_naming);
        m_settings.imgui.font_size    = m_menu_window.get_game().get_view_settings().ui_font_size;
        m_settings.imgui.scale_factor = get_ui_scale();
        m_settings.apply_ui_font(m_imgui_renderer, erhe::imgui::Layout_scaling::keep); // the layout file has its font size
        if (get_ui_mode() == Ui_mode::desktop) {
            m_imgui_windows.get_window_imgui_host()->enable_ui_scaling(default_ui_font_size);
        }
        m_tile_renderer.request_terrain_set(m_menu_window.get_game().get_view_settings().tile_set); // loaded at the start of the first frame

#if defined(ERHE_WINDOW_LIBRARY_SDL) && defined(ERHE_OS_LINUX)
        if (options.window_mode != erhe::window::Window_mode::headless) {
            SDL_Surface* icon = SDL_LoadPNG(erhe::file::get_resource_path("res/power_deluxe/icon.png").c_str());
            if ((icon == nullptr) || !SDL_SetWindowIcon(static_cast<SDL_Window*>(m_window.get_sdl_window()), icon)) {
                log_startup->warn("Cannot set window icon: {}", SDL_GetError());
            }
            SDL_DestroySurface(icon);
        }
#endif
        m_window.set_title(
            erhe::window::format_window_title(get_window_name().c_str(), m_graphics_device.get_info().api_info)
        );

        //// auto& root_event_handler = m_window.get_root_window_event_handler();
        //// root_event_handler.attach(&m_imgui_windows, 2);
        //// root_event_handler.attach(&m_commands, 1);
        m_last_window_width  = m_window.get_width();
        m_last_window_height = m_window.get_height();

        m_window.register_redraw_callback(
            [this](){
                if (m_in_tick) {
                    return;
                }
                if ((m_last_window_width < 1) || (m_last_window_height < 1)) {
                    return;
                }
                m_frame_demand.request();
                if (
                    (m_last_window_width  != m_window.get_width()) ||
                    (m_last_window_height != m_window.get_height())
                ) {
                    m_request_resize_pending = true;
                    m_last_window_width  = m_window.get_width();
                    m_last_window_height = m_window.get_height();
                    update_touch_layout();
                }
                // TODO throttle redraws - if last redraw was less than live resize redraw threshold limit ago, don't redraw
                if ((m_last_window_width != 0) && (m_last_window_height != 0)) {
                    tick(0.01f, to_nanoseconds(m_clock.get_time()));
                }
            }
        );

        if (get_ui_mode() == Ui_mode::touch) {
            m_imgui_windows.get_window_imgui_host()->set_root_window(erhe::imgui::Root_window::none);
            m_map_window.set_touch_ui(m_touch_ui);
            m_window.register_safe_area_changed_callback([this]() -> void { update_touch_layout(); });
            update_touch_layout();
        }
        m_imgui_windows.get_window_imgui_host()->set_status_bar_callback(
            [this](erhe::imgui::Window_imgui_host&) -> void { m_menu_window.get_game().status_imgui(); }
        );

        // Close the init-time command buffer opened in the member init
        // list, submit, and block until the GPU has consumed every
        // recorded upload + clear so the resources are ready for the
        // main render loop.
        m_init_command_buffer.end();
        erhe::graphics::Command_buffer* init_cbs[] = { &m_init_command_buffer };
        m_graphics_device.submit_command_buffers(std::span<erhe::graphics::Command_buffer* const>{init_cbs});
        m_graphics_device.wait_idle();

        // Advance the frame index so subsequent frames are paced on the
        // device timeline.
        const bool init_end_frame_ok = m_graphics_device.end_frame();
        ERHE_VERIFY(init_end_frame_ok);
    }

    std::optional<erhe::window::Input_event> m_window_resize_event{};
    int               m_last_window_width     {0};
    int               m_last_window_height    {0};
    uint32_t          m_swapchain_width       {0};
    uint32_t          m_swapchain_height      {0};
    bool              m_request_resize_pending{false};
    bool              m_in_tick               {false}; // the redraw callback comes from the thread of the window events, also inside of a tick

    auto on_window_resize_event(const erhe::window::Input_event& input_event) -> bool override
    {
        m_window_resize_event = input_event;
        return true;
    }

    // The window has come to a display with another scale, or the scale of the display was changed
    auto on_window_scale_event(const erhe::window::Input_event& input_event) -> bool override
    {
        m_gesture_recognizer.set_pixels_per_dp(input_event.u.window_scale_event.scale);
        m_settings.imgui.scale_factor = get_ui_scale();
        m_imgui_renderer.end_layout_scaling(); // Settings can have closed during a drag of its font size
        m_settings.apply_ui_font(m_imgui_renderer, erhe::imgui::Layout_scaling::scale);
        update_touch_layout();
        m_is_text_font_old = true;
        return true;
    }

    // Of Android; at the press, since the release comes half a second later there
    auto on_key_event(const erhe::window::Input_event& input_event) -> bool override
    {
        const erhe::window::Key_event& key_event = input_event.u.key_event;
        if ((get_ui_mode() != Ui_mode::touch) || (key_event.keycode != erhe::window::Key_back)) {
            return false;
        }
        m_is_back_requested = m_is_back_requested || key_event.pressed;
        return true;
    }

    [[nodiscard]] auto get_ui_scale() const -> float
    {
        const float display_scale = m_window.get_scale_factor();
        return (get_ui_mode() == Ui_mode::touch) ? get_touch_scale(display_scale, glm::vec2{m_window.get_safe_area().size}) : display_scale;
    }

    // Between two frames of ImGui, since the font can change
    void update_touch_layout()
    {
        const float ui_scale = get_ui_scale();
        if (ui_scale != m_settings.imgui.scale_factor) {
            m_settings.imgui.scale_factor = ui_scale;
            m_settings.apply_ui_font(m_imgui_renderer, erhe::imgui::Layout_scaling::scale);
        }
        const erhe::window::Window_area safe_area = m_window.get_safe_area();
        m_touch_ui.update_layout(
            glm::vec2{m_window.get_width(), m_window.get_height()},
            glm::vec2{safe_area.position},
            glm::vec2{safe_area.size},
            m_settings.imgui.scale_factor,
            get_top_edge()
        );
        m_frame_demand.request(); // the callback of the safe area comes without an input event
    }

    void go_back()
    {
        m_is_back_requested = false;
        const erhe::imgui::Scoped_imgui_context imgui_context{*m_imgui_windows.get_window_imgui_host()};
        m_menu_window.go_back();
    }

    [[nodiscard]] auto get_map_text_font_size() const -> int
    {
        constexpr float font_size = 14.0f;
        return std::max(1, static_cast<int>(std::lround(font_size * m_window.get_scale_factor())));
    }

    [[nodiscard]] auto classify_frame_activity() const -> Frame_activity
    {
        if (m_window.is_paused()) {
            return Frame_activity::paused;
        }
        if (get_run_kind(m_options) == Run_kind::automated) {
            return Frame_activity::active;
        }
        return
            (!m_window.is_visible() || m_window.is_session_locked()) ? Frame_activity::hidden :
            !m_window.is_focused()                                   ? Frame_activity::unfocused
                                                                     : Frame_activity::active;
    }

    void set_frame_activity(const Frame_activity activity)
    {
        if (activity != m_frame_activity) {
            m_frame_activity = activity;
            log_startup->info("The window is {}; {} frames were drawn in {} updates", c_str(activity), m_frame_counts.drawn, m_frame_counts.updates);
            m_frame_demand.request();
        }
    }

    // After poll_events(), in which Android tells of it (doc/power_deluxe.md "In the background"). Returns whether the
    // time since the last update is that of a pause, which the animation and the gestures do not get.
    [[nodiscard]] auto follow_background(const Program_clock::Duration elapsed) -> bool
    {
        constexpr std::chrono::seconds standstill{1}; // the updates of a paused program come faster unless the system stops it
        const bool was_paused      = m_is_in_background;
        const bool is_paused       = m_window.is_paused();
        const bool has_new_surface = m_window.consume_swapchain_dirty();
        if (was_paused && (elapsed > standstill)) {
            m_menu_window.get_game().add_standstill(elapsed);
        }
        m_is_in_background = is_paused;
        m_needs_surface    = m_needs_surface || (has_new_surface && !m_window.is_headless());
        set_frame_activity(classify_frame_activity());
        if (is_paused && !was_paused) {
            m_menu_window.get_game().suspend();
            m_memory_log.write("To the background");
        }
        if (!is_paused && was_paused) {
            m_gesture_recognizer.forget_tap();
            m_menu_window.get_game().resume();
            m_memory_log.write("Back from the background");
        }
        if (has_new_surface) {
            m_frame_demand.request();
        }
        return is_paused || was_paused;
    }

    // The old one belonged to a window that Android has taken back. False when there is none: the next update tries again.
    [[nodiscard]] auto ensure_surface() -> bool
    {
        if (m_needs_surface && m_window.has_native_window() && m_graphics_device.recreate_surface_for_new_window()) {
            m_needs_surface          = false;
            m_request_resize_pending = true; // the size and the rotation can be others
            m_last_window_width      = m_window.get_width();
            m_last_window_height     = m_window.get_height();
            update_touch_layout();
        }
        return !m_needs_surface;
    }

    // Windows whose content changes without anything that asks for a frame; the touch interface has no way to them
    [[nodiscard]] auto is_live_window_open() const -> bool
    {
        return (get_ui_mode() == Ui_mode::desktop) && (
            m_performance_window.is_window_visible() || m_tail_log_window.is_window_visible() || m_frame_log_window.is_window_visible() ||
            m_imgui_builtin_windows.demo || m_imgui_builtin_windows.metrics || m_imgui_builtin_windows.debug_log || m_imgui_builtin_windows.id_stack_tool
        );
    }

    [[nodiscard]] auto needs_frame() -> bool
    {
        return
            (m_options.drawing == Drawing::always) ||
            m_frame_demand.is_due() ||
            m_gesture_recognizer.has_finger() ||
            (m_imgui_windows.get_window_imgui_host()->get_time_to_next_frame() == 0.0f) ||
            is_live_window_open();
    }

    [[nodiscard]] auto get_poll_time() -> float
    {
        const float wait_time = get_wait_time(m_frame_activity);
        const bool  can_draw  = (m_frame_activity == Frame_activity::active) || (m_frame_activity == Frame_activity::unfocused);
        if ((m_options.drawing == Drawing::always) || !can_draw) {
            return wait_time;
        }
        if (needs_frame()) {
            return m_was_frame_skipped ? unfocused_frame_time_s : wait_time; // no display gives the pace of a frame that is not shown
        }
        return static_cast<float>(m_frame_demand.get_wait(m_menu_window.get_game().needs_updates() ? hidden_update_time_s : idle_update_time_s));
    }

    void on_frame_end(const Frame_result result)
    {
        m_was_frame_skipped = (result == Frame_result::skipped);
        if (m_was_frame_skipped) {
            m_frame_demand.request(); // what it was for is still to be shown
            return;
        }
        ++m_frame_counts.drawn;
        std::optional<double>      next_s       = m_menu_window.get_game().get_time_to_change();
        const std::optional<float> imgui_next_s = m_imgui_windows.get_window_imgui_host()->get_time_to_next_frame();
        if (imgui_next_s.has_value()) {
            next_s = std::min(next_s.value_or(imgui_next_s.value()), static_cast<double>(imgui_next_s.value()));
        }
        m_frame_demand.on_drawn(next_s);
    }

    ~Power_deluxe() noexcept override
    {
        m_clock.end_frames(); // the thread that closes the port in the router has a time limit
    }

    [[nodiscard]] auto run() -> int
    {
        if (!m_options.script_path.empty()) {
            m_script = std::make_unique<Input_script>(
                Input_script::Context{
                    .commands         = m_commands,
                    .context_window   = m_window,
                    .imgui_host       = *m_imgui_windows.get_window_imgui_host(),
                    .map_window       = m_map_window,
                    .menu_window      = m_menu_window,
                    .tile_renderer    = m_tile_renderer,
                    .touch_ui         = m_touch_ui,
                    .frame_counts     = m_frame_counts,
                    .clock            = m_clock,
                    .write_screenshot = [this](const std::string& path) -> bool { return write_screenshot(path); }
                },
                m_options.script_path
            );
        }

        const bool starts_by_itself = !m_options.continue_path.empty() && (m_options.window_mode == erhe::window::Window_mode::headless);
        if (!m_options.continue_path.empty()) {
            m_menu_window.continue_recording(
                m_options.continue_path,
                (m_options.port != 0) ? std::optional<int>{m_options.port} : std::nullopt,
                std::nullopt,
                std::nullopt,
                starts_by_itself ? Start_policy::when_complete : Start_policy::by_hand
            );
        }

        m_menu_window.get_game().set_change_handler([this]() -> void { m_frame_demand.request(); });
        m_menu_window.get_game().set_play_handler([this]() -> void { m_memory_log.write_later("In the game"); });
        m_memory_log.write_later("After the start");

        if (m_clock.get_mode() == Clock_mode::deterministic) {
            log_startup->info("The clock is deterministic: each frame has the same time");
        }
        int64_t timestamp_ns = to_nanoseconds(m_clock.get_time());
        Program_clock::Time_point last_poll_time = m_clock.get_limit_time();
        int64_t clock_time_ns = timestamp_ns; // goes on during a pause
        while (!m_close_requested) {
            if (m_script) {
                m_script->update();
                if (m_script->is_finished()) {
                    break;
                }
            }
            set_frame_activity(classify_frame_activity());
            m_window.poll_events(get_poll_time()); // an event ends the wait
            m_clock.begin_frame();
            const Program_clock::Time_point poll_time = m_clock.get_limit_time(); // the system, and not this program, makes a standstill
            const bool is_pause = follow_background(poll_time - last_poll_time);
            last_poll_time = poll_time;
            m_memory_log.update();
            auto& input_events = m_window.get_input_events();
            if (!input_events.empty()) {
                m_frame_demand.request();
            }
            for (erhe::window::Input_event& input_event : input_events) {
                static_cast<void>(this->dispatch_input_event(input_event));
            }
            if (m_window_resize_event.has_value()) {
                m_request_resize_pending = true;
                m_window_resize_event.reset();
                m_last_window_width  = m_window.get_width();
                m_last_window_height = m_window.get_height();
                update_touch_layout();
            }

            int64_t new_timestamp_ns = to_nanoseconds(m_clock.get_time());
            int64_t delta_time = is_pause ? 0 : (new_timestamp_ns - clock_time_ns);
            double dt_s = static_cast<double>(delta_time) / 1'000'000'000.0f;
            clock_time_ns = new_timestamp_ns;
            timestamp_ns += delta_time; // after the wait: what happens now did not happen before it
            tick(static_cast<float>(dt_s), timestamp_ns);
            if (starts_by_itself && (m_frame_number == 0)) { // the first frame has carried the request out; nobody sees the window
                const std::string& message = m_menu_window.get_game().get_replays_window().get_message();
                if (!message.empty()) {
                    log_startup->error("The game cannot go on: {}", message);
                    return EXIT_FAILURE;
                }
            }
            ++m_frame_number;
            if ((m_options.frame_count > 0) && (m_frame_number >= m_options.frame_count)) {
                m_close_requested = true;
            }
        }
        bool is_ok = !m_script || !m_script->has_failed();
        if (!m_options.screenshot_path.empty() && !write_screenshot(m_options.screenshot_path)) {
            is_ok = false;
        }
        return is_ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    [[nodiscard]] auto write_screenshot(const std::string& path) -> bool
    {
        int                      width {0};
        int                      height{0};
        erhe::dataformat::Format format{erhe::dataformat::Format::format_8_vec4_srgb};
        std::vector<std::byte>   pixels;
        if (!m_graphics_device.capture_last_frame(width, height, format, pixels)) {
            log_startup->error("Screenshot is not available, it needs --headless");
            return false;
        }
        for (std::size_t i = 3, end = pixels.size(); i < end; i += 4) {
            pixels[i] = std::byte{0xff};
        }
        const std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
        if (!writer->write_png(std::filesystem::path{path}, width, height, width * 4, format, pixels)) {
            log_startup->error("Cannot write screenshot {}", path);
            return false;
        }
        return true;
    }

    // A name with no readable set has given "classic", which the setting then says
    void use_loaded_terrain_set()
    {
        Game&         game     = m_menu_window.get_game();
        View_settings settings = game.get_view_settings();
        if (settings.tile_set != m_tile_renderer.terrain_set_name()) {
            settings.tile_set = m_tile_renderer.terrain_set_name();
            game.set_view_settings(settings);
            game.save_view_settings();
        }
    }

    void options_menu()
    {
        Game&         game     = m_menu_window.get_game();
        View_settings settings = game.get_view_settings();
        if (ImGui::MenuItem(c_animation_label, nullptr, settings.animation == Animation_mode::on)) {
            settings.animation = (settings.animation == Animation_mode::on) ? Animation_mode::off : Animation_mode::on;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        if (ImGui::MenuItem(c_pulse_label, nullptr, settings.selection == Selection_style::pulse)) {
            settings.selection = (settings.selection == Selection_style::pulse) ? Selection_style::blink : Selection_style::pulse;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        ImGui::SetItemTooltip("%s", c_pulse_tooltip);
        if (ImGui::MenuItem(c_recap_label, nullptr, settings.recap_start == Recap_start::at_once)) {
            settings.recap_start = (settings.recap_start == Recap_start::at_once) ? Recap_start::by_hand : Recap_start::at_once;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        ImGui::SetItemTooltip("%s", c_recap_tooltip);
        if (ImGui::MenuItem(c_fuel_warning_label, nullptr, settings.fuel_warning == Fuel_warning::on)) {
            settings.fuel_warning = (settings.fuel_warning == Fuel_warning::on) ? Fuel_warning::off : Fuel_warning::on;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        ImGui::SetItemTooltip("%s", c_fuel_warning_tooltip);
        ImGui::Separator();
        if (ImGui::MenuItem(c_sound_label, nullptr, settings.sound == Sound_mode::on)) {
            settings.sound = (settings.sound == Sound_mode::on) ? Sound_mode::off : Sound_mode::on;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        ImGui::SetNextItemWidth(scaled(160.0f));
        if (ImGui::SliderInt("Volume", &settings.volume, 0, 100, "%d %%", ImGuiSliderFlags_AlwaysClamp)) {
            game.set_view_settings(settings);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            game.save_view_settings();
        }
    }

    void mark_menu_item(const char* const label, const char* const tooltip, Mark_display View_settings::* const display)
    {
        Game&         game     = m_menu_window.get_game();
        View_settings settings = game.get_view_settings();
        if (ImGui::MenuItem(label, nullptr, (settings.*display) == Mark_display::on)) {
            settings.*display = ((settings.*display) == Mark_display::on) ? Mark_display::off : Mark_display::on;
            game.set_view_settings(settings);
            game.save_view_settings();
        }
        ImGui::SetItemTooltip("%s", tooltip);
    }

    void view_menu()
    {
        for (const Mark_option& option : c_mark_options) {
            mark_menu_item(option.label, option.tooltip, option.display);
        }
    }

    void viewport_menu()
    {
        erhe::imgui::Imgui_host* imgui_host_ = m_imgui_windows.get_window_imgui_host().get(); // get window hosted viewport
        if (imgui_host_ == nullptr) {
            return;
        }
        erhe::imgui::Imgui_host& imgui_host = *imgui_host_;

        erhe::imgui::Scoped_imgui_context imgui_context{imgui_host};

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{10.0f, 10.0f});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{10.0f, 2.0f});

        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Exit")) {
                    int64_t timestamp_ns = 0; // TODO
                    m_window.handle_window_close_event(timestamp_ns, erhe::window::Close_source::window);
                }
                ImGui::EndMenu();
            }
            if (true) {
                if (ImGui::BeginMenu("Developer")) {
                    m_imgui_windows.window_menu_entries(imgui_host, true);
                    ImGui::EndMenu();
                }
            }

            if (ImGui::BeginMenu("View")) {
                view_menu();
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Options")) {
                options_menu();
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Window")) {
                m_imgui_windows.window_menu_entries(imgui_host, false);

                //// ImGui::Separator();
                //// 
                if (ImGui::BeginMenu("ImGui")) {
                    ImGui::MenuItem("Demo",             "", &m_imgui_builtin_windows.demo);
                    ImGui::MenuItem("Metrics/Debugger", "", &m_imgui_builtin_windows.metrics);
                    ImGui::MenuItem("Debug Log",        "", &m_imgui_builtin_windows.debug_log);
                    ImGui::MenuItem("ID Stack Tool",    "", &m_imgui_builtin_windows.id_stack_tool);
                    ImGui::MenuItem("About",            "", &m_imgui_builtin_windows.about);
                    ImGui::MenuItem("Style Editor",     "", &m_imgui_builtin_windows.style_editor);
                    ImGui::MenuItem("User Guide",       "", &m_imgui_builtin_windows.user_guide);
                    ImGui::EndMenu();
                }

                ImGui::Separator();

                const auto& windows = m_imgui_windows.get_windows();
                if (ImGui::MenuItem("Close All")) {
                    for (const auto& window : windows) {
                        window->hide_window();
                    }
                }
                if (ImGui::MenuItem("Open All")) {
                    for (const auto& window : windows) {
                        window->show_window();
                    }
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Help")) { // in reach during a game, when the Menu window is hidden
                if (ImGui::MenuItem("Keys and Mouse", "F1")) {
                    m_menu_window.get_help_window().toggle();
                }
                Manual& manual = m_menu_window.get_manual();
                if (ImGui::MenuItem("Manual", nullptr, false, manual.is_there())) {
                    manual.open();
                }
                ImGui::SetItemTooltip("%s", manual.get_tooltip());
                if (ImGui::MenuItem("Open Source Licenses")) {
                    m_menu_window.get_licenses_window().show_window();
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }

        ImGui::PopStyleVar(2);

        if (m_imgui_builtin_windows.demo) {
            ImGui::ShowDemoWindow(&m_imgui_builtin_windows.demo);
        }

        if (m_imgui_builtin_windows.metrics) {
            ImGui::ShowMetricsWindow(&m_imgui_builtin_windows.metrics);
        }

        if (m_imgui_builtin_windows.debug_log) {
            ImGui::ShowDebugLogWindow(&m_imgui_builtin_windows.debug_log);
        }

        if (m_imgui_builtin_windows.id_stack_tool) {
            ImGui::ShowIDStackToolWindow(&m_imgui_builtin_windows.id_stack_tool);
        }

        if (m_imgui_builtin_windows.about) {
            ImGui::ShowAboutWindow(&m_imgui_builtin_windows.about);
        }

        if (m_imgui_builtin_windows.style_editor) {
            ImGui::Begin("Dear ImGui Style Editor", &m_imgui_builtin_windows.style_editor);
            ImGui::ShowStyleEditor();
            ImGui::End();
        }
    }

    // Once in each tick, also when nothing is drawn: a finger that is lifted then would stay down for ImGui and the gestures
    void process_input_events(const float dt_s, const int64_t timestamp_ns)
    {
        std::vector<erhe::window::Input_event>& input_events = m_window.get_input_events();
        m_imgui_windows.process_events(dt_s, timestamp_ns); // the fingers that ImGui takes are handled then
        m_commands.tick(timestamp_ns, input_events);
        m_menu_window.get_game().on_gestures(m_gesture_recognizer.update(input_events, timestamp_ns));
        input_events.clear(); // the redraw callback ticks again before the next events come
    }

    void tick(float dt_s, int64_t timestamp_ns)
    {
        m_in_tick = true;
        const double time_s = static_cast<double>(timestamp_ns) / 1'000'000'000.0;
        ++m_frame_counts.updates;
        m_frame_demand.set_time(time_s);

        // Also when nothing is rendered: the other players go on
        m_menu_window.get_game().update(time_s);

        const bool can_draw  = (m_frame_activity != Frame_activity::hidden) && (m_frame_activity != Frame_activity::paused);
        const bool is_wanted = can_draw && needs_frame();
        const bool is_ready  = is_wanted && ensure_surface();
        if (is_wanted && !is_ready) {
            on_frame_end(Frame_result::skipped);
        }
        if (m_is_in_background) {
            m_is_back_requested = false; // a press from before the pause is not made up for
        }
        if (!is_ready) {
            process_input_events(dt_s, timestamp_ns); // the loss of the focus, for example
            m_in_tick = false;
            return;
        }

        const bool wait_ok = m_graphics_device.wait_frame();
        ERHE_VERIFY(wait_ok);

        const erhe::graphics::Frame_begin_info frame_begin_info{
            .resize_width   = static_cast<uint32_t>(m_last_window_width),
            .resize_height  = static_cast<uint32_t>(m_last_window_height),
            .request_resize = m_request_resize_pending
        };
        m_request_resize_pending = false;

        // Allocate this frame's command buffer + drive the swapchain through
        // it (acquire + per-slot acquire/present semaphore setup).
        erhe::graphics::Command_buffer& command_buffer = m_graphics_device.get_command_buffer(0);
        erhe::graphics::Frame_state frame_state{};
        const bool wait_swap_ok  = command_buffer.wait_for_swapchain(frame_state);
        const bool should_render = wait_swap_ok && command_buffer.begin_swapchain(frame_begin_info, frame_state);

        if (should_render) {
            command_buffer.begin();
            if (m_is_text_font_old) {
                m_is_text_font_old = false;
                m_text_renderer.set_font_size(command_buffer, get_map_text_font_size());
            }
            m_tile_renderer.prepare_unit_icons(command_buffer);
            if (m_tile_renderer.apply_requested_terrain_set(command_buffer)) { // before Map_window::update_render_pass() sizes its texture for the set
                use_loaded_terrain_set();
            }

            process_input_events(dt_s, timestamp_ns);

            // The window ImGui host's swapchain render pass follows the
            // window size (the application's job since the host no longer
            // sizes it in begin_imgui_frame); one thread here, so the device
            // frame index is read directly.
            {
                const std::shared_ptr<erhe::imgui::Window_imgui_host>& window_imgui_host = m_imgui_windows.get_window_imgui_host();
                if (window_imgui_host) {
                    window_imgui_host->update_render_pass(m_window.get_width(), m_window.get_height());
                }
            }
            // Single threaded: the GPU timers are idle here.
            m_performance_window.sample_gpu_timers();
            m_imgui_windows .begin_frame(m_graphics_device.get_frame_index());
            if (get_ui_mode() == Ui_mode::desktop) {
                viewport_menu();
            } else if (m_is_back_requested) {
                go_back();
            }
            m_imgui_windows .draw_imgui_windows();
            if (get_ui_mode() == Ui_mode::touch) {
                erhe::imgui::Scoped_imgui_context imgui_context{*m_imgui_windows.get_window_imgui_host()};
                m_touch_ui.answer_press();
            }
            m_imgui_windows .end_frame();

            if (m_map_window.is_window_visible() && m_map_window.is_available()) {
                m_map_window.render(command_buffer);
            }
            // Single thread: the frame copies its node enabled flags, then
            // renders them.
            m_rendergraph   .prepare_frame();
            m_rendergraph   .execute(command_buffer);
            m_imgui_renderer.next_frame();

            command_buffer.end();

            const erhe::graphics::Frame_end_info frame_end_info{
                .requested_display_time = 0 // TODO
            };
            command_buffer.end_swapchain(frame_end_info);

            // Submit + implicit present.
            erhe::graphics::Command_buffer* cbs[] = { &command_buffer };
            m_graphics_device.submit_command_buffers(std::span<erhe::graphics::Command_buffer* const>{cbs});
        } else {
            process_input_events(dt_s, timestamp_ns);
        }

        const bool end_frame_ok = m_graphics_device.end_frame();
        ERHE_VERIFY(end_frame_ok);
        on_frame_end(should_render ? Frame_result::drawn : Frame_result::skipped);
        m_in_tick = false;
    }

    auto on_window_close_event(const erhe::window::Input_event&) -> bool override
    {
        m_close_requested = true;
        return true;
    }

    Run_options                      m_options;
    Program_clock                    m_clock{make_clock_mode()};
    int                              m_frame_number{0};
    Frame_activity                   m_frame_activity{Frame_activity::active};
    Memory_log                       m_memory_log{m_graphics_device, m_clock};
    Frame_demand                     m_frame_demand;
    Frame_counts                     m_frame_counts;
    bool                             m_was_frame_skipped{false}; // the last one
    bool                             m_is_in_background{false};  // the game knows it
    bool                             m_needs_surface{false};     // Android has made a new window
    Graphics_config                  m_graphics_config;
    erhe::window::Context_window     m_window;
    erhe::window::Gesture_recognizer m_gesture_recognizer;
    Power_deluxe_settings                m_settings;
    Touch_ui                         m_touch_ui; // before the windows, which have their places there
    bool                             m_is_back_requested{false};
    bool                             m_is_text_font_old{false};
    erhe::commands::Commands         m_commands;
    erhe::graphics::Device           m_graphics_device;
    bool                             m_shader_error_callback_set{false};
    erhe::graphics::Command_buffer&  m_init_command_buffer;
    erhe::renderer::Text_renderer    m_text_renderer;
    erhe::rendergraph::Rendergraph   m_rendergraph;
    erhe::imgui::Imgui_renderer      m_imgui_renderer;
    erhe::imgui::Imgui_windows       m_imgui_windows;
    erhe::imgui::Logs                m_logs;
    erhe::imgui::Log_settings_window m_log_settings_window;
    erhe::imgui::Tail_log_window     m_tail_log_window;
    erhe::imgui::Frame_log_window    m_frame_log_window;
    erhe::imgui::Performance_window  m_performance_window;

    Tile_renderer                  m_tile_renderer;
    Map_window                     m_map_window;
    Menu_window                    m_menu_window;
    std::unique_ptr<Input_script>  m_script; // only with --script
    bool                           m_close_requested{false};

    class Imgui_builtin_windows
    {
    public:
        bool demo         {false};
        bool metrics      {false};
        bool debug_log    {false};
        bool id_stack_tool{false};
        bool about        {false};
        bool style_editor {false};
        bool user_guide   {false};
    };
    Imgui_builtin_windows m_imgui_builtin_windows;
};

auto run_power_deluxe(const Run_options& given_options) -> int
{
    if (erhe::file::enter_program_directories("power_deluxe") != erhe::file::Enter_result::entered) {
        if (get_run_kind(given_options) == Run_kind::by_a_person) {
            erhe::window::show_start_failure(get_window_name(), erhe::file::get_enter_failure());
        }
        return EXIT_FAILURE;
    }
#if defined(POWER_DELUXE_DEV_LAUNCHER)
    if (erhe::file::get_resource_root_kind() == erhe::file::Resource_root_kind::clone) {
        SDL_SetHint(SDL_HINT_APP_ID, "power_deluxe-dev");
    }
#endif
    using erhe::file::Command_line_path_use;
    Run_options options = given_options;
    options.screenshot_path = erhe::file::to_string(erhe::file::get_command_line_path(options.screenshot_path, Command_line_path_use::output));
    for (std::string* const path : {&options.continue_path, &options.script_path}) {
        *path = erhe::file::to_string(erhe::file::get_configuration_path(erhe::file::get_command_line_path(*path, Command_line_path_use::input)));
    }

    erhe::log::redirect_stderr_to_file("logs/stderr.txt");
    erhe::log::initialize_log_sinks(erhe::log::Log_file::always);
    erhe::file::initialize_logging("config/power_deluxe/logging.json");
    erhe::file::log_program_directories(erhe::version::get_version_line("power_deluxe"));
#if defined(ERHE_GRAPHICS_API_OPENGL)
    gl::initialize_logging();
#endif
    erhe::commands::initialize_logging();
    erhe::graph::initialize_logging();
    erhe::graphics::initialize_logging();
    erhe::imgui::initialize_logging();
    erhe::renderer::initialize_logging();
    erhe::rendergraph::initialize_logging();
    erhe::window::initialize_logging();
    erhe::ui::initialize_logging();
    power_deluxe::initialize_core_logging();
    power_deluxe::initialize_logging();
    if (!power_deluxe::initialize_sessions()) {
        log_startup->error("The network cannot be used");
        return EXIT_FAILURE;
    }

    std::optional<Tiles> tiles;
    try {
        tiles.emplace();
    } catch (const std::exception& e) {
        const std::string reason = fmt::format("The unit and terrain types cannot be used: {}", e.what());
        log_startup->error("{}", reason);
        if (get_run_kind(options) == Run_kind::by_a_person) {
            erhe::window::show_start_failure(get_window_name(), reason);
        }
        return EXIT_FAILURE;
    }

    set_ui_mode((options.touch_input == erhe::window::Touch_input::mouse) ? Ui_mode::desktop : Ui_mode::touch); // before the windows
    std::unique_ptr<Power_deluxe> power_deluxe;
    try {
        power_deluxe = std::make_unique<Power_deluxe>(options, tiles.value());
    } catch (const erhe::graphics::Device_refused& e) {
        log_startup->error("{}", e.what());
        return EXIT_FAILURE;
    }
    return power_deluxe->run();
}


} // namespace power_deluxe
