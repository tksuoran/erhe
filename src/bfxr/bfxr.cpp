#include "bfxr.hpp"
#include "bfxr_log.hpp"
#include "collection.hpp"
#include "commands.hpp"
#include "file_commands.hpp"
#include "main_window.hpp"
#include "script/input_script.hpp"

#include "erhe_bfxr/bfxr_log.hpp"
#include "erhe_codegen/config_io.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_file/program_directories.hpp"
#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_gl/gl_log.hpp"
#endif
#include "erhe_graph/graph_log.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/generated/graphics_config_serialization.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_graphics/surface.hpp"
#include "erhe_graphics/swapchain.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"
#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_log/log.hpp"
#include "erhe_renderer/renderer_log.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_rendergraph/rendergraph_log.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_version/version.hpp"
#include "erhe_window/clipboard.hpp"
#include "erhe_window/start_failure.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"
#include "erhe_window/window_log.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bfxr {

namespace {

// How often the window is drawn (doc/bfxr.md "Frame rate and power saving")
enum class Frame_activity : unsigned int {
    active = 0, // at the rate of the display
    unfocused,  // seldom
    hidden      // not at all, but renders are taken and played
};

constexpr float   reduced_frame_time_s        = 1.0f / 30.0f;
constexpr int64_t deterministic_frame_time_ns = 1'000'000'000 / 60;

[[nodiscard]] auto get_wait_time(const Frame_activity activity) -> float
{
    return (activity == Frame_activity::active) ? 0.0f : reduced_frame_time_s; // the display gives the pace when active
}

[[nodiscard]] auto is_automated(const Run_options& options) -> bool
{
    return (options.window_mode == erhe::window::Window_mode::headless) || !options.script_path.empty() || (options.frame_count > 0);
}

[[nodiscard]] auto is_deterministic_clock() -> bool
{
    const char* const value = std::getenv("ERHE_DETERMINISTIC_CLOCK");
    return (value != nullptr) && (std::string_view{value} == "1");
}

[[nodiscard]] auto get_wall_time_ns() -> int64_t
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

[[nodiscard]] auto make_random_seed(const Run_options& options) -> std::uint32_t
{
    const std::uint32_t seed = options.random_seed.value_or(
        static_cast<std::uint32_t>(std::chrono::system_clock::now().time_since_epoch().count())
    );
    log_startup->info("Random seed: {}", seed);
    return seed;
}

void on_device_message(const erhe::graphics::Message_severity severity, const std::string& error_message, const std::string& callstack)
{
    if (severity == erhe::graphics::Message_severity::error) {
        erhe::window::copy_to_clipboard(error_message + "\n=== Callstack ===\n" + callstack);
        ERHE_FATAL("Device error (copied to clipboard): %s", error_message.c_str());
    }
}

}

class Bfxr : public erhe::window::Input_event_handler
{
public:
    explicit Bfxr(const Run_options& options)
        : m_options        {options}
        , m_graphics_config{erhe::codegen::load_config<Graphics_config>("config/bfxr/erhe_graphics.json")}
        , m_window{
            erhe::window::Window_configuration{
                .mode                     = options.window_mode,
                .device_input             = options.script_path.empty() ? erhe::window::Device_input::accept : erhe::window::Device_input::ignore,
                .high_pixel_density       = true,
                .size                     = glm::ivec2{1280, 800},
                .title                    = "Bfxr",
                .initialize_frame_capture = m_graphics_config.renderdoc_capture_support
            }
        }
        , m_graphics_device{
            erhe::graphics::Surface_create_info{
                .context_window            = &m_window,
                .prefer_low_bandwidth      = false,
                .prefer_high_dynamic_range = false
            },
            m_graphics_config,
            on_device_message
        }
        , m_init_command_buffer{begin_init_command_buffer()}
        , m_rendergraph        {m_graphics_device}
        , m_imgui_renderer     {m_graphics_device, m_init_command_buffer, m_imgui_settings}
        , m_imgui_windows      {m_imgui_renderer, m_graphics_device, m_rendergraph, &m_window, "config/bfxr/"}
        , m_audio_output       {options.sound_device}
        , m_model              {make_random_seed(options), m_audio_output}
        , m_file_commands      {m_model}
        , m_commands           {m_model, m_audio_output, m_file_commands, m_window}
        , m_main_window        {m_model, m_file_commands, m_commands}
    {
        erhe::imgui::Window_imgui_host& imgui_host = get_imgui_host();
        imgui_host.set_imgui_ini_path(""); // the layout is fixed, so there is nothing to keep
        imgui_host.set_status_bar_callback([this](erhe::imgui::Window_imgui_host&) -> void { m_main_window.draw_status_line(); });
        constexpr ImWchar music_sharp_sign = 0x266f; // in the keys of Jinglr, and in no font of res/
        m_imgui_renderer.primary_font()->AddRemapCodepoint(music_sharp_sign, '#');
        m_unscaled_style = imgui_host.get_imgui_context()->Style;
        set_ui_scale((options.scale > 0.0f) ? options.scale : m_window.get_scale_factor());

        m_last_window_width  = m_window.get_width();
        m_last_window_height = m_window.get_height();
        m_window.register_redraw_callback([this]() -> void { redraw_during_resize(); });

        // The uploads of the constructors are done before the first frame
        m_init_command_buffer.end();
        erhe::graphics::Command_buffer* const command_buffers[] = { &m_init_command_buffer };
        m_graphics_device.submit_command_buffers(std::span<erhe::graphics::Command_buffer* const>{command_buffers});
        m_graphics_device.wait_idle();
        const bool end_frame_ok = m_graphics_device.end_frame();
        ERHE_VERIFY(end_frame_ok);
    }

    [[nodiscard]] auto run() -> int
    {
        for (const std::string& path : m_options.open_paths) {
            if (!m_file_commands.open_path(path)) {
                return EXIT_FAILURE; // the log has the reason
            }
        }
        if (!m_options.script_path.empty()) {
            m_script = std::make_unique<Input_script>(
                Input_script::Context{
                    .context_window   = m_window,
                    .imgui_host       = get_imgui_host(),
                    .model            = m_model,
                    .file_commands    = m_file_commands,
                    .file_dialog      = m_commands.get_file_dialog(),
                    .audio_output     = m_audio_output,
                    .write_screenshot = [this](const std::string& path) -> bool { return write_screenshot(path); }
                },
                m_options.script_path
            );
        }

        const bool deterministic_clock = is_deterministic_clock();
        int        frame_number        = 0;
        int64_t    time_ns             = get_wall_time_ns();
        while (!m_close_requested) {
            if (m_script) {
                m_script->update();
                if (m_script->is_finished()) {
                    break;
                }
            }
            m_frame_activity = classify_frame_activity();
            m_window.poll_events(get_wait_time(m_frame_activity)); // an event ends the wait
            for (erhe::window::Input_event& input_event : m_window.get_input_events()) {
                static_cast<void>(dispatch_input_event(input_event));
            }

            const int64_t new_time_ns = deterministic_clock ? (time_ns + deterministic_frame_time_ns) : get_wall_time_ns();
            tick(static_cast<float>(static_cast<double>(new_time_ns - time_ns) / 1'000'000'000.0), new_time_ns);
            time_ns = new_time_ns;
            ++frame_number;
            if ((m_options.frame_count > 0) && (frame_number >= m_options.frame_count)) {
                m_close_requested = true;
            }
        }
        bool is_ok = !m_script || (m_script->is_finished() && !m_script->has_failed()); // a script that was cut short has not succeeded
        if (!m_options.screenshot_path.empty() && !write_screenshot(m_options.screenshot_path)) {
            is_ok = false;
        }
        return is_ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

private:
    auto on_window_resize_event(const erhe::window::Input_event&) -> bool override
    {
        request_resize();
        return true;
    }

    // The window has come to a display with another scale, or the scale of the display was changed
    auto on_window_scale_event(const erhe::window::Input_event& input_event) -> bool override
    {
        if (m_options.scale == 0.0f) {
            set_ui_scale(input_event.u.window_scale_event.scale);
        }
        return true;
    }

    auto on_window_close_event(const erhe::window::Input_event&) -> bool override
    {
        m_close_requested = true;
        return true;
    }

    auto on_file_drop_event(const erhe::window::Input_event& input_event) -> bool override
    {
        m_file_commands.open_dropped(input_event.file_drop_event->paths);
        return true;
    }

    [[nodiscard]] auto begin_init_command_buffer() -> erhe::graphics::Command_buffer&
    {
        const bool wait_frame_ok = m_graphics_device.wait_frame();
        ERHE_VERIFY(wait_frame_ok);
        erhe::graphics::Command_buffer& command_buffer = m_graphics_device.get_command_buffer(0);
        command_buffer.begin();
        return command_buffer;
    }

    [[nodiscard]] auto get_imgui_host() -> erhe::imgui::Window_imgui_host&
    {
        return *m_imgui_windows.get_window_imgui_host();
    }

    // Between frames
    void set_ui_scale(const float scale)
    {
        m_imgui_settings.font_size    = 16.0f;
        m_imgui_settings.scale_factor = scale;
        m_imgui_renderer.on_font_config_changed(m_imgui_settings);
        ImGuiStyle& style = get_imgui_host().get_imgui_context()->Style;
        style = m_unscaled_style; // ScaleAllSizes() rounds, so it always starts from the same sizes
        style.ScaleAllSizes(scale);
    }

    [[nodiscard]] auto classify_frame_activity() const -> Frame_activity
    {
        if (is_automated(m_options)) {
            return Frame_activity::active;
        }
        return
            (!m_window.is_visible() || m_window.is_session_locked()) ? Frame_activity::hidden :
            !m_window.is_focused()                                   ? Frame_activity::unfocused
                                                                     : Frame_activity::active;
    }

    void request_resize()
    {
        m_request_resize     = true;
        m_last_window_width  = m_window.get_width();
        m_last_window_height = m_window.get_height();
    }

    // Some systems do not return from poll_events() while the user drags the frame of the window
    void redraw_during_resize()
    {
        if (m_is_in_tick || (m_window.get_width() < 1) || (m_window.get_height() < 1)) {
            return;
        }
        if ((m_last_window_width != m_window.get_width()) || (m_last_window_height != m_window.get_height())) {
            request_resize();
        }
        tick(0.01f, get_wall_time_ns());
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
        if (!writer->write_png(erhe::file::from_string(path), width, height, width * 4, format, pixels)) {
            log_startup->error("Cannot write screenshot {}", path);
            return false;
        }
        return true;
    }

    void tick(const float dt_s, const int64_t time_ns)
    {
        m_is_in_tick = true;
        m_commands.take_dialog_answer();
        m_model.take_finished_renders(); // also when nothing is drawn: a finished sound plays
        if (m_frame_activity == Frame_activity::hidden) {
            m_imgui_windows.process_events(dt_s, time_ns); // the loss of the focus, for example
        } else {
            render_frame(dt_s, time_ns);
        }
        m_is_in_tick = false;
    }

    void render_frame(const float dt_s, const int64_t time_ns)
    {
        const bool wait_frame_ok = m_graphics_device.wait_frame();
        ERHE_VERIFY(wait_frame_ok);

        const erhe::graphics::Frame_begin_info frame_begin_info{
            .resize_width   = static_cast<uint32_t>(m_last_window_width),
            .resize_height  = static_cast<uint32_t>(m_last_window_height),
            .request_resize = m_request_resize
        };
        m_request_resize = false;

        erhe::graphics::Command_buffer& command_buffer = m_graphics_device.get_command_buffer(0);
        erhe::graphics::Frame_state     frame_state{};
        const bool wait_swapchain_ok = command_buffer.wait_for_swapchain(frame_state);
        if (wait_swapchain_ok && command_buffer.begin_swapchain(frame_begin_info, frame_state)) {
            command_buffer.begin();
            draw_imgui(dt_s, time_ns);
            m_rendergraph.prepare_frame();
            m_rendergraph.execute(command_buffer);
            m_imgui_renderer.next_frame();
            command_buffer.end();
            command_buffer.end_swapchain(erhe::graphics::Frame_end_info{.requested_display_time = 0});
            erhe::graphics::Command_buffer* const command_buffers[] = { &command_buffer };
            m_graphics_device.submit_command_buffers(std::span<erhe::graphics::Command_buffer* const>{command_buffers});
        }

        const bool end_frame_ok = m_graphics_device.end_frame();
        ERHE_VERIFY(end_frame_ok);
    }

    void draw_imgui(const float dt_s, const int64_t time_ns)
    {
        erhe::imgui::Window_imgui_host& imgui_host = get_imgui_host();
        m_imgui_windows.process_events(dt_s, time_ns);
        imgui_host.update_render_pass(m_window.get_width(), m_window.get_height());
        m_imgui_windows.begin_frame(m_graphics_device.get_frame_index());
        if (imgui_host.is_visible()) {
            const erhe::imgui::Scoped_imgui_context imgui_context{imgui_host};
            m_main_window.draw();
        }
        m_imgui_windows.draw_imgui_windows();
        m_imgui_windows.end_frame();
    }

    Run_options                     m_options;
    Frame_activity                  m_frame_activity    {Frame_activity::active};
    int                             m_last_window_width {0};
    int                             m_last_window_height{0};
    bool                            m_request_resize    {false};
    bool                            m_is_in_tick        {false};
    bool                            m_close_requested   {false};
    Graphics_config                 m_graphics_config;
    erhe::window::Context_window    m_window;
    erhe::graphics::Device          m_graphics_device;
    erhe::graphics::Command_buffer& m_init_command_buffer; // with the uploads of the constructors
    erhe::rendergraph::Rendergraph  m_rendergraph;
    erhe::imgui::Imgui_settings     m_imgui_settings;
    ImGuiStyle                      m_unscaled_style;
    erhe::imgui::Imgui_renderer     m_imgui_renderer;
    erhe::imgui::Imgui_windows      m_imgui_windows;
    Audio_output                    m_audio_output;
    Collection_model                m_model;
    File_commands                   m_file_commands;
    Commands                        m_commands;
    Main_window                     m_main_window;
    std::unique_ptr<Input_script>   m_script; // only with --script
};

auto run_bfxr(const Run_options& given_options) -> int
{
    if (erhe::file::enter_program_directories("bfxr") != erhe::file::Enter_result::entered) {
        if (!is_automated(given_options)) {
            erhe::window::show_start_failure("Bfxr", erhe::file::get_enter_failure());
        }
        return EXIT_FAILURE;
    }
    using erhe::file::Command_line_path_use;
    const auto find_input = [](const std::string& path) -> std::string {
        return erhe::file::to_string(erhe::file::get_configuration_path(erhe::file::get_command_line_path(path, Command_line_path_use::input)));
    };
    Run_options options = given_options;
    options.screenshot_path = erhe::file::to_string(erhe::file::get_command_line_path(options.screenshot_path, Command_line_path_use::output));
    options.script_path     = find_input(options.script_path);
    for (std::string& path : options.open_paths) {
        path = find_input(path);
    }

    erhe::log::redirect_stderr_to_file("logs/stderr.txt");
    erhe::log::initialize_log_sinks();
    const std::optional<std::string> logging_config = erhe::file::read("logging config", erhe::file::get_configuration_path("config/bfxr/logging.json"));
    if (logging_config.has_value()) {
        erhe::log::load_log_configuration(logging_config.value());
    }
    erhe::file::initialize_logging();
    erhe::file::log_program_directories(erhe::version::get_version_line("bfxr"));
#if defined(ERHE_GRAPHICS_API_OPENGL)
    gl::initialize_logging();
#endif
    erhe::bfxr::initialize_logging();
    erhe::graph::initialize_logging();
    erhe::graphics::initialize_logging();
    erhe::imgui::initialize_logging();
    erhe::renderer::initialize_logging();
    erhe::rendergraph::initialize_logging();
    erhe::window::initialize_logging();
    initialize_logging();

    const std::unique_ptr<Bfxr> bfxr = std::make_unique<Bfxr>(options);
    return bfxr->run();
}

} // namespace bfxr
