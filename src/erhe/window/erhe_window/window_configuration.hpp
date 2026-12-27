#pragma once

#include "erhe_window/emulated_screen.hpp"

#include <glm/glm.hpp>

#include <optional>
#include <string>

namespace erhe::window {

class Context_window;

// headless: no native window and no display; the graphics device runs surfaceless
// (doc/agents/editor_runs.md "Headless runs"). Vulkan and Metal only.
enum class Window_mode : unsigned int {
    windowed = 0,
    headless
};

// Input of the mouse, the keyboard and the controllers; injected events always pass (doc/erhe/window.md "Device input").
enum class Device_input : unsigned int {
    accept = 0,
    ignore
};

// What a touch screen sends (doc/erhe/window.md "Fingers"). SDL window only.
enum class Touch_input : unsigned int {
    mouse = 0,      // the first finger is the mouse with its left button
    fingers,        // each finger sends finger events, and no mouse event
    mouse_as_finger // the same, and the mouse sends finger events too (doc/erhe/window.md "Mouse as a finger")
};

// A part of the window, in its pixels
class Window_area
{
public:
    glm::ivec2 position{0, 0};
    glm::ivec2 size    {0, 0};
};

// poll_events() while Android has the application in the background (doc/erhe/window.md "Background"). SDL window only.
enum class Background_polling : unsigned int {
    blocked = 0, // returns when the application is in front again
    running      // returns after about 0.1 s without an event, so that the program goes on
};

// Of an application of Android
enum class Application_place : unsigned int {
    foreground = 0,
    background
};

// Of the screen of an Android device; no other window turns
enum class Screen_orientation : unsigned int {
    landscape = 0,
    any // as the user holds the device, unless its rotation is locked
};

class Window_configuration
{
public:
    Window_mode     mode                    {Window_mode::windowed};
    Device_input    device_input            {Device_input::accept};
    Touch_input     touch_input             {Touch_input::mouse};
    Background_polling background_polling   {Background_polling::blocked};
    Screen_orientation screen_orientation   {Screen_orientation::landscape};
    int             color_bit_depth         {8};
    bool            use_depth               {false};
    bool            use_stencil             {false};
    int             msaa_sample_count       {0};
    int             swap_interval           {1};

    bool            show                    {true};
    bool            fullscreen              {false};
    // Request exclusive fullscreen (Windows Vulkan,
    // VK_EXT_full_screen_exclusive, application controlled). Only
    // meaningful when fullscreen is also true; consumers must ignore it
    // otherwise. Falls back to normal (borderless) fullscreen when the
    // extension is unavailable.
    bool            exclusive_fullscreen    {false};
    // Requested display refresh rate in Hz for fullscreen (0 = keep the
    // desktop default). The closest available fullscreen mode at the
    // desktop resolution is selected; only meaningful when fullscreen is
    // true.
    float           refreshrate             {0.0f};
    bool            framebuffer_transparency{false};
    bool            high_pixel_density      {false};
    bool            enable_joystick         {false}; // SDL joystick init costs about 1 s on Windows (GameInput)
    float           hdr_reference_white_nits{0.0f};  // SDR white with HDR enabled; 0 follows the OS SDR white level
    bool            prefer_high_dynamic_range{false}; // OpenGL: a float (scRGB) framebuffer when the primary display has HDR on
#if defined(ERHE_GRAPHICS_API_OPENGL)
    bool            use_finish              {false};
    int             gl_major                {4};
    int             gl_minor                {6};
    Context_window* share                   {nullptr};
#endif
    glm::ivec2      size                    {1920, 1080};
    float           display_fraction        {0.0f}; // Windowed: over 0, this part of the width and height of the display without its panels, in place of size (SDL)
    std::optional<Emulated_screen> emulated_screen{}; // in place of size and display_fraction, and of the scale of the display (SDL)
    std::string     title                   {};
    int             initial_clear           {3};
    bool            initialize_frame_capture{false};
    std::string     renderdoc_library_path_override{};
};

} // namespace erhe::window
