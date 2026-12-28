# Driving the editor user interface over MCP

Stability: mostly stable

Run-book for an AI coding agent that needs the editor's interactive entry
points - menus, docking, property rows, viewport gestures, tool handles -
rather than its scene-scripting tools. The tools live in
`src/editor/mcp/mcp_server_ui.cpp`, their schemas in
`config/editor/mcp_tools.json`, and the server itself is described in
`doc/agents/mcp_server_usage.md`.

Reach for these tools to exercise and verify UI behavior. Set a parameter a
scene-scripting tool exposes with that tool instead; see
[mcp_api_guidelines.md](mcp_api_guidelines.md).

## The loop

1. **Inspect.** `get_imgui_windows` for the window set and their rectangles,
   `get_imgui_items` for what one frame submitted, `get_viewports` for the 3D
   views, `get_transform_handles` for the gizmo.
2. **Resolve.** `get_imgui_item_rect` turns a window plus a label into a
   rectangle and a center, or take `center_x` / `center_y` straight off a
   `get_imgui_items` entry.
3. **Act.** `imgui_click` / `imgui_hover` / `imgui_scroll` resolve and act in
   one call; `mouse_click` / `mouse_drag` / `mouse_wheel` / `key_press` /
   `type_text` act at coordinates.
4. **Confirm.** `capture_screenshot` (optionally with
   `annotate_imgui_items`), and the ordinary queries - `get_selection`,
   `get_item_properties`, `get_node_details`, `get_four_views` - for the state
   the gesture was supposed to change.

## Coordinate space

One space throughout: editor window pixels, origin at the top left, the space
a `capture_screenshot` PNG is in. `get_viewports`, `get_imgui_windows`,
`get_imgui_items`, `get_imgui_item_rect` and `get_transform_handles` all
report rectangles in it, and every `x` / `y` argument takes it.
Dear ImGui floors the pointer position to whole pixels each frame, and the
viewport tools read that floored position: a pointer argument of 1642.49
acts at 1642. Aim gizmo presses and drag ends at integer points, and probe
those same points with `probe_points`.

## Addressing an item

- `set_window_layout` sets the dock layout a script needs: it shows exactly
  the windows its placements name, docked as they state (the form of
  `config/editor/default_layout.json`), and hides the rest, so no window
  floats over a viewport at any editor window size. `set_window_visibility`
  shows or hides one window where it is.
- `window` is optional. Give it to disambiguate; omit it to search every
  window of the host, which is how a menu popup is reached (ImGui names those
  itself, `Window###Menu_00`).
- A window is named by the name or the `display_name` `get_imgui_windows`
  reports, and naming a window also reaches the items of its child regions (a
  scrolling region is a child window).
- `label` is the label as shown, or the raw label with its `##id` part.
  `display_label` is the shown part; matching accepts either spelling.
- `index` picks between items sharing a display label in one window, numbered
  in submission order the way `get_imgui_items` numbers them. It counts only
  the items the `visible_only` rule kept, so it shifts when a matching item
  scrolls out of view - address a row by `id`, or by its position in the
  `get_imgui_items` list, when several rows share a label.
- `id` (the ImGui id `get_imgui_items` reports) addresses an item exactly.
- An unresolvable or ambiguous selector is an error naming what it found.
- A recorded frame submits clipped items too (`doc/erhe/imgui.md` "Item
  recorder"), so `get_imgui_items` with `visible_only` false lists items
  scrolled out of view, with their labels. The actions aim at visible items
  only: scroll a clipped one into view with `imgui_scroll_to_item` first. An
  item in a collapsed section, a closed window, or a child region scrolled
  wholly out of its parent is not submitted at all: scroll the parent to the
  child region first. Items sharing a label without a `PushID` share one
  ImGui id, and only the first of them can be scrolled to.
- Only the desktop host is driven by `imgui_click` / `imgui_hover` /
  `imgui_scroll`. A rendertarget host (the hotbar and the other ImGui surfaces
  drawn into the scene) is inspected with the queries and driven through the
  viewport pixels that show it.

## How an item gets a label

Dear ImGui reports the label it was handed. A widget that draws its own text
hands ImGui `"##something"` and would be recorded unnamed, so erhe names it:

- `erhe::imgui::set_item_debug_label(label)` names the item submitted last
  (an item-tree row does this with the name it draws).
- `erhe::imgui::set_recorded_item_labels(first_index, label)` names a run of
  items, bracketed by `erhe::imgui::get_recorded_item_count()`. A property row
  does this with the name the row shows: one widget takes the row's name,
  several take `<name>.x`, `<name>.y`, `<name>.z`, `<name>.w` and
  `<name>.<position>` past the fourth, so `Translation.x` is one drag field.
- `erhe::imgui::set_item_debug_role(role)` gives the item submitted last a
  role within its widget; the run naming then names it `<name>.<role>`, and
  it takes no position. A reference row (an object property such as Pole
  Target) is `<name>` for its value button, `<name>.pick` for the picker
  arrow, `<name>.select` and `<name>.clear` for its buttons; the list the
  picker opens is a popup window whose entries carry the item names.

Both cost one branch in a frame nobody asked to record, and both build their
text only while `erhe::imgui::is_item_recording()` holds. When a widget turns
out to be unaddressable, name it at the place it is submitted with one of
these rather than clicking at a guessed offset. See
[../erhe/imgui.md](../erhe/imgui.md) for the recorder.

## Tools

| Tool | Arguments | What it does |
| --- | --- | --- |
| `get_imgui_hosts` | - | The ImGui contexts (desktop host, rendertarget hosts): name, default flag, whether it renders, display size, window count, whether it holds a recorded frame, `hook_calls_total` |
| `get_imgui_windows` | `host` | Windows of one host: name, `display_name`, id, rectangle, active / hidden / collapsed / child / docked / `dock_id` / focused |
| `get_imgui_items` | `host`, `window`, `label_contains`, `visible_only`, `limit` | Items of one recorded frame: id, `label`, `display_label`, window, rectangle and center, `index`, status (`visible`, `hovered`, `active`, `edited`, `checkable`, `checked`, `openable`, `opened`, `inputable`, `disabled`), and `value`, the value its widget shows, where the widget gives it (the rows of graph node inputs, linked rows of Node Properties). Reports `total` matched and the first `limit`. A text line drawn with `erhe::imgui::recorded_text()` is an item labelled by its text; a tooltip is its own window, so query it without `window` |
| `get_imgui_item_rect` | `host`, `window`, `label` \| `id`, `index`, `visible_only` | One item's rectangle, center, status and `match_count` |
| `imgui_click` | item selector, `button`, `modifiers`, `double` | Resolve, then click the item's center; returns `target` |
| `imgui_hover` | item selector, `modifiers` | Resolve, then leave the pointer on the item's center; returns `target` |
| `imgui_scroll` | `window` \| item selector, `dx`, `dy`, `modifiers` | Resolve, then turn the wheel over it; positive `dy` scrolls up |
| `imgui_scroll_to_item` | `host`, `window`, `label` \| `id`, `index`, `align` | Find the item - clipped items included - and have Dear ImGui's `ScrollToItem()` scroll its window (and parent windows) to it; returns the item after the scroll and `before`. `align`: `nearest` (default, no scroll when already in view) or `center`. Any host. Over three recorded frames |
| `mouse_click` | `x`, `y`, `button`, `modifiers`, `double` | Move, settle, press and release without moving |
| `mouse_drag` | `from`, `to`, `button`, `modifiers`, `frames`, `hold` | Move to `from`, settle, press, `frames` interpolated moves carrying `dx` / `dy`, release at `to` unless `hold` |
| `mouse_release` | `button` | End a held drag where the pointer is |
| `mouse_wheel` | `x`, `y`, `dx`, `dy`, `modifiers` | Move, settle, turn the wheel; positive `dy` zooms in over a viewport |
| `key_press` | `key`, `modifiers`, `hold_frames` | Press a key with its modifiers, hold, release. `key` is an `erhe::window::Keycode` by name (`z`, `left shift`, `Key_f5`; case and `_` insensitive) or value |
| `type_text` | `text` | UTF-8 text events to whatever holds keyboard focus, one 31-byte chunk per frame |
| `inject_input_events` | `events` | The raw form: `erhe::window::Input_event` values with a `frame` offset each. Field names are the `*_event` member names; `modifiers` is a list of `ctrl` / `shift` / `super` / `menu`; the Ctrl of an ImGui widget is `super` on macOS, `IMGUI_CTRL` of `scripts/erhe_mcp.py` names it |
| `wait_frames` | `frames` | Return after that many frames (an integer 1 - 3600); each frame counts as progress, so only a single frame longer than 5 s expires it |
| `get_input_state` | - | Pointer position, held buttons, modifier mask, whether cursor-enter / focus were sent, whether the editor ignores the user's input (`automated_test_mode`), the stepping gesture if one runs, the active tool (`active_tool`: `brush`, `move`, `rotate`, `scale`, `selection`, `paint`, `material_paint`, `weight_paint`, `physics`, `foliage_paint`, `terrain`, `navigation_paint` or `travel` (the OpenXR headset's travel tool); null when none), the active mouse command (`active_mouse_command`) the scene of the last hovered viewport (`last_hovered_scene`) and of the viewport the pointer is over now (`hovered_scene`, null when none) |
| `set_automated_test_mode` | `enabled` | Ignore the user's own mouse, keyboard and controllers, or accept them again; injected input works either way ([editor_runs.md](editor_runs.md) "Automated test mode"). The injected pointer enters the window anew after a switch |
| `set_active_tool` | `tool` (required; null for none) | Makes the named tool the active (priority) tool, as the hotbar does, or none with null; returns `active_tool`. As with the hotbar, the Move, Rotate and Scale tools show their gizmo part while active and hide it when another tool becomes active (`set_gizmo_visibility` gives the parts back); the Selection tool clears the selection when it loses priority, and the Brush tool ends its kit mode and drops its active brush. A script that changes the tool records `active_tool` first and gives it back with this |
| `get_transform_handles` | `viewport`, `probe_points`, `handles`, `handle_values`, `search` | Per shown gizmo handle, a window point that picks it (a point on the handle's geometry: the whole window pixel a press there lands on and its 8 neighbours at max(grid step, 2 px) must pick the handle; else the deepest sample of an 81 x 81 grid of picks; `search: grid` takes the grid for every handle), the world point under it, its name and `handle_value`, and for a rotate ring `ring_axis` (the world axis it turns about) and `euler_gimbal`; plus the gizmo anchor and radius. `probe_points` adds `probes`: the handle each given window point picks and, when it picks one, the world point the press grabs. `handles: false` skips the handle search (empty `handles`) when only the probes or the anchor are wanted. `handle_values` names the handles to search for and report; a drag of one handle passes it, since a handle hard to aim at (a plane seen nearly edge-on) otherwise costs the grid, about 1 s in a Debug build. Needs a selection |
| `get_transform_rotation` | - | What the Transform window's Rotation group shows: representation, Euler order, the Euler angles in degrees as displayed, and the quaternion. The values these widgets show are not in `get_imgui_items` |
| `capture_screenshot` | `path`, `annotate_imgui_items`, `annotate_window`, `annotate_limit` | The frame as a PNG; with annotation, numbered magenta rectangles over the recorded items and the number -> item table |

## Standing rules

- **Separate clicks stay single clicks.** ImGui takes a press within
  `io.MouseDoubleClickTime` (0.30 s) and `io.MouseDoubleClickMaxDist` (6 px) of
  the previous press of that button as the next click of a chain - a double
  click, which opens a drag row's text input. The first press of
  `mouse_click`, `imgui_click` and `mouse_drag` is held, a whole frame at a
  time, while ImGui's own click state says it would chain; the rest of the
  gesture follows it unchanged (`get_input_state` reports the held frames).
  On the deterministic clock the hold lasts the same number of frames on
  every run. The check reads the desktop window host's ImGui context, which
  the injected window events reach; a rendertarget host keeps its own click
  state. `double` presses its second click at once, so it chains;
  `inject_input_events` is injected as given.
- **A request expires 5 s after its last progress**, on the deterministic
  clock after 10 minutes, so that a check does not depend on the speed of the
  machine (the limits below are those of an interactive session). A queued MCP request
  that is not answered within 5 s of its last progress is dropped and
  answered "Request timed out". A request that advances frame by frame -
  `wait_frames`, an input gesture while it injects events or holds a press as
  ImGui's time moves on, `drag_selection` and `physics_drag` at each applied
  step - counts each frame as progress, so it may take longer
  than 5 s in all as long as no single wait between its frames does;
  one that stops progressing (a frame that skips ImGui's NewFrame keeps a
  held press from ending) expires 5 s later. A gesture that ends early drops
  its remaining events and releases the buttons and keys it holds (logged as
  "`<tool>` ended after N of M events"); a `drag_selection` that ends early is
  cancelled and a `physics_drag` lets its body go. A gesture goes on while a
  scene save runs. A request
  does not expire while its handler runs: one call that takes longer than
  5 s in a single frame (placing a whole kit catalog in a Debug build) is
  answered when it is done, so a request is either answered or leaves the
  editor state unchanged.
- **A wait is a frame count, not a sleep.** `wait_frames` returns after the
  given number of frames; a script that waits for something no MCP query
  reports (a log line) reads it again after each `wait_frames`.
- **A click does not move.** A move between press and release makes the
  gesture a drag, and an `erhe::commands` click binding then never fires. The
  gesture tools keep the pointer still across a click; a hand-built
  `inject_input_events` sequence must too.
- **The pointer keeps its place between gestures.** A gesture that starts
  where the pointer is sends no move. The place is the one ImGui has: when
  the window loses the pointer or the focus (a minimize) or the user moves
  the mouse, `get_input_state` reports the pointer as not `known` and the
  next gesture moves it again.
- **Put the pointer over a viewport before a viewport key command.** Keyboard
  commands reach `erhe::commands` only while ImGui does not capture the
  keyboard. `mouse_click` inside the viewport rectangle first, then
  `key_press`.
- **Let the pointer settle.** Hover is computed once per frame from the
  pointer position, so a press acts on the previous frame's hover. The
  gesture tools spend three frames on this before a press or a wheel event
  (`c_pointer_settle_frames`); a raw event list must leave the same room.
- **One gesture at a time.** A second gesture call while one is stepping is an
  error. `get_input_state` reports the gesture that runs.
- **A gesture spans at most 120 frames** (`c_max_frame_offset`), because one
  deferred pass costs an editor frame and the MCP request timeout is five
  seconds. Split a longer drag into a held `mouse_drag` plus `mouse_release`.
- **Menus take two clicks.** A menu item exists only while its menu is open:
  `imgui_click` the menu bar item, then `imgui_click` the item in the popup.
- **`hovered` and `active` are read now, not then.** `get_imgui_items` reports
  the recorded frame's rectangles but the current frame's hovered and active
  ids, which is what a caller about to click wants.
- **A clipped item cannot be clicked.** `visible_only` keeps the items Dear
  ImGui did not clip; `imgui_scroll` the window until the target reports
  `visible`. A count of items depends on the scroll position unless it is
  taken with `visible_only: false`.
- **Choose a rotate ring by `ring_axis`, not by name.** In Euler gimbal mode
  (the Transform window shows Rotation as Euler Angles with Orthogonal Gizmo
  off) the three ring handles are the rings of the Euler order: the handle
  named "Rotate X" is the first ring, which for order ZYX turns about Z, and
  the rings sit at different radii. A ring is a few pixels wide where it
  crosses another; confirm a grab point with `probe_points` (the point and
  its neighbours picking the wanted ring) before pressing there.
- **A property row with a local value is labelled `* <name>`.** The
  asterisk marks a value set on the item itself; match both spellings when a
  checkbox click gives the property a local value.
- **Rigs read differently from plain nodes.** Bone proxy meshes carry their
  bone's name, so a lookup of a bone by name filters to content nodes;
  `set_node_transform` applies the node's IK channel locks; the Move tool
  options are session state that every launch resets; and the Transform
  window in Local mode greys out locked translation and scale fields only
  (rotation fields stay editable by design).
- **Drive the gesture through the tool when the gesture is not the point.**
  `drag_selection` runs the Transform tool's drag with exact world deltas -
  as the active Move / Rotate / Scale subtool, so a translate drag of a bone
  solves IK - and a held drag (`release: false`) is retargeted per step with
  `action: "move"`, so the scene can be read between steps;
  `cancel_transform_drag` cancels a held `drag_selection` drag or a held
  pointer drag of nodes back to the drag start. Keep pointer
  drags on the handles for checks of the input path itself (hover, pick,
  press, ray-plane mapping).
- **A windowed run interleaves injected and real input.** Every tool works
  there, and a person at the keyboard is a second source of events; the
  headless run is the reproducible one.

## Verification

`ctest -C Debug -R "Mcp_"` from `build_vs2026_vulkan` covers this
surface: a key chord reaching `erhe::commands`, a viewport press / move /
release picking a mesh, wheel zoom, a gizmo drag compared against
`drag_selection`, the Hierarchy rows listing and their centers being click
targets, a menu item opened by label, a text field typed into, a double click,
hover and scroll, the annotated screenshot table, and a Properties row edited
by label.
