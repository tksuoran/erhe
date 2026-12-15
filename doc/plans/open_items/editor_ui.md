# Open items: Editor windows, input, physics, rigging

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/windows.md`, `doc/editor/properties_window.md`;
physics: `doc/editor/physics.md`.

## An agent can close

- Property rows of authored item state that are still hand-written
  (`doc/editor/properties_window.md` "Row ids"), one group per commit:
  the terrain's surface settings (`properties_terrain.cpp`: they edit a copy,
  commit on release through `Terrain_surface_operation` and preview into the
  material, so the generic row first needs a way to do the same), then the
  curve, the scene's export and bake settings (`properties.cpp`), and a graph
  node's canvas position (`node_properties.cpp`: written through the window).
- A rigid body on an animated node rewrites the node's base transform
  each physics step, conflicting with the animated layer (seen
  2026-09-12; not checked since).
- With nothing explicitly active and several scenes open, the hovered
  view's scene becomes the active scene without an
  `Active_scene_changed_message` (`Selection::get_active_scene_root()`,
  `doc/editor/selection.md` "The active scene"); no defect is known from
  it.
- `erhe::raytrace` hit filters (`doc/erhe/raytrace.md` "Hit filters"): the
  tinybvh and embree paths are verified only by `erhe_raytrace_tests` in
  macOS arm64 Debug scratch builds (tinybvh 55/55, embree 36/36 without the
  `Hierarchy` tests, which abort in Embree's instance stack on nested
  instances); the editor has not run on either backend (a tree with
  `-DERHE_RAYTRACE_LIBRARY=tinybvh` or `embree`).
  `scripts/test_raytrace_all_backends.bat` covers the backends on Windows.

## Needs another platform or hardware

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

## Needs the user

- Property rows of settings and tools (Settings, Debug Visualizations, the
  graph style, Move / Rotate / Transform; over half of `Property_row_id`):
  a registered property row records an undo entry per edit, so migrating them
  puts settings edits on the undo stack. Ruling needed: migrate them so, or
  keep them as they are and keep `Property_row_id` for them and for the
  read-only diagnostics.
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
