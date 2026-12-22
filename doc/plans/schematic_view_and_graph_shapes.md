# Schematic view and graph-defined kit shapes: shared parts and order

Status: proposed

Two plans share one new graph family, the kit graph:

- A, [schematic_view.md](schematic_view.md): a graph editor window over the
  nodes of the current scene. Kit pieces are graph nodes, their parameters
  are pins, and value, math and handle nodes drive them.
- B, [level_kit_graph_shapes.md](level_kit_graph_shapes.md): a level kit
  shape type defined by a graph instead of a C++ generator.

This document owns what both use: the shared units S1 - S4, the order, the
execution rules for the orchestrator, and the rulings and decisions that
touch both plans. It extends `doc/editor/graph_editor.md` and
`doc/plans/graph_editor.md`. Nothing of it is built.

## Rulings to confirm

- U1 (unconfirmed) In B, every placed piece of a graph shape shows the
  handles built into its shape's graph, and a drag of one sets that piece's
  own parameter. This is the orchestrator's reading of the user's words
  (2026-12-22): "Parameter pins are so that user can use graph nodes with
  them, and graph could contain constant values or math. graph could have
  nodes that show as handles in the viewport window." The user has not
  confirmed the reading; B11 waits for the answer.

The other open decisions are in each plan's "Open decisions"; the blocking
ones are OA1 and OA2 (A) and OB1 (B).

## Source facts

Verified in the source at `77dc16529` (2026-12-22); a unit that relies on
one reads the named file first.

- F1 No item flag bit of the application range is free:
  `Editor_item_flags` uses `application_bit(0)` to `application_bit(31)`
  (`src/editor/editor_item_bits.hpp`), the range is bits 32 - 63
  (`Item_flags::application_first_bit`), and the library uses bits 0 - 30
  (`Item_flags::count` is 31), so bit 31 belongs to neither range
  (`src/erhe/item/erhe_item/item_flags.hpp`). `render_bounding_volume`
  (index 11, marked TODO) is registered in `editor_item_bits.cpp` and read
  nowhere else under `src/`. Flags are saved by name, and a name the reader
  does not know is ignored: `persistent_item_flag_from_name()` returns no
  bit for it (`src/erhe/gltf/erhe_gltf/gltf_item_flags.cpp`).
- F2 `erhe::graph::Graph::would_create_cycle()` walks nodes, not pins: a
  link from a node to itself, and two nodes linked in both directions
  through different pins, are cycles (`src/erhe/graph/erhe_graph/graph.cpp`).
  `are_keys_compatible()` is virtual.
- F3 `Graph_editor_window_base` holds the palette, the context menus, the
  clipboard, Delete (`delete_selected_items()` through the hooks
  `collect_selected_nodes()` and `remove_items()`), the edit focus
  (`update_edit_focus()`, `doc/editor/selection.md` "Edit focus"), the
  header colors and the node arrangement. Still copied in
  `geometry_graph_window.cpp` and `texture_graph_window.cpp`: the canvas
  loop (`m_node_editor->Begin()` to `End()`, node iteration, link
  drawing), `handle_link_create()`, `handle_deletions()` and the ownership
  of `m_node_editor`. `Rendergraph_window`
  (`src/editor/developer/rendergraph_window.hpp`) is a third user of the
  base, with a node editor context of its own.
- F4 The geometry graph's value and math nodes (`Float_value_node`,
  `Integer_value_node`, `Vector_value_node`, `Math_node`,
  `src/editor/geometry_graph/nodes/`) derive from `Geometry_graph_node`,
  store `Geometry_payload` and evaluate through `evaluate(Geometry_graph&)`.
  The classes serve no other graph type; what another graph can share is
  `Math_node::Math_operation` and its arithmetic.
- F5 The geometry graph evaluates on a worker over a shadow clone, one run
  in flight for all assets, and a `Graph_mesh` holds one baked product that
  every bound node shares (`doc/editor/geometry_graph_mesh.md`).
- F6 The texture graph is the precedent for a pure core with
  descriptor-driven editor nodes: `src/erhe/texgen/` (`Node_descriptor`)
  and `src/editor/texture_graph/nodes/texture_descriptor_node.*`, with one
  property owner type per descriptor
  (`doc/erhe/property_system.md` section 4.5).
- F7 Formulas. `erhe::property::Expression` compiles a tinyexpr formula
  with `{object/property}` references and the functions of its table,
  `rnd()` and `rndi()` among them (`erhe_property/expression.cpp`); its
  variables are bound at compile and it evaluates on one
  `Dependency_object`, so one compiled expression serves one object on one
  thread. A texture graph node's parameters take such expressions: they
  are saved in the node's parameters JSON as `expressions`, resolve
  through the node's `resolve_expression_object()` and
  `resolve_expression_source()` (its own parameters, its seed, the
  enclosing group's exposed parameters), and a driven parameter's canvas
  widget is disabled (`doc/editor/texture_graph.md` "Parameter
  expressions"). A formula on a scene item's property is still session
  state (`doc/erhe/property_system.md` D22).
- F8 The kit shape code depends on `erhe::geometry`, glm and fmt only, so
  `editor_level_tests` builds it without the editor
  (`doc/editor/level_tools.md` "Shapes"). `src/editor/level/` did not
  change between the plan's first base (`8ff405231`) and `77dc16529`.
- F9 A graph node holds at most 16 input pins and 16 output pins
  (`erhe::graph::max_pin_count`, `src/erhe/graph/erhe_graph/node.hpp`).
  The shape with the most parameters has 13 with `shading` and `detail`
  (`architecture.window_wall`).
- F10 A node's frame is laid out in canvas units by
  `Graph_editor_node::node_editor()`: pin rows from the body top at a pitch
  of the pin label font size plus the item spacing, and the content by the
  graph content layout, one call per line (`graph_parameter_row()`,
  `graph_line()`, `graph_text_line()`, `graph_box()`); ImGui places items
  within a line only, and the node height is the layout's, not ImGui's
  (`doc/editor/graph_editor.md` "Node layout"). Pin rows and parameter
  rows have different pitches, so pin i is not beside row i.

## The kit graph

One graph family on the shared layer serves both plans, in two parts
(the split of F6):

- Core, `src/editor/level/graph/`, with the dependencies of F8 plus
  `erhe::property` (for formulas), built and tested by
  `editor_level_tests`:
  - `Kit_graph_value`: a variant of `float`, `int`, `bool`, `glm::vec3`
    (plan B adds frame, profile and part), with `Kit_graph_value_type`.
  - `Kit_graph_node_descriptor`: factory type name, category, typed inputs
    with defaults and ranges, typed outputs, parameters, and an `evaluate`
    function over input and output spans. Descriptors are function-local
    statics in a registry (`find_kit_graph_descriptor(name)`,
    `get_kit_graph_descriptors()`).
  - `Kit_graph_description`: plain data, the nodes (descriptor, parameter
    values) and links of one graph. `compile_kit_graph(description,
    out_program) -> std::string` checks types, single-link inputs and
    cycles, and orders the nodes; the result is a `Kit_graph_program`.
  - `evaluate_kit_graph(program, inputs, scratch, outputs)`: runs the
    program for one set of external inputs. The program is immutable and
    holds no evaluation state, so any thread evaluates it with its own
    `Kit_graph_scratch`; the scratch keeps its capacity between runs
    (`AGENTS.md` "Run-time Memory Allocation Discipline").
  - Descriptors of S3: `float`, `integer`, `vector`, `math` (the operation
    table of F4, moved to `src/editor/graph_editor/graph_math.hpp` and used
    by `Math_node` too, with the same factory type names and parameter
    keys), `expression` (one formula over named float inputs `a` - `h`,
    in the formula language of `erhe::property`: S3 moves the function
    table of F7 into a formula class with named variables that
    `Expression` uses too, so the editor keeps one formula language; a
    program holds the text and each scratch its compiled copy), `compare`, `switch` (float, int, vec3), `combine` and
    `separate` for vec3.
- Editor layer, `src/editor/kit_graph/`: `Kit_graph` (an
  `erhe::graph::Graph` whose `are_keys_compatible()` lets an `int` source
  feed a `float` sink), `Kit_graph_node` (a `Graph_editor_node` built from
  a descriptor, as `Texture_descriptor_node` is), `Kit_graph_pin_key`,
  `make_kit_graph_node()`, the undo traits (`kit_graph_operations.hpp`,
  C5), `register_kit_graph_properties()` (F6), and
  `make_kit_graph_description(graph)`. A node's `imgui()` places its
  widgets with the graph content layout (F10).

Why one family and not the geometry graph for either plan: both need a
synchronous evaluation of small values on the main thread at every drag
step (A: a value drives piece parameters; B: one product per set of
parameter values, also on thumbnail workers and in unit tests), and F4, F5
and F8 rule the geometry graph's classes and engine out. Plan B "Graph
type" argues its side in full.

## Shared units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above. A `sonnet` unit is specified down to its interface by this plan and
the code it names as its recipe; when one stops on something unforeseen,
the same brief goes to an `opus` coder with the finding.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| S1 | C7 remainder as F3 states it: the canvas loop, link drawing, link create, `m_node_editor` and the hover highlight of a node's scene node (`get_referenced_scene_node()`, the `hovered_in_graph` flags of `geometry_graph_window.cpp`) move into `Graph_editor_window_base`; link deletion goes through the existing `remove_items()`; the new hooks are link validation and connect. `Rendergraph_window` keeps building and working | M | opus | - |
| S2 | C8, MCP part only: the twin graph tool bodies of `mcp_server_graphs.cpp` become function templates over a traits class (asset, window, tool name prefix); geometry and texture instantiate them. The brief lists the twins from the file as it stands (`delete_selected_graph_items` already serves both) | M | opus | S1 |
| S3 | The kit graph core ("The kit graph", core) with its descriptors, the formula class in `erhe::property` (with its `CHANGELOG.md` line), `graph_math.hpp`, `Math_node` on the shared table, tests `Kit_graph*` in `editor_level_tests` and formula cases beside `test_expressions.cpp` | M | opus | - |
| S4 | The kit graph editor layer ("The kit graph", editor layer); no window and no asset yet, tested through a unit test that builds a graph, converts and evaluates it | M | opus | S1, S3 |

Checks:

- S1, S2: `scripts/geometry_nodes_smoke_test.py` and
  `scripts/texture_graph_smoke_test.py`, each in a fresh editor
  (`doc/editor/graph_editor.md` "Verification"), and for S1 one
  `capture_screenshot` of each canvas read by the coder. These two units
  change exactly what the sweeps cover, so the sweeps are their own checks.
- S3, S4: `editor_level_tests --gtest_filter=Kit_graph*`, and for S3 the
  `Math` cases of the geometry sweep (`--only` its value node section when
  the script has one, else the whole sweep once).

S1 comes first because A and B each add a window: without it the canvas
loop exists four times. S2 comes with it for the same reason on the MCP
side. C8's create menu and save / load parts stay in
`doc/plans/graph_editor.md`.

## Order

1. S1, S2, S3, S4. S3 shares no file with S1 and S2 and can run beside
   them in a worktree (`doc/agents/orchestration_harness.md` "Parallel
   coders").
2. Review R0 (below).
3. Plan A, units A1 - A12, with its reviews.
4. Plan B, units B1 - B13; B12 waits for ruling OB1.

Dependencies between the plans:

- B needs S3 and S4, and for its handles (B11) the handle descriptors and
  `Parameter_handle_tool` of A10 and A11.
- B1 - B4 touch only `src/editor/level/` (the shape code, its tests) and
  `res/editor/kit_shapes/`, and A's units touch `level_kits*.cpp`,
  `kit_parameter_rows.*`, `src/editor/schematic/` and
  `src/editor/kit_graph/`: B1 - B4 can run beside A in a second worktree.
  From B5 on, both plans edit `level_kits.cpp`, so they run one at a time.
- A does not need B.

## Execution rules

They hold for S, A and B units; the two plans state only what differs.

- Harness: `doc/agents/orchestration_harness.md`. The orchestrator holds
  this document and the plan of the unit in work, writes one brief per
  unit from the unit's row and its "Units" entry, and reads diffs, not
  sources.
- Every brief states these rules of `AGENTS.md`, since coders miss them:
  the unit runs its own checks only (the named test filter, the named
  `--only-<group>`, the named MCP query) and never a whole suite; no
  time-based waits, the scripts launch through
  `prepared_asset_verify.Editor` (`doc/testing.md` "Verify scripts");
  derived state is updated at the change site or on a message, never per
  frame; steady-state frames allocate nothing; `class`, explicit types,
  `enum class` in place of `bool` arguments; erhe logging only; ASCII.
- Build tree: the platform's Vulkan Debug tree
  (`doc/agents/linux.md`, `windows.md`, `macos.md`); editor checks run
  `--headless`. The OpenGL tree and `src/example`, `src/hello_swap`,
  `src/hextiles` are built at each review, not per unit; S3, which
  changes `erhe::property`, builds them itself.
- Documentation: each unit's report gives the lines for the current
  document of its plan ("Documents"); the orchestrator writes them at the
  commit, and rewrites the unit's row to state what is built.
- Reviews are Fable at medium effort, given the commit range and the
  plan's requirement and design labels the range claims, never the
  orchestrator's conclusions. A finding that names a symptom is confirmed
  by a repro before it is acted on.
  - R0 after S4: the shared layer (hook surface of the window base, the
    MCP templates, the core's threading and allocation rules).
  - The plans place R1 - R3 (A) and R4 - R6 (B).
- Final pass, once per plan: every build tree of "Build tree", then
  `ctest`, the full `scripts/level_tools_verify.py`, both graph smoke
  sweeps, the plan's own verify script in full and
  `py -3 scripts/check_doc_links.py`; it stops at the first failed build.
  The user's windowed test follows it and covers looks and feel only
  (canvas layout, handle picking, drag feel); everything a log or an MCP
  query shows is verified before the hand-over.
