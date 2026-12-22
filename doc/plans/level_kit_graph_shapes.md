# Level kit shape types as graphs

Status: proposed

A level kit shape type can be defined by a graph in place of a C++
generator, and such a shape appears in the Level Kit window and works in
pieces, layouts, save / load and MCP like every other shape. It extends
`doc/editor/level_tools.md` ("Shapes", "Kit brushes", "Connectors"),
`doc/editor/level_kit_shapes.md` ("Shared construction", "Texture
coordinates", "Parameter handles") and `doc/editor/graph_editor.md`. The
rulings U1 and U2, the source facts F1 - F14, the kit graph, the shared
units S1 - S5, the order and the harness are in
[schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)
(the overview). Nothing of it is built; the current document it produces
is `level_kit_graph_shapes.md` under `doc/editor/`, created by B5.

## Requirements

- GS1 A shape graph defines everything `Kit_shape_definition` holds
  (`level/kit_shape.hpp`; the table of D3).
- GS2 A graph shape is a `Kit_shape_definition` of the shape library, so
  the Level Kit window, placing, pieces, parameter rows, parameter
  handles, layouts, Replace, connections, property flow, thumbnails,
  save / load and the `level_*` MCP tools take it through the code they
  take a C++ shape through.
- GS3 The graph evaluates once per set of parameter values,
  synchronously, on any thread, holding no state between runs: it is the
  shape's `Kit_generator` and its other callbacks.
- GS4 Repeats, random values and conditionals are node types (D5).
- GS5 Reusable shape parts are node types at the granularity of D4; a
  part's hard edges, material slots, texture coordinates and tangents are
  those its building block makes, and two parts that meet either share
  their points or are reported (D4).
- GS6 Connectors are node types. A handle node inside a shape graph
  declares a parameter handle of the shape: a placed piece of the shape
  shows it as every piece shows its handles, and a drag sets that piece's
  own parameter (overview F8, OB2).
- GS7 C++ shapes and graph shapes coexist in one library.
- GS8 A converted shape matches its C++ original over its parameter range
  (D8): mesh with texture coordinates, material slots, connectors,
  handles, collision.
- GS9 A drag of a piece's parameter regenerates a graph shape within the
  limit of D9.
- GS10 An edit of a shape graph shows on the placed pieces of the shape at
  every committed edit and at every drag step of a graph value.
- GS11 A shape file that does not load never falls back to another
  definition of its id (D6).

## Source facts

Read on 2026-12-22, beside F1 - F14 of the overview.

- G1 `Kit_shape_definition` (`level/kit_shape.hpp`): data members `id`,
  `kit`, `display_name`, `description`, `tags`, `material_slots`,
  `parameters`, `normal_style`, `hard_edge_angle_degrees`,
  `default_shading`, `triangle_budget`, `mesh_kind`, `randomness`,
  `origin_rule`, `mirror_planes`, `collision`, `property_mappings`,
  `foliage_radius`, `wind`, `detail_counts`, `detail_response`, `handles`;
  callbacks over `Kit_parameter_values`: `generator` (writes a
  `GEO::Mesh`), `get_connectors`, `get_light_frames`, `get_collision`,
  `get_seam_sides`, `check_combination`, `check_walkability`,
  `get_ceiling_scale`, `get_supply`.
- G2 `Level_kits::get_brush(values, tangents)` caches one brush per mesh
  key, the shape id plus the canonical text (`get_mesh_key()`), and runs
  the generator synchronously; a parameter drag calls it at every step.
  A preview step of the stairs takes 2 - 3 ms (`doc/editor/level_tools.md`
  "Kit brushes", "Parameter changes").
- G3 `Kit_mesh_builder` (`level/kit_mesh_builder.hpp`) holds positions,
  facets, a slot, a texture kind and periods per facet, parameters per
  facet corner and per vertex, hard edges as vertex pairs, smooth ranges
  and wind data per vertex; `write()` makes the `GEO::Mesh`. It has no
  call that appends another builder under a transform and none that welds
  by position.
- G4 The solids are shared building blocks that state their own texture
  coordinates and hard edges (`doc/editor/level_kit_shapes.md` "Building
  blocks"): `add_box(frame, lo, hi, map)` and `add_beam()` of the builder,
  and `add_prism()`, `add_lathe()` (`Kit_lathe`, 13 fields), `add_loft()`
  (`Kit_loft`, 26 fields), `add_extrusion()`, `add_sweep()` and others of
  `level/kit_blocks.hpp`. Every block takes a `Kit_frame` or points.
- G5 `check_kit_mesh()` (`level/kit_shape_checks.cpp`) refuses two
  vertices at one position by bit equality; two vertices a last bit apart
  pass it. The texture checks K1 - K7 run over the library
  (`doc/plans/level_kit_texcoords.md`).
- G6 A piece record that names an unknown shape, or whose text does not
  fit the shape's parameters, keeps its loaded mesh and is reported
  (`doc/editor/level_tools.md` "Saved piece records", "Persistence").
- G7 `Kit_random` draws in sequence from one stream per name
  (`Kit_random(seed, stream_name)`); it has no draw by index. 36 of the
  104 shapes are seeded.
- G8 What the first shapes use: `basic.block` and `basic.floor_slab` one
  `add_box()` (the slab also a walkability check); `architecture.wall` one
  `add_box()`, typed connectors, property mappings and supply
  (`set_wall_run_flow()`); `basic.cylinder` one `add_prism()`;
  `traversal.ladder` boxes for two leaning rails and a loop of rungs, a
  triangle mesh body; `architecture.pillar` one `add_lathe()` of 13 or 15
  rings, collision and seam sides per values. All six list handles.

## Graph type

The request asks to compare extending the geometry graph with a graph
type of its own. Both directions, from the code (overview F6):

For the geometry graph:

- Its groups fit a shape's interface: typed inputs with instance values
  (a shape's parameters), several typed outputs, embedded definitions,
  and an editor that enters and edits them with undo, MCP and previews.
- Its value and math nodes exist, its join keeps every attribute, its
  primitives author texture coordinates, and its bakes are keyed, cached
  and timed.
- The author would learn one graph language, and a kit shape could use
  subdivision, booleans and point instancing.

Against it:

- One product per asset. A `Graph_mesh` publishes one mesh; a shape needs
  one per set of parameter values, made inside `get_brush()` at a drag
  step and on thumbnail workers (G2, F12). The node objects hold their
  payloads, so each value set needs a graph instance of its own or a
  serialized run; either is a second evaluation path beside the engine.
- The payload. A kit mesh is built by blocks that write facet slots,
  parametric texture coordinates with kinds and periods, hard edges,
  smooth ranges and wind data into a `Kit_mesh_builder` (G3, G4). A
  geometry payload is an `erhe::geometry::Geometry` that every node
  processes for connectivity; the transform node keeps a fixed attribute
  list, and no node knows a slot. The match of GS8 needs the same block
  calls, not a look-alike primitive.
- Dependencies. The node classes are `Graph_editor_node`s with ImGui in
  their header and no unit test (F6); the shape code and its checks build
  and run in `editor_level_tests` without the editor (F12).
- The rest of a definition (connectors, supply, checks, collision per
  values, handles, G1) has no place in a group's interface.

Recommended: the shape graph is a kit graph (overview "The kit graph").
What decides it is the evaluation per value set on any thread and the
builder payload; what is given up is the geometry graph's operators and
its group editor. From the existing graphs it takes the shared layer
(window base, serializer, undo operations, row pins) and the descriptor
pattern of the texture graph. Shape subgraphs can use the shared
`Embedded_group_table` when a shape needs an assembly ("Later"), and a
node that brings a geometry graph's baked mesh into a shape is "Later".
The choice is OB1.

## Design

### D1 Value types and the shape program

Plan B adds to `Kit_graph_value`:

- frame: a `Kit_frame` (origin and three axes, also sheared and scaled);
- frames: a list of frames (a repeat);
- profile: a list of `glm::vec2` rows (a lathe's rings, a section);
- part: an emission, not data. A part node, pulled under a frame, calls
  its building block on the one `Kit_mesh_builder` of the run. The
  `shape` node's `mesh` input takes several links and pulls them in link
  order, so facets and vertices come in the order a C++ generator makes
  them, and nothing is appended, copied or remapped afterwards (G3).

`compile_kit_shape(const Kit_graph_description&, Kit_shape_program&) ->
std::string` (`level/graph/kit_shape_program.*`) checks the graph (exactly
one `shape` node, unique parameter, connector and slot names, `seed` last)
and makes the program with one node slice per callback of G1: the mesh
slice holds the part nodes, the others only value nodes, so
`get_connectors` runs no block. `make_kit_shape_definition(
std::shared_ptr<const Kit_shape_program>) -> Kit_shape_definition` fills
the data members and the callbacks; each evaluation uses a `thread_local`
`Kit_graph_scratch` (with its builder), never live across a nested
evaluation. The definition owns its strings.

### D2 Nodes of a shape graph

Beside the value nodes of the overview:

| Node | Role |
|---|---|
| `parameter` | One shape parameter: every field of `Kit_parameter`. Output: its value (`float` or `int`; an enum's index). `seed`, `shading` and `detail` are parameters every shape has and are named without being declared |
| `shape` | The one sink: the data members of D3, the `mesh` part input, and the value inputs of D3 |
| `connector` | Name, accepted types, rail end; inputs `position`, `outward`, `up`; a field for its place in the shape's connector order |
| `supply` | Connector name, standard property, priority; a length input or a slot name (`Kit_supply_function`) |
| `handle` | One `Kit_parameter_handle`: the parameter's name, kind, side, span, place, start parameter and condition (D7) |
| `light_frame` | One `Kit_light_frame` |
| `check` | A `bool` input and a message with the values it names; kind `combination` or `walkability` |
| part nodes | D4 |
| `repeat`, `random`, `switch` | D5 |

A shape's connectors and handles are the same list at every value:
`connector` and `handle` nodes are unconditional, and the compile refuses
one behind a `switch` (a handle's `condition` field covers forms).

### D3 Where each member of `Kit_shape_definition` comes from

| Member | Source |
|---|---|
| `id`, `kit`, `display_name`, `description`, `tags` | fields of `shape` |
| `parameters` | the `parameter` nodes, in the order `shape` lists |
| `material_slots` | field of `shape`; a part node names its slot by index |
| `normal_style`, `hard_edge_angle_degrees`, `default_shading` | fields of `shape` |
| `triangle_budget` | computed at compile: the triangles at the default values |
| `get_ceiling_scale` | `shape` input `ceiling_scale` |
| `collision`, `get_collision` | `shape` input `collision`: unlinked a constant, linked the kind at the values |
| `mesh_kind`, `origin_rule`, `mirror_planes`, `randomness` | fields of `shape`; `randomness` is `seeded` when the mesh slice holds a `random` node |
| `get_connectors` | the `connector` nodes |
| `handles` | the `handle` nodes, in the order `shape` lists |
| `get_light_frames` | the `light_frame` nodes |
| `generator` | `shape` input `mesh` |
| `check_combination`, `check_walkability` | the `check` nodes |
| `get_seam_sides` | six `bool` inputs of `shape` |
| `property_mappings` | field of `shape` (property to parameter or slot) |
| `get_supply` | the `supply` nodes |
| `foliage_radius`, `wind` | fields of `shape`; wind data per vertex is "Later" |
| `detail_counts`, `detail_response` | field of `shape`; `finish_kit_shape_definition()`, factored out of the library's constructor (F12), adds `shading`, `detail` and the detail wrappers to C++ and graph shapes alike |

### D4 Part nodes, texture coordinates and shared points

A part node is one building block of G4: the block's class is the node's
parameter set, its frame and its lengths are inputs. A single vertex or
facet is below the node level; an assembly (a baluster, a table leg) is
above it and is a subgraph ("Later").

- First set, as the shapes of D10 need them: `box` (`add_box(frame, lo,
  hi, map)` with the `Kit_box_map` fields), `prism` (`add_prism()`),
  `lathe` (`add_lathe()` with the `Kit_lathe` fields and a profile input),
  `frame` (origin and axes, and the makers `make_kit_frame_turned()`,
  `_leaning()`, `_sloping()`, `_rising()`, `_along()` as its forms),
  `profile` (rows of two values each, linked or typed), `transform` (a
  part pulled under a frame multiplied onto the outer one).
- Each part node takes a `slot` and sets it on the builder around its
  block call, as generators do.
- Texture coordinates, tangents and hard edges are the block's: a part
  node adds no mapping of its own, so a graph shape passes the checks
  K1 - K7 and the hard edge rules exactly where its blocks do, and the
  library's tests over every shape cover it (G5). Tangents are made from
  texture coordinate 0 by the brush as for every shape.
- Shared points. The first set has no weld: every block makes its own
  vertices, as in the C++ shapes of D10. `check_kit_mesh()` gains a near
  miss check: two vertices that are not bit-equal and lie within
  `c_kit_near_miss_distance` (1e-5 of the mesh extent, the short edge
  tolerance) are refused with both indices, so parts that were meant to
  meet and differ in the last bits fail instead of passing unwelded
  (G5). It runs over the whole library; a C++ shape that fails it is
  listed in `doc/plans/open_items/level_kit.md` and left out by name.
- A `weld` part node is built with the first shape that needs two blocks
  to share a join: it pulls its inputs, then merges the vertices added by
  them that lie within the near miss distance to the first of each
  cluster, rewrites facets and hard edge pairs, and drops facets that
  collapse. Corner parameters are stored per facet corner (G3), so a
  texture seam at a merged vertex keeps both coordinates.

### D5 Repeats, random values and conditionals

- `repeat`: inputs a part, `count` (int) and a frame step; it pulls the
  part once per instance under the step applied i times. A `frames` form
  outputs the list for a part's frame input. Instances that differ in
  more than place need a subgraph with an `index` input ("Later").
- `random`: fields stream name, minimum, maximum; input `index` (int);
  output `float` (an `int` form too). It draws from `Kit_random(seed,
  stream name)` advanced to the index, so a draw depends on the seed, the
  name and the index alone, as a derived parameter does. It does not
  reproduce a sequential stream (G7, OB4).
- `switch`: selects one of its inputs by an `int` or `bool` (an enum
  parameter's index); forms for `float`, `int`, `vec3`, frame, profile
  and part. The evaluator pulls from the sink, so the inputs a switch
  does not select are not evaluated.
- Counts from lengths (a ladder's rungs) are `math` nodes with `ceil` and
  `floor`, or one `expression` node (S5).

### D6 Graph shapes in the library

- File form: a shape graph is one JSON file in the shared graph format
  (C4), so the file the window saves is the file the library loads.
  `read_kit_shape_file(text, description) -> std::string`
  (`level/graph/kit_shape_file.*`; `editor_level_tests` links
  nlohmann_json).
- Shipped shapes: `Kit_shape_library` loads `res/editor/kit_shapes/*.json`
  when it is built and adds each as a shape.
- No fallback (GS11). While a converted shape's C++ definition still
  exists, the library registers the file's definition under the id and
  keeps the C++ one out of the table, reachable only as
  `get_reference_shape(id)` for the comparison of D8. A file that does
  not parse or compile registers the id as a failed shape: it has its
  message, no generator and no thumbnail, the Level Kit window lists it
  in red with the message and does not place it, `level_get_kits` reports
  it, the `editor.scene` log has one error line, and a piece of it keeps
  its loaded mesh and is reported as G6 reports an unknown shape. The
  test `Kit_shape_files.every_file_compiles` fails the build's tests for
  a shipped file.
- `Kit_shape_graph` (`src/editor/kit_graph/kit_shape_graph.*`) is the
  editable asset, a `Graph_asset` over the kit graph, edited in
  `Kit_shape_graph_window`, with a file row (new, open, save, save as).
  Where a user's shape graphs live is OB5.
- Shapes after construction (F12): the library keeps graph shapes in
  storage whose definition objects never move
  (`add_graph_shape(description) -> std::string`), and `Kit_thumbnails`
  takes a new shape as a new layer request.
- Live registration (GS10): `Kit_shape_library::set_graph_program(id,
  program)` swaps a graph shape's program under a mutex and raises its
  mesh revision, which `Level_kits::get_mesh_key()` appends to the key of
  a graph shape. `Kit_shape_changed_message` makes `Level_kits` give
  every piece of the shape in every open scene the brush of the new key
  through the refresh queue (`refresh_scene()`), and the thumbnail is
  made again. A drag step of a graph value does the same without an undo
  entry and with preview tangents.
- An edit that changes the shape's interface while pieces of it are
  placed (a parameter added, removed or retyped, a slot or a connector
  renamed) is live editing: it registers a new definition object and
  carries each piece's values by name with the rules of Replace
  (`Level_kits::make_replace_values()`), in the undo entry of the graph
  edit (OB6). Definitions an edit replaced stay allocated until the
  editor closes, since values and operations of the undo history point at
  them.
- A graph that stops compiling during an edit keeps its last program; the
  window shows the message on the node it names, and
  `get_kit_shape_graph` reports it. This is the author's graph in work,
  not the load of GS11.

### D7 Handles

A `handle` node is a `Kit_parameter_handle` (overview F8): it names a
float parameter in meters of its graph and has the entry's fields. The
compile checks what `add_face_handles()` and the other builders of
`kit_shapes.hpp` guarantee (the parameter exists, a `centered` face has
both sides, a condition names an enum parameter), and the entries become
`Kit_shape_definition::handles`. Nothing else is new:
`Kit_piece_handle_tool` shows them for the selected piece, a drag is a
"Handle drags" drag, and the library tests `faces_follow_bounds`,
`grips_are_at_the_mesh` and `grips_are_apart` hold a graph shape to its
handles as they hold a C++ shape.

The schematic's handle nodes (plan A D8) are value sources of a scene's
graph; a shape graph does not hold them, because a shape's value is per
piece and the piece's parameter is its store (OB2).

### D8 What "matches" means

`compare_kit_shapes(reference, converted, values) -> std::string`
(`level/test/kit_shape_compare.*`) returns the first difference:

- the same vertices and facets in the same order (D1), positions within
  1e-5 m (OB3), the same slot, texture kind and periods per facet;
- the same texture coordinate 0 per corner (within 1e-5 of a tile) and
  the same corner normals at hard edges (within 1e-4);
- the same connectors by name, types, rail end, and frames within 1e-5;
- the same handles, collision kind, seam sides, light frames and check
  messages;
- the same parameter list, slots, property mappings and supply.

A converted shape's test runs it at the defaults, at every range corner
as the corner sweeps of the level tests visit them, at each enum value
and at the seeds 1, 3 and 17 with the default mask.

### D9 Regeneration limit

A preview step of a graph shape (`editor.scene` trace line "preview
step") takes at most twice the step of its C++ original at the same
values in the same build, and at most 5 ms in a Debug build for a shape
within the kit triangle ceiling. The numbers are measured and written
into the current document at R5 and in the final pass; no script gates on
a time (`doc/agents/orchestration_harness.md` "Brief contents", item 6).
What the tests gate is the cause: a second evaluation of a program at
other values grows no container of its scratch (capacity counters of
`Kit_graph_scratch`).

### D10 The first shapes

Ranked by what their generators and definitions use (G8). Five to start
with, each adding little to the one before:

| Order | Shape | Adds |
|---|---|---|
| 1 | `basic.block` (`kit_shapes_basic.cpp`) | parameters, `math`, `frame`, `box`, one slot, six generic connectors, face handles, `box` collision, constant seam sides, mirror planes |
| 2 | `architecture.wall` (`kit_shapes_architecture.cpp`) | typed connectors and the rail host end, property mappings and `supply` (`set_wall_run_flow()`); the mesh is a box |
| 3 | `basic.cylinder` | `prism` with an int count, a line handle, detail counts, the smooth normal style with its hard edge angle |
| 4 | `traversal.ladder` (`kit_shapes_extra_01_08.cpp`) | `repeat`, leaning frames, a count from lengths, `triangle_mesh` collision |
| 5 | `architecture.pillar` | an enum parameter, `switch` on profiles and values, `profile` and `lathe`, `expression` (S5) for the ring rows, a conditional handle, collision and seam sides per values |

Next by rank, each for one feature the five lack: `basic.floor_slab` (a
`check` node of kind walkability on a box), `basic.wedge` (a part from an
outline, `add_extrusion()`), a light shape (light frames),
`traversal.trestle` and `industrial.truss` (more of `repeat`),
`prop.signpost` (`random`, after OB4). The pillar is the test of
readability: if its graph needs more than about 40 nodes, R5 picks
another fifth shape and records why. The seeded shapes, the shapes with
wind and every nature shape wait for OB4 and for wind data.

## Units

Sizes and the unit of work: overview "Shared units"; rules: overview
"Harness". Tests are cases of `editor_level_tests` run by filter; editor
checks are groups of `scripts/kit_shape_graph_verify.py` (made by B5).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| B1 | D1's types and the part emission, descriptors `frame`, `box`, `transform`, `parameter`, `shape` with its mesh input, `compile_kit_shape()` for the mesh slice; test: a block description made in the test writes the mesh `basic.block` writes | M | opus | S3, OB1 |
| B2 | `connector`, `handle` (D7), the other members of D3 that a block and a wall need, `make_kit_shape_definition()`, `finish_kit_shape_definition()`, `compare_kit_shapes()` (D8); test: the description matches `basic.block` | M | opus | B1, OB2 |
| B3 | `read_kit_shape_file()`, the library's load of `res/editor/kit_shapes/`, `add_graph_shape()`, the failed shape and `get_reference_shape()` (D6), the near miss check with its unit test (D4: bit-equal, a last bit apart, apart); tests with file fixtures, a broken one included | M | opus | B2 |
| B4 | `basic.block` as a file; its D8 test; `level_tools_verify.py` groups that place a block | S | sonnet | B3 |
| B5 | `Kit_shape_graph`, `Kit_shape_graph_window`, the file row, the kit graph tools with the prefix `kit_shape_graph`, compile messages, `level_get_kits` reports a shape's source and failure; group `edit` | M | opus | S4, B3 |
| B6 | Live registration and the interface edit (D6): the program swap, the mesh revision, the piece refresh, the thumbnail, the carry; groups `live`, `interface` read mid-drag and after undo | L | opus | B5, OB6 |
| B7 | `architecture.wall`: typed connectors, mappings, `supply`; D8 test; group `flow` (a graph wall on a floor edge takes what a C++ wall takes) | M | opus | B4 |
| B8 | `basic.cylinder`: `prism`, detail counts, normal style; D8 test | M | sonnet | B4 |
| B9 | `traversal.ladder`: `repeat`, the leaning form of `frame`; D8 test | M | opus | B8 |
| B10 | `architecture.pillar`: `profile`, `lathe`, `switch`, collision and seam sides per values; D8 test | M | opus | B9, S5 |
| B11 | The home of user shape graphs by ruling OB5, the Level Kit window's entries (new, edit), thumbnails of shapes added at run time; group `home` | M | opus | B6, OB5 |
| B12 | By ruling OB7: the C++ generators and definitions of the converted shapes and their D8 tests are removed; the shapes' expectation rows and library tests stay | S | sonnet | B10, OB7 |
| B13 | Final pass (overview "Harness"), then the user's windowed test | - | orchestrator | all |

B5 and B6 are the first usable step: a shape graph edited in a window
changes the placed pieces live. B1 - B4 come before it because they are
testable without the editor and settle the evaluator; B1 - B4 and
B7 - B10 touch `src/editor/level/` and `res/` only.

## Harness

The roles, the brief rules, the build trees and the final pass are the
overview's "Harness". Coding models: the "Coder" column above. B4, B8 and
B12 are `sonnet` units: a file written against an existing test recipe, a
shape whose one new part node wraps one block, and a removal. The others
decide the evaluator, the library's storage or a node's form.

Reviews (Fable, medium effort):

- R4 after B4: the core's reentrancy and allocation, the emission order,
  D8's comparison, the failed shape, the near miss check.
- R5 after B10: the editor side, live registration and its undo, the five
  conversions, D9's measurements, the pillar's readability (D10).
- R6 after B12: the home, the removal, the document.

Documents: B5 creates the current document (`Stability: experimental`)
and its index line; each conversion moves its shape's section of
`doc/editor/level_kit_shapes.md` to "built from
`res/editor/kit_shapes/<file>`" and keeps the description; B3 and B6 add
to `doc/editor/level_tools.md` "Shapes", "Kit brushes" and "Shape
thumbnails".

## Verification

- Unit tests: `Kit_graph*`, `Kit_shape_program*`, `Kit_shape_files*`,
  `Kit_mesh_check.near_miss*`, and one `Kit_shape_match.<shape>` case per
  converted shape (D8). The library's tests over every shape (rows,
  collision, connectors, detail, the texture checks K1 - K7, the handle
  tests) run for the converted shapes through the same definitions; a
  unit runs the cases of its shape (`--gtest_filter=*<shape name>*`).
- `scripts/kit_shape_graph_verify.py` groups as the table names; `live`
  reads the pieces while the drag is held. `flow` and one placement and
  one handle drag per converted shape reuse `level_tools_verify.py`
  groups (`--only-property-flow`, `--only-connectors`,
  `--only-piece-handles`) unchanged: they pass with the converted shapes
  in place.
- Images: `scripts/level_shape_render.py --only <id>` and `--uv-check`
  before and after a conversion, compared by the coder.
- Save and load: a scene with pieces of a graph shape saves, loads and
  follows the kit (`level_get_pieces`), and a scene with a piece of a
  failed shape reports it.
- D9's numbers at R5 and B13.

## Non-goals

- Converting every shape.
- Reading scenes and content made before a conversion as before (U2).
- Wind data, foliage shapes and the nature kit.
- Changing a shape's look: a conversion is exact by D8.
- A graph language for kit layouts
  (`doc/plans/kit_layout_composition.md`).
- Extending the geometry graph ("Graph type").

## Open decisions

To confirm first, each before the unit it names; none blocks plan A.

- OB1 (B1) The graph type: a kit graph of its own, not the geometry graph
  ("Graph type"). Recommended as argued there.
- OB2 (B2) Handles in a shape graph. The request asks for the schematic's
  handle node type inside the shape graph. Per-piece handles are built as
  declared `Kit_parameter_handle` entries with their tool, drag mapping,
  snap, tests and MCP (overview F8), so the recommended `handle` node
  declares such an entry (D7), and the schematic's value handles stay
  scene nodes of plan A; the two share the drawing and picking code
  (plan A A10). Built behavior also differs from the request in one
  point: the handles show on the selected piece, not on every placed
  piece at once. The alternative, value handle nodes in shape graphs
  with an origin and an axis, is a second per-piece handle system beside
  the built one.
- OB3 D8's tolerances (1e-5 m, 1e-5 tile). Graph math and C++ arithmetic
  can round differently, so bit equality is not reachable for every
  shape. Recommended as stated; with U2 the tolerance guards the
  conversion only.
- OB4 Seeded shapes. `random` draws by stream name and index (D5), a C++
  generator in sequence (G7), so a converted seeded shape differs from
  its original at a seed. U2 lets a shape's look at a seed change.
  Recommended: the conversion commit first moves the C++ generator's
  draws to the keyed form, then D8 holds exactly. The alternative loosens
  D8 for seeded shapes to topology, slots, bounds and the checks. Decided
  when the first seeded shape is picked.
- OB5 (B11) Where a user's shape graphs live. Recommended: files in a kit
  shape directory (a setting, beside the shipped
  `res/editor/kit_shapes/`), read into the one library at startup and
  when the window saves. The library is application wide, and a scene
  opened without a shape's file keeps its pieces' meshes (G6).
  Alternative: a content library asset of the scene, saved in the scene
  file like a `Graph_mesh`; the scene is then self-contained, and shape
  lookup takes the scene at each of the library's call sites.
- OB6 (B6) An interface edit carries the placed pieces' values by name
  (D6). The alternative leaves them on their mesh as G6 does for a record
  that does not fit. Recommended: carry, since authoring a graph changes
  its parameters often and the author watches the pieces.
- OB7 (B12) When a converted shape's C++ original goes. Recommended: at
  the review that follows its conversion; until then it is the reference
  of D8 and nothing else (D6). The alternative keeps the originals as
  test references for good.
- OB8 D9's numbers (twice the original, 5 ms Debug).
- OB9 While a graph value is dragged, every piece of the shape updates at
  each step (GS10). With many distinct parameter sets a step regenerates
  that many brushes; recommended: all of them, through the refresh queue,
  so a large scene follows a few frames behind the pointer.

## Later

- Shape subgraphs on the shared `Embedded_group_table` (assemblies, a
  repeat whose instances differ), `weld` (D4), `check`, `light_frame` and
  `random` with their first shapes (D10's next list), part nodes for
  `add_loft()`, `add_extrusion()` and `add_sweep()`.
- Wind data per vertex; foliage shapes.
- A node that takes a geometry graph's baked mesh as a part.
