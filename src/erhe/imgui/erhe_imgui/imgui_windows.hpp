#pragma once

#include "erhe_window/window_event_handler.hpp"
#include "erhe_profile/profile.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graphics {
    class Device;
    class Swapchain;
}
namespace erhe::rendergraph {
    class Rendergraph;
}
namespace erhe::window {
    class Context_window;
    class Input_event;
}

struct Windows_visibility_config;

namespace erhe::imgui {

class Imgui_window;
class Imgui_host;
class Imgui_renderer;
class Window_imgui_host;

// Where the open state of the windows comes from at startup (doc/erhe/imgui.md).
enum class Window_state_source : unsigned int {
    persistent = 0, // <config_path>windows.json, written by save_window_state()
    defaults   = 1, // <config_path>default_windows.json, never written
    none       = 2  // every window is hidden; neither windows.json nor the dock layout is read or written
};

class Imgui_windows : public erhe::window::Input_event_handler
{
public:
    Imgui_windows(
        Imgui_renderer&                 imgui_renderer,
        erhe::graphics::Device&         graphics_device,
        erhe::rendergraph::Rendergraph& rendergraph,
        erhe::window::Context_window*   context_window,
        std::string_view                config_path, // prefix for windows.json and imgui_ini
        Window_state_source             window_state_source = Window_state_source::persistent
    );

    ~Imgui_windows();

    // Public API
    void lock_mutex             ();
    void unlock_mutex           ();
    // Defers an operation out of the ImGui iteration (a window or menu
    // that creates windows, rendergraph nodes or GPU work calls this). The
    // application runs flush_queue() where the deferred work is safe (the
    // editor: the start of its prepare phase, so the operations of frame N
    // run in frame N+1 before anything renders).
    void queue                  (std::function<void()>&& operation);
    // Whether the windows are being drawn: what changes the state they draw has to wait.
    [[nodiscard]] auto is_iterating() const -> bool;
    void flush_queue            ();
    void register_imgui_window  (Imgui_window* window);
    void unregister_imgui_window(Imgui_window* window);

    void begin_frame            (uint64_t frame_index);
    void process_events         (float dt_s, int64_t time_ns);
    void end_frame              ();
    void draw_imgui_windows     ();
    // Draws every window's contents disabled (ImGui::BeginDisabled) while set.
    void set_window_contents_disabled(bool disabled);

    void window_menu_entries    (Imgui_host& imgui_host, bool developer);
    auto get_windows            () -> std::vector<Imgui_window*>&;
    void save_window_state      ();

    // Save / load the window-host ImGui layout (.ini) to / from an explicit path,
    // used to persist a per-scene window layout next to the scene file. No-op when
    // there is no window imgui host (e.g. OpenXR).
    void save_imgui_ini         (const std::string& path);
    void load_imgui_ini         (const std::string& path);

    // The host newly registered windows are attached to. Defaults to the
    // window imgui host (null in OpenXR mode, where there is no desktop
    // window host). Setting a new default host also re-homes every window
    // currently attached to the old default host, so windows restored as
    // open before the host existed become visible in it.
    void set_default_host(Imgui_host* imgui_host);

    [[nodiscard]] auto get_window_imgui_host     () -> std::shared_ptr<Window_imgui_host>;
    [[nodiscard]] auto want_capture_keyboard     () const -> bool;
    [[nodiscard]] auto want_capture_mouse        () const -> bool;
    [[nodiscard]] auto get_persistent_window_open(std::string_view ini_label) const -> bool;
    // Whether the persisted window-state config has an entry for the label.
    [[nodiscard]] auto has_persistent_window_state(std::string_view ini_label) const -> bool;

    // Ini labels recorded as open in the persisted window-state config, i.e.
    // the windows that were open when the previous run last saved its state.
    // Used to restore dynamically created windows (e.g. viewport windows) at
    // startup, before their window objects exist.
    [[nodiscard]] auto get_persistent_open_window_labels() const -> std::vector<std::string>;

    // Implements Input_event_han
    // Forwards events to each window
    auto on_key_event         (const erhe::window::Input_event& input_event) -> bool override;
    auto on_char_event        (const erhe::window::Input_event& input_event) -> bool override;
    auto on_window_focus_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_cursor_enter_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_move_event  (const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_button_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_wheel_event (const erhe::window::Input_event& input_event) -> bool override;

    void debug_imgui();

private:
    auto get_windows_config() const -> const Windows_visibility_config&;
    [[nodiscard]] auto get_windows_config_path() const -> std::string;

    Imgui_renderer&                    m_imgui_renderer;
    erhe::window::Context_window*      m_context_window{nullptr};
    std::recursive_mutex               m_mutex;
    bool                               m_iterating{false};
    bool                               m_window_contents_disabled{false};
    std::vector<Imgui_window*>         m_imgui_windows;
    ERHE_PROFILE_MUTEX(std::mutex,     m_queued_operations_mutex);
    std::vector<std::function<void()>> m_queued_operations;
    erhe::rendergraph::Rendergraph&    m_rendergraph;
    std::string                        m_config_path;
    Window_state_source                m_window_state_source{Window_state_source::persistent};
    std::string                        m_imgui_ini_path;

    mutable std::unique_ptr<Windows_visibility_config> m_windows_config;
    std::shared_ptr<Window_imgui_host>                 m_window_imgui_host;
    Imgui_host*                                        m_default_host{nullptr};
};

} // namespace erhe::imgui
