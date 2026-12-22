# Level kit shape types as graphs

Status: proposed

A level kit shape type can be defined by a graph instead of a C++
generator, and such a shape appears in the Level Kit window and works in
pieces, layouts, save / load and MCP like every other shape. It extends
`doc/editor/level_tools.md` ("Shapes", "Kit brushes", "Connectors"),
`doc/editor/level_kit_shapes.md` ("Shared construction") and
`doc/editor/graph_editor.md`. The shared units S1 - S4, the kit graph, the
source facts F1 - F8 and the execution rules are in
[schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)
(the overview); the handle nodes and their tool are D8 of
[schematic_view.md](schematic_view.md). Nothing of it is built; the current
document it produces is `level_kit_graph_shapes.md` under `doc/editor/`,
created by B5.

## Requirements

- GS1 A shape graph defines everything `Kit_shape_definition` holds
  (`level/kit_shape.hpp`; the table of D3).
- GS2 A graph shape is a `Kit_shape_definition` of the shape library, so
  the Level Kit window, placing, pieces, parameter rows, layouts, Replace,
  connections, property flow, thumbnails, save / load and the `level_*` MCP
  tools take it through the code they take a C++ shape through.
- GS3 The graph evaluates once per set of parameter values, synchronously,
  on any thread, holding no state between runs: it is the shape's
  `Kit_generator` and its other callbacks.
- GS4 Repeats, random values and conditionals are node types (D5).
- GS5 Reusable shape parts are node types at the granularity of D4; parts
  that meet share the points of the join, and hard edges and material
  slots survive every composition node.
- GS6 Connectors are node types. A handle node inside a shape graph is the
  node type of the schematic (overview U1): every placed piece of the shape
  shows it, and a drag sets that piece's own parameter.
- GS7 C++ shapes and graph shapes coexist in one library. A converted
  shape keeps its id, its parameters and their order, so saved pieces and
  layouts read unchanged.
- GS8 A converted shape matches its C++ original over its parameter range
  (D8): mesh, material slots, connectors, collision.
- GS9 A drag of a piece's parameter regenerates a graph shape within the
  limit of D9.
- GS10 An edit of a shape graph shows on the placed pieces of the shape at
  every committed edit and at every drag step of a graph value.

## Source facts

Read on 2026-12-22, beside F1 - F8 of the overview.

- G1 `Kit_shape_definition` describes a shape through callbacks over
  `Kit_parameter_values`: `generator`, `get_connectors`,
  `get_light_frames`, `get_collision`, `get_seam_sides`,
  `check_combination`, `check_walkability`, `get_ceiling_scale`,
  `get_supply`; the rest is data (`level/kit_shape.hpp`).
- G2 `Level_kits::get_brush(values)` caches one brush per mesh key, the
  shape id plus the canonical text, and runs the generator synchronously;
  a parameter drag calls it at every step, and the thumbnails run
  generators on the background executor (`doc/editor/level_tools.md` "Kit
  brushes", "Parameter changes"). A preview step of the stairs takes
  2 - 3 ms.
- G3 A generator appends every part to one `Kit_mesh_builder`: vertices
  shared by index, facets with the current slot, hard edges as vertex
  pairs, smooth ranges, wind data per vertex; `write()` makes the
  `GEO::Mesh` (`level/kit_mesh_builder.hpp`). The mesh checks refuse two
  vertices at one position (`doc/plans/level_kit_shared_points.md`).
- G4 The part helpers are file-local and copied: `add_lathe` in 8 of the
  `kit_shapes_*.cpp` files, `add_prism_between` in 8, `add_placed_box` in 7
  (with the `Placement` and `Lathe` classes they take).
- G5 `Kit_shape_library` builds its table once in its constructor and adds
  the `shading` and `detail` parameters and the detail wrappers of every
  callback there; `Kit_parameter_values` point at the definitions, and the
  thumbnails index `get_shapes()` by position
  (`level/kit_shape_library.cpp`, `level/kit_thumbnails.cpp`).
- G6 A piece record that names an unknown shape, or whose text does not
  fit the shape's parameters, keeps its loaded mesh
  (`doc/editor/level_tools.md` "Derive from seed", R8.4).
- G7 A seeded generator draws from one `Kit_random` stream in sequence
  (`generate_signpost`: a heading, then a turn and a shift per arm), so its
  numbers depend on the order of the draws. 36 of the 104 shapes are
  seeded.
- G8 `Kit_connector::name` is a `const char*` literal with static storage.
- G9 The geometry graph's group node passes one geometry pin and loads a
  graph file by path (`geometry_graph/nodes/group_nodes.hpp`).

## Graph type

The shape graph is a kit graph (overview "The kit graph"), a graph type of
its own on the shared layer. The geometry graph is not extended, for
these reasons, each from the code:

- Evaluation. GS3 needs a pure function of the parameter values, called
  inside `get_brush()` at a drag step and on thumbnail workers (G2). The
  geometry graph evaluates a shadow clone on a worker, one run in flight
  for all assets, keeps payloads in its nodes and publishes one product
  per asset (F5). Giving it a synchronous, reentrant, per-values path is
  a second engine inside it.
- Payload. A kit part is a fragment of `Kit_mesh_builder` state (G3). A
  geometry payload is an `erhe::geometry::Geometry` that every node
  processes for connectivity and edges, and a join allocates a merged
  copy (`doc/editor/geometry_nodes.md` "Architecture"); slots, hard edges
  and wind data would have to ride attributes through every operation
  node, and shared points would need a weld the graph does not have.
- Dependencies. The shape code builds without the editor (F8) and its
  tests compare shapes in `editor_level_tests`; `Geometry_graph_node`
  brings ImGui, the node editor, preview textures and `App_context`.
- Metadata. Nothing in the geometry graph holds parameters with ranges
  and derive rules, connectors, collision per values or the checks (G1),
  and its group node passes one geometry (G9).

What the shape graph takes from the existing graphs is the shared layer:
window base, serializer, undo operations, MCP templates (S1, S2), and the
descriptor pattern of the texture graph (F6). A node that brings a
geometry graph's baked mesh into a shape is "Later".

## Design

### D1 Value types and the shape program

Plan B adds three types to `Kit_graph_value`:

- frame: an affine `glm::mat4` (a placement, also sheared: G4's
  `Placement`);
- profile: a list of `glm::vec2` rows (a lathe's rings, a section);
- part: an index into the scratch's pool of `Kit_part`, each the positions,
  facets with slots, hard edges, smooth ranges and wind data of
  `Kit_mesh_builder`. `Kit_part` is `Kit_mesh_builder`'s own storage: the
  builder gains `append(const Kit_mesh_builder& part, const glm::mat4&
  frame)` and `weld_equal_positions()`.

`compile_kit_shape(const Kit_graph_description&, Kit_shape_program&) ->
std::string` (`level/graph/kit_shape_program.*`) checks the graph (exactly
one `shape` node, unique parameter and connector names, `seed` last) and
makes the program with one node slice per callback of G1: the mesh slice
holds the part nodes, the others only value nodes, so `get_connectors`
runs no mesh node. `make_kit_shape_definition(std::shared_ptr<const
Kit_shape_program>) -> Kit_shape_definition` fills the callbacks with
evaluations of the slices; each evaluation uses a `thread_local`
`Kit_graph_scratch`. The definition owns its connector name strings, which
live as long as it does (G8).

### D2 Nodes of a shape graph

Beside the value nodes of the overview:

| Node | Role |
|---|---|
| `parameter` | One shape parameter: every field of `Kit_parameter`. Output: its value (`float` or `int`; an enum's index). `seed`, `shading` and `detail` are parameters every shape has and are named without being declared |
| `shape` | The one sink: the data fields of D3, the `mesh` part input, and the value inputs of D3 |
| `connector` | Name, accepted types, rail end; inputs `position`, `outward`, `up`; a field for its place in the shape's connector order |
| `supply` | Connector name, standard property, priority; a length input or a slot name (`Kit_supply_function`) |
| `light_frame` | One `Kit_light_frame` (at most four) |
| `check` | A `bool` input and a message with the values it names; kind `combination` or `walkability` (with an `agent` node for `Kit_agent`) |
| `handle_distance`, `handle_angle`, `handle_point` | D7 |
| part nodes | D4 |
| `repeat`, `random`, `switch` | D5 |

A shape's connectors are the same names at every value (D1.12 of
`doc/plans/level_tools_design.md`): `connector` nodes are unconditional,
and the compile refuses one behind a `switch`.

### D3 Where each member of `Kit_shape_definition` comes from

| Member | Source |
|---|---|
| `id`, `former_ids`, `kit`, `display_name`, `description`, `tags` | fields of `shape` |
| `parameters` | the `parameter` nodes, in the order `shape` lists |
| `material_slots` | field of `shape`; a part node names its slot by index |
| `normal_style`, `hard_edge_angle_degrees`, `default_shading` | fields of `shape` |
| `triangle_budget` | computed at compile: the triangles at the default values |
| `get_ceiling_scale` | `shape` input `ceiling_scale` |
| `collision`, `get_collision` | `shape` input `collision`: unlinked a constant, linked the kind at the values |
| `mesh_kind`, `origin_rule`, `mirror_planes`, `randomness` | fields of `shape`; `randomness` is `seeded` when the mesh slice holds a `random` node |
| `get_connectors` | the `connector` nodes |
| `get_light_frames` | the `light_frame` nodes |
| `generator` | `shape` input `mesh` |
| `check_combination`, `check_walkability` | the `check` nodes |
| `get_seam_sides` | six `bool` inputs of `shape` |
| `property_mappings` | field of `shape` (property to parameter or slot) |
| `get_supply` | the `supply` nodes |
| `foliage_radius`, `wind` | fields of `shape`; wind branch data is "Later" |
| `detail_counts`, `detail_response` | field of `shape`; `finish_kit_shape_definition()`, factored out of the library's constructor (G5), adds `shading`, `detail` and the detail wrappers to C++ and graph shapes alike |

### D4 Part nodes and their granularity

A part node is one solid of the kind a generator builds with one helper
call today: the `Kit_mesh_builder` solids and the copied helpers of G4.
A single vertex or facet is below the node level (a graph of them is
unreadable and slow), and an assembly (a baluster, a table leg) is above
it: an assembly is a subgraph.

- First set, as the shapes of D10 need them: `box` (min, max), `prism`
  (the regular prism built the way `generate_cylinder` builds it, with
  `get_kit_circle_point()`), `lathe` (profile, segments, phase, caps,
  slots per band: G4's `Lathe`), `transform` (part, frame), `frame`
  (origin and axes, with a lean form), `profile` (rows of two tinyexpr
  formulas over the node's named inputs, so the pillar's thirteen rings
  are one node), `join` (multi-link).
- Each part node takes a `slot` input and writes it on its facets.
- Shared points: `join` and `repeat` append their inputs and weld vertices
  whose positions are bit-equal, so parts that meet at a ring are one
  solid and the mesh check of G3 holds by construction. Parts that reach
  into one another stay separate solids, as "Shared construction" says.
- Hard edges and smooth ranges are part state: `append()` remaps their
  vertex indices through the frame and the weld. A node `hard_edges`
  marks the edges of a part whose facets meet above an angle, for parts
  whose builder has none.
- The C++ helpers of G4 move to `level/kit_parts.{hpp,cpp}` once, as each
  part node needs them, and the generator files call them there; the part
  descriptors call the same functions, so a part node and a C++ shape
  build one mesh.

### D5 Repeats, random values and conditionals

- `repeat`: inputs part, `count` (int), a frame step; instance i is the
  part under the step applied i times. A second form takes a group (a
  shape subgraph with an `index` and a `count` input) and evaluates it per
  instance, for repeats whose instances differ in more than place; it is
  built when a shape of D10's later list needs it.
- `random`: fields stream name, minimum, maximum; inputs `index` (int);
  output `float` (an `int` form too). It draws from `Kit_random(seed,
  stream name)` advanced to the index, so a draw depends on the seed, the
  name and the index alone, as a derived parameter does. It does not
  reproduce a sequential stream (G7, OB4).
- `switch`: selects one of its inputs by an `int` or `bool` (an enum
  parameter's index); forms for `float`, `int`, `vec3`, frame, profile
  and part. The evaluator pulls from the sink, so the inputs a switch
  does not select are not evaluated.
- Counts from lengths (a ladder's rungs) are `expression` nodes with
  `ceil`, `floor`, `min`, `max` and a `clamp`.

### D6 Graph shapes in the library

- File form: a shape graph is one JSON file in the shared graph format
  (C4), so the file the window saves is the file the library loads.
  `read_kit_shape_file(text, description) -> std::string`
  (`level/graph/kit_shape_file.*`; `editor_level_tests` links
  nlohmann_json already).
- Shipped shapes: `Kit_shape_library` loads `res/editor/kit_shapes/*.json`
  when it is built. A file whose id is a C++ shape's id replaces that
  shape's definition in place (GS7); the C++ definition stays reachable as
  `get_reference_shape(id)` for the comparison of D8.
- `Kit_shape_graph` (`src/editor/kit_graph/kit_shape_graph.*`) is the
  editable asset, a `Graph_asset` over the kit graph, edited in
  `Kit_shape_graph_window`, with the file toolbar of the geometry graph
  window (new, open, save). Where a user's shape graphs live is OB1.
- Live registration (GS10): a graph shape's definition object keeps its
  address for the session (G5); `Kit_shape_library::set_graph_program(id,
  program)` swaps its program under a mutex and raises its mesh revision,
  which `Level_kits::get_mesh_key()` appends to the key of a graph shape.
  `Kit_shape_changed_message` makes `Level_kits` give every piece of the
  shape in every open scene the brush of the new key through the refresh
  queue it uses after a load (`refresh_scene()`), and the thumbnail is
  made again. A drag step of a graph value does the same without an undo
  entry.
- An edit that changes the shape's interface (a parameter added, removed
  or retyped, a slot or a connector renamed) registers a new definition
  object and carries each piece's values by name with the rules of
  Replace (`Level_kits::make_replace_values()`), in the undo entry of the
  graph edit (OB5). Definitions an edit replaced stay allocated until the
  editor closes, since values and operations of the undo history point at
  them.
- A graph that does not compile keeps its last program; the window shows
  the message on the node it names, and `get_kit_shape_graph` reports it.

### D7 Handles

A handle node in a shape graph has a `parameter` field in place of a
stored value: it shows and edits that parameter of one piece.
`Kit_shape_definition` gains `get_handles` (`Kit_handles_function`: the
`Kit_handle` list at the values, each with its parameter index), so a C++
shape can state handles too. `Parameter_handle_tool` (plan A, D8) gets a
second point set: the handles of the piece that is the only selected item,
in the piece's frame, as layout handles show (`doc/editor/level_tools.md`
"Layout handles"). A drag runs `Level_kits::preview_parameters()` at each
step and `set_parameters()` at the release, the path of the parameter
rows; range and snap are the parameter's range and the node's snap.

### D8 What "matches" means

`compare_kit_shapes(reference, converted, values) -> std::string`
(`level/test/kit_shape_compare.*`) returns the first difference:

- the same vertices (positions within 1e-5 m, OB2) and, through that
  vertex mapping, the same facets with the same slots, whatever the order
  of vertices and facets;
- the same corner normals at hard edges (within 1e-4);
- the same connectors by name, types, rail end, and frames within 1e-5;
- the same collision kind, seam sides, light frames and check messages;
- the same parameter list, slots, property mappings and supply.

A converted shape's test runs it at the defaults, at every range corner,
at each enum value and at the seeds 1, 3 and 17 with the default mask.

### D9 Regeneration limit

A preview step of a graph shape (`editor.scene` trace line "preview step")
takes at most twice the step of its C++ original at the same values in the
same build, and at most 5 ms in a Debug build for a shape within the kit
triangle ceiling of 2000. The numbers are measured and written into the
current document at R5 and in the final pass; no script gates on a time
(`doc/agents/orchestration_harness.md` "Brief contents", item 6). What the
tests gate is the cause: a second evaluation of a program at other values
grows no container of its scratch (`Kit_graph_scratch` capacity counters).

### D10 The first shapes

The 104 shape definitions were ranked by what their generators and
definitions use (parts, loops, random draws, definition callbacks). The
five to start with, each adding little to the one before:

| Order | Shape | Adds |
|---|---|---|
| 1 | `basic.block` (`kit_shapes_basic.cpp`) | parameters, `expression`, `box`, one slot, six generic connectors, `box` collision, constant seam sides, mirror planes |
| 2 | `architecture.wall` (`kit_shapes_architecture.cpp`) | typed connectors and the rail host end (`type_wall_run_connectors()`), property mappings and `supply` (`set_wall_run_flow()`); the mesh is a box |
| 3 | `basic.cylinder` | `prism` with an int count, detail counts, the smooth normal style with its hard edge angle |
| 4 | `traversal.ladder` (`kit_shapes_extra_01_08.cpp`) | `repeat`, a sheared `frame` (the leaning rails), a count from lengths, `triangle_mesh` collision |
| 5 | `architecture.pillar` | an enum parameter, `switch` on parts and values, `profile` and `lathe`, collision and seam sides per values |

`basic.floor_slab` needs nothing `basic.block` does not and is converted
with it. Next by rank, each for one feature the five lack: `basic.wedge`
(a `check` node, a part from an outline), `light.lantern` (light frames),
`traversal.trestle` and `industrial.truss` (more of `repeat`),
`prop.signpost` (`random`, after OB4). The 36 seeded shapes, the 10 with
wind and every nature shape wait for OB4 and for wind branch data.

## Units

Rules, sizes and the unit of work: overview "Shared units" and "Execution
rules". Tests are cases of `editor_level_tests` run by filter; editor
checks are groups of `scripts/kit_shape_graph_verify.py` (made by B5).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| B1 | D1's types, `Kit_mesh_builder::append()` and `weld_equal_positions()`, `level/kit_parts.*` with the box, descriptors `box`, `frame`, `transform`, `join`; tests `Kit_part*` | M | opus | S3 |
| B2 | `parameter`, `connector`, `shape`, `compile_kit_shape()`, `make_kit_shape_definition()`, `finish_kit_shape_definition()`, `compare_kit_shapes()` (D8); test: a block description made in the test matches `basic.block` | M | opus | B1 |
| B3 | `read_kit_shape_file()`, the library's load of `res/editor/kit_shapes/`, replace in place, `get_reference_shape()` (D6); test with a file fixture | M | opus | B2 |
| B4 | `basic.block` and `basic.floor_slab` as files; their D8 tests | S | sonnet | B3 |
| B5 | `Kit_shape_graph`, `Kit_shape_graph_window`, the file toolbar, the S2 tools with the prefix `kit_shape_graph`, compile messages, `level_get_kits` reports a shape's source; group `edit` | M | opus | S4, B3 |
| B6 | Live registration and the interface edit (D6): the program swap, the mesh revision, the piece refresh, the thumbnail, the carry; groups `live`, `interface` read mid-drag and after undo | L | opus | B5, OB5 |
| B7 | `architecture.wall`: typed connectors, mappings, `supply`; D8 test; group `flow` (a graph wall on a floor edge takes what a C++ wall takes) | M | opus | B4 |
| B8 | `basic.cylinder`: `prism`, detail counts, normal style; D8 test | M | sonnet | B4 |
| B9 | `traversal.ladder`: `repeat`, sheared frames, `add_placed_box` in `kit_parts`; D8 test | M | opus | B8 |
| B10 | `architecture.pillar`: `profile`, `lathe` in `kit_parts`, `switch`, collision and seam sides per values; D8 test | M | opus | B9 |
| B11 | D7: `get_handles`, the handle nodes' `parameter` form, the tool's piece point set; a length handle on the graph wall; group `handles` read mid-drag | M | opus | B7, A11 |
| B12 | The home of user shape graphs by ruling OB1, the Level Kit window's entries (new, edit), thumbnails of shapes added at run time; group `home` | M | opus | B6, OB1 |
| B13 | Final pass (overview "Execution rules"), then the user's windowed test | - | orchestrator | all |

B5 and B6 are the first usable step: a shape graph edited in a window
changes the placed pieces live. B1 - B4 come before it because they are
testable without the editor and settle the evaluator; B1 - B4 and B7 - B10
touch `src/editor/level/` and `res/` only.

Reviews: R4 after B4 (the core: reentrancy, allocation, the weld, D8's
comparison, the library's replace in place), R5 after B10 (the editor
side, live registration and its undo, the five conversions, D9's
measurements), R6 after B12 (handles, the home, the document), then B13.

Documents: B5 creates the current document (`Stability: experimental`)
and its index line; each conversion moves its
shape's section of `doc/editor/level_kit_shapes.md` to "built from
`res/editor/kit_shapes/<file>`" and keeps the description; B3 and B6 add
to `doc/editor/level_tools.md` "Shapes" and "Kit brushes".

## Verification

- Unit tests: `Kit_graph*`, `Kit_part*`, `Kit_shape_program*`, and one
  `Kit_shape_match.<shape>` case per converted shape (D8). The library's
  existing tests over every shape (rows, collision, connectors, detail)
  run for the converted shapes through the same definitions; a unit runs
  the cases of its shape (`--gtest_filter=*<shape name>*`).
- `scripts/kit_shape_graph_verify.py` groups as the table names; `live`
  and `handles` read the pieces while the drag is held. `flow` and one
  placement per converted shape reuse `level_tools_verify.py` groups
  (`--only-property-flow`, `--only-connectors`) unchanged: they pass with
  the converted shapes in place.
- Images: `scripts/level_shape_render.py --only <id>` before and after a
  conversion, compared by the coder; equal meshes give equal images.
- Save and load: a scene saved before a conversion loads after it with
  every piece following the kit (`level_get_pieces`), since id and
  parameters are kept (GS7).
- D9's numbers at R5 and B13.

## Non-goals

- Converting every shape; removing a C++ generator (it stays as the
  reference of D8 until the user rules, OB3).
- Wind branch data, foliage shapes and the nature kit.
- Changing a shape's look: a conversion is exact by D8.
- A graph language for kit layouts (`doc/plans/kit_layout_composition.md`).
- Extending the geometry graph ("Graph type").

## Open decisions

- OB1 (blocks B12 only) Where a user's shape graphs live. Recommended:
  files in a kit shape directory (a setting, beside the shipped
  `res/editor/kit_shapes/`), read into the one library at startup and
  when the window saves. The library is application wide and indexed by
  position (G5), shipped conversions are application wide in any case,
  and a scene opened without a shape's file keeps its pieces' meshes
  (G6). Alternative: a content library asset of the scene, saved in the
  scene file like a `Graph_mesh`; the scene is then self-contained, and
  shape lookup takes the scene at each of the library's call sites.
- OB2 D8's tolerances (1e-5 m). Graph math and C++ arithmetic can round
  differently (tinyexpr computes in double), so bit equality is not
  reachable for every shape. Recommended as stated.
- OB3 A converted shape replaces its C++ definition under the same id as
  soon as its D8 test passes, and the generator stays as the test's
  reference. Recommended; the user decides later when references go.
- OB4 Seeded shapes. `random` draws by stream name and index (D5), so a
  converted seeded shape looks different from its C++ original at the
  same seed (G7), and saved pieces of it change. Either such shapes are
  converted as new shape ids, or the originals move to keyed draws first.
  Recommended: new ids, decided when the first seeded shape is picked.
- OB5 (B6) An interface edit carries pieces' values by name (D6), where a
  C++ shape's changed parameter list leaves saved pieces on their loaded
  mesh (G6). Recommended: carry, for graph shapes only, since authoring
  a graph changes its parameters often.
- OB6 D9's numbers (twice the original, 5 ms Debug).
- OB7 While a graph value is dragged, every piece of the shape updates at
  each step (GS10). With many distinct parameter sets a step regenerates
  that many brushes; recommended: all of them, through the refresh queue,
  so a large scene follows a few frames behind the pointer.

## Later

- The group form of `repeat`, `check`, `light_frame` and `random` with
  their first shapes (D10's next list).
- Wind branch data as part state; foliage shapes.
- A node that takes a geometry graph's baked mesh as a part.
- Handles on C++ shapes through `get_handles`.
