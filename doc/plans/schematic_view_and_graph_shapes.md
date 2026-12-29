# Schematic view and graph-defined kit shapes: shared parts and order

Status: in progress

Two plans extend the geometry graph:

- A, [schematic_view.md](schematic_view.md): a graph editor window over the
  nodes of the current scene. Kit pieces are graph nodes, their parameters
  are pins, and value, math and handle nodes drive them.
- B, [level_kit_graph_shapes.md](level_kit_graph_shapes.md): a level kit
  shape type defined by a geometry graph group in place of a C++
  generator.

This document owns what both use: the rulings, the source facts, the
shared units S0 - S5, the data flow of all units with the order it gives,
and the harness. It extends `doc/editor/graph_editor.md` and
`doc/editor/geometry_nodes.md`. A unit's row says when it is built.

## Rulings

- U1 (user, 2026-12-22) "Parameter pins are so that user can use graph
  nodes with them, and graph could contain constant values or math. graph
  could have nodes that show as handles in the viewport window."
- U2 (user, 2026-12-22) "we dont need to support old scenes / content
  uding level kit shapes - no migration needed". Scenes and saved content
  made before this work need not load or look the same after it. Content
  made with the new code round-trips through save and load, and undo works
  within a session.
- U3 (user, 2026-12-22, on OA1) Whether a node shows in the schematic is
  the attached bool property `Schematic.shown` with a computed default,
  not an item flag.
- U4 (user, 2026-12-22, on OA2) "graph link - we could add tinyexpr based
  expression node types if needed". Links are graph links. The geometry
  graph's `expression` node (S5) is no standing unit: it is built when a unit
  shows that it needs one.
- U5 (user, 2026-12-22, on OB2) A handle node of a shape graph declares a
  built per-piece parameter handle.
- U6 (user, 2026-12-22, on OB7) A converted shape's C++ original is
  removed at the review after its conversion.

- U7 (user, 2026-12-22, on OB1) "we extend geometry graph. you can run
  experiment if it is useful somehow". Kit shapes are geometry graph
  groups, and the schematic holds a `Geometry_graph`; the editor has one
  family of graph nodes. The experiment is unit B1 of plan B.
- U8 (user, 2026-12-22) "Work independently [...] proceed with recommended
  choices, use fable as advisor if in doubt - i'll review later". The
  recommendations of the open decisions OA3 - OA8 (plan A) and OB3 - OB6
  and OB8 - OB10 (plan B) are what is built; the user reviews them
  afterwards. No unit waits for the user.

How U1 meets what is built: a placed piece already shows viewport handles
for its dimension parameters when it is the only selected item, and a drag
sets that piece's own parameter (F8). Plan A adds handle nodes that are
value sources of the scene's graph; plan B lets a shape graph declare the
built per-piece handles (U5).

## Source facts

Read in the source and the documents at the head of `power_deluxe` on
2026-12-22. A unit that relies on one reads the named file first.

- F1 Item flags. The library uses bits 0 - 30 (`Item_flags::count` is 31),
  the application range is bits 32 - 63 (`application_first_bit`), and bit
  31 belongs to neither (`src/erhe/item/erhe_item/item_flags.hpp`).
  `Editor_item_flags` uses all 32 application bits
  (`src/editor/editor_item_bits.hpp`); `render_bounding_volume` (index 11)
  is registered and read nowhere else under `src/`. Flags are saved by
  name; a load clears every persistent flag a node's list does not name
  (`apply_persistent_item_flags()`), and a name the reader does not know
  gives no bit (`src/erhe/gltf/erhe_gltf/gltf_item_flags.cpp`). An authored
  flag has a bridged bool row in Properties (undoable); MCP
  `set_item_flags` writes the bits without an undo entry. A flag change
  reaches code through the virtual `Item_base::handle_flag_bits_update()`
  only; no message carries it.
- F2 (as it was before S3) `erhe::graph`. `Graph::would_create_cycle()` walks nodes, not pins: a
  self link, and two nodes linked both ways through different pins, are
  cycles. `are_keys_compatible()` is virtual (default: equal keys);
  `Geometry_graph_window::handle_link_create()` compares keys itself and
  does not call it. `Graph::sort()` orders the nodes topologically. A node
  has at most 32 input and 32 output pins (`max_pin_count`,
  `src/erhe/graph/erhe_graph/`). The kit shapes with the most parameters
  (`architecture.window_wall`, `architecture.tower`) have 13 with `shading`
  and `detail`.
- F3 `Graph_editor_window_base` holds the node editor context, the canvas
  loop and its hooks, link create and delete, the palette, the context
  menus, the clipboard, Delete, the edit focus, the undoable canvas layout
  and the automatic layout (`doc/editor/graph_editor.md` "The canvas
  loop"). `Rendergraph_window` is a third user of the base with a loop of
  its own.
- F4 Node content. `Graph_editor_node::node_editor()` lays the frame out in
  canvas units; the content is placed by the graph content layout, one call
  per line (`graph_parameter_row()`, `graph_line()`, `graph_text_line()`,
  `graph_box()`), and the node height is the layout's
  (`doc/editor/graph_editor.md` "Node layout"). A pin sits
  beside a content line when the node states it with `graph_line_pin()`,
  which takes an `erhe::graph` pin.
- F5 The geometry graph's value and math nodes (`Float_value_node`,
  `Integer_value_node`, `Vector_value_node`, `Math_node`,
  `src/editor/geometry_graph/nodes/`) derive from `Geometry_graph_node` and
  evaluate through `evaluate(Geometry_graph&)`; `Math_node::Math_operation`
  (add, subtract, multiply, divide, power, min, max, abs, sqrt, sine,
  cosine) and its arithmetic are inline in `math_node.cpp`; the operation is
  saved by index, so operations are only ever appended. The geometry
  graph has no expression node and saves no expressions.
- F6 (as it was before B1) The geometry graph today (`doc/editor/geometry_nodes.md` "Groups",
  `doc/editor/geometry_graph_mesh.md`): groups have typed interface pins
  (geometry, float, int, bool, vec3, vec4, mat4, material and others) with
  instance values that are properties; definitions are embedded entries or
  files, entered and edited live; `Geometry_graph::evaluate()` runs on the
  calling thread; a join carries every attribute, the transform a fixed
  list; mesh bakes have keys and a cache; nodes are timed (`Node_timer`).
  A `Graph_mesh` holds one baked product, one evaluation run is in flight
  for all assets, node objects hold their payloads, every node derives from
  `Graph_editor_node` (ImGui in its header), and no unit test builds the
  node classes.
- F7 Geometry graph node parameters are registered properties bridged
  onto the node's members, with `Property_flags::none`: Node Properties
  rows, `set_item_property` and expressions write them, no animation
  channel does, and the graph JSON is their only serializer; it saves no
  expressions (`doc/erhe/property_system.md` section 4.5). The texture
  graph saves its nodes' expressions under `expressions`
  (`doc/editor/texture_graph.md` "Parameter expressions").
- F8 (as it was before A10) Parameter handles are built (`doc/editor/level_kit_shapes.md`
  "Parameter handles", `doc/editor/level_tools.md` "Handle drags" and
  "Parameter handles"): `Kit_shape_definition::handles` lists
  `Kit_parameter_handle` entries (kinds `face`, `line`, `proportional`,
  with a place, a span and a condition), `Kit_piece_handle_tool` draws,
  picks and drags the handles of the only selected piece,
  `Level_kits::begin_handle_drag()`, `step_handle_drag()` and
  `release_handle_drag()` run a parameter preview, and MCP has
  `level_get_piece_handles` and `level_drag_piece_handle`. The tool's
  drawing and picking are private to it and tied to its target piece; the
  drawing goes through the debug renderer.
- F9 Parameter changes (`doc/editor/level_tools.md` "Parameter changes"):
  `set_parameters()` is one undo entry that ends in
  `Kit_attachment_follow_operation`; `preview_parameters()` shows a step
  outside the undo history by executing that follow operation and keeping
  it applied; one preview is live at a time; `Operation_stack` ends it
  before any entry. A preview step asks for `Kit_tangents::preview`
  brushes, the release for final ones.
- F10 A piece's parameters are one string property,
  `Kit_piece.parameters`; a string is neither a source nor a target of an
  expression and has no keyframe form, and no `Kit_piece` property is
  animatable. An expression names its source by item name or path, and its
  text on a scene item is session state (`doc/erhe/property_system.md`
  D22). A write of the record through the property path is followed by the
  mesh in the same undo entry
  (`Level_kits::append_record_mesh_follow_up()`).
- F11 While a scene plays, edits are refused and the undo stack is frozen:
  `Operation_stack::get_play_refusal()`, `Play_gate_scope`, and the MCP
  server runs only `get_play_tools()` (`doc/editor/operations.md` "While a
  scene plays").
- F12 The kit shape code depends on `erhe::geometry`, glm and fmt only, so
  `editor_level_tests` builds it without the editor. `Kit_shape_library`
  builds its table once in its constructor, has no call that adds or
  replaces a shape, and adds `shading`, `detail` and the detail wrappers
  there; values hold pointers into the table; thumbnails index it by
  pointer offset and run generators on the background executor
  (`level/kit_shape_library.cpp`, `level/kit_thumbnails.cpp`).
- F13 `erhe::property::Expression` compiles a tinyexpr formula whose
  variables are `{object/property}` references of one `Dependency_object`;
  it has no form over plain named variables
  (`src/erhe/property/erhe_property/expression.hpp`).
- F14 The twin geometry and texture tool bodies of
  `src/editor/mcp/mcp_server_graphs.cpp` are still separate functions;
  a few helpers are templates (`describe_graph_asset<>`,
  `apply_graph_clipboard<>`).
- F15 (as it was before S3) Evaluating a definition for given inputs exists as
  `Group_node::evaluate()` (`geometry_graph/nodes/group_nodes.cpp`): it
  hands each input to its `Group_input_node`, marks it dirty only when the
  value differs, runs the subgraph's `Geometry_graph::evaluate()` on the
  calling thread and reads the `Group_output_node`s.
  `Group_node::make_shadow()` copies a subgraph through
  `make_evaluation_snapshot()` (`geometry_graph_snapshot.cpp`). A node's
  `evaluate()` is written to run on a worker's private clone. The node
  factory and `Group_node` take `App_context&`; a group has at most 32
  inputs and 32 outputs (F2). The undo traits and
  `commit_parameter_operation()` of geometry nodes name
  `Geometry_graph_window` and `Graph_mesh`
  (`geometry_graph_operations.hpp`).
- F16 `Kit_mesh_builder::add_mesh()` (`level/kit_mesh_builder.cpp`)
  appends a mesh under the current slot, splits quads into triangles,
  keeps corner texture coordinate 0 and reads no hard edges and no
  normals.

## One graph family

By U7 everything is a geometry graph (`src/editor/geometry_graph/`):

- The schematic of a scene is a `Geometry_graph` in an asset of its own,
  `Scene_schematic`, with the existing value and math nodes, a kit piece
  node kind and handle nodes (plan A). It is evaluated on the main thread
  inside the change that needs it; the async engine schedules `Graph_mesh`
  assets only and never sees it.
- A kit shape is a geometry graph group file, evaluated per set of
  parameter values by detached group instances (plan B).
- What both need from the geometry graph is in S3 and S4: nodes that
  record against the asset and window of their graph, an `int` output
  that feeds a `float` input, and the general nodes `bool`, `compare`,
  `switch`, `random`, `frame`, `repeat` and the math operations `floor`,
  `ceil` and `round`.

## Shared units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above.

| Unit | Content | Size | Coder |
|---|---|---|---|
| S0 | Preparation, repeated before each wave that adds files: the empty source files of the wave's units are created and listed in `src/editor/CMakeLists.txt` and the test CMake files, so parallel units do not edit the lists (`doc/agents/orchestration_harness.md` "Parallel coders") | S | orchestrator |
| S1 | Built: the canvas loop, link create and delete, the hover highlight and the node editor context are in `Graph_editor_window_base` (`doc/editor/graph_editor.md` "The canvas loop"). For A8: Delete collects graph links only, so links that are no graph links need `collect_selected_links()` or `delete_selected_items()` opened | M | opus |
| S2 | Built: `graph_line_pin()` puts a pin beside a content line, placed in the same frame (`doc/editor/graph_editor.md` "Node layout"). For A8: the canvas-only connector pins need a sibling of it, since it takes an `erhe::graph` pin; the layout keeps the line's center | M | opus |
| S3 | Built: `IGeometry_graph_owner`, `Geometry_graph_kind`, the link types int to float and bool to int, `connect_graph_pins()` and the MCP templates (`doc/editor/geometry_nodes.md` "Graph owners", "Link types"). A2 implements such an owner; `test/test_graph_owner.cpp` is a compact example. Its kind offers no `group`, source or output node, and `get_graph_mesh_kind()` stops offering the piece node | M | opus |
| S4 | Built: `bool`, `compare`, `switch_*`, `random`, `frame`, `repeat`, the matrix input of `transform`, `floor` / `ceil` / `round`, and `transform_mesh()` carrying every attribute (`doc/editor/geometry_nodes.md` "Node types"). For B2: `kit_blocks.cpp` needs `get_kit_circle_point()` of `kit_shapes_basic.cpp` to link | M | opus |
| S5 | Built: the `expression` node (`doc/editor/geometry_nodes.md` "Expression") and `erhe::property::Formula` | M | opus |

The other geometry and texture MCP tool twins (F14, C8) stay in
`doc/plans/graph_editor.md`.

Checks:

- S1: `scripts/geometry_nodes_smoke_test.py` and
  `scripts/texture_graph_smoke_test.py`, each in a fresh editor
  (`doc/editor/graph_editor.md` "Verification"), and one
  `capture_screenshot` of each canvas and of the rendergraph viewer read
  by the coder.
- S2: the geometry sweep's value node section and a screenshot of the
  proof node at two zoom levels.
- S3: the geometry sweep (its undo, connect and MCP sections) and one
  check that a float input takes an integer node's output.
- S4, S5: `editor_geometry_graph_tests` by filter, the sweep's sections
  for the new node types, and for S5 the expression tests of
  `erhe::property`.

## Data flow of the units

What each unit produces, what it consumes, and the existing files it
writes; new files of a unit are in its own directory and listed by S0.
Paths are under `src/editor/`; `gg/` is `geometry_graph/`. Two units run
at the same time only when neither consumes what the other produces and
their written files do not overlap.

| Unit | Produces | Consumes | Writes (existing files) |
|---|---|---|---|
| S1 | the canvas loop and link hooks of the window base | - | `graph_editor/graph_editor_window_base.*`, `gg/geometry_graph_window.*`, `texture_graph/texture_graph_window.*`, `developer/rendergraph_window.*` |
| S2 | row pins | S1 (the base draws the nodes) | `graph_editor/graph_editor_node.*`, `graph_editor/graph_editor_widgets.*`, `gg/nodes/value_nodes.cpp` |
| S3 | asset-neutral node operations, int to float, type sets, MCP templates | S1 | `gg/geometry_graph_operations.*`, `gg/geometry_graph_node.*`, `gg/geometry_graph.*`, `gg/geometry_graph_node_factory.*`, `gg/geometry_graph_window.cpp`, `mcp/mcp_server_graphs.cpp` |
| S4 | general nodes | B1 (the test executable) | `gg/nodes/math_node.*`, `gg/nodes/instance_nodes.*`, `gg/nodes/transform_node.cpp`, `gg/geometry_graph_node_factory.cpp`, `src/erhe/geometry` (transform attributes), `scripts/geometry_nodes_smoke_test.py` |
| S5 | `expression` node, formula class | B1 | `src/erhe/property/`, `gg/geometry_graph_node_factory.cpp`, `CHANGELOG.md` |
| A1 | `Schematic.shown` | - | `editor.cpp` (registration) |
| A2 | `Scene_schematic`, piece nodes, the saved form, `get_schematic`, `scripts/schematic_verify.py` | S2, S3, A1 | `scene/scene_root.*`, `parsers/gltf_extensions_export.cpp`, `parsers/gltf_extensions_import.cpp`, `parsers/usd.cpp`, `mcp/mcp_server.*`, `mcp/mcp_server_graphs.cpp`, `config/editor/mcp_tools.json` |
| A3 | `Schematic_window` | S1, A2 | `editor.cpp`, `windows/` (hierarchy entry), `scripts/schematic_verify.py` |
| A4 | `Schematic_driver`, recorded links | A3, S3 | `mcp/mcp_server.*`, `mcp/mcp_server_graphs.cpp`, `config/editor/mcp_tools.json`, `scripts/schematic_verify.py` |
| A5 | the value preview | A4 | `level/level_kits.*`, `operations/operation_stack.*`, `graph_editor/graph_editor_node.*`, `gg/geometry_graph_owner.hpp`, `gg/geometry_graph_node.*` |
| A6 | piece to piece links in the follow rounds | A5 | `level/level_kits_attachment.cpp`, `level/kit_piece_operation.*`, `level/level_kits.*` |
| A7 | the driven form everywhere | A6 | `level/kit_connection_flow.*`, `level/kit_parameter_rows.*`, `windows/properties.cpp`, `level/kit_piece_handle_tool.cpp`, `level/level_kits.*`, `mcp/mcp_server_level.cpp` |
| A8, A9 | connections drawn and edited | A3 | files of `schematic/` only, `scripts/schematic_verify.py` |
| A10 | `level/kit_handle_view.*` | - | `level/kit_piece_handle_tool.*` |
| A11 - A13 | handle nodes and their tool | A5, A10 | `editor.cpp`, `mcp/mcp_server.*`, `mcp/mcp_server_graphs.cpp`, `config/editor/mcp_tools.json`, `gg/geometry_graph_node_factory.cpp` |
| B1 | `editor_geometry_graph_tests`, the shared state table | - | `src/editor/CMakeLists.txt`, what the build shows of `gg/` |
| B2 | the `part` pin, `box`, part `transform` and `repeat`, `part_to_geometry` | B1, S4 (`frame`) | `gg/geometry_payload.*`, `gg/geometry_graph_node_factory.cpp` |
| B3 | parameter inputs, `shape_output`, the instance pool, the generator | B2 | `gg/nodes/group_nodes.*`, `gg/geometry_embedded_group.*`, `gg/geometry_graph_node_factory.cpp` |
| B4 | the other definition members, `compare_kit_shapes()` | B3 | `level/kit_shape_library.*`, `gg/geometry_graph_node_factory.cpp` |
| B5 | shape files in the library, the failed shape, the near miss check | B4 | `level/kit_shape_library.*`, `level/kit_shape_checks.*`, `level/kit_thumbnails.*`, `level/level_kits.*`, `level/level_kit_window.cpp`, `mcp/mcp_server_level.cpp` |
| B6 | `basic.block` as a file | B5 | `res/editor/kit_shapes/` |
| B7 | Edit Shape, save registers | B6, S3 | `level/level_kit_window.cpp`, `gg/geometry_graph_window.*`, `gg/geometry_group_edit.*`, `level/level_kits.*`, `level/kit_thumbnails.*` |
| B8 | live edits, the interface carry | B7 | `gg/geometry_group_edit.*`, `level/level_kits.*` |
| B9 - B12 | four conversions | B6 (B12: S5) | `res/editor/kit_shapes/`, `gg/geometry_graph_node_factory.cpp` (a new part node), files of the kit part nodes |
| B13 | `geometry_part`, `kit_map` | B5 | `level/kit_mesh_builder.*`, `gg/geometry_graph_node_factory.cpp` |
| B14 | the home of user shapes | B8 | `level/level_kit_window.cpp`, `level/kit_shape_library.*`, `level/kit_thumbnails.*` |

Shared by nearly every unit, and so written by the orchestrator at
integration from the coders' reports: `src/editor/CMakeLists.txt` (S0),
the documents, and for MCP tools `config/editor/mcp_tools.json`.

## Order

Waves from the table; units of one wave run at the same time, each in a
worktree, at most two coders at once.

| Wave | Units | Why not earlier |
|---|---|---|
| 1 | S1, B1, A1, A10 | - |
| 2 | S2, S4 | S2 consumes S1; S4 consumes B1 |
| 3 | S3, then B2 | S3 consumes S1; B2 consumes S4 |
| 4 | A2, B3 | A2 consumes S2, S3, A1; B3 consumes B2 |
| 5 | A3, B4 | - |
| 6 | review R0; A4, B5 | - |
| 7 | A8, A9 beside B6; A5 | - |
| 8 | A6, A7, then B7, B8 | one at a time |
| 9 | A11 - A13 beside B9 - B12 | B12 builds S5 first; both sides only add entries to the node factory, see below |
| 10 | B13, B14, the removals, the final passes | - |

Pairs that consume nothing of each other and still cannot run together,
with the file they share:

- S2 and S3 with S1 done: independent. S3 and S4, S3 and B2, S4 and B2,
  and every unit that adds a node type: `gg/geometry_graph_node_factory.cpp`.
  S3 goes first, since it changes the factory's interface. In wave 9 both
  sides write the file, but only to add the entries of their own node types:
  the orchestrator keeps both sides' entries when it integrates them. This
  is the one overlap the order allows.
- S1 and S3, S3 and B7: `gg/geometry_graph_window.cpp`.
- A2 and A4, A2 and A11, A4 and A11: `mcp/mcp_server_graphs.cpp` and
  `mcp/mcp_server.*`.
- A5, A6, A7, B5, B7, B8: `level/level_kits.*`. Plan A's A5 - A7 and plan
  B's B5, B7, B8 run one at a time.
- B5, B7, B14 and A7: `level/level_kit_window.cpp` or
  `mcp/mcp_server_level.cpp`.
- A7 and A10: `level/kit_piece_handle_tool.cpp`; A10 goes first.
- B4, B5, B14: `level/kit_shape_library.*`.

The first usable step of plan A is A3 (wave 5), of plan B B7 (wave 8);
plan A needs no unit of plan B, and plan B none of plan A.

## Harness

`doc/agents/orchestration_harness.md` holds the roles and the report
format. The orchestrator (Opus, medium effort) holds this document and the
plan of the unit in work, writes one brief per unit from the unit's row,
and reads diffs, not sources.

- Coding model: the "Coder" column of each unit table. `sonnet` units are
  specified down to their interface by the plan and the code it names as
  the recipe; when one stops on something unforeseen, the same brief goes
  to an `opus` coder with the finding. `opus` units make a design decision
  the row names.
- Every brief states these rules of `AGENTS.md`, since coders miss them:
  the unit runs its own checks only (the named test filter, the named
  `--only-<group>`, the named MCP query), never a whole suite; no
  time-based waits, the scripts launch through `scripts/editor_build.py`
  and `prepared_asset_verify.Editor` with `ERHE_DETERMINISTIC_CLOCK=1` and
  `ERHE_DEFAULT_LAYOUT=1` (`doc/testing.md` "Verify scripts"); derived
  state is updated at the change site or on a message, never per frame;
  steady-state frames allocate nothing; `class`, explicit types,
  `enum class` in place of `bool` arguments; erhe logging only; comments
  of one line; ASCII.
- Build tree: the user's existing Vulkan Debug tree of the platform
  (`doc/agents/linux.md`, `windows.md`, `macos.md`); editor checks run
  `--headless`. The OpenGL tree and `src/example`, `src/hello_swap`,
  `src/power_deluxe` are built at each review, not per unit; S5, which changes
  `erhe::property`, builds them itself.
- Documentation: each unit's report gives the lines for the current
  document of its plan; the orchestrator writes them at the commit and
  rewrites the unit's row to state what is built.
- Reviews are Fable at medium effort, given the commit range and the
  requirement and design labels the range claims, never the orchestrator's
  conclusions. A finding that names a symptom is confirmed by a repro
  before it is acted on.
  - R0 after S1 - S4, B1 and A1 - A3: the hook surface of the window base,
    the row pins, the asset-neutral node operations, the general nodes,
    B1's shared state table, the first window.
  - Plan A places R1 - R3, plan B R4 - R6.
- Final pass, once per plan: every build tree of "Build tree", then
  `ctest`, the full `scripts/level_tools_verify.py`, both graph smoke
  sweeps, the plan's own verify script in full and
  `py -3 scripts/check_doc_links.py`; it stops at the first failed build.
  The user's windowed test follows it and covers looks and feel only
  (canvas layout, handle picking, drag feel); what a log or an MCP query
  shows is verified before the hand-over.

## User's test

Looks and feel only, in a windowed editor. The Schematic window is in the
Window menu; its palette is hidden by default.

1. Schematic: place a few walls and pillars, open the window, zoom and pan.
   Are nodes, joins (amber), "rests on" (teal) and parameter links readable,
   and is a selected link or node plain (violet)?
2. Link a float node to the height of two walls and drag the number. Do the
   walls follow smoothly? Undo, Disconnect.
3. Drag from one connector pin to another. Is it clear which piece moves?
4. Distance, angle and point handles: anchor each to a wall and drag it in the
   viewport. Is picking easy, and does the drag feel right near the edge of the
   view and seen edge on?
5. Level Kit window, Edit Shape on the pillar, drag a value with several
   pillars placed. Do the pieces follow, and is the graph readable?
6. New Shape from a box, change it, place it, save, restart. Delete it, undo.
7. `architecture.opening_wall`: move the opening by its values.
8. Two or three links cut in one stroke, then one undo.

## For the user's review

The decisions built without a ruling (U8): the "Open decisions" of both plans,
and these choices of the units:

- Hiding a piece in the schematic is a view state: with a link it stays in the
  graph, is driven and is saved. Delete on the canvas removes its links and
  hides it; it does not delete the piece.
- A click without Ctrl on a piece in the schematic deselects scene items the
  canvas does not show.
- A new piece node starts at the place of its piece in plan, shifted by height.
- On a connector drag the piece it starts from moves; a floor never does.
- The selection color of the schematic canvas is violet.
- An edit of a kit shape is live, and Save writes the file alone; the exit and a
  scene save write unsaved edits too, those of shipped shapes included.
- Values a changed shape refuses take its defaults, with a warning in the log.
- A user's shape is `user.<name>`; its files are in `config/editor/kit_shapes`,
  not in git; a deleted one moves to `deleted` there.
- Making a shape is no undo entry.
- `architecture.opening_wall` is a new shipped shape; its opening has no
  handles. Its drag step (6.4 ms) and the pillar's (5.4 ms) are over the 5 ms of
  plan B D9; the pillar's C++ original is too.
- Mesh booleans in kit shapes run repeatably, 2 to 3 times slower; scenes keep
  the fast form.
- U6: may the C++ originals of the five converted shapes go (B15)? The
  comparison of a file with its C++ shape goes with them, the one independent
  check of the conversion. Fable's reviews say they can.

Not run: XR, Android, Windows, macOS, GCC, a Release measurement of the
schematic, and the new windows in the OpenGL editor (it builds, starts and draws
the default scene).

## Assumptions

Stated in the plans and not verified in the source; the unit named checks
each before it builds on it.

- A2: `Schematic.shown` saves and loads through USD, and a reparent or a
  change of the parent's layout values reaches the schematic in the running
  editor (unit tested in A1 only).
- A2: a schematic is written to USD as the graph assets' `NodeGraph`
  prims are.
- A4: a schematic node can refuse an expression on its parameter
  (plan A D9).
- S3: a converting link round-trips through USD (section `group_usd` of the
  geometry sweep, in a build tree with USD).
- B8: `Group_content` gives the definition after each recorded edit
  (`doc/editor/geometry_nodes.md` "Undo of group edits").
- Plan B D10, the list after the first five (`basic.wedge`,
  `traversal.trestle`, `industrial.truss`, `prop.signpost`): what these
  generators use was not read again; the unit that picks one scouts it.
- The "Writes" column of "Data flow of the units" names the files each
  unit is expected to touch; file names are checked against the tree, the
  need to touch them is the planner's reading.

## Open decisions

Each plan lists its own, with the recommendation that is built (U8). They
stay listed for the user's review.
