# erhe_window

Stability: stable

## Purpose
Platform windowing abstraction over SDL and GLFW. Provides window creation, OpenGL context management, input event collection (keyboard, mouse, controller, XR), cursor control, and optional RenderDoc frame capture integration. The backend is selected at CMake configure time (`ERHE_WINDOW_LIBRARY`).

## Key Types
- `Context_window` -- Main window class (implemented separately for SDL and GLFW). Creates a window with an OpenGL/Vulkan context, collects input events into a double-buffered queue, supports cursor capture (relative hold mode), joystick/controller handling, and text input.
- `Window_configuration` -- Configuration struct for window creation: color depth, depth/stencil, MSAA, swap interval, fullscreen, size, title, GL version, context sharing.
- `Input_event` -- Tagged union of all input event types with a timestamp.
- `Input_event_handler` -- Abstract base class with virtual `on_*_event()` methods for each event type. `dispatch_input_event()` routes events to the correct handler.
- `File_drop_event` -- The files of one drop on the window ("File drop").
- `Key_event`, `Mouse_move_event`, `Mouse_button_event`, `Mouse_wheel_event`, `Controller_axis_event`, etc. -- Individual event data classes.
- `Xr_boolean_event`, `Xr_float_event`, `Xr_vector2f_event` -- XR controller action events integrated into the input system.
- `Keycode` / `Mouse_button` / `Key_modifier_mask` -- Constants for keys, mouse buttons, and modifier flags.

## Public API
- Construct `Context_window(configuration)` to create a window.
- `poll_events(wait_time)` collects input; `get_input_events()` returns the event queue.
- `register_redraw_callback(callback)`: called from inside `poll_events()` when the system wants the content of the window drawn again (SDL: `SDL_EVENT_WINDOW_EXPOSED`; GLFW: the window refresh callback), so a program can draw while the user drags the frame of the window and `poll_events()` does not return. The null window never calls it.
- `make_current()` / `swap_buffers()` for OpenGL context management.
- `set_cursor()` / `set_cursor_relative_hold()` for cursor control.
- `get_device_pointer()` / `get_window_handle()` for native handle access.
- `initialize_frame_capture()` / `start_frame_capture()` / `end_frame_capture()` for RenderDoc.
- `get_display_refresh_rate()` / `get_display_refresh_period_seconds()` / `get_display_name()` -- the current mode of the display the window is on (SDL: `SDL_GetDisplayForWindow`; the period uses the mode's refresh rate numerator / denominator when reported), and `register_display_changed_callback(callback)` -- called from `poll_events()` on `SDL_EVENT_WINDOW_DISPLAY_CHANGED` and the display mode change events. The frame pacer's window-side refresh period source (`erhe::graphics::Display_refresh_resolver`). `enumerate_displays()` (`display_info.hpp`) lists every display with its current mode, the primary flag and which one hosts the window; the SDL window logs the list when it opens. GLFW and the null window report 0 / empty / no displays and never call the callback.
- `open_file_in_browser(path)` / `make_file_url(path)` (`browser.hpp`, "Opening a file in the browser").
- `copy_to_clipboard(string_view)` (`clipboard.hpp`) -- clipboard helper for diagnostic dumps. Calls `SDL_SetClipboardText` with the SDL backend; on Android emits the message to logcat under tag `erhe.clipboard` (the dumps callers pass here can exceed the binder parcel limit, and a headset does not show them); a no-op with GLFW or no window library.
- `set_clipboard_text()`, `get_clipboard_text()` and `has_system_clipboard()` -- the system clipboard as text with the SDL backend, also on Android, without a line in the log. ImGui uses them.

## Opening a file in the browser

`open_file_in_browser(path)` (`browser.hpp`) gives the `file:` address of an absolute path to the browser of the system with
`SDL_OpenURL()`; `make_file_url(path)` makes that address. It returns `not_opened`, with the reason in the log, when SDL
refuses and with the other window libraries, which can not open anything. Main thread. A program that runs unattended does
not call it: nobody would close the browser.

## Window transparency
`Window_configuration::framebuffer_transparency` (the editor's `config/editor/window.json` `use_transparency`) creates the SDL window with `SDL_WINDOW_TRANSPARENT`. Where the compositor supports it, the desktop then shows through wherever the rendered frame's alpha is below 1.
- OpenGL: SDL picks a depth-32 GLX visual itself.
- Vulkan on X11: SDL picks a depth-32 visual only for OpenGL windows, so `request_x11_alpha_visual()` (`sdl_window_x11.cpp`, Linux + Vulkan builds, links Xlib) picks a depth-32 TrueColor visual and passes it through `SDL_HINT_VIDEO_X11_WINDOW_VISUALID`. A visual already set through that hint or the `SDL_VIDEO_X11_WINDOW_VISUALID` environment variable is kept.
- The Vulkan swapchain's composite alpha follows the setting (`doc/erhe/graphics.md` "Swapchain composite alpha").
- `erhe::imgui::Window_imgui_host` draws its root window without a background (`ImGuiWindowFlags_NoBackground`) and pushes a transparent `WindowBg` around `ImGui::DockSpace()`, whose `PassthruCentralNode` mode otherwise fills the dockspace under docked windows with `WindowBg`; windows keep their own backgrounds.

## HDR state
`Context_window::get_hdr_state()` returns the `Window_hdr_state` of the display the window is on: whether HDR is enabled, the SDR white level in units of 80 nits (the scRGB value at which SDR content, 1.0, is shown), the HDR headroom (the display peak relative to that white) and the OS SDR white level (Windows: the SDR content brightness slider). The SDR white level is the OS one unless `Window_configuration::hdr_reference_white_nits` is above 0 and HDR is enabled: then it is that many nits, and the headroom is the display peak (OS SDR white level times OS headroom) divided by it, at least 1. On macOS the SDR white level is always the OS one (1.0) and `white_level_is_absolute` is false: EDR values are relative to the system SDR white that the display brightness sets, so a nit count does not apply. `hdr_potential_headroom` is the largest headroom the display reaches: on macOS `NSScreen maximumPotentialExtendedDynamicRangeColorComponentValue` of the window's screen (`sdl_window_apple.mm`), which also sets `hdr_enabled` (the current headroom is 1.0 at full display brightness), elsewhere the current headroom. `set_hdr_reference_white_nits()` (main thread) changes the reference white at run time and calls the HDR state changed callback. The SDL window reads `SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN`, `SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT` and `SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT` when it opens and on `SDL_EVENT_WINDOW_HDR_STATE_CHANGED`, which SDL sends when HDR is switched on or off and when the window moves to a display with other values; it then logs the state and calls the callback set with `register_hdr_state_changed_callback()` from `poll_events()`. SDL on Windows re-reads these properties only on `WM_DISPLAYCHANGE`, and Windows sends no window message when the SDR content brightness slider moves, so a slider change reaches the window at its next open or HDR switch. The getter takes a mutex, so the render thread may read it. GLFW and the null window report SDR (disabled, 1.0, 1.0) and never call the callback. `enumerate_displays()` reports `Display_info::hdr_enabled` per display, and `log_displays()` logs it.

`Window_configuration::color_bit_depth` is a request for Vulkan, where the graphics backend scores surface formats with it in mind (`doc/erhe/graphics.md` "Surface output transfer"). The OpenGL SDL window requests its pixel format from `Window_configuration::prefer_high_dynamic_range` instead: a 16-bit float framebuffer (`SDL_GL_FLOATBUFFERS`, scRGB) when HDR is preferred and the primary display has HDR on, else 8-bit sRGB capable, retrying at 8 bits when the float request is refused. It stores the effective depth read back from the context in `color_bit_depth`, and the graphics backend reads the default framebuffer's format itself. The format is fixed for the window's lifetime.

## Dependencies
- SDL3 (when `ERHE_WINDOW_LIBRARY_SDL`)
- Xlib (Linux Vulkan builds with SDL, for the transparent window visual)
- GLFW (when `ERHE_WINDOW_LIBRARY_GLFW`)
- erhe::time
- glm
- Windows API (on Windows, for HWND/HGLRC access)
- liblog (Android only, for the logcat clipboard path)

XR event types (`Xr_action_boolean`, etc.) are forward-declared in `window_event_handler.hpp` but erhe::xr is not a build dependency.

## Notes
- Input events are double-buffered: one queue is written by callbacks while the other is read by the application.
- Both SDL and GLFW backends provide the same `Context_window` API; `window.hpp` includes the appropriate header based on the configured backend.
- Joystick scanning runs on a background thread to avoid blocking the main loop.
- Joystick / gamepad input is opt-in: `Window_configuration::enable_joystick` (the `enable_joystick` field of `window.json`) defaults to `false`. When it is set, `Context_window::open` initializes the SDL joystick and gamepad subsystems on the main thread, which takes about one second on Windows: SDL's GameInput backend blocks that long in Microsoft's `GameInputInitialize`. SDL skips that backend when both `SDL_HINT_JOYSTICK_GAMEINPUT` and `SDL_HINT_JOYSTICK_GAMEINPUT_RAW` are off (the raw one defaults to on and serves GIP raw-report devices only), which leaves about 0.13 s.
- The SDL backend is the default and recommended choice.

## Device input

`Window_configuration::device_input` and `Context_window::set_device_input()`
(`Device_input` `accept`, the default, or `ignore`) say whether the window
reports what its user does. With `ignore` the mouse, finger, keyboard, text,
controller, cursor enter / leave, focus and file drop events produce no input events,
`get_cursor_position()` is (0, 0), the cursor over the window is the "not
allowed" shape whatever `set_cursor()` asks, and
`set_cursor_relative_hold()` does nothing. Resize, refresh, scale and close
events and injected events pass. Switching to `ignore` reports the cursor as
having left and the focus as lost and cancels the fingers that are down, so no
hover, held key or finger stays behind;
switching back reports the window's actual focus and cursor. The editor's
automated test mode uses it (`doc/agents/editor_runs.md` "Automated test
mode"); `erhe_window_tests` covers the SDL window.

## Close events

`Window_close_event::source` says what is to end: `Close_source::window` when
the user closes the window, `Close_source::quit` for the whole program (SIGINT,
SIGTERM, Cmd+Q on macOS, a lost Wayland display). SDL reports Cmd+Q and a
signal alike. `Context_window::bring_to_front()` restores a minimized window,
for a program that asks something before it closes.

## Orientation of the screen

`Window_configuration::screen_orientation` is `landscape` unless a program asks
for `any`; it counts on Android only. A turned screen is a resize of the
window, and the safe area changes with it.

## Fingers

`Window_configuration::touch_input` (`Touch_input`) says what a touch screen
sends in the SDL window:

- `mouse`, the default: SDL turns the first finger into mouse motions and the
  left button, and there are no finger events. It is for a program that reads
  the mouse events itself: the editor, whose tools get them through
  `erhe::commands`, and `example`.
- `fingers`: every finger sends finger events and SDL makes no mouse events of
  them. `erhe::imgui` then makes the ImGui mouse
  ([imgui.md](imgui.md) "Fingers"). It is for a program that takes its pointer
  input from ImGui: `bfxr`, and `power_deluxe` on Android.
- `mouse_as_finger`: as `fingers`, and the mouse makes finger events too ("Mouse
  as a finger"). It is for trying a touch interface on a desktop
  (`power_deluxe --touch`).

A finger event (`Input_event_type::finger_event`,
`Input_event_handler::on_finger_event()`) has the `Finger_id` (the device and
the finger of it), a `Finger_phase` and the position and its change in the
pixels of the mouse events. Each finger sends one `down`, any number of `move`
and one `up` or `cancel`; `cancel` says that the system took the touch away, and
what the finger began ends without acting. A mouse and a pen send mouse events
only, except with `mouse_as_finger`, and the fingers on a touch pad send none.
Injected finger events pass in every mode.

The window cancels the fingers that are down when it loses the focus and when the application goes to the background, since the system does not always say that they are lifted.
SDL sends a second `down` of a finger only after a `cancel`, except when its device was removed meanwhile (`SDL_DelTouch()`); the window then sends the `cancel`.

## Background

Android takes the native window away from an application that is not in front. `is_paused()` is true from then until it is in front again, and no surface may be used meanwhile. `has_native_window()` tells whether a new surface can be made at once: `create_vulkan_surface()` waits for a window when there is none.
`consume_swapchain_dirty()` is true once after the return: the surface has to be made again (`doc/android.md` "Surface recreate on resume"). Both follow the events of SDL, which it sends inside
`poll_events()`, on the thread that calls it. When the application goes away the window cancels the fingers and forgets held modifier keys.

`Window_configuration::background_polling` says what `poll_events()` does meanwhile: with `blocked`, the default, it returns when the application is back; with `running` it waits 0.1 s and
returns, so the program goes on as long as Android lets it. `inject_application_place()` sends the same events for a test, on every system with SDL. With GLFW and without a window library
an application is never in the background.

## Mouse as a finger

With `Touch_input::mouse_as_finger` the SDL window turns what the mouse does into
finger events before anything else sees it, so the program gets what a touch
screen would send:

- The left button is a finger. The pointer without the button is nothing: there
  are no motion and no enter events, so nothing hovers.
- The wheel is two fingers side by side around the pointer, which stay down from
  one step to the next and go apart or together by a factor of 1.1 each. They are
  lifted when the wheel has rested for 0.15 s, the pointer moves or the button goes
  down, and put down again when they are too close or too far apart. They are real
  fingers for ImGui as well: a turn over a button presses it.
- The other buttons do nothing. A key does nothing unless a text field is active
  (`start_text_input()`), where every key works, as those of an on-screen keyboard
  do; the release of a key that went down there comes through afterwards too. Escape
  thus leaves a text field and closes nothing else.
- What belongs to the window system works: the close button of the window, the
  system's own keys to close or quit, focus, resizing and file drops. A touch screen
  works beside the mouse.

## Gestures

`Gesture_recognizer` (`gesture_recognizer.hpp`) makes gestures of the fingers that
nobody has handled, for a program that calls it after
`Imgui_windows::process_events()`. `update(input_events, time_ns)` gives the steps
of the gestures of one frame. Call it once in every frame that has a finger down,
also without events: that call is what finds a long press. The caller gives the time
of the frame, from a clock of its choice, and the time stamps of the events are not
read, so a deterministic clock decides here too. It allocates nothing once its lists
have grown.

A `Gesture` has a type, a `Gesture_phase` and a position in pixels:

| Type | Steps | Holds |
| --- | --- | --- |
| `tap` | `end`, when the finger is lifted | where the finger went down; `tap_count` 1, or 2 for the second tap of a double tap |
| `long_press` | `begin` after 0.5 s with the finger still down, then `end` | where the finger went down; it does not become a drag |
| `drag` | `begin` when the finger is more than 8 dp away, `change`, `end` | the finger, `delta` since the last step and `total`; `begin` has the way so far, so the deltas add up to the way of the finger |
| `pinch` | `begin` with the second finger, `change`, `end` | the middle of the two fingers, its `delta` and `total`, and `scale`, the factor of their distance since the last step |

- **Double tap.** A tap is reported at once, and the second one says that it is the
  second, so a single tap never waits. The second finger goes down within 0.3 s and
  24 dp; a third tap counts as a first.
- **Pinch.** What was under `position - delta` is under `position` after a step,
  `scale` times as large; applied step by step, both fingers keep what is under them.
- **From one finger to two and back.** The drag ends and the pinch begins, and when
  one finger is lifted the pinch ends and a drag begins with the other, at once and
  with a delta of 0. A third finger does nothing until one of the two is lifted. The
  last lift of a pinch is thus a short drag, never a tap.
- **Cancel.** The gesture gets the step `cancel`, a tap none at all, and nothing begins
  until every finger is gone. An application does not act on it.

`has_finger()` says whether a finger is down, so whether `update()` is needed. `forget_tap()` keeps the next tap from being the second of a double tap, for a program whose time stood still.

`Gesture_settings` has the distances in dp and the times; `set_pixels_per_dp()`
follows `get_scale_factor()`.

## Back button

With a `touch_input` other than `mouse` the back button and the back gesture of Android do not end the activity (`SDL_HINT_ANDROID_TRAP_BACK_BUTTON`): they are the key `Key_back`. Act on
the press, since from API level 33 on the release comes half a second later. While the on-screen keyboard is open, the system takes the first one to close it. The key has the name `back`.

## Safe area

`Context_window::get_safe_area()` is the part of the window, in pixels, that no camera cutout, rounded corner or bar of the system covers; without SDL and without a window it is the whole
window. `register_safe_area_changed_callback()` gives a function that `poll_events()` calls after a change.

On Android SDL also leaves out the strips along the edges where the swipes of the system start, with hidden bars too. A program that uses them gives SDL other insets
(`doc/android.md` "The whole screen").

## Screen of another device

`Window_configuration::emulated_screen` (`Emulated_screen`: a size in pixels and a
scale) gives the window the pixels of another device and makes `get_scale_factor()`
its scale, on every display, so an interface that is laid out by the scale looks as
it does there. It takes the place of `size` and `display_fraction`, and scale events
of the display are dropped. When the usable part of the display has no room for the
window, both the size and the scale get smaller by the same factor
(`fit_emulated_screen()`), which keeps the layout, and the log has a warning with
both sizes. A headless window always has the full size. A full screen window ignores
it, and so does GLFW.

## Text

A `Text_event` holds up to 31 bytes. Longer text, which an on-screen keyboard or
an input method can give in one piece, arrives as several events in a row in the
same poll, each with whole UTF-8 characters. `get_text_event_length()` gives the
length of the first part, also for code that injects text.

## Start failures

`show_start_failure(configuration, reason, advice)` (`start_failure.hpp`) shows a message box of the system with the reason and the
path of the log, and with `Start_failure_advice::graphics_driver` what the Vulkan build needs of the driver. A refusal that a setting
such as `ERHE_VULKAN_DISABLE` caused has no advice. The box is there since a program that a double click started has no terminal. The constructor of
`Context_window` calls it when the window does not open, and the Vulkan device when it finds no driver, no suitable graphics card or
not the features that erhe needs (`doc/erhe/graphics.md` "Device refusal"); the program ends when the box is closed. A headless window, and one whose `device_input` is `ignore`, as scripts and
automated tests use it, shows no box, since nobody would close it. On Android the box is there too, also before a window exists; it has no path of the log, and the advice names the version of
Vulkan and a newer Android. It is called on the thread of `main()`. The other window libraries have none. The Metal
device has no such call: every Mac with macOS 26 has Metal.

`show_start_failure(title, reason)` is for a failure before the window and the log are there. The editor, power_deluxe and bfxr call it when
`erhe::file::enter_program_directories()` fails, so when the files of the program are missing or the directory of the user cannot be written.

## File drop

Files dropped on the window arrive as one `Input_event` of the type
`file_drop_event` for the whole drop, however many files it has, so its
consumer sees which files belong together. `Input_event::file_drop_event`
points to the `File_drop_event`, whose `paths` (at least one, a file or a
folder each, absolute) are in the order the window system gives them; it is set
for this type only and stays valid in copies of the event.
`Input_event_handler::on_file_drop_event()` receives it. SDL brackets the files
of a drop between a begin and a complete event, and the event is made at the
complete one; a drop of text and a drag that leaves the window make none. The
null window reports injected drops only.

## Injected input events

`Context_window::inject_input_event(const Input_event&)` appends an event to
the write buffer of the double-buffered queue, exactly where a backend
callback puts a real one. All three backends (`sdl_window`, `null_window`,
`glfw_window`) implement it identically, so an injected event is
indistinguishable from a real one to every consumer.

- **Ordering.** The write buffer becomes readable at the next
  `poll_events()`, and `get_input_events()` then hands it to
  `Editor::dispatch_input_event`. A caller that injects from inside the tick
  (the editor's MCP server does, after that frame's dispatch) sees its event
  dispatched on the next frame, in every backend. A gesture that must span
  several frames therefore injects one frame's worth per frame; the editor's
  MCP tools do that through a deferred request
  ([../agents/mcp_ui_driving.md](../agents/mcp_ui_driving.md)).
- **The synthesizer callback is a different thing.**
  `set_input_event_synthesizer_callback()` is a single slot that produces
  events during `poll_events()`; `Fly_camera_tool` holds it for its scripted
  input test. Injection does not touch it.
- **Events carry their own state.** `modifier_mask` travels with the event,
  and `null_window` answers `get_cursor_position()` with (0, 0) and keeps no
  modifier state, so an injected button or wheel event is preceded by a move
  event to its position rather than relying on the window's own cursor.
- `Context_window::set_mouse_wheel_direction()` (`Mouse_wheel_direction`
  `normal` or `inverted`) negates both axes of every device wheel step
  before it becomes an input event; injected events are left as they are.
- On macOS the system turns Shift + a vertical wheel step into a horizontal
  scroll; `handle_mouse_wheel_event()` gives it back as a vertical step
  (Shift held, `y` 0, `x` not 0), so a Shift + wheel binding reads `y` on
  every platform.
- Relative-hold consumers (`set_cursor_relative_hold()`, fly camera mouse
  look) read `dx` / `dy` off move events, so an injected move fills them;
  `null_window` ignores the hold request itself.

## Future work
- The GLFW backend compiles with `ERHE_GRAPHICS_API=opengl` only: `glfw_window.cpp` includes `erhe_gl`, and its share context constructor is not declared for another graphics API. Repair it or remove it.
- [plans/hdr_output.md](../plans/hdr_output.md) - HDR window output: verification on an HDR display.
