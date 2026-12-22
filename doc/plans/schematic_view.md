# Schematic view

Status: proposed

A graph editor window over the nodes of the current scene: kit pieces are
graph nodes, their shape parameters are pins, and value, math and handle
nodes that are not scene nodes drive them through links. It extends
`doc/editor/graph_editor.md` (the shared layer) and
`doc/editor/level_tools.md` ("Parameter changes", "Parameter rows",
"Connections", "Property flow"). The shared units S1 - S4, the kit graph,
the source facts F1 - F8 and the execution rules are in
[schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)
(the overview). Nothing of it is built; the current document it produces is
`schematic_view.md` under `doc/editor/`, created by A2.

## Requirements

- SV1 A Schematic window shows one graph per scene. A scene node with the
  schematic flag (SV9) is a graph node; a kit piece's node has one row per
  shape parameter with the row's widget, an input pin and an output pin.
- SV2 An inline edit of a parameter row equals the same edit in the
  Properties window: every drag step shows the full result in the viewport,
  the release records one undo entry, Escape restores.
- SV3 The graph also holds nodes that are no scene nodes: constants, math,
  expressions and handles. A link from an output to a parameter's input pin
  drives the parameter for as long as the link exists: every change of the
  source, by any writer, gives the parameter its new value in the same undo
  entry. One constant through a math node sets the height of three walls.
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
  canvas positions, links, values.
- SV8 Existing connector joins, attachments and surface attachments show as
  links between the nodes of their ends, and making or removing one in the
  canvas goes through the entry points the Level Kit window uses. The
  schematic adds no connection record of its own.
- SV9 An item flag says whether a node shows in the view: on by default for
  kit pieces, off for every other node; the user sets it per node.
- SV10 A link refuses a cycle, a type mismatch and a second link into one
  input, each with a message.
- SV11 Every action has an MCP tool, and every check runs headless.

## Design

### D1 Graph, ownership and storage

- `Scene_schematic` (`src/editor/schematic/scene_schematic.{hpp,cpp}`) is a
  `Graph_asset<Scene_schematic, Kit_graph, Kit_graph_node>`: one per
  `Scene_root`, made on first use (`Scene_root::get_schematic()`), hosted
  by the scene like the content library's graph assets. One graph per scene
  makes "one driver per parameter" the single-link rule of an input pin.
- It is saved through the shared serializer (C4) as the `schematic` member
  of the glTF `ERHE_node_graphs` extension and of the USD `erhe:scene`
  block (`doc/editor/scene_serialization.md`). A piece node saves the glTF
  uid of its scene node, as attachment records do. A graph with no node is
  not written.
- A piece node whose scene node is not in the scene is dormant: it keeps
  its links, drives nothing and takes nothing, and draws greyed, so an undo
  of a node's removal finds everything in place. A save leaves dormant
  nodes and their links out.

### D2 Which nodes show

- The carrier of SV9 is `Editor_item_flags::show_in_schematic`, subject to
  OA1 (F1: no application bit is free).
- `Level_kits::place()` gives a new piece the flag, except a foliage item
  (`Editor_item_flags::foliage`) and a generated child of a kit layout
  node. `c_kit_piece_version` goes to 2, and the load refresh gives a piece
  of an older record the flag, as version 1 gave the wind shapes'
  pieces `foliage_animation` (`Level_kits::refresh_piece()`).
- The schematic follows the flag and the scene from change notifications:
  `Node::handle_flag_bits_update()` and the scene's node registration reach
  `Scene_schematic::on_node_shown()` / `on_node_hidden()`. Nothing is
  polled.
- A new piece node takes its canvas position from the piece's place in
  plan (world x and z, scaled), so the canvas starts as a plan of the
  level; the window base's arrange command reorders it.
- A node that is no kit piece shows its name, its type and its connector
  pins if it is a floor layout (D7); it has no value pins (OA7).
- Canvas selection and scene selection are one for scene nodes: selecting
  a piece node selects the scene node and the reverse. Delete on a piece
  node clears the flag; it never removes the scene node. Value, math and
  handle nodes select in the canvas only (OA6).

### D3 Piece nodes

`Schematic_piece_node` (`src/editor/schematic/schematic_piece_node.*`), a
`Kit_graph_node` that is built from a shape definition, not from a
descriptor: a header (node name, shape display name) and, per parameter of
`Kit_shape_definition::parameters`, an input pin, the row drawn by
`kit_parameter_row()` through a `Kit_piece_editor`
(`level/kit_parameter_rows.hpp`), and an output pin. Pin keys: float
parameters `float`, int and enum parameters `int` (an enum's index). The
rows are the Properties rows, so SV2 holds by sharing the code and the
`Imgui_windows::queue()` path they use. A Replace rebuilds the pins; links
to a parameter of the same name and type stay, the others are removed in
the Replace's undo entry and reported.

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
  what Properties, the flow and the refusals read.
- `evaluate(std::span<const Schematic_piece_values> pieces,
  std::vector<Schematic_driven_value>& out_values)`: scene free, the
  program's external inputs are the linked output pins' current values;
  it fills a caller-owned list with the driven values that differ.
- `build_driven_operations(Scene_root&, std::span<const
  std::shared_ptr<erhe::scene::Node>> changed_sources,
  std::vector<std::shared_ptr<Operation>>& out_operations,
  std::vector<std::shared_ptr<erhe::scene::Node>>& out_changed)`: one
  `Kit_piece_parameters_operation` per piece whose values change
  (`Level_kits::make_parameters_operation()`).

A value the piece refuses (`Kit_parameter_values::validate()`, a
combination check) leaves the piece at its last value; the link carries
the message, the pin draws red with it as tooltip, and `get_schematic`
reports it, as an expression error does in `erhe::property` (D22).

Cycles: `Graph::connect()` refuses them per node (F2), so a piece cannot
drive itself and two pieces cannot drive each other, whichever parameters
the links name (OA5).

### D5 One undo entry, and the same result at every drag step

- A recorded change of the graph (a link made or removed, a value node's
  parameter, a node removed) is one `Compound_operation`: the graph
  operation, the driven pieces' parameter operations (D4), then
  `Kit_attachment_follow_operation` with the driven pieces as its edited
  pieces, so connection flow, fits and followers are part of the entry
  (`doc/editor/level_tools.md` "Property flow").
- A change of a source parameter by any other writer (a Properties edit,
  MCP, the flow itself, a seed change) reaches the driven pieces inside
  the follow operation that ends every kit change: its rounds (design K7.3
  of `doc/plans/level_kit_connections_design.md`) evaluate the driver for
  the pieces a round changed, and a link's value beats every supply. The
  rounds end at the Connection Step Limit, and a stop there is in the flow
  report.
- A live drag (SV5) runs the same compound outside the stack at every
  step, kept applied and taken back before the next step, and the release
  records it: the pattern of the flow preview
  (`Level_kits::run_flow_preview()`, "Flow preview"). The single-piece
  `preview_parameters()` stays what the rows of one piece use.

### D6 Writers of a parameter, by priority

1. A link. A driven parameter has the link's value. `set_parameters()` and
   every route to it refuse another value for it, naming the driver (OA4);
   the Properties and Level Kit rows draw it disabled with its value, the
   label prefix `=` and the tooltip "Driven by <node>.<pin>" (the row
   convention of D22), and a context menu with Disconnect (one undo entry,
   the value stays) and Show in Schematic.
2. An author's edit of a parameter no link drives: as today.
3. Connection property flow: `choose_supply()`
   (`level/kit_connection_flow.hpp`) skips a standard property whose mapped
   parameter is driven; the piece still supplies the driven value to its
   neighbours.
4. Derive from seed: making a link into a parameter clears its bit of the
   derive mask in the same entry, as the flow does, and the row's "from
   seed" box is disabled while driven. The seed parameter itself can be
   driven; the masked values then derive from the driven seed.
5. Kit layouts: a generated child of a kit layout node has no piece node
   (D2), so nothing drives it; the layout regenerates it as today.

A duplicate of a piece keeps the original's input links, so the copy is
driven like the original; it takes none of its output links.

### D7 Connections as links

Connection records can form cycles (K6.2), which `erhe::graph` refuses, so
connections are no graph links. A piece node and a floor layout node list
their connectors as canvas-only pins; for every `Kit_attachment` entry
(`read_kit_attachments()`) the window draws a link from the owner's
connector to the target's, and for a surface attachment a link from the
piece to its support; a dormant entry draws dashed. An end that is not
shown draws a stub with the end's name, whose context menu shows the node.
The list is rebuilt on the messages `Kit_connection_rows` reads again on
(an attachment write, a node inserted or removed, a rename, a floor's
layout write). A link drag between two connector pins calls
`Level_kits::connect_piece()`, deleting one calls the removal of
`level_remove_connection`; a refusal shows as the drag's tooltip and in
the log.

### D8 Handle nodes

Three descriptors in the kit graph core, each a value source with a
viewport handle; `Kit_handle` (`src/editor/level/graph/kit_handle.hpp`) is
the evaluated placement the tool reads.

| Node | Output | Inputs | Parameters |
|---|---|---|---|
| `handle_distance` | `float` | `origin` vec3, `axis` vec3 | `value`, `min`, `max`, `snap` (step, 0 for none), `meters_per_unit` |
| `handle_angle` | `float`, degrees | `origin`, `axis`, `reference` (the direction of 0) | `value`, `min`, `max`, `snap`, `radius` (of the handle's circle) |
| `handle_point` | `vec3` | `origin` | `value`, `min`, `max` (a box), `snap` (per axis, or the level module), `plane` (free, xz, xy, yz) |

- Placed relative to: the frame of the node's anchor, a weak reference to
  a scene node saved by uid; without one, the scene's origin. `origin`,
  `axis` and `reference` are in that frame and can be linked, so a handle
  sits at the top of a wall whose height it sets. The handle is at
  `origin + axis * value * meters_per_unit` (distance), on the circle of
  `radius` about `axis` (angle), at `origin + value` (point).
- `Parameter_handle_tool` (`src/editor/schematic/parameter_handle_tool.*`)
  is a `Point_set_tool` (`doc/editor/point_set_editing.md`): its points are
  the scene's handle nodes, shown in the scene's viewports while the
  window's Handles toggle is on (OA8). `apply_point_edit()` maps the
  gizmo's world delta to a value (the projection on the axis, the angle in
  the circle's plane, the clamped point), clamps it to the range, snaps it
  and runs one preview step of D5; `commit_point_edit()` records the
  compound, `cancel_point_edit()` restores.

### D9 MCP

Through the S2 templates with the prefix `schematic`: `get_schematic`,
`schematic_add_node`, `schematic_remove_node`, `schematic_set_parameter`,
`schematic_connect`, `schematic_disconnect`, `open_schematic_window`. A
piece node is named by its scene node's id or name and a pin by the
parameter's name. Added: `schematic_set_shown`, `schematic_get_handles`,
and `schematic_drag_handle` with `begin`, `step`, `end` and `cancel`, the
form of the existing gesture tools, so a check reads the scene while the
drag is held. `level_get_pieces` reports each driven parameter with its
driver.

## Units

Rules, sizes and the unit of work: overview "Shared units" and "Execution
rules". Every unit adds its group to `scripts/schematic_verify.py` (made by
A2 on `prepared_asset_verify.Editor`) and runs that group alone.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| A1 | The flag of D2: the bit, its registration and saved name, `place()`, version 2 and the load refresh; test `Kit_piece_version*` | S | sonnet | OA1 |
| A2 | `Scene_schematic` (D1), `Schematic_piece_node` without links (D3), the sync of D2, save and load, the S2 tools and `schematic_set_shown` (D9); groups `nodes`, `roundtrip` | M | opus | S4, A1 |
| A3 | `Schematic_window` on the window base: canvas, inline rows (SV2), selection and Delete (D2), the hierarchy's Show in Schematic entry; group `inline-edit` with a mid-drag read | M | opus | A2 |
| A4 | `Schematic_driver` (D4) and recorded changes (D5, first item): value, math and expression nodes drive parameters; refusals; tests `Schematic_driver*`; group `links` | M | opus | A3, OA2 |
| A5 | Live drags of value widgets (D5, third item); group `live`, read with the button held and after Escape | M | opus | A4 |
| A6 | Output pins and piece to piece links, the driver inside the follow rounds (D5, second item), cycle messages; group `piece-links` | M | opus | A5 |
| A7 | D6: flow skip (unit test beside `choose_supply`'s), derive mask, refusals, the rows' driven form, duplicate, Replace (D3), `level_get_pieces`; group `priority` | M | opus | A6 |
| A8 | D7 drawn: connector pins, links from records, stubs, the rebuild messages; group `connections` | M | opus | A3 |
| A9 | D7 edited: connect and remove from the canvas; group `connect-edit` | S | sonnet | A8 |
| A10 | The handle descriptors and `Kit_handle` (D8), anchors, the handles drawn in the viewport, `schematic_get_handles`; group `handles` with one `render_scene_image` | M | opus | A5 |
| A11 | `Parameter_handle_tool` drags (D8) and `schematic_drag_handle`; group `handle-drag`, read mid-drag | M | opus | A10 |
| A12 | Final pass (overview "Execution rules"), then the user's windowed test | - | orchestrator | all |

A3 is the first usable step: the window shows the pieces and edits them
inline. A4 and A5 give the driving links, A8 the connections; A8 and A9
depend only on A3 and can move ahead of A4 if the user asks for the
connection view first.

Reviews: R1 after A5 (the driver, the compound, the preview pattern
against SV3 and SV5 and the allocation and no-polling rules), R2 after A9
(precedence D6 against the flow engine, the overlay links), R3 after A11
(handles, MCP surface, the document), then A12.

Documents: A2 creates the current document (`Stability: experimental`)
and its index line; each later unit adds its section there.
A7 adds the driven-parameter statements to `doc/editor/level_tools.md`
"Parameter changes", "Parameter rows" and "Property flow"; A1 the version
to "Pieces". S1 and S2 rewrite `doc/editor/graph_editor.md` "The shared
layer" and shrink `doc/plans/graph_editor.md`.

## Verification

- Unit tests (`editor_level_tests`): `Kit_graph*` (overview),
  `Schematic_driver*` (evaluation, refusal kept at the last value, masks),
  the flow skip, the piece version.
- `scripts/schematic_verify.py`, one group per unit as the table names;
  every wait reads a reported state (`doc/testing.md` "Verify scripts").
  The drag groups read the scene while the gesture is held: the driven
  pieces' parameters, bounds and connection flow at a step equal those
  after the release, and those after Escape equal the start.
- Undo: each group that records ends with undo and redo and compares the
  pieces, the graph (`get_schematic`) and `level_get_connections` with the
  states before and after.
- Round trip: `roundtrip` saves, loads and compares `get_schematic`; the
  glTF and USD legs both run.
- The final pass is A12.

## Non-goals

- Value pins on nodes that are no kit pieces (transforms, lights, kit
  layout values): "Later".
- Links stored as `erhe::property` expressions, and expressions on kit
  parameters in the Properties rows (OA2).
- Driving material slots, connector switches or transforms.
- A second schematic per scene, schematic assets shared between scenes,
  and groups (subgraphs) in the schematic.
- Changes to the geometry graph beyond `Math_node` taking the shared
  operation table (S3).

## Open decisions

Blocking ones first. Each answer is recorded here as a ruling before the
units it names start.

- OA1 (blocks A1, and with it every unit but S1 - S4) The carrier of the
  schematic flag. F1: no application bit is free. Recommended: retire
  `render_bounding_volume` (registered, read nowhere) and give its bit to
  `show_in_schematic`; a file that names the retired flag loads without it
  (to verify in A1). Alternative: an attached bool property of the node
  with a computed default (`doc/erhe/property_system.md` D31), which needs
  no version step and gets its Properties row, undo and MCP from the
  property system, but is no item flag as the request asks.
- OA2 (blocks A4 on) Links as schematic graph links evaluated by
  `Schematic_driver` (D4), not as `erhe::property` expressions.
  Recommended: graph links. An expression cannot carry this today: kit
  parameters are one string value (`Kit_piece.parameters`), which is
  neither a source nor a target (D22); an expression delivers under the
  target's item host lock, while a parameter change swaps brushes and
  uploads a mesh through `Imgui_windows::queue()`; references resolve by
  item name, which is not an identity; and expressions are not saved yet
  (`doc/plans/property_system.md`). The `expression` node keeps tinyexpr
  formulas available inside the graph. If the user prefers native
  expressions, A4 - A7 are planned again around per-parameter properties.
- OA3 One schematic per scene, saved in the scene (D1). Recommended as
  stated; the alternative, schematic assets in the content library bound
  to nodes, allows two drivers for one parameter and needs a rule for it.
- OA4 A write to a driven parameter by another writer is refused (D6).
  The alternative follows D22, where a value write replaces the formula:
  the write removes the link. Recommended: refuse; the row and the MCP
  reply name the driver, and Disconnect is one action away.
- OA5 Cycles are refused per node (F2). A per-pin rule (a piece's width
  drives its neighbour's width while that neighbour's height drives its
  own) needs `erhe::graph` to sort by pin dependency. Recommended: per
  node now; the per-pin rule is "Later".
- OA6 Selection in the canvas is the scene selection for scene nodes (D2).
  The other graph windows keep canvas selection apart (Issue 252), because
  their nodes are no scene items; here they are.
- OA7 A node that is no kit piece shows a header and connector pins only.
- OA8 Schematic handles show whenever the window's Handles toggle is on,
  for the whole scene; the alternative shows a handle only while its
  anchor or its graph node is selected, as layout handles do.
- OA9 Two choices of the planner within SV9 and SV3: foliage items and
  the generated children of kit layout nodes do not get the flag by
  default (D2; a painted level holds thousands of them, and a layout
  regenerates its children), and a duplicated piece keeps its original's
  input links (D6).

## Later

- Value pins for kit layout nodes (their layout values) and for chosen
  numeric properties of other nodes.
- Cycles per pin (OA5).
- A handle bound directly to a piece parameter without a link, and handle
  kinds for a length between two points.
