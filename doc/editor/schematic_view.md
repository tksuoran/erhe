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
  during a parameter preview the previewed one. A link into a piece does not
  change it. A node that is no kit piece has no pins.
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
| `hidden` | `Schematic.shown` is false: the node is out of the graph and its links return with it |

A shape replacement keeps the links to parameters of the same name and type;
the others return when the shape does. A link made meanwhile keeps the input.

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
- Delete sets `Schematic.shown` false on a piece and removes value nodes and
  links, as one undo entry. Show All Kit Pieces brings hidden pieces back.
- The clipboard takes value nodes and the links among them.
- Automatic Layout runs only on command. While a scene plays the canvas is
  read only.
- A node outside the view is kept without being drawn
  (`doc/editor/graph_editor.md` "Nodes outside the view"). A change of a
  node's size or pins calls `note_layout_changed()`.

## Save and load

A save holds the value nodes, and the active piece nodes with a link or a
layout edit; it writes nothing when there are none. A glTF scene holds them in
`ERHE_node_graphs` (`doc/gltf_extensions/ERHE_node_graphs.md`), a USD scene in
a top-level `NodeGraph` prim (`doc/erhe/usd_node_graphs.md`). A prepared Scene
item has no schematic, and an import into another scene ignores the one of its
file. A load drops nodes and links it cannot read, with a warning, and finds
pins by name before slot.

## MCP tools

`get_schematic` reads it; `schematic_add_node`, `schematic_remove_node`,
`schematic_set_parameter`, `schematic_connect`, `schematic_disconnect` and
`schematic_set_node_layout` edit it, one undo entry each.
`open_schematic_window`, `schematic_select_nodes`, `schematic_set_view`,
`schematic_delete_selected` and `schematic_clipboard` drive the window. A piece node goes
with `Schematic.shown` and takes its values from its scene node, so the remove
and parameter tools refuse it.

`scripts/schematic_verify.py` checks all of this in the headless editor;
`--only-scale` measures a scene with 3000 pieces.
