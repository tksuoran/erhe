# Level kit parameter handles

Status: in progress

Viewport handles that edit the dimension parameters of a selected kit piece
(width, length, height, depth, thickness, radius, diameter, span, rise,
opening sizes): a rectangle on a face of the piece that moves that face
along its normal, and a line with an end grip for a dimension inside the
piece. Extends [../editor/level_tools.md](../editor/level_tools.md)
("Parameter changes", "Parameter rows", "Layout handles") and
[../editor/level_kit_shapes.md](../editor/level_kit_shapes.md). Nothing of it
is built.

Read before a step: this plan; of `doc/editor/level_tools.md` the sections
"Parameter changes", "Parameter rows", "Layout handles", "Attachments",
"Flow preview" and "MCP" (never the whole file);
`doc/editor/transform.md` "Key Types" (`Handle_visualizations`: the analytic
hover, and `Scale_tool`'s bounding box mode, the precedent of a face drag
that keeps the opposite face); `memory-bank/topics/level_tools.md`.

## Design

### P1 Declaration

A shape lists its handles beside its parameters:
`Kit_shape_definition::handles`, a `std::vector<Kit_parameter_handle>`
(`level/kit_parameter_handle.hpp`, scene free). One entry is data only:

- `parameter`: the name of a float parameter in meters.
- `kind` (`Kit_handle_kind`): `face` (a rectangle) or `line`.
- `side` (`Kit_side`): the local direction in which the value grows.
- `span` (`Kit_handle_span`): `centered` - the value is the whole size
  across the origin plane, the handle is half the value out (width and depth
  of a shape whose origin is its base center, a diameter); `from_base` - the
  value is the reach from the origin plane (a height, a radius).
- `at` (a `glm::vec3` in the bounds' normalized coordinates, default the
  center): where a line handle crosses the two axes other than its own.

A `face` handle's rectangle is the side of the mesh bounds at the values
(`get_kit_geometry_bounds()` in the tests, the shown brush's bounds in the
editor), so its declaration states that the parameter is that bounds extent.
A `line` handle runs from the origin plane at `at` along `side` to its grip
at the value's reach. A `centered` face parameter declares one entry per
side (builders `face_handles(name, axis)` and
`add_box_handles(shape, x_name, y_name, z_name)` in `kit_shapes.hpp` write
both).

Which parameters get a handle:

- Bounds extents get `face` handles: block, floor slab and wall sizes, a
  wedge's run, rise and width, a stairs' rise and width, a pillar's width and
  height.
- Dimensions inside the bounds get `line` handles: a cylinder's radius (its
  height is a face), a door wall's `opening_width` (centered, along X, at
  the floor on the front face) and `opening_height` (from the base, along
  Y), an arch's `span`, `rise` and ring `thickness`.
- No handle: counts, angles, ratios, enums, the seed and the detail, and
  lengths that locate nothing a pointer can grab (`step_rise_limit`, a gear's
  `module`). A value derived from a handled one (a stairs' step count)
  follows the drag live, as it follows the row.

The scene free functions, unit tested:

- `get_kit_handle_shapes(values, bounds, out)`: per handle its local grip
  point, unit direction, and the rectangle's two half extents or the line's
  start.
- `apply_kit_handle_drag(handle, start_values, local_offset, options)`
  returns the step's values and the piece's local translation: the value is
  the start value plus the offset times 1 (`from_base`, or `centered` with
  the opposite side held, P3) or times 2 (`centered` about the origin);
  then the snap (P4), the clamp to the parameter's declared range, and the
  parameter's from-seed bit cleared. Values that `validate()` refuses return
  nothing and the caller keeps the last shown step.

The test that makes the table safe to fill by hand
(`Kit_parameter_handle.faces_follow_bounds`, over every shape with handles,
at the defaults and at the derived values of the seed sweep): a face handle's
plane is the bounds side within 0.1 mm; after a drag of d the side has moved
by d and, with the returned translation applied, the opposite side stays
(opposite held) or moves by d the other way (about the origin); a line
handle's grip moves by d and the value by d or 2 d. A wrong declaration
fails it.

Coverage: step 1 declares the nine starter shapes (block, wedge, cylinder,
stairs, floor slab, wall, door wall, pillar, arch). Of the 275 length
parameters of the 104 shapes about 190 carry one of the ten names above;
step 5 declares the shapes whose parameters pass the test, expected to be
about two thirds of the length parameters. A parameter the table cannot
state (a size the bounds do not show and that grows along no axis) keeps its
row only.

### P2 The tool

`Kit_piece_handle_tool` (`level/kit_piece_handle_tool.hpp`), a background
tool and an `Analytic_hover_provider`. It is not a point set tool: a point
set is dragged through the Transform gizmo on three axes and picked as a
point within 12 px, while a parameter handle has one direction and an area.

- Target: the only selected item when it is a kit piece whose record reads,
  whose shape has handles, that has no zero scale axis and is not inside a
  reference instance. A piece of a locked layout selects its layout node, so
  it has none. Several selected items show no handles. Resolved on
  `Selection_message`; its handle shapes are computed again on the
  `Mesh_geometry_changed_message` of the piece (a row edit, an undo, a
  preview step), never per frame.
- Shown in every viewport of the piece's scene while the view's Debug
  Visualization popup has Parameter Handles on (per view, saved with the
  view's settings, default on), with every transform tool.
- Drawing, with the debug line and triangle renderers the gizmo and the
  connector indicators use, x-ray at the Point Handles hidden strength:
  - face: a rectangle in the face plane at the face's center, its sides
    along the face's axes, sized per meter of distance to the camera and at
    most 60 % of the face's shorter side; an outline and a translucent
    fill. Hovered or dragged: the hover color, the outline of the whole
    face, and a line along the direction through the grip.
  - line: the segment from its start to the grip, and at the grip a bar
    across the direction, facing the camera, sized per meter of distance.
    Hovered or dragged: the hover color.
  - Colors, sizes, widths: `parameter_handle_*` fields of
    `Debug_visualizations_style` (Settings window, Debug Visualizations
    Style > Parameter Handles).
- Pick (`pick_analytic_hover()`, on the view's control ray): a face handle
  where the ray crosses its rectangle (grown to at least 12 px across), a
  line handle within 8 px of its bar. The nearest hit along the ray enters
  `Hover_entry::tool_slot`, so the object selection arms no click on it. A
  shown handle of the Transform gizmo under the pointer wins (the arcball
  region and the bounding box scale faces do not), as it wins over a layout
  handle. Connector indicators are drawn only and take no pick.
- Readout: beside the hovered handle the parameter's name and value with its
  unit; during a drag the value and, in yellow, the change from the start,
  drawn as the Transform tool's drag readout is (viewports only).

### P3 The drag

- Press (left button, or the controller trigger, on the hovered handle;
  the drag command binds as the Transform tool's drag command does): reads
  the piece's values and its scene's lengths, keeps the grab point and the
  node's matrices.
- Step, on pointer motion only: the grab point's axis line in world space
  through `Scene_view::get_closest_point_on_line()` gives the motion along
  the direction, taken into the node's frame (a scaled piece: divided by its
  scale along that axis), then `apply_kit_handle_drag()`. A step whose
  values differ from the last shown one calls
  `Level_kits::preview_parameters()` with the step's translation: the piece
  shows the full result (mesh, moved node, lights, followers and flow as
  "Flow preview"), and the Properties rows show the step's values.
- Anchor (`Kit_handle_anchor`), for `centered` handles only: `opposite_held`
  (default) grows the piece on the dragged side, the node moving half the
  change along the direction so the opposite face stays; `about_origin`
  (Alt held, read at every step) grows both sides, the node staying. A
  `from_base` handle always keeps its base.
- The node's move is a move by the author in the same undo entry as the
  parameter change, so every join acts as after a move and a value edit
  together: an attached piece joins its target again (dragging the free end
  of a wall attached by its start keeps the start; dragging the attached end
  moves the growth to the free end), a wall on a floor edge goes back onto
  its edge, its neighbours take what flows, and pieces attached to it and
  its surface attachments follow the new shape.
- Release: `Level_kits::set_parameters()` with the last shown values and
  translation, one undo entry, none when they are the start's. Escape (the
  tool's cancel command, exact mask 0) and MCP cancel:
  `cancel_parameter_preview()`, nothing recorded. A piece that leaves the
  selection, is removed or whose scene closes cancels the drag through the
  paths that cancel a row drag's preview.
- `Level_kits` gains: the optional piece translation in
  `preview_parameters()`, `set_parameters()` and
  `make_parameters_operation()` (the preview remembers and restores the
  node's transform; the entry holds a `Node_transform_operation` before the
  follow operation), and `get_preview_values(node)`, which
  `Kit_piece_editor` reads on the piece's `Mesh_geometry_changed_message`
  while a preview it did not start is live.

### P4 Snap and ranges

- With the Move tool's translate snap on (Snap Enable, or Ctrl held) the
  value lands on multiples of the translate snap size
  (`translate_snap_absolute` on) or changes in multiples of it (off). With
  the opposite side held the dragged face is so a whole number of steps from
  the held face.
- The value stays within the parameter's declared range, as a row drag; a
  combination the shape refuses keeps the last shown step.
- A drag of a from-seed parameter clears its from-seed bit: the value is
  given from then on, as a value that flows in over a connection is.

### P5 What the handles do not touch

The Level Kit window's rows of the shape to place, kit slots and kit items
hold defaults and have no handles. A kit layout node keeps its own handles
("Layout handles", "Segment handles"); a child of an unlocked layout is a
plain piece and has parameter handles.

### P6 MCP

- `level_get_piece_handles {scene_name, node_id, viewport}`: the handles of
  a piece (selected or not): `index`, `parameter`, `kind`, `side`, `span`,
  `value`, `min`, `max`, world `position` and `direction`, a face's four
  world `corners`, a line's world `start`; with `viewport` each handle's
  `window_position`. Without `node_id`: the tool's target `piece` (null when
  it shows none), its handles, `hovered`, `dragging` and `anchor`.
- `level_drag_piece_handle {scene_name, node_id, index, offset, anchor,
  snap, release}`: a drag of `offset` meters along the handle's direction
  through the steps of P3 (`anchor` `opposite_held` or `about_origin`,
  `snap` a step size or omitted); `release` false holds it as a live
  preview, and `action` `move` (a new full offset), `release` or `cancel`
  continues a held one. The reply carries the values, the piece's
  translation, `changed` and `flow`. Refused while a pointer drag of a
  handle runs.
- A script drags as a user does with `window_position` and `mouse_drag`,
  and cancels with `key_press` Escape.

## Steps

Each step is one commit. A step's checks are its own test cases and verify
group only (`AGENTS.md` "When to run the slow test suites"); it updates the
sections of `doc/editor/level_tools.md` and `doc/editor/level_kit_shapes.md`
it changes the behavior of.

1. Declaration and mapping (P1). Files: `level/kit_shape.hpp` (the member),
   new `level/kit_parameter_handle.hpp/.cpp`, the builders in
   `level/kit_shapes.hpp`, the nine starter shapes in
   `level/kit_shapes_basic.cpp` and `level/kit_shapes_architecture.cpp`, new
   `level/test/test_kit_parameter_handle.cpp`, the two CMake source lists;
   `doc/editor/level_kit_shapes.md` gets a "Parameter handles" section and a
   handles line in the nine shapes' entries. Checks: `editor_level_tests
   --gtest_filter=Kit_parameter_handle.*` (`faces_follow_bounds`; the
   mapping of each span and anchor; snap absolute and relative; the range
   clamp; a refused combination, the stairs' step limit; the from-seed bit;
   a shape without handles). Done when the nine shapes pass.
2. The change with a move, and the scripted drag (P3 `Level_kits` part, P6).
   Files: `level/level_kits.hpp/.cpp` (the translation in preview, set and
   make, `get_preview_values()`), a scene free drag state beside the mapping
   (`Kit_piece_handle_drag`: begin, step, values to show),
   `level/kit_parameter_rows.cpp` (`Kit_piece_editor` shows a foreign
   preview's values), `mcp/mcp_server_level.cpp` (both tools; the tool state
   fields come in step 3), `scripts/level_tools_verify.py` group
   `--only-piece-handles`. Checks, all through MCP in a headless editor: a
   block's +X face by 1 m with each anchor (values, node translation, world
   bounds of the mesh: the opposite face stays within 0.1 mm or both move);
   height from the base; a held drag stepped twice then released is one undo
   entry, undo and redo restore values and pose; a held drag cancelled
   leaves record, mesh and pose as before and records nothing; an offset
   past the range clamps; a wall attached by its start dragged at either end
   keeps the join; a wall on a floor edge; a piece with a surface attachment
   on its top keeps the item on the top after a height drag; the Properties
   row reads the step's value during a held drag (the UI item query). Done
   when the group passes.
3. The tool: target, drawing, pick, hover (P2 without the readout). Files:
   new `level/kit_piece_handle_tool.hpp/.cpp`, its construction and the
   `App_context` entry, the `parameter_handle_*` style fields and the
   per-view setting in `config/definitions/`, the Debug Visualization popup,
   the tool state in `level_get_piece_handles`. Checks, added to the group:
   the target follows the selection (one piece, two pieces, a layout node, a
   shape without handles); `window_position` of each handle of a block in
   two views; a pointer moved onto a handle reports it `hovered` and the
   object selection takes no click there; a pointer on a gizmo arrow over a
   handle hovers the arrow; the setting off shows and picks none;
   `capture_screenshot` of a block, a cylinder and a door wall with one
   handle hovered, read by the orchestrator. Done when the group passes and
   the images show the handles.
4. The pointer drag (P3, P4, the readout). Files: the tool (drag and cancel
   commands, snap, the Alt anchor, the readout), `doc/editor/level_tools.md`
   gets its "Parameter handles" section. Checks, added to the group, with
   `mouse_drag` held, stepped and released: mid-drag the mesh bounds, the
   node pose, the Properties row and the readout's value match the step
   (queried between the press and the release); one undo entry; Escape
   mid-drag restores the start and the release records nothing; Ctrl lands
   the value on the snap size; Alt changes the anchor mid-drag; a drag of a
   scaled and turned piece changes the value by the motion over the scale; a
   stairs' rise drag changes the step count at the steps where it should;
   the piece deselected mid-drag (MCP) cancels. Done when the group passes.
5. Handles for the other shapes, one commit per batch, declarations only:
   a. `kit_shapes_architecture.cpp` (the rest), `_classical`, `_japanese`,
      `_medieval`, `_roof`, `_build_13_16`, `_build_17_20`, `_build_21_24`;
   b. `_extra_01_08` to `_extra_33_36`;
   c. `_machine_01_08`, `_machine_09_18`;
   d. `_nature`, `_nature_plants`, `_nature_rocks`, `_nature_terrain`.
   Each batch declares the handles its shapes' parameters allow and gives
   every shape entry of `doc/editor/level_kit_shapes.md` its handles line
   (or "Handles: none" with the reason in a few words). Checks:
   `editor_level_tests --gtest_filter=Kit_parameter_handle.*`; a contact
   sheet of the batch's shapes with their handles for the user (one piece
   per shape placed and selected in turn, `capture_screenshot`). A parameter
   whose face fails `faces_follow_bounds` becomes a line handle or gets
   none; the test is never widened to let it pass.
6. Final pass. The whole `editor_level_tests`, the whole
   `scripts/level_tools_verify.py`, `ctest`, `scripts/check_doc_links.py`;
   review R2; the user's windowed test ("User test"); then this plan is
   reduced to what is still open and the item in
   `doc/plans/open_items/level_kit.md` moves to "Needs the user".

## Harness

`doc/agents/orchestration_harness.md` applies; this section holds what is
specific to the plan.

| Step | Coding model | Why |
|---|---|---|
| 1 | `opus` | settles the declaration types and the mapping every later step uses |
| 2 | `opus` | changes the preview and undo paths of `Level_kits`, with attachments and flow |
| 3 | `opus` | a new tool: hover source, pick priority, drawing |
| 4 | `opus` | drag state, cancel and lost-target paths |
| 5a - 5d | `sonnet` | table entries under a test that fails a wrong one |
| 6 | the orchestrator | gates and documents |

- One coder at a time in the main checkout, on the Debug tree that
  `memory-bank/local/context.md` names; builds name their targets
  (`editor_level_tests`, `editor`). The verify group runs from a scratch
  `--cwd`, headless, while the user's editor is closed.
- A brief names the step and the P labels to read and copies no rule text.
  It adds: commit and stage nothing, spawn nothing, only the step's checks,
  leave `config/editor/` and untracked files alone, report in the harness
  format.
- Step 5 briefs add: "reuse the builders, never copy one into a shape file",
  and the orchestrator greps each diff for a duplicated helper and for a
  change of the test.
- Review points, Fable at medium effort: R1 after step 4 (steps 1 - 4 as one
  diff: the mapping, the `Level_kits` changes, the tool; before the tables
  are filled on top of them), R2 after step 5d (the whole series, before the
  final pass). The orchestrator reads every step's diff itself.
- The rulings below are asked before step 2 starts; step 1 builds both
  anchors and both snap modes and waits for none of them. An answer is
  recorded here as a ruling with its date.

## For the user to rule on

Each has the default the steps build.

- U1 Anchor of a centered size. Default: the opposite face stays and the
  piece's origin moves half the change; Alt grows both sides about the
  origin. Alternative: about the origin by default (no node move, the way a
  scatter region resizes) and Alt holds the opposite face.
- U2 Snap step. Default: the Move tool's translate snap size, on the value.
  Alternatives: the parameter's derive step at the level's lengths (a block
  width in quarter modules); or the dragged face on the world grid.
- U3 A from-seed parameter. Default: its handle shows and a drag makes the
  value a given one. Alternative: no handle while the parameter derives from
  the seed, as its row is disabled.
- U4 Where handles show. Default: with every transform tool, per view
  switch on. Alternative: only while the Level Kit window is open, or only
  with the Scale tool.
- U5 The face rectangle's size. Default: screen-constant, at most 60 % of
  the face. Alternative: the whole face is the handle, as in the Scale
  tool's bounding box mode (a click on the piece's face then always starts a
  resize).
- U6 Joined pieces. Default: joins win over the anchor (P3). Alternative: a
  handle drag never moves a joined piece's other end, and a join that the
  drag breaks is kept apart.

## User test

Windowed, after step 6: the look of both handle kinds on small and large
pieces and beside the gizmo and the connector indicators; the feel of a
drag with and without snap and with Alt; a door wall's opening handles; a
wall in a connected room; a piece under a turned and scaled group; an XR
controller drag where a headset is at hand.

## Not in this plan

- Handles for angles (an arc handle), counts and ratios.
- Handles while several pieces are selected (one drag setting the same
  parameter of every selected piece of one shape).
- Handles on the Brush tool's placement preview and on kit slots.
- Corner and edge handles that set two sizes in one drag.
- The readout in XR (the gizmo's text is viewport only as well).
- The cost of the surface carry at each preview step with many items
  (`doc/plans/open_items/level_kit.md`, the carry item).
