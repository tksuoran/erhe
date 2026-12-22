# Level kit parameter handles

Status: in progress

Viewport handles that edit the main sizes of a selected kit piece: a
rectangle on a side of the piece, or a line with an end grip. Every step is
built and reviewed; what is left is the user's windowed test and the review
of the choices below. How the handles behave is described in
[../editor/level_tools.md](../editor/level_tools.md) ("Parameter handles",
"Handle drags", "MCP") and how a shape declares them in
[../editor/level_kit_shapes.md](../editor/level_kit_shapes.md) ("Parameter
handles", and the "Handles:" line of each shape).

## Rulings (user, 2026-12-22)

- U1 Anchor of a centered size: the opposite face stays and the piece's
  origin moves half the change; Alt grows both sides about the origin.
- U2 Snap step: the Move tool's translate snap size, on the value.
- U3 A from-seed parameter: its handle shows and a drag makes the value a
  given one.
- U4 Where handles show: with every transform tool, per view switch on;
  handles are less visible when idle (user: "U4 and U5 handles should be
  less visible, maybe smaller with no label and value, unless hovered or
  active").
- U5 The face rectangle: screen-constant, at most 60 % of the face, drawn
  smaller and without label or value unless hovered or dragged.
- U6 Joined pieces: joins win over the anchor.

## For the user to review

- A door or window opening: dragging its side changes the opening only, the
  wall never moves.
- A size the mesh only follows (a tree's canopy, a rock's size): the
  rectangle stands on the piece's bounds, so it can be slightly off an
  irregular surface, and a drag scales the value. Such a piece never moves.
- Main sizes without a handle, with the reasons, are in the shape entries:
  the piece would follow less than half of the drag (a stump's height, a
  bamboo's radius, a crankshaft's stroke), or there is no fixed place to grab
  (a crane's jib length).
- A broken pillar's width is a line low through the stump.
- Handles are hidden with the brush, paint and terrain tools, in the mesh
  component modes, and when they point within 10 degrees at the camera.
- Where two walls stand end to end, dragging the shared end shortens the
  neighbour.
- Row drags in the Properties window show their full effect on joined pieces
  live, as handle drags do.

## User test

Windowed: the look of both handle kinds on small and large pieces, on pale
walls, and beside the gizmo and the connector indicators; the feel of a drag
with and without snap and with Alt; a door wall's opening handles; a wall in
a connected room; a piece under a turned and scaled group; an XR controller
drag where a headset is at hand (the XR path has been neither compiled nor
run).

## Not in this plan

- Handles for angles (an arc handle), counts and ratios.
- Handles while several pieces are selected (one drag setting the same
  parameter of every selected piece of one shape).
- Handles on the Brush tool's placement preview and on kit slots.
- Corner and edge handles that set two sizes in one drag.
- The readout in XR (the gizmo's text is viewport only as well).
- The cost of the surface carry at each preview step with many items
  (`doc/plans/open_items/level_kit.md`, the carry item).
