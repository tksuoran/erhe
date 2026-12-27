#pragma once

#include "erhe_window/window_event_handler.hpp"
#include "erhe_window/display_info.hpp"
#include "erhe_window/window_configuration.hpp"

#include <glm/glm.hpp>

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#if defined(ERHE_OS_WINDOWS)
#   ifndef _CRT_SECURE_NO_WARNINGS
#       define _CRT_SECURE_NO_WARNINGS
#   endif
#   ifndef WIN32_LEAN_AND_MEAN
#       define WIN32_LEAN_AND_MEAN
#   endif
#   define VC_EXTRALEAN
#   ifndef STRICT
#       define STRICT
#   endif
#   ifndef NOMINMAX
#       define NOMINMAX
#   endif
#   include <windows.h>
#endif

#if defined(ERHE_OS_LINUX)
struct wl_display;
#endif

namespace erhe::window {

// Values -1 .. 10 mirror ImGuiMouseCursor_ (imgui.h) so ImGui::GetMouseCursor()
// can be cast directly (see Window_imgui_host); Crosshair is an erhe extension.
using Mouse_cursor = signed int;
constexpr Mouse_cursor Mouse_cursor_None       = -1;
constexpr Mouse_cursor Mouse_cursor_Arrow      =  0;
constexpr Mouse_cursor Mouse_cursor_TextInput  =  1;   // When hovering over InputText, etc.
constexpr Mouse_cursor Mouse_cursor_ResizeAll  =  2;   // (Unused by Dear ImGui functions)
constexpr Mouse_cursor Mouse_cursor_ResizeNS   =  3;   // When hovering over an horizontal border
constexpr Mouse_cursor Mouse_cursor_ResizeEW   =  4;   // When hovering over a vertical border or a column
constexpr Mouse_cursor Mouse_cursor_ResizeNESW =  5;   // When hovering over the bottom-left corner of a window
constexpr Mouse_cursor Mouse_cursor_ResizeNWSE =  6;   // When hovering over the bottom-right corner of a window
constexpr Mouse_cursor Mouse_cursor_Hand       =  7;   // (Unused by Dear ImGui functions. Use for e.g. hyperlinks)
constexpr Mouse_cursor Mouse_cursor_Wait       =  8;   // When waiting for something to process/load.
constexpr Mouse_cursor Mouse_cursor_Progress   =  9;   // When waiting for something to process/load, but application is still interactive.
constexpr Mouse_cursor Mouse_cursor_NotAllowed = 10;   // When hovering something with disallowed interaction. Usually a crossed circle.
constexpr Mouse_cursor Mouse_cursor_Crosshair  = 11;   // Crosshair cursor
constexpr Mouse_cursor Mouse_cursor_COUNT      = 12;

typedef void (*SDL_FunctionPointer)(void);

// SDL gives a finger as a fraction of the window; the result is in the pixels of the mouse events.
[[nodiscard]] auto get_finger_pixel_position(glm::vec2 window_fraction, glm::ivec2 window_size, float pixel_density) -> glm::vec2;

class Context_window
{
public:
    explicit Context_window(const Window_configuration& configuration);

#if defined(ERHE_GRAPHICS_API_OPENGL)
    explicit Context_window(Context_window* share);
#endif
    virtual ~Context_window() noexcept;

    [[nodiscard]] auto get_window_configuration() const -> const Window_configuration&;
    [[nodiscard]] auto get_width               () const -> int;
    [[nodiscard]] auto get_height              () const -> int;
    [[nodiscard]] auto get_cursor_relative_hold() const -> bool;
    [[nodiscard]] auto get_sdl_window          () const -> void* { return m_sdl_window; }
    [[nodiscard]] auto get_input_events        () -> std::vector<Input_event>&;

    void register_redraw_callback(std::function<void()> callback);

    auto open                             (const Window_configuration& configuration) -> bool;

#if defined(ERHE_GRAPHICS_API_OPENGL)
    void make_current                     () const;
    void clear_current                    () const;
    auto delay_before_swap                (float seconds) const -> bool;
    void swap_buffers                     () const;
    void set_swap_interval                (int interval);
#endif
    void poll_events                      (float wait_time = 0.0f);
    void get_cursor_position              (float& xpos, float& ypos);
    void get_cursor_relative_hold_position(float& xpos, float& ypos);
    void set_title                        (const std::string& title);
    void bring_to_front                   (); // restores a minimized window
    void set_visible                      (bool visible);
    void set_cursor                       (Mouse_cursor cursor);
    void set_cursor_relative_hold         (bool relative_hold_enabled);
    void set_text_input_area              (int x, int y, int w, int h);
    void start_text_input                 ();
    void stop_text_input                  ();
    void handle_key_event                 (int64_t timestamp, int key, int scancode, bool pressed, int modifiers);
    void handle_text_event                (int64_t timestamp, const char* utf8_text);
    void handle_mouse_button_event        (int64_t timestamp, int button, bool pressed);
    void handle_mouse_wheel_event         (int64_t timestamp, float x, float y);
    void handle_mouse_move                (int64_t timestamp, float x, float y, float dx, float dy);
    void handle_finger_event              (int64_t timestamp, Finger_id id, Finger_phase phase, float x, float y);
    void handle_controller_axis_event     (int64_t timestamp, int device, int axis, int value);
    void handle_controller_button_event   (int64_t timestamp, int device, int button, bool pressed);
    void handle_window_resize_event       (int64_t timestamp, int width, int height);
    void handle_window_scale_event        (int64_t timestamp);
    void handle_window_refresh_event      (int64_t timestamp);
    void handle_window_close_event        (int64_t timestamp, Close_source source);
    void handle_window_focus_event        (int64_t timestamp, bool focused);
    void handle_cursor_enter_event        (int64_t timestamp, bool entered);
    void handle_file_drop_event           (int64_t timestamp, std::vector<std::filesystem::path>&& paths);

    void set_input_event_synthesizer_callback(std::function<void(Context_window& context_window)> callback);
    void inject_input_event                  (const Input_event& event);
    void set_mouse_wheel_direction           (Mouse_wheel_direction direction);
    void set_device_input                    (Device_input device_input);
    [[nodiscard]] auto get_device_input() const -> Device_input;

    [[nodiscard]] auto get_modifier_mask () const -> Key_modifier_mask;
    [[nodiscard]] auto get_device_pointer() const -> void*; // This would be an ID3D11Device, HGLRC/GLXContext, ID3D12Device, etc
    [[nodiscard]] auto get_window_handle () const -> void*; // This would be an HWND, GLXDrawable, etc
    [[nodiscard]] auto get_scale_factor  () const -> float;

#if defined(ERHE_OS_WINDOWS)
    [[nodiscard]] auto get_hwnd() const -> HWND;
    [[nodiscard]] auto get_hglrc() const -> HGLRC;
#endif
#if defined(ERHE_OS_LINUX)
    [[nodiscard]] auto get_wl_display() const -> struct wl_display*;
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
    [[nodiscard]] auto get_required_vulkan_instance_extensions() -> const std::vector<std::string>&;
    [[nodiscard]] auto create_vulkan_surface(void* vulkan_instance) -> void*;
    [[nodiscard]] auto has_vulkan_surface() const -> bool;
#endif

    [[nodiscard]] auto sdl_event_filter(void* event) -> bool;

    // Of an application in the background, set inside poll_events() (doc/erhe/window.md "Background"):
    // nothing is drawn while it is paused, and a dirty swapchain needs a new surface first.
    [[nodiscard]] auto is_paused              () const -> bool;
    [[nodiscard]] auto has_native_window      () const -> bool; // without one create_vulkan_surface() waits
    [[nodiscard]] auto consume_swapchain_dirty() -> bool;
    void inject_application_place(Application_place place); // for a test, as Android tells it; SDL window only

    // Window_mode::headless: no SDL window exists (get_sdl_window() is null) and SDL video is not initialized.
    void turn_emulated_screen(); // by 90 degrees, for tests of a headless window with one
    [[nodiscard]] auto is_headless() const -> bool;

    // Window activity state, queried from SDL_GetWindowFlags() each call so it
    // is always authoritative and self-healing (no event bookkeeping). Used by
    // the main loop to render at a reduced frequency when the window is idle.
    // Headless: always active.
    [[nodiscard]] auto is_focused   () const -> bool; // has keyboard input focus
    [[nodiscard]] auto is_minimized () const -> bool;
    [[nodiscard]] auto is_occluded  () const -> bool; // fully covered by other windows
    [[nodiscard]] auto is_hidden    () const -> bool;
    [[nodiscard]] auto is_visible   () const -> bool; // !minimized && !occluded && !hidden
    [[nodiscard]] auto is_fullscreen() const -> bool;
    // OS session (desktop) locked - presents cannot reach the display while
    // locked, so the main loop pauses presentation deliberately instead of
    // reacting to present errors. Windows: throttled WTSQuerySessionInformation
    // poll (authoritative and self-healing like the SDL_GetWindowFlags queries
    // above, and covers launching while already locked, which
    // WM_WTSSESSION_CHANGE bookkeeping would miss). Other platforms: false.
    [[nodiscard]] auto is_session_locked() const -> bool;
    // Current display mode refresh rate in Hz for the display the window is
    // on; 0.0 when unknown. Frame pacing's window-side refresh source
    // (erhe::graphics::Display_refresh_resolver).
    [[nodiscard]] auto get_display_refresh_rate() const -> float;
    // The same as an exact period in seconds (from the mode's refresh rate
    // numerator / denominator when the platform reports them, e.g.
    // 1001/120000 s for 119.88 Hz); 0.0 when unknown.
    [[nodiscard]] auto get_display_refresh_period_seconds() const -> double;
    // Name of the display the window is on (platform string); empty when
    // unknown.
    [[nodiscard]] auto get_display_name() const -> std::string;
    // Called from poll_events() when the window moved to another display,
    // the display it is on changed mode, or the window entered or left
    // fullscreen: the refresh rate above, or how the display presents, may
    // have changed.
    void register_display_changed_callback(std::function<void()> callback);
    // The part that no camera cutout, rounded corner or gesture area of the system covers; the whole window on most desktops
    [[nodiscard]] auto get_safe_area() const -> Window_area;
    // Called from poll_events() after get_safe_area() changed, also with the size of the window.
    void register_safe_area_changed_callback(std::function<void()> callback);
    // Thread-safe; updated by poll_events() on SDL_EVENT_WINDOW_HDR_STATE_CHANGED.
    [[nodiscard]] auto get_hdr_state() const -> Window_hdr_state;
    // Called from poll_events() after get_hdr_state() changed.
    void register_hdr_state_changed_callback(std::function<void()> callback);
    // Main thread. The white SDR content renders at while HDR is enabled, in nits; 0 follows the OS.
    // Calls the HDR state changed callback.
    void set_hdr_reference_white_nits(float nits);
    // Every display the window system reports, with its current mode and
    // which one hosts the window; empty when unknown.
    [[nodiscard]] auto enumerate_displays() const -> std::vector<Display_info>;
    // Logs enumerate_displays() under erhe.window; called when the window opens.
    void log_displays() const;

private:
#if defined(ERHE_GRAPHICS_API_OPENGL)
    void get_extensions();
#endif

    // Dispatch a single SDL_Event (passed as void* to keep SDL out of this
    // public header). Shared by the timed-wait and poll paths in poll_events().
    void handle_sdl_event(void* sdl_event);
    // Runs the event synthesizer and hands the events collected since the last poll to get_input_events().
    void swap_input_events();
    void cancel_fingers(int64_t timestamp);
    void add_event_watch(); // sdl_event_filter()

    // Touch_input::mouse_as_finger
    [[nodiscard]] auto handle_mouse_as_finger(void* sdl_event) -> bool; // whether the event goes no further
    [[nodiscard]] auto take_text_key         (int key, bool pressed) -> bool;
    [[nodiscard]] auto is_finger_down        (Finger_id id) const -> bool;
    void turn_wheel_pinch                    (int64_t timestamp, glm::vec2 center, float steps);
    void send_wheel_fingers                  (int64_t timestamp, Finger_phase phase);
    void lift_wheel_fingers                  (int64_t timestamp);

    void update_hdr_state();
    void apply_hdr_reference_white();

    // The two fingers that the wheel has put down
    class Wheel_pinch
    {
    public:
        glm::vec2 center;
        float     half_distance;
        int64_t   timestamp; // of the last turn
    };

    struct Joystick_info
    {
        std::vector<float>     axis_values;
        std::vector<bool>      button_values;
    };

    void*                      m_sdl_window                    {nullptr};
    void*                      m_sdl_gl_context                {nullptr};
    Mouse_cursor               m_current_mouse_cursor          {Mouse_cursor_Arrow};
    void*                      m_mouse_cursors[Mouse_cursor_COUNT]{}; // SDL_Cursor*, created for the primary window
    bool                       m_is_mouse_relative_hold_enabled{false};
    bool                       m_is_window_visible             {false};
    bool                       m_mouse_inside_window           {false};
    bool                       m_use_raw_mouse                 {false};
    Mouse_wheel_direction      m_mouse_wheel_direction         {Mouse_wheel_direction::normal};
    Window_configuration       m_configuration;
    float                      m_pixel_density             {1.0f};
    float                      m_last_mouse_x             {0.0f};
    float                      m_last_mouse_y             {0.0f};
    float                      m_mouse_relative_hold_xpos{0.0f};
    float                      m_mouse_relative_hold_ypos{0.0f};
    float                      m_mouse_virtual_xpos      {0.0f};
    float                      m_mouse_virtual_ypos      {0.0f};
    unsigned int               m_key_modifiers{0};
    std::atomic<bool>          m_joystick_scan_done{false};
    std::vector<Joystick_info> m_joystick_info;
    int                        m_input_event_queue_write{0};
    std::vector<Input_event>   m_input_events[2];
    std::vector<Finger_event>  m_fingers; // the last event of each finger that is down
    std::optional<Wheel_pinch> m_wheel_pinch;
    std::vector<int>           m_text_keys; // SDL keys that went down while text was entered
    bool                       m_is_text_input_active{false};
    std::vector<std::filesystem::path> m_drop_paths; // of the drop that is not complete yet
    std::thread                m_joystick_scan_task;
    std::function<void(Context_window& context_window)> m_input_event_synthesizer_callback;
    std::function<void()>      m_redraw_callback;
    std::function<void()>      m_display_changed_callback;
    std::function<void()>      m_hdr_state_changed_callback;
    std::function<void()>      m_safe_area_changed_callback;
    mutable std::mutex         m_hdr_state_mutex;
    Window_hdr_state           m_hdr_state;
    Window_hdr_state           m_os_hdr_state;
    float                      m_hdr_reference_white_nits{0.0f};

    // Set by sdl_event_filter; SDL calls it in the thread that pumps the events, the main one. Atomic
    // primitives only, not lock-free structures, so this stays within the project's mutex-only rule.
    std::atomic<bool>          m_paused           {false};
    std::atomic<bool>          m_swapchain_dirty  {false};

#if defined(ERHE_GRAPHICS_API_OPENGL)
    SDL_FunctionPointer m_NV_delay_before_swap{nullptr};
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
    std::vector<std::string> m_required_instance_extensions;
#endif

    static int s_window_count;
};

} // namespace erhe::window
