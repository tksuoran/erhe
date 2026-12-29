# erhe_imgui

Stability: stable

## Purpose
Custom ImGui backend and window management layer for erhe. Provides GPU-accelerated
ImGui rendering via erhe::graphics, a host abstraction that supports multiple
independent ImGui contexts (one per viewport or render target), and a window
management system that tracks, registers, and dispatches input events to ImGui windows.

## Key Types
- `Imgui_renderer` -- GPU rendering backend: manages shaders, buffers, font atlas, texture samplers; renders ImDrawData
- `Imgui_host` -- abstract base (also a `Rendergraph_node` + `Input_event_handler`): hosts an ImGui context; subclassed by `Window_imgui_host` and editor's `Rendertarget_imgui_host`
- `Window_imgui_host` -- concrete host that renders ImGui into the main OS window via swapchain
- `Imgui_window` -- base class for individual ImGui windows; override `imgui()` to draw content
- `Imgui_windows` -- registry/manager: registers windows, dispatches input events, persists visibility state, provides menu entries. A window the persisted state has no entry for is visible unless its constructor calls `Imgui_window::set_default_visibility(Window_visibility::hidden)`. `Window_state_source` chooses the file: `persistent` reads and writes `<config_path>windows.json`, `defaults` reads `<config_path>default_windows.json` and writes nothing
- `Imgui_settings` -- font paths, sizes, scale factor configuration
- `Scoped_imgui_context` -- RAII guard for switching the active ImGui context
- `Finger_mouse` -- the fingers of a touch screen as the ImGui mouse ("Fingers")
- `Input_script` -- plays a JSON list of steps (clicks, text, waits, screenshots) through the window events ("Input script"); `Script_input` injects the events of one gesture
- Helper functions in `imgui_helpers.hpp`: `make_button()`, `make_combo()`, `make_scalar_button()`, `draw_spinner()`, etc.

## Public API
- Create an `Imgui_renderer`, then create `Imgui_host` subclasses (each gets its own ImGuiContext).
- Derive from `Imgui_window` and register with `Imgui_windows` to add UI panels.
- Per frame: `Imgui_windows::begin_frame(frame_index)` -> draw windows -> `Imgui_windows::end_frame()` (copies each host's draw data) -> per host `update_draw_data_textures()` and `render_draw_data(encoder, pass, host.get_draw_data())` -> `next_frame()`.
- `image()` / `image_button()` for rendering GPU textures in ImGui, and `image_polygon()` for the part of an image that a convex polygon covers, which is no item. The ImGui shader blends in linear space: it decodes an sRGB-format texture through the sampler and treats other texels as linear. `Draw_texture_parameters::texel_transfer = Texel_transfer::srgb` names the stored values sRGB-encoded, and the shader decodes them when the format does not (a texture graph target, which holds Material Maker style values).
- `Imgui_windows::set_window_contents_disabled(true)` draws every window's contents inside `ImGui::BeginDisabled()` until cleared (the editor sets it for a running scene save).

## Dependencies
- `erhe::graphics` -- shaders, buffers, textures, render pipeline, ring buffers
- `erhe::rendergraph` -- `Rendergraph_node` base class for hosts
- `erhe::window` -- `Input_event_handler`, `Context_window`
- `erhe::math` -- `Viewport`
- `erhe::dataformat` -- vertex format for ImGui geometry
- External: Dear ImGui, glm, nlohmann_json (the steps of `Input_script`)
- Dear ImGui (`src/imgui`) calls this library back, for `ImGui_ImplErhe_assert_user_error()` and the item hooks. `src/imgui/CMakeLists.txt` links it for that, so that linkers that read static libraries in order find both.

## Notes
- Each `Imgui_host` has its own `ImGuiContext`, enabling multiple independent ImGui viewports (e.g., main window + VR render targets).
- The renderer uses indirect draw calls with a ring buffer strategy for vertex/index/draw-parameter data. Each batch is one `multi_draw_indexed_primitives_indirect`; command `i` reads its clip rectangle, texture and array layer from `draw.draw_parameters[ERHE_PRIMITIVE_INDEX]` and carries `first_instance` `i` where `Device_info::record_indexing` is `Record_indexing::first_instance` (0 under `draw_position`, where `ERHE_PRIMITIVE_INDEX` is the command's position), so both name record `i` (`doc/erhe/graphics.md` "Draw records").
- Font atlas is shared across all hosts.
- A host with a layout ini path (`get_imgui_ini_path()`, `set_imgui_ini_path()`) persists its window positions, sizes and docking there. The host reads the ini itself, right before its first `ImGui::NewFrame()`, from `erhe::file::get_configuration_path()` ([file.md](file.md) "Program directories"). `io.IniFilename` stays null: ImGui would truncate the file, so the host writes it, with `erhe::codegen::save_config_text()`, when ImGui wants it saved and when the host is destroyed. Under `erhe::codegen::Config_persistence::read_only` it is never written.
- The `windows/` subdirectory has reusable utility windows (performance, log, pipeline inspector, graph plotter, framebuffer viewer).
- `draw_spinner(center, radius, thickness, color)` is the indeterminate
  progress spinner: an arc added to the current window's draw list whose start
  angle is a function of `ImGui::GetTime()`. It holds no state and emits no
  ImGui item, so it animates from the draws that are already happening and the
  caller keeps ownership of the layout - a row that spins instead of showing
  its content keeps the height it would have had. It works in every host,
  including the editor's `Rendertarget_imgui_host` (the hotbar in the 3D
  viewport), because each host sets `io.DeltaTime` and renders every frame, so
  nothing has to force a redraw for the animation.

## Clipping

Each ImGui command has a clip rectangle. With `Device_info::use_clip_distance` the vertex
shader clips with `gl_ClipDistance` (`ERHE_HAS_CLIP_DISTANCE`), the scissor is the whole
frame and a batch is one multi-draw. It is the only user of clip distances in the
repository. Metal and desktop OpenGL always have them.

Without it, `render_draw_data()` sets a scissor (`clip_scissor.hpp`), and only a change
of it splits a multi-draw: consecutive commands with the same scissor stay one multi-draw.
With `Record_indexing::first_instance` the batch goes on, so the buffers and the texture
heap stay bound. With `Record_indexing::draw_position` a change splits the batch too,
since the position counts from 0 in each multi-draw. A command whose scissor has no pixel
is left out. The whole frame is the scissor again at the end.

- **Rounding.** The clip distance keeps the pixels whose centers are in the rectangle.
  The scissor has the same pixels: an edge at `e` becomes `ceil(e - 0.5)`, so an edge
  exactly on a center belongs to the pixel after it, as the fill rule of the rasterizer
  has it. The two differ only in the interpolated values of a triangle that the clip
  distance cuts, by the rounding of the driver, and on a turned surface for an edge
  exactly on a center.
- **Turned surface.** The scissor is in pixels of the framebuffer, which is in the
  native orientation of the panel, so `get_clip_scissor()` turns the rectangle as
  `get_clip_rotation()` turns the positions. `erhe_imgui_tests` (`Clip_scissor`)
  compares them for each of the four transforms.
- **`Record_indexing::draw_position`.** The record of a draw is its position in the
  multi-draw, so a changed scissor begins a new batch there, with its own upload of the
  draw list. No device that erhe knows has neither feature.

The origin of the scissor is the top left corner. A framebuffer whose origin is the
lower left one (OpenGL) needs it mirrored before it can take this path.

## Blending

`Imgui_renderer` draws with `Color_blend_state::color_blend_alpha_over`, the
blend of Dear ImGui's own backends: color `SRC_ALPHA, ONE_MINUS_SRC_ALPHA`,
alpha `ONE, ONE_MINUS_SRC_ALPHA`. Destination alpha accumulates coverage, so a
translucent item (text, hover highlight) over an opaque window leaves the pixel
opaque, and the window's own alpha shows through a transparent desktop window
or an XR quad layer. Over a transparent clear the result is premultiplied
color, which is what the swapchain composite alpha (`doc/erhe/graphics.md`
"Swapchain composite alpha") and `erhe::xr::Quad_layer` expect.

## Output transfer

`Imgui_renderer::render_draw_data()` takes an `Imgui_output_transfer`
(`scale`, `transfer`): the fragment shader multiplies the linear color by
`scale`, then applies the sRGB encode for `Output_transfer::shader_srgb` or
the Rec.709 to Rec.2020 conversion and PQ encode for `Output_transfer::pq`
(the draw block's `output_transfer` vec4). The default (scale 1,
`hardware_srgb`) suits `_SRGB` and float render targets, which the
render-to-texture hosts use. `make_imgui_output_transfer(transfer,
sdr_white_level)` sets the scale: the SDR white level for `extended_linear`,
the SDR white level in units of 10000 nits for `pq`, 1 otherwise.
`Window_imgui_host` builds it from `Device::get_surface_output_transfer()`
and the window's `Window_hdr_state` each frame it renders
(`doc/erhe/graphics.md` "Surface output transfer"), and recreates its
swapchain render pass when `Device::get_surface_color_format()` changes. With
a shader encode, blending happens on encoded values instead of linear ones,
which shows only on translucent edges.

## Flow toolbar

`Flow_toolbar` and `Flow_item` (`erhe_imgui/flow_toolbar.hpp`) draw a toolbar
that uses as many lines as the width of its window needs. A menu bar of Dear
ImGui has one line and clips the rest.

- `Flow_toolbar` lives while the toolbar is drawn, at the top of a window
  without `ImGuiWindowFlags_MenuBar`. Its items lie beside each other as in a
  menu bar, `ImGui::BeginMenu()` works in it, and the window's content goes on
  below its last line.
- `Flow_item` lives while one item is drawn, or several that stay together. It
  starts a new line when the item is wider than what is left of the line. The
  width is that of the frame before.
- Outside a `Flow_toolbar`, `Flow_item` does nothing, so a toolbar function can
  be drawn in a plain window too (`Scene_view::viewport_toolbar()` in the
  headset's window).

## Cross splitter (Dear ImGui fork feature)

erhe's Dear ImGui (the in-tree copy `src/imgui/imgui/`, file-identical to the
`erhe` branch of the `tksuoran/imgui` fork, where ImGui changes are made
first) adds a cross-bar splitter for four windows docked as a 2 x 2 grid. It
is generic docking code, independent of erhe.

- The grid is one dock split node whose two children are both split on the
  other axis. `ImGuiDockNodeFlags_CrossSplit` on that node turns its splitter
  (the outer bar) and its children's splitters (the two inner segments) into
  one cross: child 1's split follows child 0's in `DockNodeTreeUpdatePosSize`,
  so the inner segments stay collinear through host resizes and with a
  central node in any cell.
- `DockNodeTreeUpdateCrossSplitter` drives the cross. Dragging an inner
  segment moves both inner segments within the intersection of their limits;
  dragging the outer bar moves it alone; the crossing (grown by
  `WindowsBorderHoverPadding`) is a handle that moves both axes, with the
  ResizeAll cursor. The inner segments highlight together, the handle
  highlights all three bars. `NoResize` / `NoResizeX` / `NoResizeY` disable
  the matching axis.
- The cross is engaged only while all four cells are visible
  (`ImGuiDockNode::IsCrossSplitEngaged()`); otherwise the nodes are plain dock
  nodes and the flag stays set, so reopening a closed window re-engages it.
  The flag follows the child nodes through tree merges
  (`DockNodeMoveChildNodes`).
- The flag is saved in the docking ini as ` Cross=1`.
- API (`imgui_internal.h`): `DockBuilderSplitNodeCross(node_id, outer_axis,
  ratio_outer, ratio_inner, out_ids[4])` builds the grid (leaf ids in
  row-major order) and `DockBuilderSetNodeCrossSplit(node_id, enabled)` sets
  the flag on an existing split node.
- User control: the dock node window menu of the four cells offers "Cross
  splitter"; Metrics > Docking shows a `CrossSplit` checkbox per node.
- Editor default layout: a `Dock_placement` entry (`"_version": 2`) with
  `cross_windows` (four titles: top-left, top-right, bottom-left,
  bottom-right) splits the target's dock node into the grid; see
  `src/editor/editor_default_layout.cpp`.
- Headless verification: the MCP tool `mouse_drag` injects the pointer gesture
  into the editor's window, so the cross is driven the way a user drives it.
  Open a 2 x 2 grid (the editor's four view is one: Window > Open Four View),
  read the four cells' rectangles with `get_imgui_windows`, hide any floating
  window covering the bars (`set_window_visibility`), then
  `mouse_drag {from: [crossing], to: [elsewhere], frames: 12}` and read the
  rectangles again: both columns and both rows change together, the cells of
  one column keep one width and the cells of one row keep one height, which is
  the inner segments staying collinear. `capture_screenshot` shows the same
  thing as pixels.

## UI scale

A change of the UI font size zooms the whole desktop UI. A program opts in
with `Window_imgui_host::enable_ui_scaling(style_font_size)`: the style of the
context, as it is at the call, is for a UI font of that many pixels. The editor
and power_deluxe in desktop mode do so (16 pixels); bfxr scales its style itself, so
it does not opt in and `on_font_config_changed()` changes only its text. The effective size is `Imgui_renderer::get_ui_font_size()`, the font size
of the settings times the scale of the display, so both changes take the same
path.

- **Style.** The host keeps the style of the opt-in and makes the scaled one
  from it at each change (`make_scaled_style()`, `ImGuiStyle::ScaleAllSizes()`),
  before `ImGui::NewFrame()`. Lines of one pixel stay one pixel at a scale
  below 1. At scale 1 the style is the base style, unchanged. Colors keep their
  present values; other edits of the style editor last until the next change.
- **Layout.** `Imgui_renderer::on_font_config_changed(settings, layout_scaling)`
  takes `Layout_scaling::scale` for a change the user sees, and `keep` (the
  default) when the layout has the size of the font already or comes from the
  layout file, as at a start.
- **The layout file** has the font size of its layout, `[UiFont][Layout]` with
  `Size=<pixels>`. When it is another one than that of the program, the layout is
  scaled in the first frame, so a committed layout fits every display. A file
  without the entry is taken as it is.
- **How.** `Ui_layout_scaler` stores the layout before the change and applies the factor
  to it in the next frame, right before `ImGui::DockSpace()`.
- **An edit of many steps** is enclosed in `begin_layout_scaling()` and
  `end_layout_scaling()`: every step scales the layout stored at the begin, so a
  drag to another size and back restores it exactly. Without them each change
  scales the layout as it is.
- **Docked panels.** A dock node beside the central node gets the factor times
  its size on the split axis (`ImGuiDockNode::SizeRef`), and the central node
  the rest. The central node keeps a quarter of the dockspace per axis, or its
  own size when that is smaller: all panels of that axis then get the same
  smaller factor. Splits without the central node below them, and a cross
  splitter grid that holds it (a four view), keep their proportions.
- **Floating windows** get the factor times their size, at most the main
  viewport below the menu bar, also those that are closed. The free space
  around a window is divided as before, so all of it stays in the viewport and
  a window at an edge stays there.
- **Sizes in the code of a window** multiply with `Imgui_host::get_ui_scale()`,
  as `Imgui_window::begin()` does with the size limits of the window (the
  editor: `App_settings::get_ui_scale()`). Resizable fixed columns of ImGui
  tables follow the font by themselves (`ImGuiTable::RefScale`).
- Rendertarget hosts do not scale their style or layout.

## Input routing

Every input event goes to the `Imgui_host` first, then to the application
(`erhe::commands` in the editor) unless the host marks it handled. The host
marks a mouse event handled when `io.WantCaptureMouse` holds, and a key, text
or char event when `io.WantCaptureKeyboard` holds - except while one of its
windows requests that input: a window whose `want_mouse_events()` /
`want_keyboard_events()` returns true makes the host pass the events through
to the application too (`Imgui_host::want_capture_mouse()` /
`want_capture_keyboard()`). The editor's viewport windows request input this
way, so that the 3D view gets the pointer and the keys while the pointer is
over it. An open combo or menu does not set `io.WantCaptureKeyboard`; the host
marks an Escape press handled while one is open (`Imgui_host::is_popup_escape()`),
since Dear ImGui closes it with that key.

- **An interaction keeps the input until it ends.**
  `is_input_owned_elsewhere(window)` (`imgui_helpers.hpp`) is true while Dear
  ImGui is in the middle of an interaction that `window` does not own: an
  active item submitted outside `window` and its child windows (a drag field
  being dragged, a text field being edited - it stays active after its click
  until Enter, Escape or a click elsewhere - a window being moved), or a mouse
  button held since a press outside `window`'s rectangle. Popup and dock
  hierarchies are not crossed.
  `Imgui_windows::draw_imgui_windows()` honors a window's
  `want_mouse_events()` / `want_keyboard_events()` only while
  `Imgui_window::is_input_owned_elsewhere()` (the predicate as of the window's
  last `end()`) is false. So typing into a text field of one window with the
  pointer over a viewport edits the text and does not reach the viewport's
  key bindings; a drag that started in another window and moves over a
  viewport stays that window's drag, its release included.
- **The request lags one frame.** Requests are collected while the windows are
  drawn and apply to the events the next frame delivers. The event that ends
  an interaction (the button release, Enter) is therefore still routed by the
  request made while it was in progress, and stays with ImGui; the window gets
  the input from the following frame on.
- `Imgui_renderer::is_value_edit_open()` is true while a widget of any host is
  held or focused and has changed its value since it became active.
- A window with finer-grained needs calls `is_input_owned_elsewhere()` itself
  with the window that holds its interactive area. The editor's
  `Viewport_window` does so for its child window, and lets an ImGui drag and
  drop over the viewport drive its hover (for the drop preview) without
  requesting input (`doc/editor/windows.md`).

## Windows with fixed places

A program that places its windows itself (power_deluxe in touch mode) constructs `Imgui_windows` with `Window_state_source::none`: every window starts hidden, and neither `windows.json` nor the layout file of ImGui is read or
written. `Window_imgui_host::set_root_window(Root_window::none)` leaves out the menu bar, the dock space and the status bar, and turns docking off. Such a window calls
`clear_initial_placement()` and places itself in `on_begin()`. `Imgui_window::on_visibility_change()` tells a window that it was shown or hidden.

## Fingers

`Window_imgui_host` handles the finger events of the window
([window.md](window.md) "Fingers") with `Finger_mouse`
(`erhe_imgui/finger_mouse.{hpp,cpp}`). The down event decides whose the finger
is, and it stays so until the finger is gone:

- **The application's**: it went down inside a window whose
  `Imgui_window::want_finger_events()` is true (false unless overridden) and not
  on its scroll bar, or beside every window. The host leaves all of its events
  unhandled and ImGui does not see it. A child window belongs to its root
  window, so an item laid over such a window needs a window of its own.
- **ImGui's**: everywhere else, and anywhere while a popup is open, since a tap
  beside it closes it. The host marks all of its events handled. The first of
  these fingers is the ImGui mouse with its left button and
  `ImGuiMouseSource_TouchScreen`; another one that goes down before it is lifted
  does nothing.

`Input_event::handled` is thus the owner of the finger for whoever reads the
events after `Imgui_windows::process_events()`.

The host gives ImGui one step in each frame: the position, the press, the
motions (only the newest), the release at the position and then the position
taken away, so that an item is hovered before it is pressed and nothing is
hovered afterwards. A tap is therefore never lost, however short, and its press
comes one frame after the finger. A canceled finger takes the position away and
releases in the same frame, so no button acts and a slider keeps its value.

A finger can rest on an item as long as it wants: a button, check box or combo
acts when the finger is lifted on it, as on Android. An item with a meaning of
its own for a long press (a finger that stays within 8 dp of where it went down
for 0.5 s, the values of the recognizer, [window.md](window.md) "Gestures")
calls `set_item_takes_long_press()` after itself; the lift after a long press is
then a canceled release, which does not click it. A button with
`ImGuiItemFlags_ButtonRepeat` repeats while the finger is down.

### Drawing on demand

The steps are used up by frames. A program that does not draw all the time asks `Window_imgui_host::get_time_to_next_frame()` after each frame and each `process_events()`: 0 when a finger is
down or has steps left, when ImGui has input that waits, or when an item recording is requested; the time to the next change of the text cursor while a text field is active; nothing otherwise.

- The time of ImGui stands still between two frames. `Finger_mouse` adds the time since the last one (`set_pending_time()`), so a tap after a long rest is no long press.
- An update without a frame drops the steps that wait and puts one cancel in their place (`on_frame_missed()`): a tap acts in the next frame or not at all, never later on what is there then. A finger that is
  still down does nothing until it is lifted.

### Scrolling by drag

A finger that goes down in the scrolled part of a window that can scroll (not on
its title or scroll bar), or of a child of one, is not pressed at once. What
happens first decides, once, whose it is:

- **It is lifted**: press and release, a click.
- **It rests for 0.5 s**: it is pressed, and the item has it (a long press).
- **It moves further than 8 dp**, mostly sideways over an item that takes typed
  input (a slider, a drag field, a text field, which drag sideways): it is
  pressed where it went down, and the item has it.
- **It moves further than 8 dp over an item that said so**: a widget that
  drags up and down as well calls `set_item_takes_drag()` after its item (the
  envelope graph of bfxr), and has the finger in every direction.
- **It moves further than 8 dp otherwise**: it scrolls, by the whole way of the
  finger, and is never pressed, so no item is clicked, dragged or left active.
  The window is the innermost one under the finger that can scroll along the
  larger direction of the motion and has room left in it, else the innermost one
  that can scroll along it. A popup does not pass the finger on to the window
  that opened it. When none can scroll that way, the item has the finger.

A window that can not scroll leaves the finger to its item: it is pressed one
frame after it went down. Which items take typed input `Finger_mouse` learns
from `Imgui_item_recorder::watch_hovered_item()` in the frame that first shows
ImGui the pointer (`ImGuiItemStatusFlags_Inputable`; `VSliderScalar()` does not
set it). There is no coasting after the lift.

## Presses within one frame

ImGui processes its input queue at `ImGui::NewFrame()`. Without
`io.ConfigInputTrickleEventQueue` a press and its release in one frame cancel
each other out: a click on a slow frame, or a key of an on-screen keyboard, is
lost. With it, ImGui spreads the queue over frames, but it also takes only one of
a motion and a wheel step per frame, and a headset controller sends both in every
frame, so the queue grows and the pointer falls behind. Each host therefore calls
`update_input_trickling()` right before `ImGui::NewFrame()`: trickling is on for
a frame whose queue changes the same button or the same key twice, and off for
all others, which take the whole queue.

## Input script

`Input_script` (`erhe_imgui/input_script.{hpp,cpp}`) plays a JSON list of steps
in a program that runs without a person. The program calls `update()` once per
frame before the window polls its events, ends when `is_finished()`, and
reports `has_failed()`. Mouse and keyboard steps are gestures of
`Script_input`, which injects window events like those of a user, spread over
frames. The steps of fingers inject finger events ([window.md](window.md)
"Fingers"), whatever `touch_input` is, and each waits 0.35 s of ImGui's time after
the finger before it, so that only `count` makes a double tap. A step waits until
what it needs is there, at most `timeout_s` seconds (30 unless the step has
another value). The log category
`erhe.imgui.input_script` names each step at level `info`, and the reason at
level `error` when one fails.

| Step | Does |
| --- | --- |
| `{"wait": {"<condition>": <value>}}` | Waits for all of the conditions. `item` (as in `click`) is an item that is shown and enabled; the program adds others |
| `{"click": {"item", "window", "index", "across"}}`, `{"click": "<item>"}` | Left click on an ImGui item by the label it shows, in its middle or at the part `across` of its width (0 to 1) |
| `{"enter": {"item", "window", "index", "text"}}` | Replaces the text of a field; the log has the text |
| `{"drag_item": {"item", "window", "index", "by"}}` | Drags from an item to the right by this many pixels, for a number field |
| `{"paste": {"item", "window", "index"}}` | Replaces the text of a field with the clipboard |
| `{"save_clipboard": "<path>"}`, `{"load_clipboard": "<path>"}` | Writes the clipboard to a file, or the text of a file to the clipboard; a headless window has a clipboard of the process |
| `{"tap": {<place>, "count", "cancel"}}`, `{"tap": "<item>"}` | A finger goes down and up, `count` times (1). The place of a finger is an item, as in `click`, or `"x"` and `"y"` in pixels of the window; a program adds others with `find_place()`. With `"cancel": true` the system takes the touch away in place of the lift, in this and the next three steps too |
| `{"long_press": {<place>, "cancel"}}` | A finger that stays down for 0.6 s |
| `{"drag_finger": {<place>, "by": [x, y], "cancel"}}` | A finger that goes down at the place and moves by these pixels |
| `{"pinch": {<place>, "scale", "by": [x, y], "cancel"}}` | Two fingers with the place in their middle, whose distance is multiplied by `scale` while the middle moves by `by` (0, 0) |
| `{"wheel": <steps>}` | Turns the mouse wheel where the pointer is |
| `{"key": "<name>"}` | A key by the name of `erhe::window::c_str(Keycode)`, for example `space`, `keypad 8`, with any of `ctrl+`, `shift+` and `alt+` before it, for example `ctrl+s`; `ctrl` is what ImGui takes for it, Cmd on macOS |
| `{"hold_shift": true}` | Presses Shift and holds it until `false` releases it |
| `{"drop_files": ["<path>"]}` | Drops these files on the window, all in one drop; a relative path is made absolute |
| `{"screenshot": "<path>"}` | The window as a PNG file, by `Context::write_screenshot` of the program; `Device::capture_last_frame()` needs a headless window |
| `{"run": "<path>"}` | Waits for the file and plays its steps next |
| `{"quit": true}` | Ends the script |

A program with steps of its own derives from `Input_script` and overrides:

- `run_step()`: runs its own steps and passes the others to the base, which
  fails the script for a name it does not have. It is called each frame until
  it returns `done` or `failed`; `m_phase` is 0 at the start of a step, and
  `m_status` is the reason given when the step fails or its time is over.
- `is_condition_met()`: the same for the conditions of `wait`.
- `is_ready()`: false, with `m_status` set, while no step may go on.

Steps find items in a frame recorded on request ("Item recorder").
`find_item()` gives the place of an item that is shown, enabled and has stayed
in place for a frame. `list_items()` gives the window and the label of every
item of the recorded frame, also of the clipped and, with
`Item_filter::disabled`, only of the disabled ones, so it tells whether an item
exists. `list_item_rects()` gives for every item of the recorded frame its
window, label, id, place in pixels and size in dp. `power_deluxe` is the example (`src/power_deluxe/script/input_script.cpp`).

## Item recorder

`Imgui_item_recorder` (`erhe_imgui/imgui_item_recorder.{hpp,cpp}`) records
what Dear ImGui submitted in one frame, which is what the editor's
`get_imgui_*` MCP tools read
([../agents/mcp_ui_driving.md](../agents/mcp_ui_driving.md)).

- **Hooks.** Dear ImGui reports every item to four extern functions -
  `ImGuiTestEngineHook_ItemAdd`, `ImGuiTestEngineHook_ItemInfo`,
  `ImGuiTestEngineHook_Log` and `ImGuiTestEngine_FindItemDebugLabel` - when
  `IMGUI_ENABLE_TEST_ENGINE` is defined and `ImGuiContext::TestEngineHookItems`
  is true. `imgui_item_recorder.cpp` supplies the four; the `imgui_test_engine`
  library, one other implementation of them, carries its own non-MIT license
  and erhe does not use it.
- **The definition is PUBLIC on the `imgui` target**
  (`src/imgui/CMakeLists.txt`). It decides whether `imgui_internal.h` declares
  the hook functions and the `ImGuiItemStatusFlags_Openable` / `Opened` /
  `Checkable` / `Checked` / `Inputable` enumerators, so every translation unit
  that includes the headers must agree on it.
- **A watched frame** (`watch_hovered_item()`, "Scrolling by drag") records
  nothing and tells only about the item under the pointer.
- **Recording is on request.** `Imgui_host::request_item_recording()` sets
  `TestEngineHookItems` for exactly the next `NewFrame` .. `Render` and clears
  it after, and the recorder keeps that frame's records until the next
  request. With the flag false Dear ImGui calls no hook at all, which
  `get_imgui_hosts`'s `hook_calls_total` shows. The record vector and the
  label arena are cleared with their capacity kept, so a recorded frame
  reaches a high-water mark and stops allocating.
- **Visibility is recorded at ItemAdd.** Dear ImGui calls the ItemAdd hook
  before it sets `ImGuiItemStatusFlags_Visible`, and some widgets (a combo
  box) never report ItemInfo, so the ItemAdd hook applies ItemAdd's own
  clipping test (the item rectangle against the window clip rectangle) and
  records the result; an ItemInfo that follows replaces the status flags.
- **Text lines are recorded through `recorded_text()`.** Dear ImGui reports
  no item without an ID, so a `TextUnformatted` line is not recorded.
  `erhe::imgui::recorded_text(text)` draws the same line and, on a recorded
  frame, records it with an ID hashed from the text in the current ID stack,
  the line's rectangle and the text as its label; equal lines of one window
  share the ID as separate records. The record carries its own clip test
  (`Item_record::has_clip_test`), so a `visible_only` query drops a clipped
  line. On other frames it costs one branch.
  Text that a verify script asserts on goes through it. Inside a widget that
  names its items (`set_recorded_item_labels()`, a Properties row) the line
  takes the widget's name; with `Recorded_text_name::widget_and_text` it is
  named `<label>.<text>`.
- **Clipped items are recorded in full.** For the recorded frame the host
  sets `ImGuiContext::ItemUnclipByLog` (restoring its previous value after),
  the switch Dear ImGui's log capture uses: a widget outside its window's clip
  rectangle is then submitted like a visible one, so it reports its label and
  its real rectangle, without `ImGuiItemStatusFlags_Visible`. Drawing stays
  clipped by the draw list, and `ImGuiListClipper` still skips the rows it
  virtualizes, and `Begin()` still skips the items of a child region
  scrolled wholly out of its parent (only a log capture, `LogEnabled`,
  submits those). This is what lets an item scrolled out of view be found and
  scrolled to (`imgui_scroll_to_item`).
- **One recorder per `ImGuiContext`**, owned by the `Imgui_host` that owns
  the context; the hooks find it through a registry keyed by context.
- **The first non-empty label wins.** A widget built out of another one
  reports twice - a menu is a `Selectable("")` reporting an empty label and
  `BeginMenu()` then reports the menu's name for the same id - so a recorded
  name is not overwritten and an empty one gives way.
- **Naming an item erhe draws itself.** `set_item_debug_label()` names the
  item submitted last; `set_recorded_item_labels(first_index, label)` names a
  run of items bracketed with `get_recorded_item_count()`, giving a single
  item the label and several the `.x` / `.y` / `.z` / `.w` / `.<position>`
  component suffixes. An item given a role with `set_item_debug_role()` is
  named `<label>.<role>` instead and takes no position (the reference field
  names its picker arrow `pick`, its select and clear buttons `select` and
  `clear`, so the value button alone takes the row's name). It names only the items of the window current when it
  is called (the row's window), so a popup the widget opened - a combo's
  list - keeps its entries' own labels. `is_item_recording()` guards building the text. Item
  tree rows and property rows use these. `set_recorded_item_value(first_index,
  value)` gives such a run the value its widget shows, which Dear ImGui does
  not report (`Imgui_item_recorder::get_value()`).
- **Threading.** Every ImGui context erhe creates is driven from the main
  thread in the editor's M2 phase (`doc/editor/editor.md` "Frame phases and
  the render thread") - `Imgui_windows::begin_frame` / `draw_imgui_windows` /
  `end_frame`, `ImGui::NewFrame` .. `ImGui::Render`, for the desktop host and
  for every `Rendertarget_imgui_host` alike - so the registry and the records
  need no synchronization. The draw data is consumed on the render thread in
  R: each host's `execute_rendergraph_node` calls
  `Imgui_renderer::update_draw_data_textures` (recording into the frame
  command buffer) and `render_draw_data`, which asserts the render thread and
  the `r_render` phase. Work a window or menu must not do inside the ImGui
  iteration (creating windows or rendergraph nodes, recording GPU work,
  blocking loads) goes through `Imgui_windows::queue()`; `draw_imgui_windows`
  does not run the queue, the application calls `Imgui_windows::flush_queue()`
  where that work is safe (the editor: the start of M2, so an operation
  queued in frame N runs in frame N+1 before anything is prepared or
  rendered).
- **The draw data R renders is a copy.** `Imgui_windows::end_frame` calls
  `Imgui_host::copy_draw_data()` for every host right after its
  `ImGui::Render()`: `Imgui_renderer::copy_draw_data` first turns the
  context's texture requests (`ImTextureData` create / update / destroy,
  the font atlas pages) into `Imgui_texture_request` entries - the
  `Imgui_texture` object exists at once, so ImGui gets its id and status OK
  in the ImGui phase, the pixel rows are copied into the request, and the
  render thread creates the GPU texture and uploads - then deep-copies the
  `ImDrawData` (display position, size and framebuffer scale, every draw
  list's vertices, indices and commands, flattened into owned vectors with
  per-list ranges, `Imgui_draw_data_copy`) into the host's slot for the
  ImGui phase's device frame (`Imgui_renderer::begin_frame(frame_index)`).
  The vectors are cleared and refilled, so the copies reach a high-water
  mark and stop allocating. Copied commands carry the resolved texture id
  and no `ImTextureData` pointer; callbacks are not supported (the hosts
  install none; `copy_draw_data` verifies it). A host that rendered nothing
  leaves its slot stamped and not valid.
- **R reads only the copy of its frame.** A host node calls
  `Imgui_renderer::wait_for_draw_data()`, then
  `update_draw_data_textures()` (runs, in order, the queued texture
  requests of the frame it records and earlier; the first host node of the
  frame runs them) and `render_draw_data(encoder, pass,
  get_draw_data())`. `Imgui_host::get_draw_data()` picks the slot of the
  role-keyed `Device::get_frame_index()` and verifies it was filled for
  that frame. No ImGui context is made current and the `Imgui_renderer`
  mutex is not taken in R, so the next frame's `NewFrame` .. `Render` may
  run while this frame renders.
- **Texture references are per frame.** `image()`, `image_button()` and `image_polygon()` push
  the reference into the slot of the ImGui phase's frame; the first
  `render_draw_data()` of that frame moves them into the retained set (the
  references of the frame drawn last), and the displaced ones are released
  in `next_frame()`, outside `Rendergraph::execute()`. A texture R creates
  or replaces is passed as a reference R resolves (a `Rendergraph_node`
  resolves its output), never read in the ImGui phase.

The tool vocabulary the MCP server exposes over this
(`get_imgui_items`, `get_imgui_item_rect`, `imgui_click`, `imgui_hover`,
`imgui_scroll`, annotated screenshots) comes from
[SaloQT/imgui-mcp](https://github.com/SaloQT/imgui-mcp) (MIT). That project is
a standalone UI design tool: it spawns its own SDL2 + OpenGL renderer process
and records rectangles only for the widgets it declared itself, with no
embedding API and no hook into a host application's ImGui calls, which is why
erhe implements the hooks itself instead of depending on it.
