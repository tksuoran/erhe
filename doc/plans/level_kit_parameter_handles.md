# Level kit parameter handles

Status: in progress

Viewport handles that edit the dimension parameters of a selected kit piece
(width, length, height, depth, thickness, radius, diameter, span, rise,
opening sizes): a rectangle on a face of the piece that moves that face
along its normal, and a line with an end grip for a dimension inside the
piece. Extends [../editor/level_tools.md](../editor/level_tools.md)
("Parameter changes", "Parameter rows", "Layout handles") and
[../editor/level_kit_shapes.md](../editor/level_kit_shapes.md). "Steps"
says what is built.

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
  value is the reach from the origin plane (a height, a radius); `inside` -
  as `centered`, for a size the outer size does not follow (a door wall's
  opening width): both its sides move and the piece never does;
  `proportional` - a size the mesh only follows (a tree's canopy, a rock's
  size): a rectangle on the bounds side at the present values, and a drag of d
  changes the value by the factor (reach + d) / reach, the reach being that
  side's distance from the origin plane at the press; the piece never moves,
  with either anchor.
- `at` (`Kit_handle_place`, default the center): where the handle stands on
  the two axes other than its own, a line's segment or a face's rectangle; per
  axis a share of the bounds, or meters or a factor of a parameter from the
  origin plane (`doc/editor/level_kit_shapes.md` "Parameter handles" says when
  to use which).
- `start_parameter` (a `line`, optional): the `from_base` parameter at whose
  reach the segment starts instead of the origin plane (an arch's ring
  thickness over its rise).
- `condition` (`Kit_handle_condition`, optional): an enum parameter and the
  values at which the entry applies (a standing and a lying barrel have their
  own); at others the handle is not shown, picked or dragged. Handle indices
  are places in the shape's list whatever applies.

A `face` handle's rectangle is the side of the mesh bounds at the values
(`get_kit_geometry_bounds()` in the tests, the shown brush's bounds in the
editor), so its declaration states that the parameter is that bounds extent
(a `proportional` one: that the side grows with it).
A `line` handle runs from the origin plane at `at` along `side` to its grip
at the value's reach. A `centered` face parameter declares one entry per
side (builders `add_face_handles(shape, name, axis)`,
`add_top_face_handle()`, `add_box_handles(shape, x_name, y_name, z_name)`
`add_line_handles()`, `add_from_base_handle()` and
`add_proportional_handles()` in `kit_shapes.hpp`).

Which parameters get a handle:

- Bounds extents get `face` handles: block, floor slab and wall sizes, a
  wedge's run, rise and width, a stairs' rise and width, a pillar's width and
  height.
- Dimensions inside the bounds get `line` handles: a cylinder's radius (its
  height is a face), a door wall's `opening_width` (inside, along X, a
  quarter up the front face) and `opening_height` (from the base, along
  Y), an arch's `span`, `rise` and ring `thickness`.
- Nominal lines: a main size whose face fails the bounds test gets a `line`
  to its nominal reach (the value, or half of it) when the grip lies within
  about a tenth of the size from the surface it names at the defaults and
  at other seeds and sizes; a condition limits it to
  the forms it is right in.
- Proportional: a main size that neither states, where the bounds side follows
  the drag by at least half of it over every form and seed
  (`Kit_parameter_handle.proportional_handles_follow_bounds`).
- No handle: counts, angles, ratios, enums, the seed and the detail, and
  lengths that locate nothing a pointer can grab (`step_rise_limit`, a gear's
  `module`). A value derived from a handled one (a stairs' step count)
  follows the drag live, as it follows the row.

The scene free functions, unit tested:

- `get_kit_handle_shapes(values, bounds, out)`: per handle its local grip
  point, unit direction, and the rectangle's two half extents or the line's
  start.
- `apply_kit_handle_drag(handle, start_values, start_reach, offset, options)`
  returns the step's values and the piece's local translation: the value is
  the start value plus the offset times 1 (`from_base`, or `centered` with
  the opposite side held, P3) or times 2 (`centered` about the origin), or
  the start value times the `proportional` factor;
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
fails it. `grips_are_at_the_mesh` holds every grip, of a line too, to the mesh
surface.

Coverage: step 1 declares the nine starter shapes (block, wedge, cylinder,
stairs, floor slab, wall, door wall, pillar, arch). Of the 275 length
parameters of the 104 shapes about 190 carry one of the ten names above;
step 5 declares the shapes whose parameters pass the test, expected to be
about two thirds of the length parameters. A parameter the table cannot
state (a size the bounds do not show and that grows along no axis) keeps its
row only; a main size the bounds show only roughly gets a nominal line or a
proportional entry.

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
  view's settings, default on), with every tool but those that place or paint
  under the pointer, and not in a mesh component mode. A handle whose direction
  is within 10 degrees of the line of sight is neither shown nor picked.
- Drawing, with the debug line and triangle renderers the gizmo and the
  connector indicators use, x-ray at the Point Handles hidden strength:
  - Idle handles are unobtrusive (ruling U4/U5): small, thin and dimmed,
    with no label or value. Hovered or dragged, a handle grows to its full
    size, takes the hover color and shows its readout.
  - face: a rectangle in the face plane at the entry's place, its sides
    along the face's axes, sized per meter of distance to the camera and at
    most 60 % of the face's shorter side and the room to its edges (idle: a smaller size and an
    outline only; hovered or dragged: the full size, an outline and a
    translucent fill, the outline of the whole face, and a line along the
    direction through the grip).
  - line: the segment from its start to the grip, and at the grip a bar
    across the direction, facing the camera, sized per meter of distance
    (idle: a short bar and a dimmed segment; hovered or dragged: the full
    bar, the hover color).
  - Colors, sizes (idle and hovered), widths: `parameter_handle_*` fields of
    `Debug_visualizations_style` (Settings window, Debug Visualizations
    Style > Parameter Handles).
- Pick (`pick_analytic_hover()`, on the view's control ray): a face handle
  where the ray crosses its full-size rectangle (grown to at least 12 px
  across, so the small idle drawing does not shrink the pick area), a
  line handle within 8 px of its bar. The nearest hit along the ray enters
  `Hover_entry::tool_slot`, so the object selection arms no click on it. What
  stands in front of the handle, other than the piece itself, keeps its click. A
  shown handle of the Transform gizmo under the pointer wins (the arcball
  region and the bounding box scale faces do not), as it wins over a layout
  handle. Connector indicators are drawn only and take no pick.
- Readout: only on the hovered or dragged handle, never on idle ones;
  beside it the parameter's name and value with its unit; during a drag
  the value and, in yellow, the change from the start, drawn as the Transform tool's drag readout is (viewports only).

### P3 The drag

- Press (left button, or the controller trigger, on the hovered handle;
  the drag command binds as the Transform tool's drag command does): reads
  the piece's values and its scene's lengths, keeps the grab point and the
  node's matrices.
- Step, on pointer motion or a change of Ctrl or Alt only: the grab point's axis line in world space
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
  moves the growth to the free end; where the target is a wall that fits,
  C3.16 of `level_kit_connections.md`, the target's end follows the dragged end
  instead), a wall on a floor edge goes back onto its edge, its neighbours take what flows, and pieces attached to it and
  its surface attachments follow the new shape.
- Release: `Level_kits::set_parameters()` with the last shown values and
  translation, one undo entry, none when they are the start's. Escape (the
  tool's cancel command, with any modifiers, since Ctrl or Alt may be held) and MCP cancel:
  `cancel_parameter_preview()`, nothing recorded; so does any other change of a
  scene. A piece that leaves the
  selection, is removed or whose scene closes cancels the drag through the
  paths that cancel a row drag's preview.
- `Level_kits` gains: the optional piece translation in
  `preview_parameters()` and `set_parameters()` (the preview remembers and restores the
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
  it shows none), its handles (with `viewport` also `shown`), `hovered`,
  `dragging`, `anchor` and `readout`.
- `level_set_piece_handle_visualization {show, viewport}`: the per view switch.
- `level_drag_piece_handle {scene_name, node_id, index, offset, anchor,
  snap, snap_mode, release, action}`: a drag of `offset` meters along the handle's direction
  through the steps of P3 (`anchor` `opposite_held` or `about_origin`,
  `snap` a step size or omitted, `snap_mode` `absolute` or `relative`); `release` false holds it as a live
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

1. Built: declaration and mapping (P1), the nine starter shapes
   (`doc/editor/level_kit_shapes.md` "Parameter handles").
2. Built: the change with a move, the drag state (`Kit_piece_handle_drag`),
   the scripted drag and both MCP tools (`doc/editor/level_tools.md` "Handle
   drags", "MCP"), the full flow in every parameter preview, live Properties
   rows, the verify group `--only-piece-handles`.
3. Built: `Kit_piece_handle_tool` (P2 without the readout), its style fields,
   the per view switch and the tool state over MCP
   (`doc/editor/level_tools.md` "Parameter handles", "MCP").
4. Built: the pointer drag (P3, P4) with snap, the Alt anchor and Escape, and
   the readout (`doc/editor/level_tools.md` "Parameter handles").
5. Handles for the other shapes, one commit per batch, declarations only:
   a. Built: `kit_shapes_architecture.cpp` (the rest), `_classical`, `_japanese`,
      `_medieval`, `_roof`, `_build_13_16`, `_build_17_20`, `_build_21_24`;
   b. Built: `_extra_01_08` to `_extra_33_36`;
   c. Built: `_machine_01_08`, `_machine_09_18`;
   d. Built: `_nature`, `_nature_plants`, `_nature_rocks`, `_nature_terrain`.
   e. Built (`opus`): the condition and the `proportional` span (P1), the place
      of a face on its side, and with them the main sizes batches a to d left.
      The shape entries of `doc/editor/level_kit_shapes.md` name the sizes
      that stay without one and why.
   Each batch declares the handles its shapes' parameters allow and gives
   every shape entry of `doc/editor/level_kit_shapes.md` its handles line
   (or "Handles: none" with the reason in a few words). Checks:
   `editor_level_tests --gtest_filter=Kit_parameter_handle.*`; a contact
   sheet of the batch's shapes with their handles for the user (one piece
   per shape placed and selected in turn, `capture_screenshot`). A parameter
   whose face fails `faces_follow_bounds` becomes a line (a nominal one, P1) or gets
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
| 5e | `opus` | two additions to the declaration, its mapping and its tests |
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
  are filled on top of them), R2 after step 5e (the whole series, before the
  final pass). The orchestrator reads every step's diff itself.
- The rulings below were given by the user on 2026-12-22.

## Rulings (user, 2026-12-22)

- U1 Anchor of a centered size: the opposite face stays and the piece's
  origin moves half the change; Alt grows both sides about the origin.
- U2 Snap step: the Move tool's translate snap size, on the value.
- U3 A from-seed parameter: its handle shows and a drag makes the value a
  given one.
- U4 Where handles show: with every transform tool, per view switch on;
  handles are less visible when idle (user: "U4 and U5 handles should be
  less visible, maybe smaller with no label and value, unless hovered or
  active"), P2 "Drawing".
- U5 The face rectangle: screen-constant, at most 60 % of the face, drawn
  smaller and without label or value unless hovered or dragged.
- U6 Joined pieces: joins win over the anchor (P3).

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
