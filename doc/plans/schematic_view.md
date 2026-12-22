# Schematic view

Status: proposed

A graph editor window over the nodes of the current scene: kit pieces are
graph nodes, their shape parameters are pins, and value, math and handle
nodes that are not scene nodes drive them through links. It extends
`doc/editor/graph_editor.md` (the shared layer) and
`doc/editor/level_tools.md` ("Parameter changes", "Parameter handles",
"Parameter rows", "Connections", "Property flow"). The rulings U1 and U2,
the source facts F1 - F14, the kit graph, the shared units S1 - S5, the
order and the harness are in
[schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)
(the overview). Nothing of it is built; the current document it produces
is `schematic_view.md` under `doc/editor/`, created by A2.

## Requirements

- SV1 A Schematic window shows one graph per scene. A scene node that is
  shown (SV9) is a graph node; a kit piece's node has one row per shape
  parameter with the row's widget, an input pin and an output pin beside
  it.
- SV2 An inline edit of a parameter row equals the same edit in the
  Properties window: every drag step shows the full result in the
  viewport, the release records one undo entry, Escape restores.
- SV3 The graph also holds nodes that are no scene nodes: constants, math
  and handles (U1). A link from an output to a parameter's input pin
  drives the parameter for as long as the link exists: every change of the
  source, by any writer, gives the parameter its new value in the same
  undo entry. One constant through a math node sets the height of three
  walls.
- SV4 A parameter's output pin drives other parameters and feeds math in
  the same way.
- SV5 A drag of a value in the graph (a constant's widget, a handle in the
  viewport) shows, at every step, what its release records: the driven
  pieces, their connection flow and their followers.
- SV6 A handle node shows as a draggable handle in the viewports of its
  scene; its output is the value the drag sets. Kinds: distance along an
  axis, angle about an axis, point. Each states what it is placed relative
  to, its range and its snap (D8).
- SV7 The graph is saved with the scene and comes back with it: nodes,
  canvas layout, links, values.
- SV8 Existing connector joins, attachments and surface attachments show
  as links between the nodes of their ends, and making or removing one in
  the canvas goes through the entry points the Level Kit window uses. The
  schematic adds no connection record of its own.
- SV9 A per-node setting says whether a node shows in the view: on by
  default for kit pieces, off for every other node; the user sets it per
  node (OA1 decides its carrier).
- SV10 A link refuses a cycle, a type mismatch and a second link into one
  input, each with a message.
- SV11 Every action has an MCP tool, and every check runs headless.

## Design

### D1 Graph, ownership and storage

- `Scene_schematic` (`src/editor/schematic/scene_schematic.{hpp,cpp}`) is
  a `Graph_asset<Scene_schematic, Kit_graph, Kit_graph_node>`: one per
  `Scene_root`, made on first use (`Scene_root::get_schematic()`), owned
  by the scene as `Scene_settings` is and not listed in the content
  library. One graph per scene makes "one driver per parameter" the
  single-link rule of an input pin.
- It is saved through the shared serializer (C4): the `schematic` member
  of the glTF `ERHE_node_graphs` extension, and in USD a `NodeGraph` prim
  as the graph assets are (`doc/editor/scene_serialization.md`). A piece
  node saves the glTF uid of its scene node, as attachment records do. A
  graph with no value node, no link and no layout edit is not written.
- A piece node whose scene node is not in the scene is dormant: it keeps
  its links, drives nothing and takes nothing, and draws greyed, so an
  undo of a node's removal finds everything in place. A save leaves
  dormant nodes and their links out. Two scene nodes with one uid (a file
  imported twice) are both dormant, as their attachments are.

### D2 Which nodes show

- The setting of SV9 is the bool `Schematic.shown` of a node (OA1), with
  the computed default "the node carries `Kit_piece`, is no foliage item
  (`Editor_item_flags::foliage`) and is no generated child of a kit layout
  node". Properties shows its row, and `set_item_property` writes it; both
  are undoable. Nothing is written when a piece is placed, and a scene
  made before this work shows its pieces by the same default (U2 needs no
  step for it).
- `Scene_schematic` follows the scene from the node-system change sites
  (`doc/erhe/scene.md` "Node systems"; the precedent is
  `Geometry_graph_mesh_system`): a node registered or unregistered, and a
  write of `Kit_piece` or `Schematic.shown`, add or remove the piece node.
  Nothing is polled.
- A new piece node takes its canvas position from the piece's place in
  plan (world x and z, scaled), so the canvas starts as a plan of the
  level; the window base's arrange command reorders it. Such a position is
  a built layout (`note_layout_built()`), no undo entry.
- A node that is no kit piece shows its name, its type and, for a floor
  layout, its connector rows (D7); it has no value pins (OA6).
- Selection: selecting a piece node selects its scene node, and a scene
  selection selects the piece nodes of its items; value, math and handle
  nodes select in the canvas only (OA5).
- Delete and the clipboard keys act while the window holds the edit focus
  (F3). Delete removes value nodes and links; on a piece node it writes
  `Schematic.shown` false and never removes the scene node. Copy, cut,
  paste and duplicate take value nodes with the links among them; piece
  nodes are left out.

### D3 Piece nodes

`Schematic_piece_node` (`src/editor/schematic/schematic_piece_node.*`) is
a `Kit_graph_node` built from a shape definition: a header (node name,
shape display name) and, per parameter of
`Kit_shape_definition::parameters`, the row drawn by `kit_parameter_row()`
through a `Kit_piece_editor` (`level/kit_parameter_rows.hpp`) on a
`graph_parameter_row()` line, with an input pin and an output pin beside
the line (S2). Pin keys: float parameters `float`, int and enum parameters
`int` (an enum's index). The rows are the Properties rows, so SV2 holds by
sharing the code and the `Imgui_windows::queue()` path they use.

- The parameters with pins are all of the shape's, `seed`, `shading` and
  `detail` included; a node holds 16 pins per direction (F2), and a test
  asserts that every shape of the library fits.
- A piece whose record does not read shows its shape id and the problem
  and has no pins.
- A Replace rebuilds the pins; links to a parameter of the same name and
  type stay, the others are removed in the Replace's undo entry and named
  in its report.

### D4 Links are graph links, evaluated by `Schematic_driver`

Subject to OA2. A link is an `erhe::graph` link of the schematic, stored
and undone by the shared layer. `Schematic_driver`
(`src/editor/schematic/schematic_driver.*`) owns the compiled
`Kit_graph_program` of the schematic (compiled again by each structural
graph operation's execute and undo) and two maps kept by the link
operations: per piece node a 64-bit mask of driven parameters (the width
of the derive mask), and per source parameter its sinks.

- `is_driven(const erhe::scene::Node&, std::size_t parameter_index) const
  -> bool` and `get_driver_text(node, parameter_index, std::string& out)`:
  what the rows, the handles, the flow and the refusals read.
- `evaluate(std::span<const Schematic_piece_values> pieces,
  std::vector<Schematic_driven_value>& out_values)`: scene free and unit
  tested; the program's external inputs are the linked output pins'
  current values, and it fills a caller-owned list with the driven values
  that differ.
- `build_driven_operations(Scene_root&, std::span<const
  std::shared_ptr<erhe::scene::Node>> changed_sources,
  std::vector<std::shared_ptr<Operation>>& out_operations,
  std::vector<std::shared_ptr<erhe::scene::Node>>& out_changed)`: one
  `Kit_piece_parameters_operation` per piece whose values change
  (`Level_kits::make_parameters_operation()`).

A value the piece refuses (`Kit_parameter_values::validate()`, a
combination check) leaves the piece at its last value; the link carries
the message, the pin draws red with it as tooltip, and `get_schematic`
reports it. A float into an int pin is refused at the link; an int feeds a
float (F2).

Cycles: `Graph::connect()` refuses them per node (F2), so a piece cannot
drive itself and two pieces cannot drive each other, whichever parameters
the links name (OA4).

### D5 One undo entry, and the same result at every drag step

- A recorded change of the graph (a link made or removed, a value node's
  parameter, a node removed) is one `Compound_operation`: the graph
  operation, the driven pieces' parameter operations (D4), then
  `Kit_attachment_follow_operation` with the driven pieces as its edited
  pieces, so connection flow, fits and followers are part of the entry
  (`doc/editor/level_tools.md` "Property flow").
- A change of a source parameter by any other writer (a Properties edit, a
  piece handle drag, MCP, the flow, a seed change, a write of the raw
  record) reaches the driven pieces inside the follow operation that ends
  every kit change (F9): its rounds evaluate the driver for the pieces a
  round changed, and a link's value beats every supply. The rounds end at
  the Connection Step Limit, and a stop there is in the flow report.
- Live drags (SV5). A row or handle drag of a source piece is a parameter
  preview, whose every step executes that follow operation and keeps it
  applied, so the driven pieces follow it with no further code. A drag of
  a value node's widget or of a handle node has no edited piece: the
  preview state of `Level_kits` gains a step made of the compound's kit
  part (the driven operations and the follow), kept applied and taken back
  before the next step, ended by everything that ends a parameter preview
  (F9); the release records the compound of the first item. Steps ask for
  `Kit_tangents::preview` brushes, the release for final ones.

### D6 Writers of a parameter, by priority

1. A link. A driven parameter has the link's value. `set_parameters()`,
   `begin_handle_drag()` and every route to them refuse another value for
   it, naming the driver (OA3); a write of the raw record is followed by
   the link's value in the same entry (F10, D5). The Properties and Level
   Kit rows draw it disabled with its value, the label prefix `=` and the
   tooltip "Driven by <node>.<pin>" (the row convention of D22), and a
   context menu with Disconnect (one undo entry, the value stays) and
   Show in Schematic. `Kit_piece_handle_tool` shows no handle for a driven
   parameter.
2. An author's edit of a parameter no link drives: as today.
3. Connection property flow: `choose_supply()`
   (`level/kit_connection_flow.hpp`) skips a standard property whose
   mapped parameter is driven; the piece still supplies the driven value
   to its neighbours.
4. Derive from seed: making a link into a parameter clears its bit of the
   derive mask in the same entry, as the flow does, and the row's "from
   seed" box is disabled while driven. The seed parameter itself can be
   driven; the masked values then derive from the driven seed.
5. Kit layouts: a generated child of a kit layout node has no piece node
   (D2), so nothing drives it; the layout regenerates it as today.

A duplicate of a piece keeps the original's input links, so the copy is
driven like the original; it takes none of its output links (OA8).

### D7 Connections as links

Connection records can form cycles, which `erhe::graph` refuses, and a
node's 16 pins are taken by its parameters, so connections are no graph
links. A piece node and a floor layout node list their connectors as rows
of a "Connectors" section, each with a canvas pin that is no
`erhe::graph` pin (ids from a range of their own). For every
`Kit_attachment` entry (`read_kit_attachments()`) the window draws a link
from the owner's connector to the target's, and for a surface attachment
a link from the piece to its support; a dormant entry draws dashed. An
end that is not shown draws a stub with the end's name, whose context
menu shows the node. The list is rebuilt on the messages
`Kit_connection_rows` reads again on (an attachment write, a node inserted
or removed, a rename, a floor's layout write). A link drag between two
connector pins calls `Level_kits::connect_piece()`, deleting one calls the
removal of `level_remove_connection`; a refusal shows as the drag's
tooltip and in the log.

### D8 Handle nodes

Three descriptors in the kit graph core, each a value source with a
viewport handle; `Kit_graph_handle` (`level/graph/kit_graph_handle.hpp`)
is the evaluated placement a tool reads.

| Node | Output | Inputs | Parameters |
|---|---|---|---|
| `handle_distance` | `float` | `origin` vec3, `axis` vec3 | `value`, `min`, `max`, `snap` (step; 0 takes the Move tool's Snap Value), `meters_per_unit` |
| `handle_angle` | `float`, degrees | `origin`, `axis`, `reference` (the direction of 0) | `value`, `min`, `max`, `snap`, `radius` (of the arc) |
| `handle_point` | `vec3` | `origin` | `value`, `min`, `max` (a box), `snap` (per axis, or the level module), `plane` (free, xz, xy, yz) |

- Placed relative to: the frame of the node's anchor, a weak reference to
  a scene node saved by uid; without one, the scene's origin. `origin`,
  `axis` and `reference` are in that frame and can be linked, so a handle
  sits at the top of a wall whose height it sets. The grip is at
  `origin + axis * value * meters_per_unit` (distance), on the arc of
  `radius` about `axis` (angle), at `origin + value` (point).
- Range: `min` and `max`, clamped at every step. Snap: as the piece
  handles snap (the Move tool's Snap Enable or Ctrl, absolute or relative),
  by the node's `snap` step when it is above 0.
- Drawing, picking and the readout are the piece handles': the view form,
  the pick tests and the draw calls of `Kit_piece_handle_tool` (F8) move
  to `level/kit_handle_view.{hpp,cpp}`, taking a handle in world space and
  its kind, and both tools call them. `handle_distance` draws as a `line`
  handle; `handle_angle` adds the arc form; `handle_point` is a point of a
  `Point_set_tool` (`doc/editor/point_set_editing.md`), moved with its
  gizmo.
- `Schematic_handle_tool` (`src/editor/schematic/schematic_handle_tool.*`),
  a background tool and an `Analytic_hover_provider` as the piece tool is,
  shows the handle nodes of a scene in its viewports under the Debug
  Visualization "Parameter Handles" toggle (OA7), follows the graph from
  its operations and the anchors from their transform messages, and drags
  through the value preview of D5: a step maps the pointer's motion along
  the axis (or in the arc's plane) since the press to a value, clamps and
  snaps it; the release records the compound; Escape and whatever ends a
  parameter preview cancel. A piece handle under the pointer wins over a
  schematic handle at the same spot.

### D9 Play, animation and expressions

- While a scene plays, every schematic edit is refused through
  `Operation_stack::get_play_refusal()`: the window's widgets sit in a
  `Play_gate_scope`, the handle tool calls `refuse_gesture_during_play()`,
  and no `schematic_*` tool is a play tool (F11). The graph is read and
  drawn as it is.
- Animation does not reach a kit parameter: the record is a string and no
  `Kit_piece` property is animatable (F10). A driven parameter therefore
  never meets an animated layer.
- A value node's parameters are no registered properties (overview "The
  kit graph"), so no expression and no channel writes one outside an undo
  entry. Driving a constant from a scene item's property is "Later".

### D10 MCP

The kit graph tool templates with the prefix `schematic`: `get_schematic`,
`schematic_add_node`, `schematic_remove_node`, `schematic_set_parameter`,
`schematic_connect`, `schematic_disconnect`, `schematic_set_node_layout`,
`open_schematic_window`. A piece node is named by its scene node's id or
name and a pin by the parameter's name. Added: `schematic_get_handles`,
and `schematic_drag_handle` with the `action` values of
`level_drag_piece_handle` (`drag`, `move`, `release`, `cancel`), so a
check reads the scene while the drag is held. `level_get_pieces` reports
each driven parameter with its driver. Shown and hidden go through
`set_item_property`.

## Units

Sizes and the unit of work: overview "Shared units"; rules: overview
"Harness". Every unit adds its group to `scripts/schematic_verify.py`
(made by A2 on `prepared_asset_verify.Editor`) and runs that group alone.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| A1 | `Schematic.shown` with its computed default (D2) by ruling OA1; test `Schematic_shown*` | S | opus | OA1 |
| A2 | `src/editor/kit_graph/`: `Kit_graph`, pin keys, `Kit_graph_node`, the undo traits. `Scene_schematic` (D1), `Schematic_piece_node` without links (D3), the sync of D2, save and load, `get_schematic`; groups `nodes`, `roundtrip` | M | opus | S1, S2, A1 |
| A3 | `Schematic_window` on the window base: canvas, inline rows (SV2), selection, Delete and the clipboard rules (D2), the hierarchy's Show in Schematic entry, the window's Show All Kit Pieces command, the play gate (D9); group `inline-edit` with a mid-drag read | M | opus | A2 |
| A4 | `Schematic_driver` (D4) and recorded changes (D5, first item): value and math nodes drive parameters; refusals; tests `Schematic_driver*`; group `links` | M | opus | S4, OA2 |
| A5 | The value preview (D5, third item) for value node widgets; group `live`, read with the button held and after Escape | M | opus | A4 |
| A6 | Output pins and piece to piece links, the driver inside the follow rounds (D5, second item), cycle messages; group `piece-links` with a row drag and a piece handle drag of the source read mid-drag | M | opus | A5 |
| A7 | D6: flow skip (unit test beside `choose_supply`'s), derive mask, refusals, the rows' driven form, no piece handle for a driven parameter, duplicate, Replace (D3), `level_get_pieces`; group `priority` | M | opus | A6 |
| A8 | D7 drawn: connector rows and pins, links from records, stubs, the rebuild messages; group `connections` | M | opus | A3 |
| A9 | D7 edited: connect and remove from the canvas; group `connect-edit` | S | sonnet | A8 |
| A10 | `level/kit_handle_view.*` out of `Kit_piece_handle_tool` (D8), behavior unchanged; `level_tools_verify.py --only-piece-handles` | M | opus | - |
| A11 | `handle_distance`, `Kit_graph_handle`, anchors, `Schematic_handle_tool` drawing and dragging, `schematic_get_handles`, `schematic_drag_handle`; group `handles` with one `render_scene_image` and a mid-drag read | M | opus | A5, A10 |
| A12 | `handle_angle` with the arc form; group `handle-angle` | M | opus | A11 |
| A13 | `handle_point` on `Point_set_tool`; group `handle-point` | M | opus | A11 |
| A14 | Final pass (overview "Harness"), then the user's windowed test | - | orchestrator | all |

A3 is the first usable step: the window shows the pieces and edits them
inline. A4 and A5 give the driving links, A8 the connections, A11 the
first handle. A8 and A9 depend only on A3 and A10 on nothing, so they can
move ahead if the user asks for the connection view or the handles first.
A12 and A13 ship separately and in either order.

## Harness

The roles, the brief rules, the build trees and the final pass are the
overview's "Harness". Coding models: the "Coder" column above; A9 is the
one `sonnet` unit (two calls into existing entry points), the others
decide ownership, undo composition or tool behavior.

Reviews (Fable, medium effort):

- R0 (overview) after A3.
- R1 after A6: the driver, the compound, the value preview against SV3
  and SV5, the allocation and no-polling rules.
- R2 after A9: precedence D6 against the flow engine, the overlay links.
- R3 after A13: handles, the MCP surface, the document.

Documents: A2 creates the current document (`Stability: experimental`)
and its index line; each later unit adds its section there. A7 adds the
driven-parameter statements to `doc/editor/level_tools.md` "Parameter
changes", "Parameter handles", "Parameter rows" and "Property flow"; A10
its file to "Parameter handles". S1 and S2 rewrite
`doc/editor/graph_editor.md` "The shared layer" and "Node layout" and
shrink `doc/plans/graph_editor.md`.

## Verification

- Unit tests (`editor_level_tests`): `Kit_graph*` (overview),
  `Schematic_driver*` (evaluation, a refused value kept at the last one,
  masks), the flow skip, `Schematic_shown*`.
- `scripts/schematic_verify.py`, one group per unit as the table names;
  every wait reads a reported state. The drag groups read the scene while
  the gesture is held: the driven pieces' parameters, bounds and
  connection flow at a step equal those after the release, and those
  after Escape equal the start.
- Undo: each group that records ends with undo and redo and compares the
  pieces, the graph (`get_schematic`) and `level_get_connections` with
  the states before and after.
- Round trip: `roundtrip` saves, loads and compares `get_schematic`; the
  glTF and USD legs both run.
- Play: `inline-edit` starts a play and reads the refusal of one edit.
- The final pass is A14.

## Non-goals

- Value pins on nodes that are no kit pieces (transforms, lights, kit
  layout values): "Later".
- Links stored as `erhe::property` expressions, and expressions on kit
  parameters in the Properties rows (OA2).
- Animation of kit parameters and of value nodes (D9).
- Driving material slots, connector switches or transforms.
- A second schematic per scene, schematic assets shared between scenes,
  and groups in the schematic.
- Loading scenes made before this work with any schematic state (U2).
- Changes to the geometry graph beyond `Math_node` taking the shared
  operation table (S3) and the proof node of S2.

## Open decisions

Blocking ones first. Each answer is recorded in the overview's "Rulings"
before the units it names start.

- OA1 (blocks A1, and with it all of plan A) The carrier of SV9. The
  request asks for an item flag. Three carriers:
  - An attached bool property `Schematic.shown` with a computed default
    (D2). Its Properties row, undo, `set_item_property`, save and change
    notification exist (`doc/erhe/property_system.md` section 4.23, the
    node-system change sites), and the default needs no write at a
    placement. It is no bit, so an `Item_filter` cannot test it; the
    schematic keeps its own node list and needs none.
  - `Editor_item_flags::show_in_schematic` in the bit of
    `render_bounding_volume`, which is registered and read nowhere (F1).
    `place()` sets it on new pieces and the window's Show All Kit Pieces
    command on the others; a flag change needs a new route from
    `handle_flag_bits_update()` to the schematic, and `set_item_flags`
    stays without undo.
  - Bit 31 (F1): `application_first_bit` goes from 32 to 31. It spends the
    library's only spare bit for an editor concept and changes
    `erhe::item` (`CHANGELOG.md`); the rest is as the second carrier.
  Recommended: the property. If the user keeps the flag: the bit of
  `render_bounding_volume`.
- OA2 (blocks A4 on) Links as schematic graph links evaluated by
  `Schematic_driver` (D4), not as `erhe::property` expressions.
  Recommended: graph links. What speaks for expressions: they are the
  editor's own mechanism, push driven, with cycle checks, rows and MCP
  (D22). What stops them here (F10): a piece's parameters are one string,
  which is no source and no target, so each shape's parameters would
  first become registered properties; an expression result is delivered
  outside an operation, while a kit change is an undo entry with its
  follow operation (flow, fits, followers); a reference names its source
  by name or path, not by identity; and an expression on a scene item is
  not saved. If the user prefers expressions, A4 - A7 are planned again
  around per-parameter properties.
- OA3 A write to a driven parameter by another writer is refused (D6). The
  alternative follows D22, where a value write replaces the formula: the
  write removes the link. Recommended: refuse; the row and the MCP reply
  name the driver, and Disconnect is one action away.
- OA4 Cycles are refused per node (F2). A per-pin rule (a piece's width
  drives its neighbour's width while that neighbour's height drives its
  own) needs `erhe::graph` to sort by pin dependency. Recommended: per
  node now; the per-pin rule is "Later".
- OA5 Selection in the canvas is the scene selection for scene nodes (D2).
  The other graph windows keep canvas selection apart, because their
  nodes are no scene items; here they are.
- OA6 A node that is no kit piece shows a header and connector rows only.
- OA7 Handle nodes show for the whole scene whenever the viewport's
  Parameter Handles toggle is on; the alternative shows one only while
  its anchor or its graph node is selected, as piece handles show for the
  selected piece. Recommended: the whole scene, since a handle node is a
  control the author placed.
- OA8 Three choices of the planner within SV9 and SV3: foliage items and
  the generated children of kit layout nodes are not shown by default
  (D2; a painted level holds thousands of them, and a layout regenerates
  its children), one schematic per scene saved in the scene (D1; schematic
  assets bound to nodes would allow two drivers for one parameter), and a
  duplicated piece keeps its original's input links (D6).

## Later

- Value pins for kit layout nodes (their layout values) and for chosen
  numeric properties of other nodes.
- A value node's parameter as a registered property, so an expression on
  it reads a scene item (`{cube/world_translation.x}` sets a height); it
  needs the delivery turned into a recorded kit change.
- Cycles per pin (OA4).
- A piece handle of a driven parameter that drags the driving constant.
- A handle kind for a length between two points.
