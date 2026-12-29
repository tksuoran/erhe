# Open items: Editor windows, input, physics, rigging

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/windows.md`, `doc/editor/properties_window.md`;
physics: `doc/editor/physics.md`.

## Needs another platform or hardware

- Found while the editor manual was written (2026-12-26, played with mouse and keys in a headless editor):
  - A renamed scene keeps its old file name.
  - Add Default Scene is several undo steps (lights, floor, solids); after one undo, adding again makes a second floor.
  - Ctrl+D leaves the original selected on top of the copy; Ctrl+V pastes below the last selected item even after Escape.
  - Box3D (not the releases, which use Jolt): a solid with too many hull points (octahedron after two Catmull-Clark) gets
    no hull ("b3CreateHull failed") and hangs in the air.
  - The Load Scene dialog shows no USD files until "All files" is chosen, and the command that saves a USD scene is named
    "Save glTF (erhe)". Sliders of the Create window take no typed number on a double-click, as other number fields do.
  - No command brings back the default window layout. Input Bindings: Reset All does not ask, commands have internal names.
- UI Font Size as a zoom (`doc/erhe/imgui.md` "UI scale"), what keeps its pixels: the navigation gizmo and the zoom / pan
  buttons of the viewport, Hotbar Icon Size, table columns that are not resizable (Log, Light Mixer, geometry sheet), pixel
  widths in about 25 editor files (most in `lightmap_window`, `debug_visualizations`, `texture_graph_widgets`, `paint_tool`):
  multiply by `App_settings::get_ui_scale()`. A start on a display of another scale than that of the saved layout does not
  scale the layout. Not tried: a window that moves to a monitor of another scale.
- Collision under scale, what remains (`doc/editor/physics.md` "Collision
  shapes follow the node's scale"): a brush of a density other than the
  default writes the mass of its placed volume, which a later scale change
  does not follow; a body loaded from a scene saved before 2026-11-16 keeps
  the explicit mass its brush wrote then. An implicit imported collider on a
  node without a mesh, or a compound with a rotated child, under a scale the
  backend cannot take, gets the nearest valid scale with a warning.
- Three Scene Hierarchy MCP tests failed on one machine (suspected: the
  ini's Scene Hierarchy height 37); `ctest -L editor` passes in full on
  macOS at 3b181b4f4; re-check on Windows.
- Injected pointer input does not reach the viewport in the windowed
  OpenXR Debug clang build on Linux (2026-12-12, level kit texcoords D2):
  `scripts/level_tools_verify.py` loses the kit preview after its Alt +
  right click (8 checks; again in D2B on 01f579135, where the three
  `Mcp_test` input cases `injected_pointer_click_selects_the_mesh_under_it`,
  `mouse_wheel_over_a_viewport_zooms_the_camera` and
  `mouse_drag_on_a_transform_handle_moves_the_selection`, failing in D2,
  passed). Suspect for the script: the
  fly camera's relative cursor hold after Alt + right, a real SDL warp in a
  windowed build (`fly_camera_tool.cpp`, `sdl_window.cpp`).
  The script passes whole with `--headless` (2461 checks, 2026-12-12).

## An agent can close

- Save As for scenes in the user interface: the service has it (`Scene_save_source_binding::set_source`), only MCP
  `save_scene` with `path` and `set_as_source` reaches it. With it the refusal of a terrain container that did not read
  (`c_unreadable_advice` in `terrain_store.cpp`) can name it again.
- Mesh normal and tangent frame editing: `doc/plans/mesh_normal_editing.md`;
  every step is built, the "Open" points of the steps are left.

## Needs the user

- On Quest, a scene saved with its sky on shows the sky and hides the camera
  passthrough; new scenes start with the sky off
  (`doc/editor/settings_codegen_scene_reference.md` "Scene settings and their
  defaults"): a ruling whether the headset should override the scene.
- Property system: the windowed checks of the 2026-09 property work
  (`doc/plans/property_system.md` "Interactive checks not yet made").
- Input Bindings window in the windowed build: the feel of the capture
  modal, real keyboard chords, and the Edit Input Bindings button under
  Settings > User Interface (`doc/editor/input_bindings.md`).
- Cross splitter of the four view: mouse feel, the ResizeAll cursor, and
  the "Cross splitter" dock menu toggle (`doc/erhe/imgui.md`).
- Ctrl+A select-all in the Scene Hierarchy and the Asset Browser,
  windowed.
- Viewport context menu (`doc/editor/windows.md` "Viewport context
  menu"): the Level Kit entries placing at the hovered point, and a
  windowed run. For the user's review, the orchestrator's choices: Create
  and Paste parent under the target item; the viewport menu has no
  Rename; a Bone is not placed.
- Physics: a gizmo mouse drag of a jointed body in the windowed build (the
  right-drag is verified; `doc/editor/physics.md`).
- Rigging: stiffness and the Phase 1 feel questions; the deferred interactive
  items (IK settings slice, pole picker and angle rows, live drag with pole,
  Move tool Effector Orientation combo, chain / root / pole visualization
  during drag) (`doc/plans/rigging/interactive_test_pass.md`).
- MCP server: the time limit of a request does not end a client that always has data ready
  (`Deadline_stream`, httplib's `SocketStream::wait_readable`), and on Windows `close_connections()`
  does not wake a thread that waits for an idle client.

## On hold

- MCP token by default (`doc/agents/mcp_server_usage.md` "Authentication"):
  the editor makes the token file when it is missing; every client, curl example
  and test sends the token; a way to get it off an Android device.
- USD additions, including keys outside the stage's time samples
  (`doc/plans/animation.md` Q7), are future work (user, 2026-12-16).

- Property rows of editor-global settings and tools (Settings, Debug
  Visualizations, the graph style, Move / Rotate / Transform): deferred (user,
  2026-12-15); they keep `Property_row_id`.
