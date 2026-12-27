#include "erhe_window/sdl_window.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_gl/dynamic_load.hpp"
# include "erhe_gl/wrapper_functions.hpp"
#endif
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_window/renderdoc_capture.hpp"
#include "erhe_window/start_failure.hpp"
#include "erhe_window/window_log.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_time/sleep.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/printf.h>
#include <algorithm>
#include <SDL3/SDL.h>
#include <SDL3/SDL_joystick.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#if defined(ERHE_OS_LINUX)
# include <wayland-client.h>
#endif
#if defined(ERHE_OS_LINUX) && defined(ERHE_GRAPHICS_API_VULKAN)
# include "erhe_window/sdl_window_x11.hpp"
#endif
#if defined(ERHE_OS_WINDOWS)
# include <wtsapi32.h> // WTSQuerySessionInformationW (is_session_locked)
#endif
#if defined(__APPLE__)
# include "erhe_window/sdl_window_apple.hpp"
#endif

#if defined(ERHE_GRAPHICS_API_OPENGL)
# if defined(ERHE_OS_WINDOWS)
#   include <GL/wglext.h>
# endif
#endif

#if defined(ERHE_GRAPHICS_API_VULKAN)
# include <SDL3/SDL_vulkan.h>
# include "volk.h"
#endif

#include <cmath>
#include <cstdlib>
#include <ctime>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace gl {

using glproc = void (*)();

auto get_proc_address(const char* procname) -> glproc
{
    auto proc = SDL_GL_GetProcAddress(procname);
    return proc;
}

} // namespace gl

namespace erhe::window {

namespace {

auto sdl_key_to_erhe(const SDL_Keycode sdl_key) -> Keycode
{
    switch (sdl_key) {
        case SDLK_SPACE              : return Key_space;
        case SDLK_APOSTROPHE         : return Key_apostrophe;
        case SDLK_COMMA              : return Key_comma;
        case SDLK_MINUS              : return Key_minus;
        case SDLK_PERIOD             : return Key_period;
        case SDLK_SLASH              : return Key_slash;
        case SDLK_0                  : return Key_0;
        case SDLK_1                  : return Key_1;
        case SDLK_2                  : return Key_2;
        case SDLK_3                  : return Key_3;
        case SDLK_4                  : return Key_4;
        case SDLK_5                  : return Key_5;
        case SDLK_6                  : return Key_6;
        case SDLK_7                  : return Key_7;
        case SDLK_8                  : return Key_8;
        case SDLK_9                  : return Key_9;
        case SDLK_SEMICOLON          : return Key_semicolon;
        case SDLK_EQUALS             : return Key_equal;
        case SDLK_A                  : return Key_a;
        case SDLK_B                  : return Key_b;
        case SDLK_C                  : return Key_c;
        case SDLK_D                  : return Key_d;
        case SDLK_E                  : return Key_e;
        case SDLK_F                  : return Key_f;
        case SDLK_G                  : return Key_g;
        case SDLK_H                  : return Key_h;
        case SDLK_I                  : return Key_i;
        case SDLK_J                  : return Key_j;
        case SDLK_K                  : return Key_k;
        case SDLK_L                  : return Key_l;
        case SDLK_M                  : return Key_m;
        case SDLK_N                  : return Key_n;
        case SDLK_O                  : return Key_o;
        case SDLK_P                  : return Key_p;
        case SDLK_Q                  : return Key_q;
        case SDLK_R                  : return Key_r;
        case SDLK_S                  : return Key_s;
        case SDLK_T                  : return Key_t;
        case SDLK_U                  : return Key_u;
        case SDLK_V                  : return Key_v;
        case SDLK_W                  : return Key_w;
        case SDLK_X                  : return Key_x;
        case SDLK_Y                  : return Key_y;
        case SDLK_Z                  : return Key_z;
        case SDLK_LEFTBRACKET        : return Key_left_bracket;
        case SDLK_BACKSLASH          : return Key_backslash;
        case SDLK_RIGHTBRACKET       : return Key_right_bracket;
        case SDLK_GRAVE              : return Key_grave_accent;
        case SDLK_ESCAPE             : return Key_escape;
        case SDLK_RETURN             : return Key_enter;
        case SDLK_TAB                : return Key_tab;
        case SDLK_BACKSPACE          : return Key_backspace;
        case SDLK_INSERT             : return Key_insert;
        case SDLK_DELETE             : return Key_delete;
        case SDLK_RIGHT              : return Key_right;
        case SDLK_LEFT               : return Key_left;
        case SDLK_DOWN               : return Key_down;
        case SDLK_UP                 : return Key_up;
        case SDLK_PAGEUP             : return Key_page_up;
        case SDLK_PAGEDOWN           : return Key_page_down;
        case SDLK_HOME               : return Key_home;
        case SDLK_END                : return Key_end;
        case SDLK_CAPSLOCK           : return Key_caps_lock;
        case SDLK_SCROLLLOCK         : return Key_scroll_lock;
        case SDLK_NUMLOCKCLEAR       : return Key_num_lock;
        case SDLK_PRINTSCREEN        : return Key_print_screen;
        case SDLK_PAUSE              : return Key_pause;
        case SDLK_F1                 : return Key_f1;
        case SDLK_F2                 : return Key_f2;
        case SDLK_F3                 : return Key_f3;
        case SDLK_F4                 : return Key_f4;
        case SDLK_F5                 : return Key_f5;
        case SDLK_F6                 : return Key_f6;
        case SDLK_F7                 : return Key_f7;
        case SDLK_F8                 : return Key_f8;
        case SDLK_F9                 : return Key_f9;
        case SDLK_F10                : return Key_f10;
        case SDLK_F11                : return Key_f11;
        case SDLK_F12                : return Key_f12;
        case SDLK_F13                : return Key_f13;
        case SDLK_F14                : return Key_f14;
        case SDLK_F15                : return Key_f15;
        case SDLK_F16                : return Key_f16;
        case SDLK_F17                : return Key_f17;
        case SDLK_F18                : return Key_f18;
        case SDLK_F19                : return Key_f19;
        case SDLK_F20                : return Key_f20;
        case SDLK_F21                : return Key_f21;
        case SDLK_F22                : return Key_f22;
        case SDLK_F23                : return Key_f23;
        case SDLK_F24                : return Key_f24;
        case SDLK_KP_0               : return Key_kp_0;
        case SDLK_KP_1               : return Key_kp_1;
        case SDLK_KP_2               : return Key_kp_2;
        case SDLK_KP_3               : return Key_kp_3;
        case SDLK_KP_4               : return Key_kp_4;
        case SDLK_KP_5               : return Key_kp_5;
        case SDLK_KP_6               : return Key_kp_6;
        case SDLK_KP_7               : return Key_kp_7;
        case SDLK_KP_8               : return Key_kp_8;
        case SDLK_KP_9               : return Key_kp_9;
        case SDLK_KP_DECIMAL         : return Key_kp_decimal;
        case SDLK_KP_DIVIDE          : return Key_kp_divide;
        case SDLK_KP_MULTIPLY        : return Key_kp_multiply;
        case SDLK_KP_MINUS           : return Key_kp_subtract;
        case SDLK_KP_PLUS            : return Key_kp_add;
        case SDLK_KP_ENTER           : return Key_kp_enter;
        case SDLK_KP_EQUALS          : return Key_kp_equal;
        case SDLK_LSHIFT             : return Key_left_shift;
        case SDLK_LCTRL              : return Key_left_control;
        case SDLK_LALT               : return Key_left_alt;
        case SDLK_LGUI               : return Key_left_super;
        case SDLK_RSHIFT             : return Key_right_shift;
        case SDLK_RCTRL              : return Key_right_control;
        case SDLK_RALT               : return Key_right_alt;
        case SDLK_RGUI               : return Key_right_super;
        case SDLK_MENU               : return Key_menu;
        case SDLK_AC_BACK            : return Key_back;
        case SDLK_UNKNOWN            : return Key_unknown;
        default:                       return Key_unknown;
    }
}

auto sdl_modifiers_to_erhe(const unsigned int sdl_modifiers) -> Key_modifier_mask
{
    uint32_t mask = 0;
    // TODO GLFW_MOD_CAPS_LOCK
    // TODO GLFW_MOD_NUM_LOCK
    if (sdl_modifiers & SDL_KMOD_CTRL ) mask |= Key_modifier_bit_ctrl;
    if (sdl_modifiers & SDL_KMOD_SHIFT) mask |= Key_modifier_bit_shift;
    if (sdl_modifiers & SDL_KMOD_GUI  ) mask |= Key_modifier_bit_super;
    if (sdl_modifiers & SDL_KMOD_ALT  ) mask |= Key_modifier_bit_menu;
    return mask;
}

auto sdl_mouse_button_to_erhe(const int sdl_mouse_button) -> Mouse_button
{
    switch (sdl_mouse_button) {
        case SDL_BUTTON_LEFT:   return Mouse_button_left;
        case SDL_BUTTON_MIDDLE: return Mouse_button_middle;
        case SDL_BUTTON_RIGHT:  return Mouse_button_right;
        case SDL_BUTTON_X1:     return Mouse_button_x1;
        case SDL_BUTTON_X2:     return Mouse_button_x2;
        default: {
            // TODO
            return Mouse_button_left;
        }
    }
}

auto sdl_pixel_format_to_erhe(const SDL_PixelFormat sdl_pixel_format)
{
    switch (sdl_pixel_format) {

        case SDL_PIXELFORMAT_UNKNOWN:
            return erhe::dataformat::Format::format_undefined;

        case SDL_PIXELFORMAT_INDEX8:
            return erhe::dataformat::Format::format_8_scalar_uint;

        case SDL_PIXELFORMAT_RGB24:
        case SDL_PIXELFORMAT_BGR24:
            return erhe::dataformat::Format::format_8_vec3_unorm; // TODO or format_8_vec3_srgb ?

        case SDL_PIXELFORMAT_XRGB8888:
        case SDL_PIXELFORMAT_RGBX8888:
        case SDL_PIXELFORMAT_XBGR8888:
        case SDL_PIXELFORMAT_BGRX8888:
        case SDL_PIXELFORMAT_ARGB8888:
        case SDL_PIXELFORMAT_RGBA8888:
        case SDL_PIXELFORMAT_ABGR8888:
        case SDL_PIXELFORMAT_BGRA8888:
            return erhe::dataformat::Format::format_8_vec4_unorm; // TODO or format_8_vec3_srgb ?

        case SDL_PIXELFORMAT_XRGB2101010:
        case SDL_PIXELFORMAT_XBGR2101010:
        case SDL_PIXELFORMAT_ARGB2101010:
        case SDL_PIXELFORMAT_ABGR2101010:
            return erhe::dataformat::Format::format_packed1010102_vec4_unorm;

        case SDL_PIXELFORMAT_RGB48:
        case SDL_PIXELFORMAT_BGR48:
            return erhe::dataformat::Format::format_16_vec3_uint;

        case SDL_PIXELFORMAT_RGBA64:
        case SDL_PIXELFORMAT_ARGB64:
        case SDL_PIXELFORMAT_BGRA64:
        case SDL_PIXELFORMAT_ABGR64:
            return erhe::dataformat::Format::format_16_vec4_uint;

        case SDL_PIXELFORMAT_RGB48_FLOAT:
        case SDL_PIXELFORMAT_BGR48_FLOAT:
            return erhe::dataformat::Format::format_16_vec3_float;

        case SDL_PIXELFORMAT_RGBA64_FLOAT:
        case SDL_PIXELFORMAT_ARGB64_FLOAT:
        case SDL_PIXELFORMAT_BGRA64_FLOAT:
        case SDL_PIXELFORMAT_ABGR64_FLOAT:
            return erhe::dataformat::Format::format_16_vec4_float;

        case SDL_PIXELFORMAT_RGB96_FLOAT:
        case SDL_PIXELFORMAT_BGR96_FLOAT:
            return erhe::dataformat::Format::format_32_vec3_float;

        case SDL_PIXELFORMAT_RGBA128_FLOAT:
        case SDL_PIXELFORMAT_ARGB128_FLOAT:
        case SDL_PIXELFORMAT_BGRA128_FLOAT:
        case SDL_PIXELFORMAT_ABGR128_FLOAT:
            return erhe::dataformat::Format::format_32_vec4_float;
        default: {
            // TODO
            return erhe::dataformat::Format::format_undefined;
        }
    }
}

[[nodiscard]] auto sdl_key_to_modifier(int key) -> int
{
    if (key == SDLK_LCTRL || key == SDLK_RCTRL) {
        return SDL_KMOD_CTRL;
    }
    if (key == SDLK_LSHIFT || key == SDLK_RSHIFT) {
        return SDL_KMOD_SHIFT;
    }
    if (key == SDLK_LALT || key == SDLK_RALT) {
        return SDL_KMOD_ALT;
    }
    if (key == SDLK_LGUI || key == SDLK_RGUI) {
        return SDL_KMOD_GUI;
    }
    return 0;
}


} // namespace

int Context_window::s_window_count{0};

Context_window::Context_window(const Window_configuration& configuration)
{
    ERHE_PROFILE_FUNCTION();
    if (configuration.initialize_frame_capture) {
        initialize_frame_capture(configuration.renderdoc_library_path_override);
    }

    const bool ok = open(configuration);
    if (!ok) {
        const std::string sdl_error = SDL_GetError();
        show_start_failure(configuration, sdl_error.empty() ? std::string{"The window could not be opened."} : fmt::format("The window could not be opened: {}.", sdl_error), Start_failure_advice::graphics_driver);
    }
    ERHE_VERIFY(ok);
}

#if defined(ERHE_GRAPHICS_API_OPENGL)
Context_window::Context_window(Context_window* share)
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(share != nullptr);

    const bool ok = open(
        {
            .fullscreen = false,
            .share      = share,
            .size       = glm::ivec2{64, 64},
            .title      = "erhe share context"
        }
    );

    ERHE_VERIFY(ok);
}
#endif

auto Context_window_SDL_EventFilter(void* userdata, SDL_Event* event) -> bool
{
    return static_cast<Context_window*>(userdata)->sdl_event_filter(event);
}

auto Context_window::sdl_event_filter(void* event_) -> bool
{
    SDL_Event* event = static_cast<SDL_Event*>(event_);
    switch (event->type) {
        case SDL_EVENT_WINDOW_EXPOSED:
            if (m_redraw_callback) {
                m_redraw_callback();
            }
            break;
        // Android only. Here and not in handle_sdl_event(): SDL can block, or the
        // system stop the process, before the event comes out of the queue.
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
            m_paused.store(true, std::memory_order_release);
            break;
        case SDL_EVENT_WILL_ENTER_FOREGROUND:
        case SDL_EVENT_DID_ENTER_FOREGROUND:
            m_paused.store(false, std::memory_order_release);
            m_swapchain_dirty.store(true, std::memory_order_release);
            break;
        case SDL_EVENT_RENDER_DEVICE_RESET:
            m_swapchain_dirty.store(true, std::memory_order_release);
            break;
        default:
            break;
    }
    return true; // allow event to be added
}

auto Context_window::is_paused() const -> bool
{
    return m_paused.load(std::memory_order_acquire);
}

auto Context_window::consume_swapchain_dirty() -> bool
{
    return m_swapchain_dirty.exchange(false, std::memory_order_acq_rel);
}

void Context_window::inject_application_place(const Application_place place)
{
    const bool is_background = (place == Application_place::background);
    for (const SDL_EventType type : {
        is_background ? SDL_EVENT_WILL_ENTER_BACKGROUND : SDL_EVENT_WILL_ENTER_FOREGROUND,
        is_background ? SDL_EVENT_DID_ENTER_BACKGROUND  : SDL_EVENT_DID_ENTER_FOREGROUND
    }) {
        SDL_Event event{};
        event.type = type;
        if (!SDL_PushEvent(&event)) {
            log_window->warn("SDL_PushEvent() failed: {}", SDL_GetError());
        }
    }
}

auto Context_window::is_headless() const -> bool
{
    return m_configuration.mode == Window_mode::headless;
}

auto Context_window::is_focused() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return is_headless();
    }
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

auto Context_window::is_minimized() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return false;
    }
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
}

auto Context_window::is_occluded() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return false;
    }
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_OCCLUDED) != 0;
}

void Context_window::bring_to_front()
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return;
    }
    if (is_minimized()) {
        SDL_RestoreWindow(window);
    }
    SDL_RaiseWindow(window);
}

auto Context_window::is_hidden() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return false;
    }
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) != 0;
}

auto Context_window::is_visible() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return is_headless();
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    return (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)) == 0;
}

auto Context_window::is_fullscreen() const -> bool
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return false;
    }
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

auto Context_window::is_session_locked() const -> bool
{
    if (is_headless()) {
        return false;
    }
#if defined(ERHE_OS_WINDOWS)
    // Debug aid: simulate a locked session for the first N seconds of
    // runtime, so launch-while-locked behavior (frame lifecycle without any
    // swapchain engagement, deferred swapchain creation, hidden-tick GPU
    // recording) is reproducible without locking the desktop and waiting
    // for a manual unlock: ERHE_SIMULATE_SESSION_LOCK_SECONDS=30. Kept as a
    // permanent hook because this class of bug has bitten twice (invisible
    // meshes from a locked init, hidden-tick recording into a never-begun
    // command buffer) and real-lock testing cannot be automated.
    static const char* const simulate_env = std::getenv("ERHE_SIMULATE_SESSION_LOCK_SECONDS");
    if (simulate_env != nullptr) {
        return SDL_GetTicks() < static_cast<Uint64>(std::atof(simulate_env) * 1000.0);
    }
    // Poll the authoritative source (same philosophy as the
    // SDL_GetWindowFlags queries above) instead of registering for
    // WM_WTSSESSION_CHANGE, which needs a wndproc subclass and misses the
    // launch-while-locked case. The query is an LPC to the terminal
    // services subsystem, so throttle it; the state is per session, not
    // per window, hence the file-scope cache.
    static Uint64 s_last_query_ticks_ms{0};
    static bool   s_locked{false};
    static bool   s_queried_once{false};
    const Uint64 now_ms = SDL_GetTicks();
    if (!s_queried_once || ((now_ms - s_last_query_ticks_ms) >= 500)) {
        s_last_query_ticks_ms = now_ms;
        s_queried_once        = true;
        WTSINFOEXW* info  = nullptr;
        DWORD       bytes = 0;
        if (
            WTSQuerySessionInformationW(
                WTS_CURRENT_SERVER_HANDLE,
                WTS_CURRENT_SESSION,
                WTSSessionInfoEx,
                reinterpret_cast<LPWSTR*>(&info),
                &bytes
            )
        ) {
            if ((info != nullptr) && (info->Level == 1)) {
                const bool locked = (info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK);
                if (locked != s_locked) {
                    log_window->info("session {}", locked ? "locked" : "unlocked");
                }
                s_locked = locked;
            }
            if (info != nullptr) {
                WTSFreeMemory(info);
            }
        }
    }
    return s_locked;
#else
    return false;
#endif
}

auto Context_window::get_display_refresh_rate() const -> float
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return 0.0f;
    }
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (display == 0) {
        return 0.0f;
    }
    const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(display);
    if (mode == nullptr) {
        return 0.0f;
    }
    return mode->refresh_rate;
}

auto Context_window::get_display_refresh_period_seconds() const -> double
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return 0.0;
    }
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (display == 0) {
        return 0.0;
    }
    const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(display);
    if (mode == nullptr) {
        return 0.0;
    }
    if ((mode->refresh_rate_numerator > 0) && (mode->refresh_rate_denominator > 0)) {
        return static_cast<double>(mode->refresh_rate_denominator) / static_cast<double>(mode->refresh_rate_numerator);
    }
    if (mode->refresh_rate > 0.0f) {
        return 1.0 / static_cast<double>(mode->refresh_rate);
    }
    return 0.0;
}

auto Context_window::get_display_name() const -> std::string
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return {};
    }
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (display == 0) {
        return {};
    }
    const char* const name = SDL_GetDisplayName(display);
    return (name != nullptr) ? std::string{name} : std::string{};
}

void Context_window::register_display_changed_callback(std::function<void()> callback)
{
    m_display_changed_callback = std::move(callback);
}

auto Context_window::get_hdr_state() const -> Window_hdr_state
{
    const std::lock_guard<std::mutex> lock{m_hdr_state_mutex};
    return m_hdr_state;
}

void Context_window::register_safe_area_changed_callback(std::function<void()> callback)
{
    m_safe_area_changed_callback = std::move(callback);
}

auto Context_window::get_safe_area() const -> Window_area
{
    SDL_Window* const window = static_cast<SDL_Window*>(m_sdl_window);
    SDL_Rect          area{};
    if ((window == nullptr) || !SDL_GetWindowSafeArea(window, &area)) {
        return Window_area{.position = glm::ivec2{0, 0}, .size = glm::ivec2{get_width(), get_height()}};
    }
    const float pixel_density = SDL_GetWindowPixelDensity(window);
    return Window_area{
        .position = glm::ivec2{glm::round(pixel_density * glm::vec2{area.x, area.y})},
        .size     = glm::ivec2{glm::round(pixel_density * glm::vec2{area.w, area.h})}
    };
}

void Context_window::register_hdr_state_changed_callback(std::function<void()> callback)
{
    m_hdr_state_changed_callback = std::move(callback);
}

void Context_window::update_hdr_state()
{
    SDL_Window* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return;
    }
    const SDL_PropertiesID properties  = SDL_GetWindowProperties(window);
    const float            os_white    = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f);
    Window_hdr_state os_hdr_state{
        .hdr_enabled        = SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false),
        .sdr_white_level    = os_white,
        .hdr_headroom       = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f),
        .os_sdr_white_level = os_white
    };
#if defined(__APPLE__)
    // EDR values are relative to the system SDR white, which the display brightness sets: no value is a nit count.
    // The current headroom is 1.0 at full brightness also on an EDR display, so the potential one tells the capability.
    void* const ns_window = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    os_hdr_state.white_level_is_absolute = false;
    os_hdr_state.hdr_potential_headroom  = std::max(os_hdr_state.hdr_headroom, get_potential_edr_headroom(ns_window));
    os_hdr_state.hdr_enabled             = os_hdr_state.hdr_enabled || (os_hdr_state.hdr_potential_headroom > 1.0f);
#else
    os_hdr_state.hdr_potential_headroom = os_hdr_state.hdr_headroom;
#endif
    {
        const std::lock_guard<std::mutex> lock{m_hdr_state_mutex};
        m_os_hdr_state = os_hdr_state;
    }
    apply_hdr_reference_white();
}

void Context_window::apply_hdr_reference_white()
{
    Window_hdr_state hdr_state{};
    {
        const std::lock_guard<std::mutex> lock{m_hdr_state_mutex};
        hdr_state = m_os_hdr_state;
        if (hdr_state.white_level_is_absolute && hdr_state.hdr_enabled && (m_hdr_reference_white_nits > 0.0f)) {
            // The display peak stays; the headroom is what is left above the reference white.
            const float peak = hdr_state.os_sdr_white_level * hdr_state.hdr_headroom;
            hdr_state.sdr_white_level        = m_hdr_reference_white_nits / 80.0f;
            hdr_state.hdr_headroom           = std::max(1.0f, peak / hdr_state.sdr_white_level);
            hdr_state.hdr_potential_headroom = hdr_state.hdr_headroom;
        }
        m_hdr_state = hdr_state;
    }
    log_window->info(
        "Window HDR state: HDR {}, SDR white level {} (OS {}), HDR headroom {} (potential {})",
        hdr_state.hdr_enabled ? "enabled" : "disabled",
        hdr_state.sdr_white_level,
        hdr_state.os_sdr_white_level,
        hdr_state.hdr_headroom,
        hdr_state.hdr_potential_headroom
    );
}

void Context_window::set_hdr_reference_white_nits(const float nits)
{
    {
        const std::lock_guard<std::mutex> lock{m_hdr_state_mutex};
        m_hdr_reference_white_nits = std::max(0.0f, nits);
    }
    apply_hdr_reference_white();
    if (m_hdr_state_changed_callback) {
        m_hdr_state_changed_callback();
    }
}

auto Context_window::enumerate_displays() const -> std::vector<Display_info>
{
    std::vector<Display_info> displays;
    int display_count = 0;
    SDL_DisplayID* const display_ids = SDL_GetDisplays(&display_count);
    if (display_ids == nullptr) {
        return displays;
    }
    ERHE_DEFER( SDL_free(display_ids); );
    auto* const         window         = reinterpret_cast<SDL_Window*>(m_sdl_window);
    const SDL_DisplayID window_display = (window != nullptr) ? SDL_GetDisplayForWindow(window) : 0;
    const SDL_DisplayID primary        = SDL_GetPrimaryDisplay();
    displays.reserve(static_cast<std::size_t>(display_count));
    for (int i = 0; i < display_count; ++i) {
        const SDL_DisplayID    id   = display_ids[i];
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(id);
        const char* const      name = SDL_GetDisplayName(id);
        Display_info info{};
        info.name         = (name != nullptr) ? name : "";
        info.primary      = (id == primary);
        info.hosts_window = (id == window_display);
        info.hdr_enabled  = SDL_GetBooleanProperty(SDL_GetDisplayProperties(id), SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false);
        if (mode != nullptr) {
            info.width        = mode->w;
            info.height       = mode->h;
            info.refresh_rate = mode->refresh_rate;
            if ((mode->refresh_rate_numerator > 0) && (mode->refresh_rate_denominator > 0)) {
                info.refresh_period_seconds = static_cast<double>(mode->refresh_rate_denominator) / static_cast<double>(mode->refresh_rate_numerator);
            } else if (mode->refresh_rate > 0.0f) {
                info.refresh_period_seconds = 1.0 / static_cast<double>(mode->refresh_rate);
            }
        }
        displays.push_back(info);
    }
    return displays;
}

void Context_window::log_displays() const
{
    const std::vector<Display_info> displays = enumerate_displays();
    log_window->info("Displays: {}", displays.size());
    for (const Display_info& display : displays) {
        log_window->info(
            "  '{}' {}x{} @ {:.3f} Hz ({:.3f} ms){}{}{}",
            display.name, display.width, display.height,
            display.refresh_rate, display.refresh_period_seconds * 1000.0,
            display.primary      ? ", primary" : "",
            display.hosts_window ? ", hosts the window" : "",
            display.hdr_enabled  ? ", HDR enabled" : ""
        );
    }
    if (displays.size() > 1) {
        log_window->info("Multiple displays: the frame pacer's refresh period follows the display that hosts the window (erhe.graphics.display_refresh)");
    }
}

void Context_window::register_redraw_callback(std::function<void()> callback)
{
    m_redraw_callback = callback;
}

namespace {

// Gives a hidden window the pixels of the screen, or what there is room for; the result is what it has got
[[nodiscard]] auto resize_to_emulated_screen(SDL_Window* const window, const Emulated_screen& wanted) -> Emulated_screen
{
    const float pixel_density = SDL_GetWindowPixelDensity(window);
    SDL_Rect    usable_bounds{};
    if ((pixel_density <= 0.0f) || !SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable_bounds)) {
        log_window->warn("The room for the emulated screen is not known: {}", SDL_GetError());
        return wanted;
    }
    int top   {0};
    int left  {0};
    int bottom{0};
    int right {0};
    static_cast<void>(SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right)); // all 0 where the system does not tell
    const glm::ivec2      room{usable_bounds.w - left - right, usable_bounds.h - top - bottom};
    const Emulated_screen screen = fit_emulated_screen(wanted, glm::ivec2{pixel_density * glm::vec2{room}});
    const glm::ivec2      size{glm::round(glm::vec2{screen.size_in_pixels} / pixel_density)};
    if (!SDL_SetWindowSize(window, size.x, size.y)) {
        log_window->warn("SDL_SetWindowSize() failed: {}", SDL_GetError());
    }
    static_cast<void>(SDL_SetWindowPosition(window, usable_bounds.x + left + ((room.x - size.x) / 2), usable_bounds.y + top + ((room.y - size.y) / 2)));
    static_cast<void>(SDL_SyncWindow(window));
    if (screen == wanted) {
        log_window->info("Emulated screen: {} x {} pixels, scale {}", screen.size_in_pixels.x, screen.size_in_pixels.y, screen.scale_factor);
    } else {
        log_window->warn(
            "The display has no room for the emulated screen of {} x {} pixels at scale {}: the window has {} x {} pixels at scale {}, which keeps the layout",
            wanted.size_in_pixels.x, wanted.size_in_pixels.y, wanted.scale_factor,
            screen.size_in_pixels.x, screen.size_in_pixels.y, screen.scale_factor
        );
    }
    return screen;
}

}

// Currently this is not thread safe.
// For now, only call this from main thread.
auto Context_window::open(const Window_configuration& configuration) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (configuration.touch_input != Touch_input::mouse) {
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1"); // Key_back in place of the end of the activity
    }
    if (configuration.background_polling == Background_polling::running) {
        SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"); // before SDL_Init()
    }

    if (configuration.mode == Window_mode::headless) {
#if defined(ERHE_GRAPHICS_API_OPENGL)
        log_window->error("Headless mode needs the Vulkan or Metal backend: OpenGL has no context without a window");
        return false;
#else
        // Events without video: SIGINT and SIGTERM arrive as SDL_EVENT_QUIT, a clean shutdown as with a window.
        if (!SDL_Init(SDL_INIT_EVENTS)) {
            log_window->error("SDL_Init(SDL_INIT_EVENTS) failed: {}", SDL_GetError());
            return false;
        }
        ++s_window_count;
        m_configuration = configuration;
        if (m_configuration.emulated_screen.has_value()) {
            m_configuration.size = m_configuration.emulated_screen->size_in_pixels;
        }
        log_window->info("Headless: no window, {} x {} backbuffer", m_configuration.size.x, m_configuration.size.y);
        add_event_watch();
        return true;
#endif
    }

    const bool primary = s_window_count == 0;
    if (primary) {
        // Else each close of the last window is reported as a quit too.
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
#if defined(ERHE_OS_LINUX)
        SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, "1");
        SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_PREFER_LIBDECOR, "1");
#endif
#if defined(ERHE_OS_ANDROID) && !defined(ERHE_XR_LIBRARY_OPENXR)
        // Before SDL_Init(). The Quest flavor renders through the XR compositor and must not constrain its flat activity.
        SDL_SetHint(
            SDL_HINT_ORIENTATIONS,
            (configuration.screen_orientation == Screen_orientation::any) ? "LandscapeLeft LandscapeRight Portrait PortraitUpsideDown" : "LandscapeLeft LandscapeRight"
        );
#endif

        bool sdl_init_ok = false;
        {
            ERHE_PROFILE_SCOPE("SDL_Init video + events");
            sdl_init_ok = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
        }
        if (sdl_init_ok && configuration.enable_joystick) {
            {
                ERHE_PROFILE_SCOPE("SDL_InitSubSystem joystick");
                sdl_init_ok = SDL_InitSubSystem(SDL_INIT_JOYSTICK);
            }
            if (sdl_init_ok) {
                ERHE_PROFILE_SCOPE("SDL_InitSubSystem gamepad");
                sdl_init_ok = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
            }
        }
        if (!sdl_init_ok) {
            log_window->error("Failed to initialize SDL: {}", SDL_GetError());
            return false;
        }
    }

#if defined(ERHE_GRAPHICS_API_VULKAN)
    bool vulkan_load_library_status = false;
    {
        ERHE_PROFILE_SCOPE("SDL_Vulkan_LoadLibrary");
        vulkan_load_library_status = SDL_Vulkan_LoadLibrary(nullptr);
    }
#if defined(__APPLE__)
    if (!vulkan_load_library_status) {
        vulkan_load_library_status = SDL_Vulkan_LoadLibrary("/usr/local/lib/libvulkan.dylib");
    }
#endif
    if (!vulkan_load_library_status) {
        log_window->error("SDL_Vulkan_LoadLibrary() failed: {}", SDL_GetError());
        return false;
    }
#endif

    // Scanning joysticks can be slow, so do it in worker thread
    if (primary && configuration.enable_joystick) {
        m_joystick_scan_task = std::thread{
            [this]() {
                ERHE_PROFILE_SCOPE("Scan joysticks");
                int joystick_count{0};
                SDL_JoystickID* joysticks = SDL_GetJoysticks(&joystick_count);
                if ((joystick_count > 0) && (joysticks != nullptr)) {
                    for (int i = 0; i < joystick_count; ++i) {
                        ERHE_PROFILE_SCOPE("Joystick");
                        SDL_JoystickID id = joysticks[i];
                        if (id == 0) {
                            break;
                        }
                        SDL_Joystick* joystick = SDL_OpenJoystick(id); // TODO close?
                        if (joystick == nullptr) {
                            continue;
                        }
                        const char* name         = SDL_GetJoystickName(joystick);
                        Uint16      vendor       = SDL_GetJoystickVendor(joystick);
                        Uint16      product      = SDL_GetJoystickProduct(joystick);
                        int         axis_count   = SDL_GetNumJoystickAxes(joystick);
                        int         button_count = SDL_GetNumJoystickButtons(joystick);

                        if (m_joystick_info.size() <= id) {
                            m_joystick_info.resize(id + 8);
                        }
                        log_window->info(
                            "Joystick id = {} name = {} vendor = {:04x} product = {:04x} axis_count = {} button_count = {}",
                            id,
                            (name != nullptr) ? name : "",
                            vendor,
                            product,
                            axis_count,
                            button_count
                        );
                    }
                }
                m_joystick_scan_done.store(true);
            }
        };
    };

    SDL_WindowFlags window_flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE;
#if defined(ERHE_GRAPHICS_API_OPENGL)
    window_flags |= SDL_WINDOW_OPENGL;
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
    window_flags |= SDL_WINDOW_VULKAN;
#endif
#if defined(ERHE_GRAPHICS_API_METAL)
    window_flags |= SDL_WINDOW_METAL;
#endif
    if (configuration.fullscreen) {
        window_flags |= SDL_WINDOW_FULLSCREEN;

        int display_count = 0;
        SDL_DisplayID* display_ids = SDL_GetDisplays(&display_count);
        SDL_DisplayID primary_display = SDL_GetPrimaryDisplay();
        for (int i = 0; i < display_count; ++i) {
            const SDL_DisplayID display_id = display_ids[i];
            int display_mode_count = 0;
            SDL_DisplayMode** display_modes = SDL_GetFullscreenDisplayModes(display_id, &display_mode_count);
            if (display_modes == nullptr) {
                log_window->error("SDL_GetFullscreenDisplayModes() failed: {}", SDL_GetError());
                continue;
            }
            ERHE_DEFER( SDL_free(display_modes); );
            const SDL_DisplayMode* desktop_display_mode = SDL_GetDesktopDisplayMode(display_id);
            log_window->info(
                "Display '{}' [{:08x}] {}:",
                SDL_GetDisplayName(display_id),
                display_id,
                (display_id == primary_display) ? " (primary display)" : "",
                display_mode_count
            );
            for (int j = 0; j < display_mode_count; ++j) {
                SDL_DisplayMode& m = *display_modes[j];
                if ((m.w != desktop_display_mode->w) || (m.h != desktop_display_mode->h)) {
                    continue;
                }
                log_window->info(
                    "  format = {}, width = {}, height = {}, refreshrate = {} ({}/{})",
                    SDL_GetPixelFormatName(m.format),
                    m.w,
                    m.h,
                    m.refresh_rate,
                    m.refresh_rate_numerator,
                    m.refresh_rate_denominator
                );
            }
        }
        ERHE_DEFER( SDL_free(display_ids); );
        
    }
#if defined(ERHE_OS_ANDROID)
    // On Android the activity always covers the whole display, and
    // SDL_WINDOW_FULLSCREEN is what drives SDL's immersive system-UI handling
    // (SDLActivity.setWindowStyle -> SYSTEM_UI_FLAG_IMMERSIVE_STICKY, plus the
    // re-hide-after-swipe loop). Without it the editor renders behind the top
    // status bar (clock/battery) and the bottom navigation bar. Force it on so
    // the mobile editor runs edge-to-edge regardless of the window configuration.
    window_flags |= SDL_WINDOW_FULLSCREEN;
#endif
    if (configuration.framebuffer_transparency) {
        window_flags |= SDL_WINDOW_TRANSPARENT;
#if defined(ERHE_OS_LINUX) && defined(ERHE_GRAPHICS_API_VULKAN)
        request_x11_alpha_visual();
#endif
    }
    if (configuration.high_pixel_density) {
        window_flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    }
    if (!primary) {
        window_flags |= SDL_WINDOW_HIDDEN;
        window_flags |= SDL_WINDOW_NOT_FOCUSABLE;
    }

#if defined(ERHE_GRAPHICS_API_OPENGL)
    // The pixel format is fixed for the window's lifetime: a float framebuffer
    // (scRGB) when HDR is preferred and the primary display has HDR on, else
    // 8-bit sRGB capable, where blending runs on linear values (a 10-bit
    // framebuffer would need the sRGB encode before blending). The GL
    // swapchain reads the created format back; a refused float request
    // retries at 8 bits.
    const bool request_float_framebuffer =
        configuration.prefer_high_dynamic_range &&
        SDL_GetBooleanProperty(SDL_GetDisplayProperties(SDL_GetPrimaryDisplay()), SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false);
    const auto set_color_depth_attributes = [](const int color_bit_depth) {
        const bool float_buffers = (color_bit_depth > 8);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE,   color_bit_depth);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, color_bit_depth);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,  color_bit_depth);
        SDL_GL_SetAttribute(SDL_GL_FLOATBUFFERS,             float_buffers ? 1 : 0);
        SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, float_buffers ? 0 : 1);
    };
    const int requested_color_bit_depth = request_float_framebuffer ? 16 : 8;
    set_color_depth_attributes(requested_color_bit_depth);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,     configuration.use_depth   ? 24 : 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE,   configuration.use_stencil ?  8 : 0);
    // For debugging:
    // SDL_GL_SetAttribute(SDL_GL_ACCELERATED_VISUAL, 0);

    if (configuration.msaa_sample_count > 0) {
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, configuration.msaa_sample_count);
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, configuration.gl_major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, configuration.gl_minor);
# if !defined(NDEBUG)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,         SDL_GL_CONTEXT_DEBUG_FLAG | SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,  SDL_GL_CONTEXT_PROFILE_CORE);
# else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,         0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,  SDL_GL_CONTEXT_PROFILE_CORE);
# endif

    if (configuration.share != nullptr) {
        configuration.share->make_current();
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    } else {
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    }
#endif

    glm::ivec2 window_size = configuration.size;
    std::optional<Emulated_screen> emulated_screen = ((window_flags & SDL_WINDOW_FULLSCREEN) != 0) ? std::nullopt : configuration.emulated_screen;
    if (emulated_screen.has_value()) {
        window_flags |= SDL_WINDOW_HIDDEN; // until it has its size, which needs the pixel density of the window
    } else if ((configuration.display_fraction > 0.0f) && !configuration.fullscreen) {
        SDL_Rect usable_bounds{};
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable_bounds)) {
            window_size = glm::ivec2{configuration.display_fraction * glm::vec2{usable_bounds.w, usable_bounds.h}};
        } else {
            log_window->warn("SDL_GetDisplayUsableBounds() failed: {}", SDL_GetError());
        }
    }

    SDL_Window* sdl_window = nullptr;
    {
        ERHE_PROFILE_SCOPE("SDL_CreateWindow");
        sdl_window = SDL_CreateWindow(configuration.title.c_str(), window_size.x, window_size.y, window_flags);
#if defined(ERHE_GRAPHICS_API_OPENGL)
        if ((sdl_window == nullptr) && (requested_color_bit_depth > 8)) {
            const char* const sdl_error = SDL_GetError();
            log_window->warn(
                "No GL visual with {}-bit float color: {}; retrying with 8-bit color",
                requested_color_bit_depth,
                (sdl_error != nullptr) ? sdl_error : ""
            );
            set_color_depth_attributes(8);
            sdl_window = SDL_CreateWindow(configuration.title.c_str(), window_size.x, window_size.y, window_flags);
        }
#endif
    }
    m_sdl_window = sdl_window;

    if (sdl_window == nullptr) {
        log_window->error("Failed to open SDL window");
        const char* const sdl_error = SDL_GetError();
        if (sdl_error != nullptr) {
            log_window->error("SDL error: {}", sdl_error);
        }

        if (s_window_count == 0) {
            SDL_Quit();
        }
        return false;
    }

    if (emulated_screen.has_value()) {
        emulated_screen = resize_to_emulated_screen(sdl_window, emulated_screen.value());
    }

    // Requested fullscreen refresh rate (frame pacing testing): pick the
    // fullscreen mode at the desktop resolution whose refresh rate is
    // closest to the request. The available modes are listed in the log
    // above; 0 keeps the desktop default (borderless fullscreen).
    if (configuration.fullscreen && (configuration.refreshrate > 0.0f)) {
        const SDL_DisplayID window_display = SDL_GetDisplayForWindow(sdl_window);
        int display_mode_count = 0;
        SDL_DisplayMode** display_modes = SDL_GetFullscreenDisplayModes(window_display, &display_mode_count);
        if (display_modes == nullptr) {
            log_window->error("refreshrate: SDL_GetFullscreenDisplayModes() failed: {}", SDL_GetError());
        } else {
            ERHE_DEFER( SDL_free(display_modes); );
            const SDL_DisplayMode* desktop_display_mode = SDL_GetDesktopDisplayMode(window_display);
            const SDL_DisplayMode* best_mode            = nullptr;
            for (int j = 0; j < display_mode_count; ++j) {
                const SDL_DisplayMode* mode = display_modes[j];
                if (
                    (desktop_display_mode != nullptr) &&
                    ((mode->w != desktop_display_mode->w) || (mode->h != desktop_display_mode->h))
                ) {
                    continue;
                }
                if (
                    (best_mode == nullptr) ||
                    (std::abs(mode->refresh_rate - configuration.refreshrate) <
                     std::abs(best_mode->refresh_rate - configuration.refreshrate))
                ) {
                    best_mode = mode;
                }
            }
            if (best_mode == nullptr) {
                log_window->error(
                    "refreshrate: no fullscreen mode at the desktop resolution found; keeping desktop default"
                );
            } else if (!SDL_SetWindowFullscreenMode(sdl_window, best_mode)) {
                log_window->error("refreshrate: SDL_SetWindowFullscreenMode() failed: {}", SDL_GetError());
            } else {
                SDL_SyncWindow(sdl_window);
                log_window->info(
                    "refreshrate: requested {} Hz -> selected fullscreen mode {}x{} @ {} Hz ({}/{})",
                    configuration.refreshrate,
                    best_mode->w,
                    best_mode->h,
                    best_mode->refresh_rate,
                    best_mode->refresh_rate_numerator,
                    best_mode->refresh_rate_denominator
                );
            }
        }
    }

#if defined(ERHE_GRAPHICS_API_OPENGL)
    SDL_GLContext sdl_context = SDL_GL_CreateContext(sdl_window);
    if (sdl_context == nullptr) {
        log_window->error("Failed to open GL context for GL {}.{}.", configuration.gl_major, configuration.gl_minor);
        const char* const sdl_error = SDL_GetError();
        if (sdl_error != nullptr) {
            log_window->error("SDL error: {}", sdl_error);
        }

        if (s_window_count == 0) {
            SDL_Quit();
        }
        return false;
    }

    m_sdl_gl_context = sdl_context;
    if (primary) {
        SDL_GL_MakeCurrent(sdl_window, sdl_context);
        get_extensions();
        // TODO Is is a bug in RenderDoc? The query should be valid according to Table 9.1,
        //      but returns invalid operation.
        //
        // gl::Error_code error_code_before = gl::get_error();
        // ERHE_VERIFY(error_code_before == gl::Error_code::no_error);
        // GLint color_encoding = 0;
        // gl::get_named_framebuffer_attachment_parameter_iv(
        //     0,
        //     gl::Framebuffer_attachment::back_left,
        //     gl::Framebuffer_attachment_parameter_name::framebuffer_attachment_color_encoding,
        //     &color_encoding
        // );
        // gl::Error_code error_code_after = gl::get_error();
        // ERHE_VERIFY(error_code_after == gl::Error_code::no_error);
        // const bool is_linear = color_encoding == GL_LINEAR;
        // const bool is_srgb   = color_encoding == GL_SRGB;
        // ERHE_VERIFY(is_linear != is_srgb);
    }
#endif

#if defined(ERHE_GRAPHICS_API_OPENGL)
    int red_size = 0;
    int green_size = 0;
    int blue_size = 0;
    SDL_GL_GetAttribute(SDL_GL_RED_SIZE,   &red_size);
    SDL_GL_GetAttribute(SDL_GL_GREEN_SIZE, &green_size);
    SDL_GL_GetAttribute(SDL_GL_BLUE_SIZE,  &blue_size);
    log_window->info("OpenGL context color depth red = {}, green = {}, blue = {}", red_size, green_size, blue_size);
#endif
    m_pixel_density = SDL_GetWindowPixelDensity(sdl_window);
    const float display_scale = SDL_GetWindowDisplayScale(sdl_window);
    log_displays();
    log_window->info("Window pixel density = {}, display scale = {}", m_pixel_density, display_scale);
    m_hdr_reference_white_nits = std::max(0.0f, configuration.hdr_reference_white_nits);
    update_hdr_state();

#if defined(ERHE_GRAPHICS_API_VULKAN)
    Uint32 vulkan_instance_extension_count = 0;
    char const* const* vulkan_instance_extensions = SDL_Vulkan_GetInstanceExtensions(&vulkan_instance_extension_count);
    m_required_instance_extensions.clear();
    for (Uint32 i = 0; i < vulkan_instance_extension_count; ++i) {
        m_required_instance_extensions.emplace_back(vulkan_instance_extensions[i]);
    }
#endif

    if (primary) {
        ERHE_PROFILE_SCOPE("SDL_ShowWindow");
        SDL_ShowWindow(sdl_window);

        // ImGui mouse cursor shapes -> SDL system cursors. Consumed by
        // set_cursor(), fed from ImGui::GetMouseCursor() once per frame by
        // Window_imgui_host.
        m_mouse_cursors[Mouse_cursor_Arrow     ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        m_mouse_cursors[Mouse_cursor_TextInput ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
        m_mouse_cursors[Mouse_cursor_ResizeAll ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
        m_mouse_cursors[Mouse_cursor_ResizeNS  ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
        m_mouse_cursors[Mouse_cursor_ResizeEW  ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
        m_mouse_cursors[Mouse_cursor_ResizeNESW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NESW_RESIZE);
        m_mouse_cursors[Mouse_cursor_ResizeNWSE] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NWSE_RESIZE);
        m_mouse_cursors[Mouse_cursor_Hand      ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
        m_mouse_cursors[Mouse_cursor_Wait      ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
        m_mouse_cursors[Mouse_cursor_Progress  ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_PROGRESS);
        m_mouse_cursors[Mouse_cursor_NotAllowed] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NOT_ALLOWED);
        m_mouse_cursors[Mouse_cursor_Crosshair ] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
    }

    s_window_count++;
    m_is_mouse_relative_hold_enabled = false;
    if (configuration.device_input == Device_input::ignore) {
        set_cursor(Mouse_cursor_NotAllowed); // before m_configuration: the cursor is fixed from there on
    }
    m_configuration = configuration;
    m_configuration.emulated_screen = emulated_screen;
#if defined(ERHE_GRAPHICS_API_OPENGL)
    // Effective depth of the GL default framebuffer; the other backends pick
    // the swapchain format from the requested depth.
    m_configuration.color_bit_depth = red_size;
#endif
    SDL_GetMouseState(&m_last_mouse_x, &m_last_mouse_y);

    add_event_watch();
    return true;
}

void Context_window::add_event_watch()
{
    const bool event_watch_ok = SDL_AddEventWatch(Context_window_SDL_EventFilter, static_cast<void*>(this));
    if (!event_watch_ok) {
        log_window->warn("SDL_AddEventWatch() failed");
        const char* const sdl_error = SDL_GetError();
        if (sdl_error != nullptr) {
            log_window->warn("  SDL error: {}", sdl_error);
        }
    }
}

Context_window::~Context_window() noexcept
{
    // open() registers the watch with `this` as userdata for every window,
    // share contexts included; leaving it registered dangles once any
    // Context_window is destroyed before the last one stops pumping events.
    SDL_RemoveEventWatch(Context_window_SDL_EventFilter, static_cast<void*>(this));

    if (is_headless()) {
        --s_window_count;
        if (s_window_count == 0) {
            SDL_Quit();
        }
        return;
    }

#if defined(ERHE_GRAPHICS_API_VULKAN)
    SDL_Vulkan_UnloadLibrary();
#endif

    if (m_joystick_scan_task.joinable()) {
        m_joystick_scan_task.join();
    }

    for (Mouse_cursor cursor_n = 0; cursor_n < Mouse_cursor_COUNT; cursor_n++) {
        if (m_mouse_cursors[cursor_n] != nullptr) {
            SDL_DestroyCursor(reinterpret_cast<SDL_Cursor*>(m_mouse_cursors[cursor_n]));
            m_mouse_cursors[cursor_n] = nullptr;
        }
    }

#if defined(ERHE_GRAPHICS_API_OPENGL)
    if (m_sdl_gl_context != nullptr) {
        if (!SDL_GL_DestroyContext(static_cast<SDL_GLContext>(m_sdl_gl_context))) {
            log_window->warn("SDL_GL_DestroyContext() failed");
            const char* const sdl_error = SDL_GetError();
            if (sdl_error != nullptr) {
                log_window->warn("  SDL error: {}", sdl_error);
            }
        }
        m_sdl_gl_context = nullptr;
    }
#endif

    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_DestroyWindow(window);
        --s_window_count;
        if (s_window_count == 0) {
            SDL_Quit();
        }
    }
}

auto Context_window::has_native_window() const -> bool
{
#if defined(ERHE_OS_ANDROID)
    SDL_Window* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    return (window != nullptr) && (SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr) != nullptr);
#else
    return true;
#endif
}

#if defined(ERHE_GRAPHICS_API_VULKAN)
auto Context_window::get_required_vulkan_instance_extensions() -> const std::vector<std::string>&
{
    return m_required_instance_extensions;
}

auto Context_window::create_vulkan_surface(void* vulkan_instance) -> void*
{
    SDL_Window* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return nullptr;
    }

#if defined(ERHE_OS_ANDROID)
    // An application in the background has no native window; SDL takes back the last one before it tells of the pause.
    while (!has_native_window() && !SDL_HasEvent(SDL_EVENT_QUIT)) {
        SDL_PumpEvents(); // waits while the application is paused, 0.1 s with Background_polling::running
    }
#endif

    VkSurfaceKHR vulkan_surface{nullptr};
    VkInstance instance = static_cast<VkInstance>(vulkan_instance);
    bool result = SDL_Vulkan_CreateSurface(window, instance, nullptr, &vulkan_surface);
    if (result == false) {
        log_window->error("SDL_Vulkan_CreateSurface() failed");
        return nullptr;
    }
    return static_cast<void*>(vulkan_surface);
}

auto Context_window::has_vulkan_surface() const -> bool
{
    return !is_headless();
}
#endif

void Context_window::poll_events(float wait_time)
{
    ERHE_PROFILE_FUNCTION();

    if (is_headless()) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            handle_sdl_event(&event);
        }
        swap_input_events();
        return;
    }

    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return;
    }

    if (m_is_mouse_relative_hold_enabled) {
        // WarpMouseInWindow takes window coordinates (logical points), convert from pixel coords
        SDL_WarpMouseInWindow(window, m_mouse_relative_hold_xpos / m_pixel_density, m_mouse_relative_hold_ypos / m_pixel_density);
    }

    // When the caller requests a wait (window unfocused / not visible), block
    // until an event arrives or the timeout elapses, instead of busy-polling.
    // This yields the CPU and is what makes reduced-frequency rendering save
    // power; we still drain any further queued events below.
    if (wait_time > 0.0f) {
        ERHE_PROFILE_SCOPE("wait");
        int32_t wait_time_ms = static_cast<int32_t>(wait_time * 1000.0f);
        if (wait_time_ms < 1) {
            wait_time_ms = 1; // never request a 0 ms timeout (that would busy-poll)
        }
        SDL_Event first_event{};
        if (SDL_WaitEventTimeout(&first_event, wait_time_ms)) {
            handle_sdl_event(&first_event);
        }
    }

    SDL_Event poll_event{};
    while (SDL_PollEvent(&poll_event)) {
        handle_sdl_event(&poll_event);
    }


    // SDL only emits MOUSE_ENTER / MOUSE_LEAVE on boundary crossings, so the initial ENTER can
    // be missed (e.g. the window appears under an already-stationary cursor, or the event lands
    // before the imgui host starts processing input). Reconcile against the authoritative
    // SDL_WINDOW_MOUSE_FOCUS flag each poll so has_cursor() is correct from the first frame and
    // self-heals from any missed enter/leave event. handle_cursor_enter_event() de-duplicates,
    // so this is a no-op when the state already matches.
    if (m_configuration.device_input == Device_input::accept) {
        handle_cursor_enter_event(
            static_cast<int64_t>(SDL_GetTicksNS()),
            (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_FOCUS) != 0
        );
    }

    swap_input_events();
}

void Context_window::swap_input_events()
{
    if (m_wheel_pinch.has_value()) {
        constexpr int64_t rest_time_ns = 150'000'000; // the wheel has stopped
        const int64_t     timestamp    = static_cast<int64_t>(SDL_GetTicksNS());
        if ((timestamp - m_wheel_pinch->timestamp) > rest_time_ns) {
            lift_wheel_fingers(timestamp);
        }
    }

    if (m_input_event_synthesizer_callback) {
        m_input_event_synthesizer_callback(*this);
    }

    // Swap input event buffers
    int old_read_buffer = 1 - m_input_event_queue_write;
    m_input_events[old_read_buffer].clear();
    m_input_event_queue_write = old_read_buffer;
}

namespace {

[[nodiscard]] auto is_device_input_event(const uint32_t sdl_event_type) -> bool
{
    switch (sdl_event_type) {
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        case SDL_EVENT_JOYSTICK_AXIS_MOTION:
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP:
        case SDL_EVENT_DROP_BEGIN:
        case SDL_EVENT_DROP_FILE:
        case SDL_EVENT_DROP_TEXT:
        case SDL_EVENT_DROP_POSITION:
        case SDL_EVENT_DROP_COMPLETE:
            return true;
        default:
            return false;
    }
}

// SDL also has finger events for a mouse and a pen, which send mouse events too, and for a touch pad.
[[nodiscard]] auto is_touch_screen(const SDL_TouchID touch_id) -> bool
{
    if ((touch_id == SDL_MOUSE_TOUCHID) || (touch_id == SDL_PEN_TOUCHID)) {
        return false;
    }
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        return true; // headless: SDL knows no devices, the events are those of a test
    }
    return SDL_GetTouchDeviceType(touch_id) == SDL_TOUCH_DEVICE_DIRECT;
}

// The fingers of Touch_input::mouse_as_finger; SDL uses the device for the finger events of a mouse, which is_touch_screen() refuses
constexpr Finger_id mouse_button_finger{.device = SDL_MOUSE_TOUCHID, .finger = 1};
constexpr Finger_id wheel_left_finger  {.device = SDL_MOUSE_TOUCHID, .finger = 2};
constexpr Finger_id wheel_right_finger {.device = SDL_MOUSE_TOUCHID, .finger = 3};

[[nodiscard]] auto to_finger_phase(const uint32_t sdl_event_type) -> Finger_phase
{
    switch (sdl_event_type) {
        case SDL_EVENT_FINGER_DOWN  : return Finger_phase::down;
        case SDL_EVENT_FINGER_MOTION: return Finger_phase::move;
        case SDL_EVENT_FINGER_UP    : return Finger_phase::up;
        default:                      return Finger_phase::cancel;
    }
}

}

auto get_finger_pixel_position(const glm::vec2 window_fraction, const glm::ivec2 window_size, const float pixel_density) -> glm::vec2
{
    const glm::vec2 size{window_size};
    return glm::clamp(window_fraction * size, glm::vec2{0.0f}, glm::max(size - 1.0f, glm::vec2{0.0f})) * pixel_density;
}

void Context_window::handle_sdl_event(void* sdl_event)
{
    SDL_Event& poll_event = *static_cast<SDL_Event*>(sdl_event);
    if ((m_configuration.device_input == Device_input::ignore) && is_device_input_event(poll_event.type)) {
        return;
    }
    if ((m_configuration.touch_input == Touch_input::mouse_as_finger) && handle_mouse_as_finger(sdl_event)) {
        return;
    }
    {
        const int64_t timestamp = static_cast<int64_t>(poll_event.common.timestamp);
        switch (poll_event.type) {
            case SDL_EVENT_MOUSE_MOTION: {
                //// log_window_event->info("SDL_EVENT_MOUSE_MOTION x = {}, y = {}", poll_event.motion.x, poll_event.motion.y);
                handle_mouse_move(timestamp, poll_event.motion.x, poll_event.motion.y, poll_event.motion.xrel, poll_event.motion.yrel);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP:
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                //// log_window_event->info("SDL_MouseButtonEvent button = {}, down = {}", poll_event.button.button, poll_event.button.down);
                handle_mouse_button_event(timestamp, poll_event.button.button, poll_event.button.down);
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                //// log_window_event->info("SDL_EVENT_MOUSE_WHEEL x = {}, y = {}", poll_event.wheel.x, poll_event.wheel.y);
                handle_mouse_wheel_event(timestamp, poll_event.wheel.x, poll_event.wheel.y);
                break;
            }
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED: {
                const Finger_phase phase = to_finger_phase(poll_event.type);
                if (m_configuration.touch_input == Touch_input::mouse) {
                    break;
                }
                if ((phase == Finger_phase::down) && !is_touch_screen(poll_event.tfinger.touchID)) {
                    break;
                }
                glm::ivec2 window_size = m_configuration.size;
                if (m_sdl_window != nullptr) {
                    SDL_GetWindowSize(static_cast<SDL_Window*>(m_sdl_window), &window_size.x, &window_size.y);
                }
                const glm::vec2 position = get_finger_pixel_position(glm::vec2{poll_event.tfinger.x, poll_event.tfinger.y}, window_size, m_pixel_density);
                handle_finger_event(
                    timestamp,
                    Finger_id{.device = poll_event.tfinger.touchID, .finger = poll_event.tfinger.fingerID},
                    phase,
                    position.x,
                    position.y
                );
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                //// log_window_event->info("SDL_KeyboardEvent key = {}, down = {}, mod = {}", poll_event.key.key, poll_event.key.down, poll_event.key.mod);
                handle_key_event(timestamp, poll_event.key.key, poll_event.key.scancode, poll_event.key.down, poll_event.key.mod);
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                //// log_window_event->info("SDL_EVENT_TEXT_INPUT text = {}", poll_event.text.text);
                handle_text_event(timestamp, poll_event.text.text);
                break;
            }
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST: {
                const bool gained = poll_event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
                //// log_window_event->info("{}", gained ? "SDL_EVENT_WINDOW_FOCUS_GAINED" : "SDL_EVENT_WINDOW_FOCUS_LOST");
                handle_window_focus_event(timestamp, gained);
                break;
            }
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
                const bool entered = poll_event.type == SDL_EVENT_WINDOW_MOUSE_ENTER;
                //// log_window_event->info("{}", entered ? "SDL_EVENT_WINDOW_MOUSE_ENTER" : "SDL_EVENT_WINDOW_MOUSE_LEAVE");
                handle_cursor_enter_event(timestamp, entered);
                break;
            }
            case SDL_EVENT_WINDOW_EXPOSED: {
                //// log_window_event->info("SDL_EVENT_WINDOW_EXPOSED");
                handle_window_refresh_event(timestamp);
                break;
            }
            case SDL_EVENT_WINDOW_RESIZED: {
                //// log_window_event->info("SDL_EVENT_WINDOW_RESIZED {} x {}", poll_event.window.data1, poll_event.window.data2);
                handle_window_resize_event(timestamp, poll_event.window.data1, poll_event.window.data2);
                break;
            }
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                // Pixel (framebuffer) size changed. This fires on a pure DPI
                // change (e.g. window moved to a different-density display) even
                // when the logical size is unchanged, so SDL_EVENT_WINDOW_RESIZED
                // would not. Route through the resize path: it recaches
                // m_pixel_density and drives swapchain recreation at the new
                // pixel extent (the editor re-queries get_width()/get_height()).
                //// log_window_event->info("SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED {} x {}", poll_event.window.data1, poll_event.window.data2);
                handle_window_resize_event(timestamp, poll_event.window.data1, poll_event.window.data2);
                break;
            }
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
            case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: {
                // The window is on another display, or its display changed
                // mode: the refresh rate the frame pacer runs on may differ.
                // Entering or leaving fullscreen changes how the display
                // presents (a variable refresh rate display has no grid when
                // driven fullscreen). The mode events arrive for every
                // display; the callback re-reads the window's own display
                // and decides.
                if (m_display_changed_callback) {
                    m_display_changed_callback();
                }
                break;
            }
            case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED: {
                if (m_safe_area_changed_callback) {
                    m_safe_area_changed_callback();
                }
                break;
            }
            case SDL_EVENT_WINDOW_HDR_STATE_CHANGED: {
                update_hdr_state();
                if (m_hdr_state_changed_callback) {
                    m_hdr_state_changed_callback();
                }
                break;
            }
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
                // Display scale (pixel density * content scale) changed. Emit a
                // window_scale_event so the UI can rescale fonts to keep their
                // physical size.
                //// log_window_event->info("SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED");
                handle_window_scale_event(timestamp);
                break;
            }
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
                //// log_window_event->info("SDL_EVENT_WINDOW_CLOSE_REQUESTED");
                handle_window_close_event(timestamp, Close_source::window);
                break;
            }
            case SDL_EVENT_QUIT: {
                // SIGINT, SIGTERM, Cmd+Q (doc/erhe/window.md "Close events").
                handle_window_close_event(timestamp, Close_source::quit);
                break;
            }
            case SDL_EVENT_WILL_ENTER_BACKGROUND: {
                // The system does not tell of fingers and keys that are lifted there.
                cancel_fingers(timestamp);
                m_key_modifiers = 0;
                m_text_keys.clear();
                break;
            }
            case SDL_EVENT_DROP_BEGIN: {
                m_drop_paths.clear();
                break;
            }
            case SDL_EVENT_DROP_FILE: {
                const std::string_view utf8_path{poll_event.drop.data};
                m_drop_paths.emplace_back(std::u8string{utf8_path.begin(), utf8_path.end()});
                break;
            }
            case SDL_EVENT_DROP_COMPLETE: {
                // A drop of text, or a drag that left the window, has no files
                if (!m_drop_paths.empty()) {
                    handle_file_drop_event(timestamp, std::move(m_drop_paths));
                    m_drop_paths.clear();
                }
                break;
            }
            case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_AXIS_MOTION axis = {} value = {}", poll_event.jaxis.axis, poll_event.jaxis.value);
                handle_controller_axis_event(timestamp, poll_event.jaxis.which, poll_event.jaxis.axis, poll_event.jaxis.value);
                break;
            };
            case SDL_EVENT_JOYSTICK_BALL_MOTION: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_BALL_MOTION");
                break;
            };
            case SDL_EVENT_JOYSTICK_HAT_MOTION: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_HAT_MOTION");
                break;
            };
            case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            case SDL_EVENT_JOYSTICK_BUTTON_UP: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_BUTTON button = {} down = {}", poll_event.jbutton.button, poll_event.jbutton.down);
                handle_controller_button_event(timestamp, poll_event.jbutton.which, poll_event.jbutton.button, poll_event.jbutton.down);
                break;
            };
            case SDL_EVENT_JOYSTICK_ADDED: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_ADDED device = {}", poll_event.jdevice.which);
                break;
            };
            case SDL_EVENT_JOYSTICK_REMOVED: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_REMOVED");
                break;
            };
            case SDL_EVENT_JOYSTICK_BATTERY_UPDATED: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_BATTERY_UPDATED power_level = {}", poll_event.jbattery.percent);
                break;
            };
            case SDL_EVENT_JOYSTICK_UPDATE_COMPLETE: {
                //// log_window_event->info("SDL_EVENT_JOYSTICK_UPDATE_COMPLETE");
                break;
            };
            default: {
                break;
            }
        }
    }
}

void Context_window::inject_input_event(const Input_event& event)
{
    m_input_events[m_input_event_queue_write].push_back(event);
}

void Context_window::set_device_input(const Device_input device_input)
{
    if (m_configuration.device_input == device_input) {
        return;
    }
    const int64_t timestamp = static_cast<int64_t>(SDL_GetTicksNS());
    if (device_input == Device_input::ignore) {
        // Nothing the user holds or hovers stays behind.
        set_cursor_relative_hold(false);
        set_cursor(Mouse_cursor_NotAllowed);
        m_key_modifiers = 0;
        m_text_keys.clear();
        m_drop_paths.clear();
        cancel_fingers(timestamp);
        handle_cursor_enter_event(timestamp, false);
        handle_window_focus_event(timestamp, false);
        m_configuration.device_input = device_input;
    } else {
        // poll_events() reports the cursor, the next set_cursor() its shape.
        m_configuration.device_input = device_input;
        handle_window_focus_event(timestamp, is_focused());
    }
}

auto Context_window::get_device_input() const -> Device_input
{
    return m_configuration.device_input;
}

void Context_window::set_input_event_synthesizer_callback(std::function<void(Context_window& context_window)> callback)
{
    m_input_event_synthesizer_callback = callback;
}

void Context_window::get_cursor_position(float& xpos, float& ypos)
{
    if (is_headless() || (m_configuration.device_input == Device_input::ignore)) {
        xpos = 0.0f;
        ypos = 0.0f;
        return;
    }
    SDL_GetMouseState(&xpos, &ypos);
    xpos *= m_pixel_density;
    ypos *= m_pixel_density;
}

void Context_window::get_cursor_relative_hold_position(float& xpos, float& ypos)
{
    xpos = static_cast<float>(m_mouse_relative_hold_xpos);
    ypos = static_cast<float>(m_mouse_relative_hold_ypos);
}

void Context_window::set_title(const std::string& title)
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_SetWindowTitle(window, title.c_str());
    }
    m_configuration.title = title;
}

void Context_window::set_visible(const bool visible)
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        if (m_is_window_visible != visible) {
            m_is_window_visible = visible;
            if (m_is_window_visible) {
                SDL_ShowWindow(window);
            } else {
                SDL_HideWindow(window);
            }
        }
    }
}

void Context_window::set_cursor(const Mouse_cursor cursor)
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window == nullptr) {
        return;
    }
    if ((m_current_mouse_cursor == cursor) || (m_configuration.device_input == Device_input::ignore)) {
        return;
    }
    if (m_is_mouse_relative_hold_enabled) {
        // Pointer is captured / hidden. Keep m_current_mouse_cursor
        // unchanged so the shape is (re)applied after release.
        return;
    }
    m_current_mouse_cursor = cursor;
    if (cursor == Mouse_cursor_None) {
        SDL_HideCursor();
        return;
    }
    SDL_Cursor* const sdl_cursor =
        ((cursor >= 0) && (cursor < Mouse_cursor_COUNT) && (m_mouse_cursors[cursor] != nullptr))
            ? reinterpret_cast<SDL_Cursor*>(m_mouse_cursors[cursor])
            : reinterpret_cast<SDL_Cursor*>(m_mouse_cursors[Mouse_cursor_Arrow]);
    if (sdl_cursor != nullptr) {
        SDL_SetCursor(sdl_cursor);
    }
    SDL_ShowCursor();
}

void Context_window::set_cursor_relative_hold(const bool relative_hold_enabled)
{
    if (m_configuration.device_input == Device_input::ignore) {
        return; // an injected drag does not capture the user's mouse
    }
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) 
    {
        if (m_is_mouse_relative_hold_enabled != relative_hold_enabled) {
            SDL_SetWindowRelativeMouseMode(window, relative_hold_enabled);
            if (relative_hold_enabled) {
                SDL_GetMouseState(&m_mouse_relative_hold_xpos, &m_mouse_relative_hold_ypos);
                m_mouse_relative_hold_xpos *= m_pixel_density;
                m_mouse_relative_hold_ypos *= m_pixel_density;
                m_mouse_virtual_xpos = m_mouse_relative_hold_xpos;
                m_mouse_virtual_ypos = m_mouse_relative_hold_ypos;
            }
            m_is_mouse_relative_hold_enabled = relative_hold_enabled;
        }
    }
}

void Context_window::set_text_input_area(int x, int y, int w, int h)
{
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_Rect r;
        r.x = x;
        r.y = y;
        r.w = w;
        r.h = h;
        log_window_event->info("SDL_SetTextInputArea({}, {}, {}, {})", x, y, w, h);
        SDL_SetTextInputArea(window, &r, 0);
    }
}

void Context_window::start_text_input()
{
    m_is_text_input_active = true;
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        log_window_event->info("SDL_StartTextInput()");
        SDL_StartTextInput(window);
    }
}

void Context_window::stop_text_input()
{
    m_is_text_input_active = false;
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        log_window_event->info("SDL_StopTextInput()");
        SDL_StopTextInput(window);
    }
}

auto Context_window::get_modifier_mask() const -> Key_modifier_mask
{
    return sdl_modifiers_to_erhe(m_key_modifiers);
}

void Context_window::handle_key_event(int64_t timestamp, int key, int scancode, bool pressed, int modifiers)
{
    static_cast<void>(scancode);

    m_key_modifiers = modifiers;

    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::key_event,
            .timestamp_ns = timestamp,
            .u = {
                .key_event = {
                    .keycode       = sdl_key_to_erhe(key),
                    .modifier_mask = sdl_modifiers_to_erhe(modifiers),
                    .pressed       = pressed
                }
            }
        }
    );
}

void Context_window::handle_text_event(int64_t timestamp, const char* utf8_text)
{
    std::string_view text{utf8_text};
    while (!text.empty()) {
        const std::size_t length = get_text_event_length(text);
        Input_event text_event{
            .type = Input_event_type::text_event,
            .timestamp_ns = timestamp,
            .u = {
                .text_event = {}
            }
        };
        std::copy_n(text.begin(), length, text_event.u.text_event.utf8_text);
        m_input_events[m_input_event_queue_write].push_back(text_event);
        text.remove_prefix(length);
    }
}

void Context_window::handle_window_resize_event(int64_t timestamp, int width, int height)
{
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        m_pixel_density = SDL_GetWindowPixelDensity(window);
    }
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::window_resize_event,
            .timestamp_ns = timestamp,
            .u = {
                .window_resize_event = {
                    .width  = width,
                    .height = height
                }
            }
        }
    );
}

void Context_window::handle_window_scale_event(int64_t timestamp)
{
    if (m_configuration.emulated_screen.has_value()) {
        return; // its scale stays
    }
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    const float scale = (window != nullptr) ? SDL_GetWindowDisplayScale(window) : 1.0f;
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::window_scale_event,
            .timestamp_ns = timestamp,
            .u = {
                .window_scale_event = {
                    .scale = scale
                }
            }
        }
    );
}

void Context_window::handle_window_refresh_event(int64_t timestamp)
{
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::window_refresh_event,
            .timestamp_ns = timestamp,
            .u = {
                .window_refresh_event = {}
            }
        }
    );
}

void Context_window::handle_window_close_event(int64_t timestamp, const Close_source source)
{
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::window_close_event,
            .timestamp_ns = timestamp,
            .u = {
                .window_close_event = { .source = source }
            }
        }
    );
}

void Context_window::handle_window_focus_event(int64_t timestamp, bool focused)
{
    if (!focused) {
        cancel_fingers(timestamp); // the system does not always tell that they are lifted
    }
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::window_focus_event,
            .timestamp_ns = timestamp,
            .u = {
                .window_focus_event = {
                    .focused = (focused != 0)
                }
            }
        }
    );
}

void Context_window::handle_cursor_enter_event(int64_t timestamp, bool entered)
{
    if (entered && (m_configuration.touch_input == Touch_input::mouse_as_finger)) {
        return; // a finger does not hover
    }
    // Only emit on an actual change. This avoids redundant events and lets the
    // SDL_WINDOW_MOUSE_FOCUS reconciliation in poll_events() share this path safely.
    if (entered == m_mouse_inside_window) {
        return;
    }
    m_mouse_inside_window = entered;
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::cursor_enter_event,
            .timestamp_ns = timestamp,
            .u = {
                .cursor_enter_event = {
                    .entered = entered
                }
            }
        }
    );
}

void Context_window::handle_mouse_button_event(int64_t timestamp, int button, bool pressed)
{
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::mouse_button_event,
            .timestamp_ns = timestamp,
            .u = {
                .mouse_button_event = {
                    .button        = sdl_mouse_button_to_erhe(button),
                    .pressed       = pressed,
                    .modifier_mask = sdl_modifiers_to_erhe(m_key_modifiers)
                }
            }
        }
    );
}

void Context_window::set_mouse_wheel_direction(const Mouse_wheel_direction direction)
{
    m_mouse_wheel_direction = direction;
}

void Context_window::handle_mouse_wheel_event(int64_t timestamp, float x, float y)
{
#if defined(__APPLE__)
    // macOS turns Shift + vertical wheel into a horizontal scroll (SDL negates x): give the vertical step back.
    if (((get_modifier_mask() & Key_modifier_bit_shift) != 0) && (y == 0.0f) && (x != 0.0f)) {
        y = -x;
        x = 0.0f;
    }
#endif
    if (m_mouse_wheel_direction == Mouse_wheel_direction::inverted) {
        x = -x;
        y = -y;
    }
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::mouse_wheel_event,
            .timestamp_ns = timestamp,
            .u = {
                .mouse_wheel_event = {
                    .x             = x,
                    .y             = y,
                    .modifier_mask = get_modifier_mask()
                }
            }
        }
    );
}

void Context_window::handle_mouse_move(int64_t timestamp, float x, float y, float dx, float dy)
{
    // SDL3 mouse events are in window coordinates (logical points).
    // Scale to pixel coordinates to match get_width()/get_height() and GL framebuffer.
    const float px  = x  * m_pixel_density;
    const float py  = y  * m_pixel_density;
    const float pdx = dx * m_pixel_density;
    const float pdy = dy * m_pixel_density;

    if (m_is_mouse_relative_hold_enabled) {
        m_input_events[m_input_event_queue_write].push_back(
            Input_event{
                .type = Input_event_type::mouse_move_event,
                .timestamp_ns = timestamp,
                .u = {
                    .mouse_move_event = {
                        .x             = m_mouse_relative_hold_xpos,
                        .y             = m_mouse_relative_hold_ypos,
                        .dx            = pdx,
                        .dy            = pdy,
                        .modifier_mask = get_modifier_mask()
                    }
                }
            }
        );
    } else {
        m_last_mouse_x = px;
        m_last_mouse_y = py;
        m_input_events[m_input_event_queue_write].push_back(
            Input_event{
                .type = Input_event_type::mouse_move_event,
                .timestamp_ns = timestamp,
                .u = {
                    .mouse_move_event = {
                        .x             = px,
                        .y             = py,
                        .dx            = pdx,
                        .dy            = pdy,
                        .modifier_mask = get_modifier_mask()
                    }
                }
            }
        );
    }
}

void Context_window::handle_finger_event(int64_t timestamp, const Finger_id id, const Finger_phase phase, const float x, const float y)
{
    if ((phase == Finger_phase::down) && is_finger_down(id)) {
        // SDL cancels such a finger itself, but not when its device went away and came back (SDL_DelTouch()).
        handle_finger_event(timestamp, id, Finger_phase::cancel, x, y);
    }
    Finger_event event{.id = id, .phase = phase, .x = x, .y = y, .dx = 0.0f, .dy = 0.0f};
    const std::vector<Finger_event>::iterator i = std::find_if(m_fingers.begin(), m_fingers.end(), [id](const Finger_event& finger) { return finger.id == id; });
    if (phase == Finger_phase::down) {
        m_fingers.push_back(event);
    } else {
        if (i == m_fingers.end()) {
            return; // its down event was not taken
        }
        event.dx = x - i->x;
        event.dy = y - i->y;
        if (phase == Finger_phase::move) {
            *i = event;
        } else {
            m_fingers.erase(i);
        }
    }
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::finger_event,
            .timestamp_ns = timestamp,
            .u = {
                .finger_event = event
            }
        }
    );
}

void Context_window::cancel_fingers(const int64_t timestamp)
{
    while (!m_fingers.empty()) {
        const Finger_event finger = m_fingers.back();
        handle_finger_event(timestamp, finger.id, Finger_phase::cancel, finger.x, finger.y);
    }
    m_wheel_pinch.reset();
}

auto Context_window::is_finger_down(const Finger_id id) const -> bool
{
    return std::any_of(m_fingers.begin(), m_fingers.end(), [id](const Finger_event& finger) { return finger.id == id; });
}

auto Context_window::handle_mouse_as_finger(void* sdl_event) -> bool
{
    const SDL_Event& event     = *static_cast<const SDL_Event*>(sdl_event);
    const int64_t    timestamp = static_cast<int64_t>(event.common.timestamp);
    switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION: {
            lift_wheel_fingers(timestamp);
            handle_finger_event(timestamp, mouse_button_finger, Finger_phase::move, event.motion.x * m_pixel_density, event.motion.y * m_pixel_density);
            return true;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const bool is_press = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if ((event.button.button != SDL_BUTTON_LEFT) || (is_press == is_finger_down(mouse_button_finger))) {
                return true;
            }
            lift_wheel_fingers(timestamp);
            handle_finger_event(
                timestamp,
                mouse_button_finger,
                is_press ? Finger_phase::down : Finger_phase::up,
                event.button.x * m_pixel_density,
                event.button.y * m_pixel_density
            );
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            if (!is_finger_down(mouse_button_finger) && (event.wheel.y != 0.0f)) {
                const float direction = (m_mouse_wheel_direction == Mouse_wheel_direction::inverted) ? -1.0f : 1.0f;
                turn_wheel_pinch(timestamp, m_pixel_density * glm::vec2{event.wheel.mouse_x, event.wheel.mouse_y}, direction * event.wheel.y);
            }
            return true;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            return !take_text_key(static_cast<int>(event.key.key), event.key.down);
        }
        default: {
            return false;
        }
    }
}

// Keys work in a text field only; the release of a key that went down there comes through afterwards too
auto Context_window::take_text_key(const int key, const bool pressed) -> bool
{
    const std::vector<int>::iterator i = std::find(m_text_keys.begin(), m_text_keys.end(), key);
    if (!pressed) {
        if (i == m_text_keys.end()) {
            return false;
        }
        m_text_keys.erase(i);
        return true;
    }
    if (!m_is_text_input_active) {
        return false;
    }
    if (i == m_text_keys.end()) { // else the key repeats
        m_text_keys.push_back(key);
    }
    return true;
}

void Context_window::turn_wheel_pinch(const int64_t timestamp, const glm::vec2 center, const float steps)
{
    constexpr float start_half_distance = 8.0f; // so close that both fingers are on what the pointer is on
    constexpr float min_half_distance   = 2.0f;
    constexpr float max_half_distance   = 64.0f;
    constexpr float step_factor         = 1.1f;
    const float     factor              = std::pow(step_factor, steps);
    if (m_wheel_pinch.has_value()) {
        const float half_distance = factor * m_wheel_pinch->half_distance;
        if ((half_distance < min_half_distance) || (half_distance > max_half_distance)) {
            lift_wheel_fingers(timestamp); // and put down again, as a person does
        }
    }
    if (!m_wheel_pinch.has_value()) {
        m_wheel_pinch = Wheel_pinch{.center = center, .half_distance = start_half_distance, .timestamp = timestamp};
        send_wheel_fingers(timestamp, Finger_phase::down);
    }
    m_wheel_pinch->half_distance = std::clamp(factor * m_wheel_pinch->half_distance, min_half_distance, max_half_distance);
    m_wheel_pinch->timestamp     = timestamp;
    send_wheel_fingers(timestamp, Finger_phase::move);
}

void Context_window::send_wheel_fingers(const int64_t timestamp, const Finger_phase phase)
{
    const Wheel_pinch pinch = m_wheel_pinch.value();
    handle_finger_event(timestamp, wheel_left_finger,  phase, pinch.center.x - pinch.half_distance, pinch.center.y);
    handle_finger_event(timestamp, wheel_right_finger, phase, pinch.center.x + pinch.half_distance, pinch.center.y);
}

void Context_window::lift_wheel_fingers(const int64_t timestamp)
{
    if (m_wheel_pinch.has_value()) {
        send_wheel_fingers(timestamp, Finger_phase::up);
        m_wheel_pinch.reset();
    }
}

void Context_window::handle_file_drop_event(int64_t timestamp, std::vector<std::filesystem::path>&& paths)
{
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::file_drop_event,
            .timestamp_ns = timestamp,
            .u = {
                .dummy = true
            },
            .file_drop_event = std::make_shared<const File_drop_event>(File_drop_event{.paths = std::move(paths)})
        }
    );
}

void Context_window::handle_controller_axis_event(int64_t timestamp, int device, int axis, int value_)
{
    float normalized_value = static_cast<float>(value_) / 32767.0f;
    if (normalized_value < -1.0f) {
        normalized_value = -1.0f;
    }
    if (normalized_value > 1.0f) {
        normalized_value = 1.0f;
    }
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::controller_axis_event,
            .timestamp_ns = timestamp,
            .u = {
                .controller_axis_event = {
                    .controller    = device,
                    .axis          = axis,
                    .value         = normalized_value,
                    .modifier_mask = get_modifier_mask()
                }
            }
        }
    );
}

void Context_window::handle_controller_button_event(int64_t timestamp, int device, int button, bool pressed)
{
    m_input_events[m_input_event_queue_write].push_back(
        Input_event{
            .type = Input_event_type::controller_button_event,
            .timestamp_ns = timestamp,
            .u = {
                .controller_button_event = {
                    .controller    = device,
                    .button        = button,
                    .value         = pressed,
                    .modifier_mask = get_modifier_mask()
                }
            }
        }
    );
}

auto Context_window::get_cursor_relative_hold() const -> bool
{
    return m_is_mouse_relative_hold_enabled;
}

auto Context_window::get_window_configuration() const -> const Window_configuration&
{
    return m_configuration;
}

auto Context_window::get_width() const -> int
{
    if (is_headless()) {
        return m_configuration.size.x;
    }
    int width {0};
    int height{0};
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_GetWindowSizeInPixels(window, &width, &height);
    }
    return width;
}

auto Context_window::get_height() const -> int
{
    if (is_headless()) {
        return m_configuration.size.y;
    }
    int width {0};
    int height{0};
    auto* const window = reinterpret_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_GetWindowSizeInPixels(window, &width, &height);
    }
    return height;
}

void Context_window::turn_emulated_screen()
{
    ERHE_VERIFY(is_headless() && m_configuration.emulated_screen.has_value());
    m_configuration.size = glm::ivec2{m_configuration.size.y, m_configuration.size.x};
    m_configuration.emulated_screen->size_in_pixels = m_configuration.size;
    handle_window_resize_event(0, m_configuration.size.x, m_configuration.size.y);
}

auto Context_window::get_input_events() -> std::vector<Input_event>&
{
    return m_input_events[1 - m_input_event_queue_write];
}

#if defined(ERHE_GRAPHICS_API_OPENGL)
void Context_window::get_extensions()
{
    ERHE_PROFILE_FUNCTION();
    gl::dynamic_load_init(SDL_GL_GetProcAddress);

# if defined(ERHE_OS_WINDOWS)
    m_NV_delay_before_swap = SDL_GL_GetProcAddress("wglDelayBeforeSwapNV");
# else // TODO
# endif
}

void Context_window::make_current() const
{
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_GLContext sdl_context = static_cast<SDL_GLContext>(m_sdl_gl_context);
        SDL_GL_MakeCurrent(window, sdl_context);
    }
}

void Context_window::clear_current() const
{
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_GL_MakeCurrent(window, nullptr);
    }
}

auto Context_window::delay_before_swap(float seconds) const -> bool
{
#if defined(ERHE_OS_WINDOWS)
    if (m_NV_delay_before_swap != nullptr) {
        auto* window = static_cast<SDL_Window*>(m_sdl_window);
        if (window != nullptr) {
            SDL_PropertiesID properties = SDL_GetWindowProperties(window);
            void* untyped_hdc = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HDC_POINTER, nullptr);
            HDC dc = static_cast<HDC>(untyped_hdc);
            PFNWGLDELAYBEFORESWAPNVPROC p_WGL_NV_delay_before_swap = (PFNWGLDELAYBEFORESWAPNVPROC)(m_NV_delay_before_swap);
            BOOL return_value = p_WGL_NV_delay_before_swap(dc, seconds);
            return return_value == TRUE;
        }
        return false;
    } else {
        return false;
    }
#else
    // TODO
    static_cast<void>(seconds);
    return false;
#endif
}

void Context_window::swap_buffers() const
{
    ERHE_PROFILE_FUNCTION();
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_GL_SwapWindow(window);
    }
}

void Context_window::set_swap_interval(int interval)
{
    log_window->info("Setting swap interval to {}", interval);
    SDL_GL_SetSwapInterval(interval);
}
#endif

auto Context_window::get_device_pointer() const -> void*
{
#if defined(ERHE_GRAPHICS_API_OPENGL)
# if defined(ERHE_OS_WINDOWS)
    return wglGetCurrentContext();
# else
    ERHE_FATAL("TODO");
    return nullptr; // TODO
# endif
#elif defined(ERHE_GRAPHICS_API_VULKAN)
    return nullptr; // TODO
#else
    // Metal and null backends have no device pointer to expose here
    return nullptr;
#endif
}

auto Context_window::get_window_handle() const -> void*
{
#if defined(ERHE_OS_WINDOWS)
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        void* untyped_hwnd = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        HWND hwnd = static_cast<HWND>(untyped_hwnd);
        return hwnd;
    } else {
        return nullptr;
    }
#else
    return nullptr; // TODO
#endif
}

#if defined(ERHE_OS_WINDOWS)
auto Context_window::get_hwnd() const -> HWND
{
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        void* untyped_hwnd = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        HWND hwnd = static_cast<HWND>(untyped_hwnd);
        return hwnd;
    } else {
        return nullptr;
    }
}
# if defined(ERHE_GRAPHICS_API_OPENGL)
auto Context_window::get_hglrc() const -> HGLRC
{
    return wglGetCurrentContext();
}
# endif
#endif

#if defined(ERHE_OS_LINUX)
auto Context_window::get_wl_display() const -> struct wl_display*
{
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    if (window != nullptr) {
        SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        void* untyped_wayland_display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
        struct wl_display* wayland_display = static_cast<struct wl_display*>(untyped_wayland_display);
        return wayland_display;
    } else {
        return nullptr;
    }
}
#endif


auto Context_window::get_scale_factor() const -> float
{
    if (m_configuration.emulated_screen.has_value()) {
        return m_configuration.emulated_screen->scale_factor;
    }
    auto* window = static_cast<SDL_Window*>(m_sdl_window);
    return window != nullptr ? SDL_GetWindowDisplayScale(window) : 1.0f;
}

}
