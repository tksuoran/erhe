# Schematic of a scene

Stability: experimental

The schematic of a scene is a geometry graph (`doc/editor/geometry_nodes.md`)
with a node per shown scene node and value nodes beside them. The plan of the
units still to build is `doc/plans/schematic_view.md`.

## Nodes

- `Schematic.shown` of a scene node says whether the schematic has a node for
  it. Its computed default is true for a level kit piece that is no foliage
  item and no generated child of a kit layout.
- A piece node (`Schematic_piece_node`) has an input and an output pin per
  parameter of its shape, at most 16. An output has the value the piece shows,
  during a parameter preview the previewed one. A node that is no kit piece has no pins.
- The value nodes a schematic offers (`get_schematic_kind()`): float, integer,
  vector, bool, math, compare, random, frame and the float, int and vec3
  switches.
- A piece node starts at the place of its piece in plan (world x and z),
  shifted by its height so that stacked pieces do not cover each other.

A piece node is in one of these states (`Schematic_piece_state`):

| State | Meaning |
|---|---|
| `active` | its scene node shows |
| `absent` | its scene node is not in the scene; the node keeps its links until the undo history lets the scene node go |
| `ambiguous` | more than one shown scene node has its uid |

A shape replacement keeps the links to parameters of the same name and type;
the others wait and return when the shape has the pin again; a save leaves
them out. A link made meanwhile keeps the input.

## Following the scene

`Scene_root::get_schematic()` makes the schematic at its first call;
`find_schematic()` makes none. `Schematic_shown_system` records which nodes
changed, under its own mutex since a load registers nodes on worker threads.
`Scene_schematic::update()` applies the changes on the main thread, and every
reader calls it first, without the scene's `item_host_mutex` held. The async
geometry graph engine never runs a schematic.

## The window

The Schematic window (Window menu; `Schematic_window`) shows the schematic of
the active scene and is hidden by default, as its palette is. "Show in
Schematic" in the hierarchy's context menu opens it on a node, and sets
`Schematic.shown` when needed.

- A piece node has the rows of Properties with its pins beside them; a drag
  previews the piece at every step and records one undo entry at release.
- Piece nodes are selected as their scene nodes are; value nodes are selected
  on the canvas alone. A click without Ctrl on a piece also deselects the
  scene items the canvas does not show.
- Delete removes the links of a piece and sets its `Schematic.shown` false,
  and removes value nodes and links, as one undo entry. Show All Kit Pieces brings hidden pieces back.
- The clipboard takes value nodes and the links among them.
- Automatic Layout runs only on command. While a scene plays the canvas is
  read only.
- A node outside the view is kept without being drawn
  (`doc/editor/graph_editor.md` "Nodes outside the view"). A change of a
  node's size or pins calls `note_layout_changed()`.

## Connections

The connection records of the scene (connector joins and surface attachments)
show as links of the canvas. They are read from the records and are no links
of the graph: they may form cycles, and Automatic Layout ignores them.

- The connectors of a piece or floor layout are rows below its parameters,
  with diamond pins on the node border. "Connectors N of M" lists the
  connected ones with the name of the other end; a click on it unfolds the free ones (hollow
  pins). The fold state is neither saved nor an undo entry.
- Joins are amber, "rests on" / "carries" teal, both thicker than parameter
  links. A dormant record is dashed; one whose other end is not shown is a
  stub. A link leaves each node on the side that faces the other.
- `Schematic_connections` indexes the records by owner and by target uid. It
  follows nodes entering and leaving the scene, `Kit_piece` and `Kit_layout`
  properties, moves, preview steps and floor outlines; a change reads the
  changed nodes and those whose records name them.
- A drag from one connector pin to another joins the two through
  `Level_kits::connect_piece()`. The piece the drag starts from moves; a floor
  layout never does, so the piece at its other end moves. The tooltip names
  what moves, or why the drop is refused. During the drag the other nodes show
  their free connectors that take the link.
- A connected connector takes another link only after its connection is
  removed: by the pin's menu, Alt+click on the link, or Delete. Ctrl+click
  selects connections, nodes and parameter links together, and Delete takes
  them as one undo entry. The selection color of this canvas is violet.
- A surface attachment is made by snapping in the viewport and can be removed
  here.

## Links drive parameters

A link into an input of a piece sets that parameter. The change is the last
part of the undo entry that caused it (`Schematic_drive_operation`, made by
the follow-up of `Operation_stack`, `doc/editor/operations.md`): connecting
sets the value at once, disconnecting leaves the last one, and the connection
followers of a driven piece are part of the entry. `Schematic_driver`
evaluates the nodes that depend on a change and tells which pieces their links
ask for other values; pieces changed by it feed the next round. The rounds end
at the Connection Step Limit; a stop there is a warning and is in the flow
report.

- A value the piece cannot have is refused: the piece keeps its last value,
  and the link and the pin turn red and say why (`refusal` in
  `get_schematic`).
- A link beats connection flow: a driven parameter takes no supply (`driven` in
  the flow report), and a wall of driven length does not fit a moved neighbour.
- A link that would close a cycle is refused with its path, also between two
  parameters of one piece. One that an undo, redo or Replace brings back waits
  until the other link is gone; a cycle in a file loses its last link with a
  warning.
- Children of a locked kit layout are neither shown nor linked.
- A dormant source drives nothing. A link ends "from seed" for its parameter.
- Nodes of a schematic take no expressions.

Who may write a driven parameter:

| Writer | What happens |
|---|---|
| A row in Properties, the Level Kit window or on the canvas | Disabled; the line below names the driver, which a click shows, and has Disconnect (one undo entry, the value stays) |
| A raw write to several selected pieces | The link wins on the driven pieces, the others take the value |
| A viewport handle | Not shown for the parameter |
| `level_set_piece_parameters`, `level_drag_piece_handle` | Refused, naming the driver |
| A write of the raw record, Paste Properties, Replace | The link wins, in the same entry; Replace names the links that wait |
| A new seed | The driven value stays, the rest derives anew |
| Connection flow, wall fit | Skipped |

Placing a piece copies values and no link. A duplicate or pasted copy keeps
the input links of its original, and links among copied pieces go among the
copies.

The schematics with links are brought up to date before each entry executes,
after undo and redo and when a load ends (the settle hook of
`Operation_stack`), so `Level_kits::find_driver()` is right at any time; code
that changes a scene outside the stack calls `settle_schematic()`. A refused
value is tried again when the piece's own or its linked values change.

Every step of a drag that changes a source piece (a row, a piece handle, a
transform, a floor edge) runs the same operation after its connection follow,
so the driven pieces show what the release records.

While a value node's parameter is dragged, on the canvas or in Node
Properties, the pieces show at every step what the release will give them,
followers and lights included (`Schematic_value_preview`, in the parameter
preview state of `Level_kits`). The release is one undo entry; Escape on the
canvas, and whatever else ends a parameter preview, gives the state before the
drag back. A refused value keeps the last accepted one, which the release
records. A save waits for the drag; a play is refused.

`Schematic.shown` is a view state: a hidden piece with a link stays in the
graph, is driven, drives and is saved; the canvas draws neither it nor its
links. A hidden piece without a link is not in the graph.

## Handle nodes

A handle node is a value source with a handle in the viewports; dragging the
handle sets the value. `handle_distance` gives a float: the distance of its
grip from `origin` along `axis`. `handle_angle` gives a float in degrees about
`axis` from `reference`, and `handle_point` a vec3 from `origin`; `components`
splits a vector into the floats a piece takes.

- To use one: add it from the palette's Handles, drop a scene node on its
  Anchor row or press Use Selected, link its output, drag the handle in a view.
  The driven pieces follow at every step (`Schematic_value_preview`); the
  release is one undo entry and Escape restores.
- The handle is in the frame of its anchor, a scene node known by uid, or of
  the scene without one. `origin` and `axis` can be linked. Its place is
  computed where it is drawn or picked; only finding the anchor of a new uid
  reads the scene.
- The output is held within Min and Max; the axis length and Meters per Unit
  scale the motion. A Snap of 0 is the Move tool's step.
- A deleted anchor hides the handle, with a warning, until an undo brings it
  back. A copy of the anchor gets no handle; a copy of the handle node keeps
  the anchor. glTF saves the anchor's uid, USD its prim path.
- A zero axis or scale, or a value that is not finite, gives no handle and a
  warning; Min above Max gives no range and a warning.
- The angle grows counterclockwise about the axis in the anchor's frame, so a
  mirrored anchor turns it clockwise in the world. The drag follows the pointer
  in the arc's plane and counts turns from the press. Seen edge on, the arc is
  dragged as the rim of a wheel. A reference parallel to the axis gives no
  handle. It snaps by the Rotate tool's step or the node's own.
- The point is a mark that drags in the view plane or the node's `plane`, with
  an arm per movable axis that drags along it alone. Min and Max are a box. It
  snaps by the Move tool's step, the node's own per axis, or the level module.
- A handle whose value is linked, and one of a playing scene, does not drag and
  says why on hover. The drag is cancelled by Escape, the Parameter Handles
  toggle, a mesh component mode, another edit or undo, and the removal of the
  node, the anchor or the scene.
- `Schematic_handle_tool` shares its drawing (`level/kit_handle_view.hpp`) and
  pointer input (`level/kit_handle_drag_input.hpp`) with the piece handles,
  which win at the same spot.

## Save and load

A save holds the value nodes, and the active piece nodes with a link or a
layout edit; it writes nothing when there are none. A glTF scene holds them in
`ERHE_node_graphs` (`doc/gltf_extensions/ERHE_node_graphs.md`), a USD scene in
a top-level `NodeGraph` prim (`doc/erhe/usd_node_graphs.md`). A prepared Scene
item has no schematic, and an import into another scene ignores the one of its
file. A load drops nodes and links it cannot read, with a warning, and finds
pins by name before slot.

## MCP tools

`get_schematic` reads it, with the `waiting_links`; `level_get_pieces` gives
the `drivers` of a piece as `<node>.<pin>` by parameter. It lists the
`connections`, with `include_connector_pins` also the pin places, and the
`connect_tip` of a drag; `schematic_add_node`, `schematic_remove_node`,
`schematic_set_parameter`, `schematic_connect`, `schematic_disconnect` and
`schematic_set_node_layout` edit it, one undo entry each.
`schematic_get_handles` and `schematic_drag_handle` read and drag the handles.
`open_schematic_window`, `schematic_select_nodes`, `schematic_set_view`,
`schematic_delete_selected` and `schematic_clipboard` drive the window. A piece node goes
with `Schematic.shown` and takes its values from its scene node, so the remove
and parameter tools refuse it.

`scripts/schematic_verify.py` checks all of this in the headless editor;
`--only-scale` measures a scene with 3000 pieces, `--only-handle-scale` one with
many handles.
