# Schematic view and graph-defined kit shapes: shared parts and order

Status: proposed

Two plans share one graph family, the kit graph:

- A, [schematic_view.md](schematic_view.md): a graph editor window over the
  nodes of the current scene. Kit pieces are graph nodes, their parameters
  are pins, and value, math and handle nodes drive them.
- B, [level_kit_graph_shapes.md](level_kit_graph_shapes.md): a level kit
  shape type defined by a graph in place of a C++ generator.

This document owns what both use: the rulings, the source facts, the kit
graph, the shared units S1 - S5, the order and the harness. It extends
`doc/editor/graph_editor.md` and takes over the C7 remainder of
`doc/plans/graph_editor.md`. Nothing of it is built.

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
  expression node types if needed". Links are graph links. The
  `expression` node (S5) is no standing unit: it is built when a unit
  shows that it needs one.
- U5 (user, 2026-12-22, on OB2) A handle node of a shape graph declares a
  built per-piece parameter handle.
- U6 (user, 2026-12-22, on OB7) A converted shape's C++ original is
  removed at the review after its conversion.

How U1 meets what is built: a placed piece already shows viewport handles
for its dimension parameters when it is the only selected item, and a drag
sets that piece's own parameter (F8). Plan A adds handle nodes that are
value sources of the scene's graph; plan B lets a shape graph declare the
built per-piece handles (U5).

## Source facts

Read in the source and the documents at the head of `hextiles` on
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
- F2 `erhe::graph`. `Graph::would_create_cycle()` walks nodes, not pins: a
  self link, and two nodes linked both ways through different pins, are
  cycles. `are_keys_compatible()` is virtual (default: equal keys);
  `Geometry_graph_window::handle_link_create()` compares keys itself and
  does not call it. `Graph::sort()` orders the nodes topologically. A node
  has at most 16 input and 16 output pins (`max_pin_count`,
  `src/erhe/graph/erhe_graph/`). The kit shapes with the most parameters
  (`architecture.window_wall`, `architecture.tower`) have 13 with `shading`
  and `detail`.
- F3 `Graph_editor_window_base` holds the palette, the context menus, the
  clipboard, Delete (`delete_selected_items()`), the edit focus
  (`update_edit_focus()`, `doc/editor/selection.md` "Edit focus"),
  `sync_canvas_with_model()` with the undoable canvas layout, and the
  automatic layout. Still copied in `geometry_graph_window.cpp` and
  `texture_graph_window.cpp` (about 100 lines each): the canvas loop
  (`Begin()` to `End()`, node iteration, link drawing),
  `handle_link_create()`, `handle_deletions()` and the ownership of the
  node editor context. `Rendergraph_window` is a third user of the base.
- F4 Node content. `Graph_editor_node::node_editor()` lays the frame out in
  canvas units; the content is placed by the graph content layout, one call
  per line (`graph_parameter_row()`, `graph_line()`, `graph_text_line()`,
  `graph_box()`), and the node height is the layout's
  (`doc/editor/graph_editor.md` "Node layout"). Pin rows and content lines
  start at the body top with different pitches, so pin i is not beside
  line i, and no node places a pin beside a parameter row.
- F5 The geometry graph's value and math nodes (`Float_value_node`,
  `Integer_value_node`, `Vector_value_node`, `Math_node`,
  `src/editor/geometry_graph/nodes/`) derive from `Geometry_graph_node` and
  evaluate through `evaluate(Geometry_graph&)`; `Math_node::Math_operation`
  (add, subtract, multiply, divide, power, min, max, abs, sqrt, sine,
  cosine) and its arithmetic are inline in `math_node.cpp`; the operation is
  saved by index, so operations are only ever appended. The geometry
  graph has no expression node and saves no expressions.
- F6 The geometry graph today (`doc/editor/geometry_nodes.md` "Groups",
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
- F7 The texture graph is the precedent for a pure core with
  descriptor-driven editor nodes: `src/erhe/texgen/` and
  `src/editor/texture_graph/nodes/texture_descriptor_node.*`. Its node
  parameters take `erhe::property` expressions, saved under `expressions`
  in the node's parameters JSON (`doc/editor/texture_graph.md` "Parameter
  expressions").
- F8 Parameter handles are built (`doc/editor/level_kit_shapes.md`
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

## The kit graph

One graph family on the shared layer serves both plans, split as the
texture graph is (F7):

- Core, `src/editor/level/graph/`, with the dependencies of F12, built and
  tested by `editor_level_tests`:
  - `Kit_graph_value`: a variant of `float`, `int`, `bool`, `glm::vec3`
    (plan B adds its types), with `Kit_graph_value_type`.
  - `Kit_graph_node_descriptor`: factory type name, palette category,
    typed inputs with defaults and ranges, typed outputs, parameters, and
    an `evaluate` function over input and output spans. Descriptors are
    function-local statics in a registry
    (`find_kit_graph_descriptor(name)`, `get_kit_graph_descriptors()`).
  - `Kit_graph_description`: plain data, the nodes (descriptor name,
    parameter values) and links of one graph.
    `compile_kit_graph(description, out_program) -> std::string` checks
    types, single-link inputs and cycles and orders the nodes; the result
    is a `Kit_graph_program`.
  - `evaluate_kit_graph(program, inputs, scratch, outputs)`: one run for
    one set of external inputs. A program is immutable and holds no
    evaluation state, so any thread evaluates it with its own
    `Kit_graph_scratch`, which keeps its capacity between runs
    (`AGENTS.md` "Run-time Memory Allocation Discipline").
  - Descriptors of S3: `float`, `integer`, `vector`, `math`, `compare`,
    `switch` (float, int, vec3), `combine` and `separate` for vec3. The
    math operations are the table of F5, moved to
    `src/editor/graph_editor/graph_math.hpp` and used by `Math_node` too,
    with `floor`, `ceil` and `round` appended.
- Editor layer, `src/editor/kit_graph/`: `Kit_graph` (an
  `erhe::graph::Graph` whose `are_keys_compatible()` lets an `int` source
  feed a `float` sink), `Kit_graph_pin_key`, `Kit_graph_node` (a
  `Graph_editor_node`; `Kit_descriptor_node` is built from a descriptor as
  `Texture_descriptor_node` is), `make_kit_graph_node()`, the undo traits
  (`kit_graph_operations.hpp`, C5), `make_kit_graph_description(graph)`,
  and the MCP tool bodies of a kit graph asset, written once as function
  templates over (asset, window, tool name prefix).

A descriptor node's parameters are edited through the graph's own
`Graph_parameter_operation` and the Node Properties "Parameters" entry;
they are no registered properties, so no expression and no animation
channel writes one (plan A D9).

Why the kit graph and not the geometry graph: plan A needs small values
evaluated on the main thread inside an undo entry and at every drag step,
and plan B a pure function per set of parameter values on any thread;
plan B "Graph type" weighs both directions.

## Shared units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| S1 | The C7 remainder (F3): the canvas loop, link drawing, link create, deletions and the node editor context move into `Graph_editor_window_base`; link create asks the graph's `are_keys_compatible()` (F2); the new hooks are link validation, connect and the per-node draw. The hover highlight of a node's scene node moves with the loop. `Rendergraph_window` keeps building and working | M | opus | - |
| S2 | Pins beside rows (F4): a node states, per pin, the content line the pin sits beside (an argument of `graph_parameter_row()` or a call after it; the coder picks the form), `node_editor()` places those pins at their line's center from the layout of the frame before, as the label width is taken, and the other pins keep the pitch below them. One geometry node kind uses it as the proof (a value node's output beside its value row) | M | opus | S1 |
| S3 | The kit graph core ("The kit graph", core) with its descriptors, `graph_math.hpp`, `Math_node` on the shared table (new operations appended after the last index, F5); tests `Kit_graph*` in `editor_level_tests` | M | opus | - |
| S4 | The kit graph editor layer ("The kit graph", editor layer): `Kit_descriptor_node` with its canvas widgets on the content layout, the palette, the MCP tool templates; tested by a unit test that builds a graph, converts and evaluates it | M | opus | S1, S3, A2 |
| S5 | Built only when a unit needs it (U4). The `expression` descriptor: one formula over named float inputs `a` - `h`. `erhe::property` gains a formula class with named variables (F13) that `Expression` uses for its function table, so the editor keeps one formula language (`CHANGELOG.md` line); a program holds the text, each scratch its compiled copy. Tests beside `test_expressions.cpp` and `Kit_graph.expression*` | M | opus | S3 |

The geometry and texture MCP tool twins (F14, C8) are not part of this
work: the kit graph writes its tools once for its two assets, and C8 stays
in `doc/plans/graph_editor.md`. Plan A's unit A2 makes `Kit_graph`, the pin
keys, the `Kit_graph_node` base and the undo traits, since the first window
needs them; S4 adds the rest of the editor layer.

Checks:

- S1: `scripts/geometry_nodes_smoke_test.py` and
  `scripts/texture_graph_smoke_test.py`, each in a fresh editor
  (`doc/editor/graph_editor.md` "Verification"), and one
  `capture_screenshot` of each canvas and of the rendergraph viewer read
  by the coder. The unit changes exactly what the sweeps cover.
- S2: the geometry sweep's value node section and a screenshot of the
  proof node at two zoom levels.
- S3, S5: `editor_level_tests --gtest_filter=Kit_graph*`, the `Math` cases
  of the geometry sweep, and for S5 the expression tests of
  `erhe::property`.
- S4: `editor_level_tests --gtest_filter=Kit_graph*` and the `nodes` group
  of `scripts/schematic_verify.py`.

## Order

1. S1, S2, then A1 - A3 of plan A: the Schematic window that shows and
   edits pieces, the first usable step.
2. S3 beside them in a second worktree (it shares no file with S1, S2 and
   A1 - A3; `doc/agents/orchestration_harness.md` "Parallel coders"), then
   S4.
3. Review R0, then plan A from A4 on with its reviews.
4. Plan B; S5 when a unit needs it (U4; B10 is the first that does). B1 - B4 touch `src/editor/level/` and `res/` only and
   can run beside plan A from A4 on in the second worktree; from B5 on
   both plans edit `level_kits*.cpp` and run one at a time.

Plan A needs no unit of plan B. Plan B needs S3 and S4, and S5 by U4; its handles are the
built ones (F8) and need no unit of plan A.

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
  `src/hextiles` are built at each review, not per unit; S5, which changes
  `erhe::property`, builds them itself.
- Documentation: each unit's report gives the lines for the current
  document of its plan; the orchestrator writes them at the commit and
  rewrites the unit's row to state what is built.
- Reviews are Fable at medium effort, given the commit range and the
  requirement and design labels the range claims, never the orchestrator's
  conclusions. A finding that names a symptom is confirmed by a repro
  before it is acted on.
  - R0 after S1, S2, S4 and A1 - A3: the hook surface of the window base,
    the row pins, the core's threading and allocation rules, the first
    window.
  - Plan A places R1 - R3, plan B R4 - R6.
- Final pass, once per plan: every build tree of "Build tree", then
  `ctest`, the full `scripts/level_tools_verify.py`, both graph smoke
  sweeps, the plan's own verify script in full and
  `py -3 scripts/check_doc_links.py`; it stops at the first failed build.
  The user's windowed test follows it and covers looks and feel only
  (canvas layout, handle picking, drag feel); what a log or an MCP query
  shows is verified before the hand-over.

## Assumptions

Stated in the plans and not verified in the source; the unit named checks
each before it builds on it.

- A1: an attached bool property can carry a computed default that reads
  the node's other values, and the node-system change sites report its
  writes and the `Kit_piece` record's (plan A D2).
- A2: a schematic is written to USD as the graph assets' `NodeGraph`
  prims are.
- S5: `editor_level_tests` can link `erhe::property`.
- Plan B D10, the list after the first five (`basic.wedge`,
  `traversal.trestle`, `industrial.truss`, `prop.signpost`): what these
  generators use was not read again; the unit that picks one scouts it.

## Open decisions

Each plan lists its own. To rule before their units: OB1 (B1, and A2:
[level_kit_graph_shapes_geometry_graph.md](level_kit_graph_shapes_geometry_graph.md)
scopes the other answer), OB6 (B6), OB5 (B11). S1, S2, A1 and A10 depend
on none of them.
