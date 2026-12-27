#include "erhe_window/null_window.hpp"
#include "erhe_window/window_log.hpp"

namespace erhe::window {

Context_window::Context_window(const Window_configuration& configuration)
    : m_configuration{configuration}
{
    if (m_configuration.emulated_screen.has_value()) {
        m_configuration.size = m_configuration.emulated_screen->size_in_pixels;
    }
    log_window->info("Null window backend: created window '{}' ({}x{})", m_configuration.title, m_configuration.size.x, m_configuration.size.y);
}

Context_window::~Context_window() noexcept = default;

auto Context_window::get_window_configuration() const -> const Window_configuration&
{
    return m_configuration;
}

auto Context_window::get_width() const -> int
{
    return m_configuration.size.x;
}

auto Context_window::get_height() const -> int
{
    return m_configuration.size.y;
}

auto Context_window::get_cursor_relative_hold() const -> bool
{
    return false;
}

auto Context_window::get_input_events() -> std::vector<Input_event>&
{
    const int read_index = 1 - m_input_event_queue_write;
    return m_input_events[read_index];
}

auto Context_window::is_headless () const -> bool { return true;  }
auto Context_window::is_focused  () const -> bool { return true;  }
auto Context_window::is_minimized() const -> bool { return false; }
auto Context_window::is_occluded () const -> bool { return false; }
auto Context_window::is_hidden   () const -> bool { return false; }
void Context_window::bring_to_front() {}
auto Context_window::is_visible  () const -> bool { return true;  }
auto Context_window::is_fullscreen() const -> bool { return false; }
auto Context_window::is_session_locked() const -> bool { return false; }
auto Context_window::is_paused() const -> bool { return false; }
auto Context_window::has_native_window() const -> bool { return true; }
auto Context_window::consume_swapchain_dirty() -> bool { return false; }
void Context_window::inject_application_place(Application_place) {}
auto Context_window::get_display_refresh_rate() const -> float { return 0.0f; }
auto Context_window::get_display_refresh_period_seconds() const -> double { return 0.0; }
auto Context_window::get_display_name() const -> std::string { return {}; }
void Context_window::register_display_changed_callback(std::function<void()> callback) { static_cast<void>(callback); }
void Context_window::register_safe_area_changed_callback(std::function<void()> callback) { static_cast<void>(callback); }
auto Context_window::get_safe_area() const -> Window_area { return Window_area{.position = glm::ivec2{0, 0}, .size = glm::ivec2{get_width(), get_height()}}; }
auto Context_window::get_hdr_state() const -> Window_hdr_state { return Window_hdr_state{}; }
void Context_window::register_hdr_state_changed_callback(std::function<void()> callback) { static_cast<void>(callback); }
void Context_window::set_hdr_reference_white_nits(const float nits) { static_cast<void>(nits); }
auto Context_window::enumerate_displays() const -> std::vector<Display_info> { return {}; }

void Context_window::register_redraw_callback(std::function<void()> callback)
{
    m_redraw_callback = std::move(callback);
}

auto Context_window::open(const Window_configuration& configuration) -> bool
{
    m_configuration = configuration;
    return true;
}

#if defined(ERHE_GRAPHICS_API_OPENGL)
void Context_window::make_current() const
{
}

void Context_window::clear_current() const
{
}

auto Context_window::delay_before_swap(float seconds) const -> bool
{
    static_cast<void>(seconds);
    return false;
}

void Context_window::swap_buffers() const
{
}

void Context_window::set_swap_interval(int interval)
{
    static_cast<void>(interval);
}
#endif

void Context_window::poll_events(float wait_time)
{
    static_cast<void>(wait_time);

    // Swap event buffers
    const int write_index = m_input_event_queue_write;
    m_input_event_queue_write = 1 - write_index;
    m_input_events[m_input_event_queue_write].clear();

    if (m_input_event_synthesizer_callback) {
        m_input_event_synthesizer_callback(*this);
    }
}

void Context_window::get_cursor_position(float& xpos, float& ypos)
{
    xpos = 0.0f;
    ypos = 0.0f;
}

void Context_window::get_cursor_relative_hold_position(float& xpos, float& ypos)
{
    xpos = 0.0f;
    ypos = 0.0f;
}

void Context_window::set_title(const std::string& title)
{
    m_configuration.title = title;
}

void Context_window::set_visible(bool visible)
{
    static_cast<void>(visible);
}

void Context_window::set_cursor(Mouse_cursor cursor)
{
    static_cast<void>(cursor);
}

void Context_window::set_cursor_relative_hold(bool relative_hold_enabled)
{
    static_cast<void>(relative_hold_enabled);
}

void Context_window::set_text_input_area(int x, int y, int w, int h)
{
    static_cast<void>(x);
    static_cast<void>(y);
    static_cast<void>(w);
    static_cast<void>(h);
}

void Context_window::start_text_input()
{
}

void Context_window::stop_text_input()
{
}

void Context_window::handle_key_event(int64_t timestamp, int key, int scancode, bool pressed, int modifiers)
{
    static_cast<void>(timestamp);
    static_cast<void>(key);
    static_cast<void>(scancode);
    static_cast<void>(pressed);
    static_cast<void>(modifiers);
}

void Context_window::handle_text_event(int64_t timestamp, const char* utf8_text)
{
    static_cast<void>(timestamp);
    static_cast<void>(utf8_text);
}

void Context_window::handle_mouse_button_event(int64_t timestamp, int button, bool pressed)
{
    static_cast<void>(timestamp);
    static_cast<void>(button);
    static_cast<void>(pressed);
}

void Context_window::set_mouse_wheel_direction(Mouse_wheel_direction)
{
    // No device wheel.
}

void Context_window::handle_mouse_wheel_event(int64_t timestamp, float x, float y)
{
    static_cast<void>(timestamp);
    static_cast<void>(x);
    static_cast<void>(y);
}

void Context_window::handle_mouse_move(int64_t timestamp, float x, float y, float dx, float dy)
{
    static_cast<void>(timestamp);
    static_cast<void>(x);
    static_cast<void>(y);
    static_cast<void>(dx);
    static_cast<void>(dy);
}

void Context_window::handle_controller_axis_event(int64_t timestamp, int device, int axis, int value)
{
    static_cast<void>(timestamp);
    static_cast<void>(device);
    static_cast<void>(axis);
    static_cast<void>(value);
}

void Context_window::handle_controller_button_event(int64_t timestamp, int device, int button, bool pressed)
{
    static_cast<void>(timestamp);
    static_cast<void>(device);
    static_cast<void>(button);
    static_cast<void>(pressed);
}

void Context_window::turn_emulated_screen()
{
    m_configuration.size = glm::ivec2{m_configuration.size.y, m_configuration.size.x};
    handle_window_resize_event(0, m_configuration.size.x, m_configuration.size.y);
}

void Context_window::handle_window_resize_event(int64_t timestamp, int width, int height)
{
    static_cast<void>(timestamp);
    m_configuration.size.x = width;
    m_configuration.size.y = height;
}

void Context_window::handle_window_refresh_event(int64_t timestamp)
{
    static_cast<void>(timestamp);
}

void Context_window::handle_window_close_event(int64_t timestamp, const Close_source source)
{
    static_cast<void>(timestamp);
    static_cast<void>(source);
}

void Context_window::handle_window_focus_event(int64_t timestamp, bool focused)
{
    static_cast<void>(timestamp);
    static_cast<void>(focused);
}

void Context_window::handle_cursor_enter_event(int64_t timestamp, bool entered)
{
    static_cast<void>(timestamp);
    static_cast<void>(entered);
}

void Context_window::set_input_event_synthesizer_callback(std::function<void(Context_window& context_window)> callback)
{
    m_input_event_synthesizer_callback = std::move(callback);
}

void Context_window::set_device_input(const Device_input device_input)
{
    m_configuration.device_input = device_input;
}

auto Context_window::get_device_input() const -> Device_input
{
    return m_configuration.device_input;
}

void Context_window::inject_input_event(const Input_event& event)
{
    m_input_events[m_input_event_queue_write].push_back(event);
}

auto Context_window::get_modifier_mask() const -> Key_modifier_mask
{
    return 0;
}

auto Context_window::get_device_pointer() const -> void*
{
    return nullptr;
}

auto Context_window::get_window_handle() const -> void*
{
    return nullptr;
}

auto Context_window::get_scale_factor() const -> float
{
    return m_configuration.emulated_screen.has_value() ? m_configuration.emulated_screen->scale_factor : 1.0f;
}

#if defined(ERHE_OS_WINDOWS)
auto Context_window::get_hwnd() const -> HWND
{
    return nullptr;
}

auto Context_window::get_hglrc() const -> HGLRC
{
    return nullptr;
}
#endif

#if defined(ERHE_OS_LINUX)
auto Context_window::get_wl_display() const -> struct wl_display*
{
    return nullptr;
}
#endif

#if defined(ERHE_GRAPHICS_API_VULKAN)
auto Context_window::get_required_vulkan_instance_extensions() -> const std::vector<std::string>&
{
    return m_required_instance_extensions;
}

auto Context_window::create_vulkan_surface(void* vulkan_instance) -> void*
{
    static_cast<void>(vulkan_instance);
    return nullptr;
}

auto Context_window::has_vulkan_surface() const -> bool
{
    // The null (headless) window has no native surface, so the Vulkan
    // backend runs surfaceless with an emulated swapchain.
    return false;
}
#endif

} // namespace erhe::window
