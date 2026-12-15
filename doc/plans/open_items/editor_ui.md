# Open items: Editor windows, input, physics, rigging

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/windows.md`, `doc/editor/properties_window.md`;
physics: `doc/editor/physics.md`.

## An agent can close

- Physics play and animation, one series of steps in two plans:
  `doc/plans/physics_play.md` (its "Combined order" is the order of both) and
  `doc/plans/animation.md`. Every decision is answered.
  The series closes the defect that a rigid body on an animated node rewrites
  the node's authored transform each physics step.
- Delete with the pointer over the Animation window deletes the selected key
  and also the selected nodes (reported 2026-12-15 by the coder of the play
  gate fixes; reproduce it first).
- Separate sets the new mesh's local transform before the mesh has a parent
  (`operations/separate_operation.cpp`), so a mesh below a moved parent may land
  in the wrong place. Read, not reproduced.
- A nested node cut while a paused animation shows its pose, then pasted after
  the stop, may lose its parent's transform: the stop recomputes the world
  transform of the node while it has no parent. Read, not reproduced.
- Flying a keyed camera while its animation plays writes the pose plus the last
  step as the camera's authored transform (`scene/frame_controller.cpp`); the
  motion belongs on the authored transform alone.
- The undo of a skew edit made at a paused pose, after a seek, does not restore
  the skew: skew has no animated layer (`transform/node_edit.cpp`).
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

## On hold

- Property rows of editor-global settings and tools (Settings, Debug
  Visualizations, the graph style, Move / Rotate / Transform): deferred (user,
  2026-12-15); they keep `Property_row_id`.
