# Level kit shapes in the geometry graph: scoping study

Status: proposed

What it takes to define level kit shapes in the geometry graph instead of
a kit graph of its own: the answer to OB1 of
[level_kit_graph_shapes.md](level_kit_graph_shapes.md) (plan B) the user
asked for (2026-12-22: "see what it would take to extend geometry graph
with what level kit shapes need"). It gives the best form of the
extension, its units, a comparison with plan B and with the overview
([schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)),
and a recommendation. Plan B is not rewritten until the user rules. It
extends `doc/editor/geometry_nodes.md`. Read on 2026-12-22; paths are
under `src/editor/`.

## The extension in one paragraph

A kit shape is a geometry graph group file. Its `group_input` nodes are
the shape's parameters, kit part nodes carry a list of building block
calls on a new pin type `part`, a `shape_output` node takes the parts and
the shape's other values, and the shape library evaluates a detached
instance of the group per set of parameter values on the calling thread.
The author edits a shape by entering the group in the Geometry Graph
window, with node previews, timings, undo and the instance value rows as
the parameter rows. The schematic of plan A holds a `Geometry_graph` too,
so the editor has one family of value and math nodes and the kit graph
core is not built.

## E1 Evaluation per set of parameter values

What the code has (`geometry_graph/`):

- `Geometry_graph::evaluate()` (`geometry_graph.hpp`) runs on the calling
  thread, incrementally: dirty nodes and their dependents.
- A node's `evaluate()` is written to run on a worker's private clone and
  touch no live node (`doc/editor/geometry_nodes.md` "Evaluation run").
- `Group_node::evaluate()` (`nodes/group_nodes.cpp`) already is "evaluate
  a definition for these input values": it hands each input to its
  `Group_input_node`, marks it dirty only when the value differs, runs
  `m_subgraph->graph.evaluate()` and reads the `Group_output_node`s.
  `Group_node::make_shadow()` makes a private copy of a subgraph through
  `make_evaluation_snapshot()` (`geometry_graph_snapshot.cpp`).

Three ways to get one product per value set on any thread:

- Definitions apart from run state: every node class splits into an
  immutable definition and a per-run payload store. Cleanest, and the
  async engine would lose its snapshot copy (1.7 us per inner node). It
  rewrites the base and about 34 node classes: not proposed.
- Group instance values and the bake cache: a `Graph_mesh` per value set
  holding one group node, run by the engine. No new evaluation path, but
  the engine has one run in flight for all assets and publishes frames
  later, which a drag step cannot wait for: not proposed.
- An instance pool (proposed, the smallest that meets the need).
  `Kit_shape_instances` (`level/kit_shape_instances.*`, editor side)
  holds, per graph shape, detached `Group_node`s built from the shape's
  definition on the main thread: one for the main thread and one per
  thumbnail worker (`Kit_thumbnail_builds::num_workers()`), built when
  the shape is registered or changes. A caller takes a free instance
  under a mutex, sets the values, evaluates, reads the outputs and gives
  it back. An instance keeps its payloads, so a drag of one parameter
  runs only the nodes that depend on it, and a callback asked again for
  the values an instance last ran returns them without a run.

The async engine gains and loses nothing: shape instances never enter its
scheduler. Stored mesh bakes are not used; the kit brush cache already
holds one brush per mesh key.

## E2 The payload

A kit generator's product already is a `GEO::Mesh` with the kit's
attributes (slot, texture kind and periods per facet, texture coordinate
0, corner normals at hard edges), which is what `erhe::geometry::Geometry`
wraps. Two ways to make it in the graph:

- Part nodes that output `geometry`: each runs its block on a builder of
  its own and writes a mesh; a join merges them, and it carries every
  attribute (`merge_attributes`, `erhe::geometry`). Each node then pays
  `write()`, `process_for_graph()` and a merged copy, and hard edges are
  settled per part.
- A pin type `part` (proposed): the payload is a shared, immutable list
  of block calls (the block's class and its frame). Lists concatenate on
  a pin that takes several links, in link order
  (`Geometry_payload::operator+=`), `repeat` and `transform` rewrite
  frames, and nothing touches a mesh until the sink. `shape_output`, and
  a `part_to_geometry` node for use with other geometry nodes, run the
  list on one `Kit_mesh_builder` and call `write()` once.

Exactness: with `part`, the same blocks run in the same order on one
builder, so vertices, facets, texture coordinates and hard edges are the
C++ generator's, as in plan B D1.

Booleans, subdivision, Conway operators, instancing: a shape can use
them. Their `geometry` output enters the shape through a `geometry_part`
node that calls `Kit_mesh_builder::add_mesh()`, which takes the vertices and facets of a mesh under
the current slot and keeps corner texture coordinate 0, but splits every
quad into two triangles and reads no slots, hard edges or normals
(`level/kit_mesh_builder.cpp`). An operator's result is therefore one
material with the shape's own shading until X8 extends the call. Whether such a mesh passes is for the
kit's checks to say, shape by shape: `check_kit_mesh()` wants a closed
manifold with planar facets and no doubled position, K1 - K7 want metric
texture coordinates (a `kit_map` node over `map_planar()` and
`map_projected()` gives them where the operator's are missing or not in
meters per tile), and the triangle ceiling holds. Collision needs nothing
new: hull and triangle mesh shapes are made from any geometry. The
transform node keeps a fixed attribute list and drops the kit's facet
attributes; it is taught to carry every attribute, as the join does.

## E3 Shape metadata

- Parameters are `group_input` nodes of type `float` or `int`, with
  optional fields for what `Kit_parameter` has beyond a group pin: unit,
  range, default scale, derive rule, enum labels. Range and unit serve
  every group's instance value rows. `seed`, `shading` and `detail` are
  inputs every shape has.
- `shape_output` is the one sink: the data members of plan B D3 as
  fields; inputs `mesh` (part, several links), `collision`, `ceiling
  scale` and six seam side bools.
- `connector`, `supply`, `handle` (a `Kit_parameter_handle`, ruling U5),
  `check` and `light_frame` are nodes with value inputs, collected by
  `make_kit_shape_definition()` from the instance after a run, as plan B
  D2 lists them.
- One run gives every callback its answer. A graph of value and part
  nodes costs little to run whole, because the builder work happens only
  when the generator asks for the mesh; a shape that holds geometry
  operators runs them on a connector query too, once per value set (E1).
- A shape graph is scene free: `material`, `brush`, `scene_mesh`,
  `transform_from_node`, `lattice` and the publishing nodes are refused
  in it, as publishing nodes are in every group
  (`is_publishing_geometry_node_type()`).

## E4 Dependencies and tests

- `Geometry_graph_node`'s constructor takes a label; the factory and
  `Group_node` take `App_context&`, and the node header includes ImGui
  through `Graph_editor_node`. No unit test builds a node class today.
- Graph shape tests therefore run in a new deviceless executable,
  `editor_geometry_graph_tests`, that compiles the node sources it needs
  as `editor_texture_graph_tests` compiles editor sources
  (`texture_graph/test/CMakeLists.txt`), with an `App_context` whose
  members are null. `editor_level_tests` keeps building the C++ shape
  code without the editor; the tests over every shape run in both
  executables, the new one with the graph shapes registered.
- How much of the editor the node sources pull in is not known. It is the
  largest uncertainty ("Experiment").

## E5 New nodes

| Node | Serves |
|---|---|
| `bool` value, `compare`, `switch` (float, int, vec3, part, geometry), `floor` / `ceil` / `round` in `Math_node` | every geometry graph; Ungroup today refuses a bool value for want of a constant node |
| `random` (seed, stream name, index) | every geometry graph |
| `frame` (origin and axes to `mat4`, with the kit's leaning, sloping and turned makers), `repeat` (a count and a step to parts or instances) | every geometry graph |
| `expression` (tinyexpr, by U4 only when needed) | every geometry graph |
| `box`, `prism`, `lathe`, `profile`, later `loft`, `extrusion`, `sweep`; `part_to_geometry`, `geometry_part`, `kit_map` | kit shapes |
| `shape_output`, `connector`, `supply`, `handle`, `check`, `light_frame` | kit shapes |

## E6 The schematic of plan A

`Scene_schematic` holds a `Geometry_graph` and geometry graph nodes: the
existing `float`, `integer`, `vector` and `math` nodes, a `kit_piece`
node kind (plan A D3) and the handle nodes (plan A D8).
`Schematic_driver` calls `Geometry_graph::evaluate()` on the main thread
inside the change (the engine never schedules a schematic) and reads the
driven values from the piece nodes' inputs; the compound, the preview,
the priorities and the window are plan A's.

- The kit graph core and its editor layer are not built: S3 and S4 go,
  and S5 becomes the geometry graph's `expression` node. One family of
  value nodes serves the geometry graph, the shapes and the schematic.
- One unit is added: the geometry nodes' undo traits and
  `commit_parameter_operation()` name `Geometry_graph_window` and
  `Graph_mesh` (`geometry_graph_operations.hpp`); they are widened so a
  node of a schematic records against its own asset and window (X2).
- A mixed answer (shapes in the geometry graph, the schematic on a kit
  graph core, or the reverse) leaves two families of value and math
  nodes and builds both evaluators. Not proposed.
- Before OB1 is ruled: S1, S2, A1 and A10 can start; they are the same
  under both answers. A2 chooses the graph and node base class, so A2 and
  what follows it wait.

## E7 Drag step cost (estimate)

Not measured; the basis is what the documents record.

- A preview step of the stairs takes 2 - 3 ms, most of it the brush's
  `Geometry::process()`, the upload and the primitive swap
  (`doc/editor/level_tools.md` "Parameter changes"); a graph shape pays
  that unchanged.
- The builder work of a `part` shape is the C++ generator's. The graph
  adds, per node that runs, input pulls, a payload variant and a timer,
  and for a part node one small list allocation. Estimate: 5 to 20 us per
  node in a Debug build, so a shape of 30 nodes adds under 1 ms to a
  step, and less in a drag that reaches a few of them. The kit graph's
  evaluator would add less (plan B D9), since its scratch allocates
  nothing after the first run.
- A geometry operator node adds its own `process_for_graph()` (connect
  and edges) each run, about what the brush's process costs for a mesh of
  that size: estimate 0.5 to 1 ms per such node at the stairs' size.
- The snapshot copy of 1.7 us per node is paid when an instance is built,
  not per step.

## Units

They replace S3, S4 and B1 - B3 and B5 - B6 of plan B; the conversions,
the home, the removal and the final pass (B4, B7 - B13) stay as plan B
states them, on these nodes. Sizes and the harness are the overview's.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| X1 | The experiment below: `editor_geometry_graph_tests` with the value, math, join and group nodes, a detached group instance evaluated on the calling thread and on two threads at once, a timing of a 30 node instance | M | opus | - |
| X2 | The undo traits and parameter commit of geometry nodes take the asset and window of their graph (E6); `Scene_schematic` on `Geometry_graph` replaces the `Kit_graph` of A2 | M | opus | S1 |
| X3 | General nodes of E5 (`bool`, `compare`, `switch`, the three math operations, `random`, `frame`, `repeat` for instances); the transform node carries every attribute; smoke test sections | M | sonnet | X1 |
| X4 | The `part` pin and payload, `box`, `transform` and `repeat` on parts, `part_to_geometry`; test: the part list of a block writes the mesh `basic.block` writes | M | opus | X1 |
| X5 | `group_input` fields of E3, `shape_output`, `connector`, `handle`, `Kit_shape_instances` (E1), `make_kit_shape_definition()`, `compare_kit_shapes()` (plan B D8); test: a block group matches `basic.block`, from two threads | L | opus | X4 |
| X6 | The library's load of shape group files from `res/editor/kit_shapes/`, the failed shape (plan B D6), the near miss check (plan B D4), the refusal of scene nodes in a shape (E3) | M | opus | X5 |
| X7 | Editing: Level Kit window "Edit Shape" opens a scratch graph with one instance and enters it; a save of the group file registers the new definition, rebuilds the instances and refreshes the placed pieces (plan B D6 "Live registration", OB6) | L | opus | X6 |
| X8 | `geometry_part` and `kit_map` (E2), with one shape that uses a geometry operator and passes the kit's checks | M | opus | X6 |

Reviews (Fable, medium effort): after X1 (its result decides OB1), after
X6 (the pool's threading, the part payload, the failed shape), after X8.

## Harness

The overview's "Harness" holds. Coding models: the "Coder" column; X3 is
`sonnet` because each node follows `Math_node` and the value nodes as its
recipe, the others decide threading, payload or ownership. X1 is built
before OB1 is ruled and commits only its test target.

## Side by side

| | Kit graph (plan B) | Geometry graph extension |
|---|---|---|
| Units up to the first converted shape | S3, S4, B1 - B4: 6 | X1, X3 - X6, B4: 6 (X2 is plan A's) |
| New code | core (values, descriptors, compile, evaluate), editor layer, a window, an MCP tool set, the file reader | a pin type, about 20 node classes, the instance pool, a test executable; no window, no evaluator, no MCP tool set |
| Authoring | a new window with parameter rows; no node previews | the Geometry Graph window: enter and edit, previews and timings per node, group tools, instance values as parameter rows, existing MCP tools |
| Reach | the kit's building blocks | the blocks, and booleans, subdivision, Conway operators and instancing where the checks pass |
| Value nodes in the editor | two families (geometry, kit) | one |
| Match with the C++ original | same blocks, same order | the same, through `part` |
| Tests | `editor_level_tests`, no editor sources | a second executable with editor sources |
| Cost per drag step | the generator's, plus little | the generator's, plus under 1 ms Debug (estimate) |
| Main risk | a second graph language and editor to keep up | the group code (`group_nodes.cpp`, 1960 lines) used detached from a `Graph_mesh` and from several threads; the weight of the test executable |
| Schematic (plan A) | on the kit graph core | on `Geometry_graph`, one added unit (X2) |

What the user gives up with the extension: shape evaluation that is a
pure function tested without editor sources, an evaluator that allocates
nothing per run, and a shape file format independent of the geometry
graph's. What the user gives up with the kit graph: previews, timings and
group editing for shapes, the geometry operators, and a single family of
value nodes.

## Recommendation

Plan B's "Graph type" recommends the kit graph, for the evaluation per
value set and the builder payload. Read closely, both objections have
answers inside the geometry graph that need no change to its engine: a
group instance evaluated on the calling thread (E1) and a `part` payload
(E2). The extension takes as many units to the first shape but builds no second
window, evaluator or tool set, gives the author more, and leaves
one family of value nodes. Recommended now: run X1, and take the
extension if it passes; fall back to plan B if it does not.

## Experiment

X1 settles the largest uncertainty, whether geometry graph nodes build and
run outside the editor and off the main thread. It passes when:

- `editor_geometry_graph_tests` links without a graphics device, a window
  or the editor's parts, with an `App_context` of null members;
- a group definition of about 30 value, math and join nodes, built into
  two detached `Group_node`s, evaluates on two threads at once under
  ThreadSanitizer or the ASAN tree with no report;
- one evaluation after a change of one input takes under 0.5 ms in a
  Debug build (read from `Node_timer`, recorded, not gated).

It fails when the node sources pull in what a test cannot provide, or a
detached instance needs its `Graph_mesh`.

## Not verified

- The dependency closure of the node sources and of `Group_node` without
  an owning `Graph_mesh` (X1).
- That node objects can be built for a pool without the main thread; the
  design builds them there.
- What subdivision, booleans and Conway operators do to texture
  coordinates and to the kit's facet attributes; X8 finds out.
- The build type behind the 2 - 3 ms of a preview step, and every number
  of E7.
