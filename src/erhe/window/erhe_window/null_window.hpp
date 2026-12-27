#pragma once

#include "erhe_window/window_event_handler.hpp"
#include "erhe_window/display_info.hpp"
#include "erhe_window/window_configuration.hpp"

#include <functional>
#include <string>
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

using Mouse_cursor = signed int;
constexpr Mouse_cursor Mouse_cursor_None       = -1;
constexpr Mouse_cursor Mouse_cursor_Arrow      =  0;
constexpr Mouse_cursor Mouse_cursor_TextInput  =  1;
constexpr Mouse_cursor Mouse_cursor_ResizeAll  =  2;
constexpr Mouse_cursor Mouse_cursor_ResizeNS   =  3;
constexpr Mouse_cursor Mouse_cursor_ResizeEW   =  4;
constexpr Mouse_cursor Mouse_cursor_ResizeNESW =  5;
constexpr Mouse_cursor Mouse_cursor_ResizeNWSE =  6;
constexpr Mouse_cursor Mouse_cursor_Hand       =  7;
constexpr Mouse_cursor Mouse_cursor_Wait       =  8;
constexpr Mouse_cursor Mouse_cursor_Progress   =  9;
constexpr Mouse_cursor Mouse_cursor_NotAllowed = 10;
constexpr Mouse_cursor Mouse_cursor_Crosshair  = 11;
constexpr Mouse_cursor Mouse_cursor_COUNT      = 12;

class Context_window
{
public:
    explicit Context_window(const Window_configuration& configuration);
    virtual ~Context_window() noexcept;

    [[nodiscard]] auto get_window_configuration() const -> const Window_configuration&;
    [[nodiscard]] auto get_width               () const -> int;
    [[nodiscard]] auto get_height              () const -> int;
    [[nodiscard]] auto get_cursor_relative_hold() const -> bool;
    [[nodiscard]] auto get_input_events        () -> std::vector<Input_event>&;

    void turn_emulated_screen(); // by 90 degrees, for tests
    [[nodiscard]] auto is_headless () const -> bool;

    // Window activity queries (see sdl_window.hpp). Headless: always active.
    [[nodiscard]] auto is_focused  () const -> bool;
    [[nodiscard]] auto is_minimized() const -> bool;
    [[nodiscard]] auto is_occluded () const -> bool;
    [[nodiscard]] auto is_hidden   () const -> bool;
    [[nodiscard]] auto is_visible  () const -> bool;
    [[nodiscard]] auto is_fullscreen() const -> bool;
    [[nodiscard]] auto is_session_locked() const -> bool;
    [[nodiscard]] auto is_paused              () const -> bool;
    [[nodiscard]] auto has_native_window      () const -> bool;
    [[nodiscard]] auto consume_swapchain_dirty() -> bool;
    void inject_application_place(Application_place place); // for a test, as Android tells it; SDL window only
    [[nodiscard]] auto get_display_refresh_rate() const -> float;
    [[nodiscard]] auto get_display_refresh_period_seconds() const -> double;
    [[nodiscard]] auto get_display_name() const -> std::string;
    void register_display_changed_callback(std::function<void()> callback);
    [[nodiscard]] auto get_safe_area() const -> Window_area; // the whole window
    void register_safe_area_changed_callback(std::function<void()> callback);
    [[nodiscard]] auto get_hdr_state() const -> Window_hdr_state;
    void register_hdr_state_changed_callback(std::function<void()> callback);
    // Main thread. The white SDR content renders at while HDR is enabled, in nits; 0 follows the OS.
    // Calls the HDR state changed callback.
    void set_hdr_reference_white_nits(float nits);
    // Every display the window system reports, with its current mode and
    // which one hosts the window; empty when unknown.
    [[nodiscard]] auto enumerate_displays() const -> std::vector<Display_info>;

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
    void handle_controller_axis_event     (int64_t timestamp, int device, int axis, int value);
    void handle_controller_button_event   (int64_t timestamp, int device, int button, bool pressed);
    void handle_window_resize_event       (int64_t timestamp, int width, int height);
    void handle_window_refresh_event      (int64_t timestamp);
    void handle_window_close_event        (int64_t timestamp, Close_source source);
    void handle_window_focus_event        (int64_t timestamp, bool focused);
    void handle_cursor_enter_event        (int64_t timestamp, bool entered);

    void set_input_event_synthesizer_callback(std::function<void(Context_window& context_window)> callback);
    void inject_input_event                  (const Input_event& event);
    void set_mouse_wheel_direction           (Mouse_wheel_direction direction);
    void set_device_input                    (Device_input device_input);
    [[nodiscard]] auto get_device_input() const -> Device_input;

    [[nodiscard]] auto get_modifier_mask () const -> Key_modifier_mask;
    [[nodiscard]] auto get_device_pointer() const -> void*;
    [[nodiscard]] auto get_window_handle () const -> void*;
    [[nodiscard]] auto get_scale_factor  () const -> float;

#if defined(ERHE_OS_WINDOWS)
    [[nodiscard]] auto get_hwnd () const -> HWND;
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

private:
    Window_configuration     m_configuration;
    int                      m_input_event_queue_write{0};
    std::vector<Input_event> m_input_events[2];
    std::function<void(Context_window& context_window)> m_input_event_synthesizer_callback;
    std::function<void()>    m_redraw_callback;

#if defined(ERHE_GRAPHICS_API_VULKAN)
    std::vector<std::string> m_required_instance_extensions;
#endif
};

} // namespace erhe::window
