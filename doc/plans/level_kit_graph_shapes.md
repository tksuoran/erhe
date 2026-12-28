# Level kit shape types as graphs

Status: in progress

A level kit shape type can be defined by a geometry graph group in place
of a C++ generator, and such a shape appears in the Level Kit window and
works in pieces, layouts, save / load and MCP like every other shape. It
extends `doc/editor/geometry_nodes.md` ("Groups"),
`doc/editor/level_tools.md` ("Shapes", "Kit brushes", "Connectors") and
`doc/editor/level_kit_shapes.md` ("Shared construction", "Texture
coordinates", "Parameter handles"). The rulings U1 - U7, the source facts
F1 - F16, the shared units S0 - S5, the data flow with its order and the
harness are in
[schematic_view_and_graph_shapes.md](schematic_view_and_graph_shapes.md)
(the overview). B1 - B14 are built; the current document is
`doc/editor/level_kit_graph_shapes.md`.

## Requirements

- GS1 A shape graph defines everything `Kit_shape_definition` holds
  (`level/kit_shape.hpp`; the table of D3).
- GS2 A graph shape is a `Kit_shape_definition` of the shape library, so
  the Level Kit window, placing, pieces, parameter rows, parameter
  handles, layouts, Replace, connections, property flow, thumbnails,
  save / load and the `level_*` MCP tools take it through the code they
  take a C++ shape through.
- GS3 The graph evaluates once per set of parameter values,
  synchronously, on the calling thread, on the main thread and on the
  thumbnail workers at the same time (D1).
- GS4 Repeats, random values and conditionals are node types (overview
  S4, D5).
- GS5 Reusable shape parts are node types at the granularity of D4; a
  part's hard edges, material slots, texture coordinates and tangents are
  those its building block makes, and two parts that meet either share
  their points or are reported (D4).
- GS6 Connectors are node types. A handle node inside a shape graph
  declares a parameter handle of the shape (U5): a placed piece of the
  shape shows it as every piece shows its handles, and a drag sets that
  piece's own parameter.
- GS7 C++ shapes and graph shapes coexist in one library.
- GS8 A converted shape matches its C++ original over its parameter range
  (D8): mesh with texture coordinates, material slots, connectors,
  handles, collision.
- GS9 A drag of a piece's parameter regenerates a graph shape within the
  limit of D9.
- GS10 An edit of a shape graph shows on the placed pieces of the shape at
  every recorded edit and at every drag step of a graph value.
- GS11 A shape file that does not load never falls back to another
  definition of its id (D6).

## Porting the remaining shapes

Started by the user on 2026-12-23 ("Proceed"). This replaces the non-goal
"Converting every shape" below.

### State of unit 0

Built: the links in place of names, `map_property` and `detail_count` as
nodes, the fixes of the Fable review, the pin kinds of all graph
editors (`doc/editor/graph_editor.md` "Pin kinds"), the seven shape files.
`editor_geometry_graph_tests` and `editor_level_tests` pass, and so do the whole
runs of `kit_shape_graph_verify.py`, `geometry_nodes_smoke_test.py`,
`schematic_verify.py` and `kit_shape_files_verify.py`. `kit_shape_author.py`
makes the six shipped graphs. The drag steps are in
`doc/editor/level_kit_graph_shapes.md`; over the 5 ms of D9 are the pillar
(its C++ original is too) and the opening wall (two booleans). Left to do:

- The user's look at the canvas.
- Two choices for the user's review: `max_pin_count` of `erhe::graph` is 32, so
  Shape Output keeps one named pin per kind of member (OB10; a node takes
  3.3 KB more); connectors, handles and supplies that several shapes have alike
  are written by helpers of `kit_shape_author.py`, and a nested group does not
  pass members up.

`basic.block.json` has the user's own node layout: keep it. The user's rulings
are under "Decisions".

### Next steps

All 104 C++ shapes are graph shapes, and `architecture.opening_wall`.
Units 0 to 10 are built, and reviewed by Fable with the findings fixed. The user's own shapes in `config/editor/kit_shapes/` (untracked) have a
`part_to_geometry` and a `group_output`; they must go on loading, and are never
written. `get_kit_near_miss_shapes()` lists the plants of which two separate leaves may almost
meet, as C++ shapes and as files (ruled 2026-12-24, for the user's review). In order:

1. **`main` fast-forwarded to this work** (user, 2026-12-24), once the release work on `main` is done: rebase on `main`, run
   the final pass again (`ctest`, the whole `kit_shape_files_verify.py`, `kit_shape_graph_verify.py`, `geometry_nodes_smoke_test.py`,
   `schematic_verify.py` and `level_tools_verify.py`, from a copy of the committed `config/`), then the fast-forward.
2. **The user's review**, below.
3. **The C++ originals go** when the user says so.

**For the user's review.** Choices made while the user was away, and limits that stay:

- Near misses between separate leaves are allowed to `bamboo`, `leaf_plant` and `palm_shrub` alone; two vertices of one body are refused to them too.
- Every part: at most 1e6 m from the origin, scale 1e-4 to 1e4, and at most 1e6 times its scale from the origin.
- C++ shapes changed in last bits of normals, tangents or points (at least 17 shapes, 11 nature shapes, the rope bridge, hill and land mass;
  the largest difference of the last two is not measured). Prepared scenes keep the old values until the next export.
- Box textures move by up to 2.0e-3 tile (crane at an extreme), 3.7e-5 at the defaults. Cracked floor slabs of 8 m and longer, about 8 times
  as long as wide, change by 0.9 mm (0.1 x 16 m) to 176 mm (64 x 0.1 m).
- Hard edge angle 45 to 50 for `basic.cylinder` and `ruin.broken_pillar`, 45 to 46 for `architecture.tunnel`. The same rounding tie is left in
  `architecture.pillar` (round, 8 sides) and `ruin.broken_arch` (4 or 5 segments, rise half the span).
- Small changes of the C++ shapes at rare values: tower, broken arch, connecting rod; caps of hip and pyramid roofs; garland items shrink when crowded.
- Drag steps over 5 ms in Debug for many shapes, about those of C++: bamboo 59 against 51 ms. The graph with its mesh alone takes over
  twice the C++ time for rock arch, water, hill, land mass and shell, at most 1.5 ms.
- Graphs of more than 40 nodes: window wall, stairs with walls, fire, rope bridge, tree, column, bush, log, shell, blocky tree, the leafy
  plants, bamboo and the palms. The pins of Ring Wall are hard to use by hand.
- An instance of a shape's group in an ordinary graph takes raw defaults; the angle of a USD spot light is not decided.
- A NaN that a graph computes can still end the editor at `output` and `lattice` (`doc/plans/open_items/level_kit.md`); about 10 places of the
  texture graph nodes read numbers unchecked.
- To look at: the new nodes on the canvas, wind motion of the plants. Not run: arm64, GCC, an FMA build since the cracked floor, `foliage_wind_verify.py`.

The brief of a batch in short: about eight shapes per `sonnet` coder; port only
with nodes that exist, one entry per shape in `scripts/kit_shape_authors/`, the
file made by `kit_shape_author.py`; skip a shape that needs more and report what
is missing; change no node, no C++ shape and no tolerance; state the collision
and its rule by values separately; `Kit_shape_match` (`<shape>_<part>`), a `SWITCH_SHAPES`
entry, renders beside the original that fill the image, `--measure`. The main
session reads the diff and the renders and commits. Another session may build on
the same machine: `JOBS=8 bash build/b.sh ...` then, as two builds at full width
run out of memory.

Later, not now (user, 2026-12-23: "You can ignore graphs looking complex for
now, we will deal with that later"): a sub-assembly as a named group that runs
once, layout by the real sizes of the nodes, at most about 40 nodes on a canvas
(`prop.table` has 188). The user's layout of `machine.gear` is committed and
need not be kept ("can be ignored for now"); `basic.block` keeps its layout.

One coder at a time in this checkout: a second build tree does not fit the
disk.

**Scope.** 99 of the 104 C++ shapes remained at the start. The groups below come from a scan of the generators' calls; each unit re-reads its shapes first. Defects you find in the current test are fixed before unit 1.

**What is missing today.** `repeat_part` only repeats one part under one fixed step. Most generators loop with values that change per step, build point rings, name single faces, or draw random numbers. So nodes come first, each proven on a pilot shape.

### Units

0. **Links in place of names**, in the six existing shape files before any new one:
   - Connector, Handle and Supply get an output, linked to new `connectors`, `handles` and `supplies` pins of Shape Output. A node without that link is not part of the shape.
   - Handle takes its parameter by a link from the Group Input; Supply takes its connector by a link.
   - A Group Input that can take a random value gets a `seed` pin, linked from the seed input.
   - Shape Output's property mappings and detail counts, and the parameters a handle's place or condition names, become links too.
   - Math shows the incoming value of a linked input, as Box does.
1. **Small nodes**, built: `extrusion`, `check`, `light_frame`, `detail`, and `agent` (walkability checks) and `formula_profile`, which the pilots needed. Pilots: `basic.floor_slab` and `harbour.quay_wall`; the lighthouse needs `for_each_part`. The lit shapes `light.lantern` and `light.lamp_post` are files.
2. **`for_each_part`** and **`formulas`**, built. Pilots: `machine.gear`, `harbour.lighthouse`; the quay wall is made again with `formulas` (55 to 31 nodes). State carried from one index to the next is decided in unit 4. The gear and the lighthouse are over the 5 ms of D9 (18 to 21 ms), as their C++ originals are.
   The Fable review of units 1 and 2 is done and its findings are fixed. Open: the drag steps of gear, lighthouse and quay wall were last measured beside other builds; measure them again on an idle machine.
3. **The solid shapes** (boxes, prisms, lathes, extrusions), by the survey of unit 1:
   - built: `prop.crate`, `pot`, `table`, `market_stall`, `cart`, `well`, `architecture.timber_bay`;
   - built: `industrial.tank`, `container`; `machine.rack`, `piston`, `connecting_rod`, `follower`, `pulley`, `cylinder`;
   - built: `machine.pillow_block`, `bearing`; `light.lantern`, `lamp_post`; `traversal.trestle`, `scaffold`; `industrial.truss`, `vent`;
   - built: `architecture.buttress`; `machine.crankshaft`; `harbour.crane`;
   - built in later units: `machine.cam`, `camshaft`, `washer`, `bevel_gear`, `architecture.stepped_platform` (unit 5), `stone_lantern` (unit 6), `basic.wedge`, `architecture.pediment`, `entablature`, `battlement` (unit 7); `harbour.mooring`, `buoy`, `prop.signpost`, `industrial.antenna` (unit 8).
4. **Point lists**, built: `formula_points`, `loft`, `sweep` (a wire too) and `bored_plate`. Pilot: `industrial.pipe`.
   - The list is the `points` value the graph had for `distribute`: positions, ring after ring.
   - **State carried from one index to the next** is a named row in `formula_points` or `formula_profile` that reads itself or a row below it: that gives the value of the index before, 0 at the first ("Formula profile" in `doc/editor/geometry_nodes.md`). For-each runs share nothing, so they stay free to run in any order. Arc length sums mostly need no state: the `along` of a loft or a sweep is the length of a profile. Barrel bands are rows with `if`. The foots of a cargo stack are a closed form with `select`. The arch's voussoirs are carried rows (unit 7). The loose planks of the rope bridge are such a row over drawn values (unit 8).
   - Not built, since nature alone uses them (units 9 and 10): open and paired lofts, alternating cells, smooth lofts, slots of cells, a closed sweep.
5. **14 ring and path shapes:** railing, bridge deck, torii, barrel, spring, nut, worm and others.
   - built: `machine.washer`, `nut`, `cam`, `camshaft`, `bevel_gear`, `spring`, `worm`; `prop.barrel`; `architecture.torii`, `railing`, `bridge_deck`, `stepped_platform`; `ruin.broken_arch`; `light.garland`.
6. **`faces`:** facets over point lists, with shared points, hard edges and mapping, and `weld` (D4), built. Pilots: `architecture.door_wall`, `stone_lantern`.
7. **15 hand-built shapes:** arch, roof, window wall, column, both stairs, boat, bolt, tower, tunnel and others. The stairs fitting tool keeps its C++ step calculation.
   - built: `basic.stairs`, `wedge`; `architecture.arch`, `battlement`, `pediment`, `entablature`, `roof`, `spiral_stairs`, `stairs`, `tower`, `tunnel`, `window_wall` (its sums by `point_at`); `harbour.boat`; `machine.bolt`. The `faces` and `weld` of the arch and the bolt have the `edges` choice `named`;
   - the tower's wall is the node `ring_wall`, whose block the C++ tower calls too. In formulas the order of the corners and jambs is a state carried from cell to cell, which the points, the texture, the facets and the level faces would each repeat for six bands and 28 cells, more points than a list takes;
   - `architecture.column` came with unit 9, as its order with leaves needs the leaf node.
   - The Fable review of units 6 and 7 is done and its findings are fixed; that of unit 8 takes in `architecture.tunnel`.
8. **Random by index:** 12 seeded shapes: pier, cargo, rubble, fire, cracked floor and others. A C++ original keeps its draws and its look ("Decisions"), and a graph takes the same draws by their number ("Converting a C++ shape" in `doc/editor/level_kit_graph_shapes.md`), so the two are compared exactly. The draws need no change of a generator; four of them compute in double in part, as the formulas do, where a last bit shows: `ruin.cracked_floor` in all (its corners are made anew), the break of `ruin.broken_wall`, the angle of a tumbled block of `ruin.rubble`, and the angles of the drums of `ruin.broken_pillar`.
   - built: `harbour.buoy`, `cargo`, `mooring`, `pier`; `industrial.antenna`; `prop.signpost`; `light.fire`; `ruin.broken_pillar`, `broken_wall`, `rubble`, `cracked_floor`; `traversal.rope_bridge`. `lathe` has the pin `point scales` for the hoop of the pile cluster.
9. **Nature nodes**, built: `trunk`, `limb`, `foliage_clump`, `foliage_tier`, `leaf`, `leaf_shell`, `rock_piece`, `wind_branch`, `leaf_coordinate`. Each calls the block of the C++ shapes ("Trees, leaves, rocks and wind" in `doc/editor/geometry_nodes.md`). Pilots, built: `nature.rock`, `nature.tree`, `architecture.column`.
10. **23 nature shapes**, built, the largest generators (`nature.leaf_plant` reaches about 900 lines with its helpers).
   - built (10a): `nature.bush`, `boulder_cluster`, `stepping_stone`, `rock_arch`, `rock_spire`, `basalt_columns`, `cliff`, with the nodes `stone`, `rock_shaft`, `rock_face`, `grid_solid`, `loft_lengths`, `hex_lattice`, `limit_rise` and the draws of a named stream in formulas (`stream_draw`).
   - built (10b): `nature.hill`, `land_mass`, `water`, `dune`, `ground_patch`, `shore`, `shell`, `log`, `blocky_tree`, with the `cell slots`, `point places`, `ring places` and `all_rings` of `loft`, the node `loft_slope`, the `measure` of `leaf_coordinate` and the weights `ends` of `wind_branch`.
   - built (10c): `nature.grass_tuft`, `succulent`, `palm_shrub`, `leaf_plant`, `bamboo`, `palm`, `palm_clump`, with the nodes `leaf_arc`, `ribbon`, `frond`, `pointed_leaf`, `stem`, `tube`, the `floor`, image and `flutter` of `leaf_shell` and the `ring weights` of `loft`.
11. **Remove the C++ originals**, when the user says so ("Decisions"), and the final pass, which does not wait for that.

### Checks

- Per shape: the existing file comparison (mesh, texture coordinates, connectors, handles, collision), a render beside the original for you, and the graph's readability.
- Per group: drag step at most twice the C++ time and 5 ms in Debug, as now. A pilot over the limit stops its group until the node is faster.
- `ctest` and the full verify scripts run once, in unit 11.

### Harness

- Opus orchestrates. Opus codes units 0, 1, 2, 4, 6, 8, 9 and 10; Sonnet codes 3, 5, 7 and 11 from the pilots, and hands a stuck shape to Opus.
- At most two coders at once, in separate worktrees; the node factory file has one writer at a time.
- Fable reviews after units 0, 2, 5, 7, 8 and 10.

### Decisions

Ruled by the user on 2026-12-23:

- **C++ originals stay for now** ("Keep C++ originals - for now"). They remain
  the references of the comparison; unit 11 waits for the user's word.
- **Texture coordinates** may differ from the original by 1e-4 of a tile
  ("Allow slightly looser texture coordinate limit"), 0.1 mm on a 1 m tile, so
  an author entry states the formulas an author would write. Positions stay at
  1e-5 m.
- **Seeded shapes** may look different at the same seed as their C++ original
  ("Accept that seeded shapes look different at the same seed - if this is C++
  vs graph"). A C++ original keeps its look.
- **Complex nature shapes** use shared C++ nodes for their algorithms, composed
  by the graph ("yes we prefer reuse").

Made by the orchestrator, for the user's review:

- Check messages print lengths with
  3 decimals and angles with 2, and such a number may differ by one unit of its last
  digit, since formulas compute in double and C++ in float. The place where a check starts to fail is alike within 1e-5.
- The hard edge angle is 50 degrees of `ruin.broken_pillar` and `basic.cylinder` and 46 of
  `architecture.tunnel`, each 45 before, at which the sides of 8 (the tunnel's head of 4) segments meet: a last bit chose which
  edges were hard. Those are smooth now, and other looks are as before. Left as they are, since another angle changes
  ordinary looks: `architecture.pillar` (round, 8 sides) and `ruin.broken_arch` (4 or 5 segments of a true circle), both 45.

## Source facts

Read on 2026-12-22, beside F1 - F16 of the overview.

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
  and wind data per vertex; `write()` makes the `GEO::Mesh`, which is the
  mesh type `erhe::geometry::Geometry` wraps. It has no call that welds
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
  rings, collision and seam sides per values. All six list handles, and
  no shape has more than 13 parameters with `seed`, `shading` and
  `detail`.
- G9 Group definitions, files and edits (`doc/editor/geometry_nodes.md`
  "Groups", "Group files", "Undo of group edits"): a group file is
  entered and edited live in the Geometry Graph window; the other
  instances follow at the save (`save_geometry_group_file()`); each
  recorded edit is a `Group_edit_operation` holding the `Group_content`
  before and after; a reload follows pins by name and type.

## Why the geometry graph

By U7 a kit shape is a geometry graph group. It gives the author the
Geometry Graph window with previews and timings per node, group editing,
the existing MCP tools, the geometry operators, and one family of value
and math nodes for shapes, schematics and meshes. It gives up shape
evaluation as a pure function that is tested without editor sources, an
evaluator that allocates nothing per run, and a shape file format of the
kit's own.

## Design

### D1 Evaluation per set of parameter values

- A shape is a group definition (D6). `Kit_shape_instances`
  (`level/kit_shape_instances.*`) holds, per graph shape, detached
  `Group_node`s built from the definition on the main thread: one for the
  main thread and one per thumbnail worker
  (`Kit_thumbnail_builds::num_workers()`), built when the shape is
  registered or its definition changes.
- A callback of the definition takes a free instance under the pool's
  mutex, gives the parameter values to the `Group_input_node`s, runs the
  subgraph's `Geometry_graph::evaluate()` on its own thread (overview
  F15), reads the result and gives the instance back. A callback that
  finds no free instance waits for one; the pool is sized so that none
  does.
- An instance keeps its payloads between runs, so a drag of one parameter
  runs only the nodes that depend on it. The products of the value sets
  used last are kept (`c_kept_kit_shape_products_limit`, at most 45 KB each),
  and a callback asked for one of them reads it without a run. One run
  serves every callback of G1.
- The async engine is untouched: instances are no `Graph_mesh` and never
  enter its scheduler. Stored mesh bakes are not used; the kit brush
  cache holds one brush per mesh key.
- Thread safety rests on "B1 results": the table of the state reachable
  from a node's `evaluate()` that two instances share. A node type is
  allowed in a shape only when the table marks it safe in two instances
  at once; `is_kit_shape_node_type()` is that list, and a definition with
  another node type is refused when it is registered, naming the node.
  Shared state the table finds in an allowed type is removed at its
  cause, not locked around.
- A shape graph is scene free: `material`, `brush`, `scene_mesh`,
  `transform_from_node`, `lattice` and the publishing nodes are outside
  the list.

### D2 The part payload

A new pin type `part` (`Geometry_pin_key::part`) carries a shared,
immutable list of building block calls (`Kit_part_list`,
`level/kit_part_list.*`: per entry the block's class and its `Kit_frame`
and slot). Nothing touches a mesh until a sink.

- Lists concatenate in link order on a pin that takes several links
  (`Geometry_payload::operator+=`); `transform` and `repeat` rewrite the
  frames of a list.
- `run_kit_part_list(list, builder)` calls the blocks in order on one
  `Kit_mesh_builder`, so vertices, facets, texture coordinates and hard
  edges come as a C++ generator makes them, with one `write()`.
- `shape_output` runs its list when the generator asks for the mesh;
  `part_to_geometry` does the same for use with other geometry nodes, and
  `shape_output` for an instance of the shape in another graph and for its
  preview.
- A `geometry` output of any node enters a shape through `geometry_part`
  (D4), so a shape can use booleans, subdivision, Conway operators and
  instancing where the kit's checks pass.

### D3 Parameters, the sink and the other members

- Parameters are `group_input` nodes of type `float` or `int`, in their
  `order`, with added optional fields for what `Kit_parameter` has beyond
  a group pin: unit, range, default scale, derive rule, enum labels, text
  presence. Range and unit also serve the instance value rows of every
  group. `seed`, `shading` and `detail` are inputs every shape declares
  last, in that order.
- Pins: a node has at most 32 inputs (overview F2), and no shape has
  more than 13 parameters (G8). A shape with more than 32 parameters is
  refused when it is registered, with the count. `shape_output` has 9 inputs:
  `mesh` (part, several links), `collision` (int, the kind), `ceiling
  scale` (float) and six seam side bools; unlinked, each is the constant
  of the node's field. It has no output pin.
- `shape_output` holds the data members as fields, and the other nodes
  are collected from the instance after a run:

| Member | Source |
|---|---|
| `id`, `kit`, `display_name`, `description`, `tags` | fields of `shape_output` |
| `parameters` | the `group_input` nodes |
| `material_slots` | field of `shape_output`; a part node names its slot by index |
| `normal_style`, `hard_edge_angle_degrees`, `default_shading` | fields of `shape_output` |
| `triangle_budget` | computed at registration: the triangles at the default values |
| `get_ceiling_scale`, `collision` and `get_collision`, `get_seam_sides` | inputs of `shape_output` |
| `mesh_kind`, `origin_rule`, `mirror_planes`, `randomness` | fields of `shape_output`; `randomness` is `seeded` when the graph holds a `random` node or a formula with a `draw()` |
| `generator` | input `mesh` of `shape_output` |
| `get_connectors` | the `connector` nodes: name, accepted types, rail end, a place in the order; inputs `position`, `outward`, `up`, `only if` |
| `handles` | the `handle` nodes (D7), in their stated order |
| `get_light_frames` | the `light_frame` nodes |
| `check_combination`, `check_walkability` | the `check` nodes: a bool input and a message |
| `property_mappings` | field of `shape_output` |
| `get_supply` | the `supply` nodes: connector, standard property, priority, a length input or a slot name |
| `foliage_radius`, `wind` | fields of `shape_output`; wind data per vertex is "Later" |
| `detail_counts`, `detail_response` | field of `shape_output`; `finish_kit_shape_definition()`, factored out of the library's constructor (overview F12), adds `shading`, `detail` and the detail wrappers to C++ and graph shapes alike |

A shape's handles are the same list at every value, each with its condition.
Its connectors are one declared list, of which the values have those whose
`only if` is true (`doc/editor/level_kit_graph_shapes.md` "The graph of a shape").

### D4 Part nodes, texture coordinates and shared points

A part node is one building block of G4: the block's class is the node's
parameter set, its frame and its lengths are inputs, its output a `part`.
A single vertex or facet is below the node level; an assembly (a
baluster, a table leg) is a group.

- First set, as the shapes of D10 need them: `box` (`add_box(frame, lo,
  hi, map)` with the `Kit_box_map` fields), `prism` (`add_prism()`),
  `lathe` (`add_lathe()` with the `Kit_lathe` fields and a `profile`
  input), `profile` (rows of two values each, linked or typed). Frames
  are the `mat4` of the general `frame` node (overview S4).
- Texture coordinates, tangents and hard edges are the block's: a part
  node adds no mapping of its own, so a graph shape passes the checks
  K1 - K7 and the hard edge rules exactly where its blocks do, and the
  library's tests over every shape cover it. Tangents are made from
  texture coordinate 0 by the brush as for every shape.
- Shared points. The first set has no weld: every block makes its own
  vertices, as in the C++ shapes of D10. `check_kit_mesh()` gains a near
  miss check: two vertices that are not bit-equal and lie within
  `c_kit_near_miss_distance` (1e-5 of the mesh extent, the short edge
  tolerance) are refused with both indices, so parts that were meant to
  meet and differ in the last bits fail instead of passing unwelded
  (G5). It runs over the whole library; a shape of many separate leaves
  that fails it by chance is listed in `get_kit_near_miss_shapes()`, and
  may have near misses between two bodies alone.
- The `weld` node on parts serves shapes in which two blocks share a join
  (`architecture.door_wall`, `stone_lantern`): it merges the vertices its inputs add that lie
  within the near miss distance, rewrites facets and hard edge pairs and
  drops facets that collapse. Corner parameters are per facet corner
  (G3), so a texture seam at a merged vertex keeps both coordinates.
- `geometry_part` brings a `geometry` into a shape through
  `Kit_mesh_builder::add_mesh()`, which today splits quads, uses the
  current slot only and reads no hard edges or normals (overview F16).
  B13 extends it: polygons kept, a slot per facet from a facet attribute
  or the node's field, corner normals taken as given. `kit_map` gives such
  facets metric texture coordinates through `map_planar()` and
  `map_projected()`. Whether an operator's mesh is a valid kit mesh
  (closed, planar facets, no doubled position, K1 - K7, the triangle
  ceiling) is for the checks to say, shape by shape.

### D5 Repeats, random values and conditionals

The nodes are the general ones of the overview's S4, usable in every
geometry graph: `repeat` (on parts: the list once per instance under the
step applied i times), `random` (a draw from `Kit_random(seed, stream
name)` advanced to the index, so it depends on the seed, the name and the
index alone, G7, OB4),
`switch` (also on `part` and `profile`, B2 and B12), `compare`. Counts
from lengths (a ladder's rungs) are `math` nodes with `ceil` and `floor`;
the `expression` node only by U4.

### D6 Graph shapes in the library

- File form: a shape is a geometry graph group file (G9) that holds one
  `shape_output` node. The file the window saves is the file the library
  loads. A link names its pins as well as their slots, and a load follows
  the names. Enum fields are saved by name (`math.operation` by index,
  append only). A field or value a node does not read back refuses the
  file. Pins, enum values and material slots are only ever appended: a
  piece saves its materials by slot index. A `group` node of a shape names
  an embedded entry, not a file (review R4).
- Shipped shapes: `Level_kits` registers `res/editor/kit_shapes/*.json`
  at startup through `Kit_shape_library::add_graph_shape()`, which keeps
  graph shapes in storage whose definition objects never move (overview
  F12); `Kit_thumbnails` takes a shape added later as a new layer
  request.
- No fallback (GS11). While a converted shape's C++ definition still
  exists (U6), the library registers the file's definition under the id
  and keeps the C++ one out of the table, reachable only as
  `get_reference_shape(id)` for the comparison of D8. A file that does
  not read, holds a refused node (D1) or fails a registration check
  registers the id as a failed shape: it has its message, no generator
  and no thumbnail, the Level Kit window lists it in red with the message
  and does not place it, `level_get_kits` reports it, the `editor.scene`
  log has one error line, and a piece of it keeps its loaded mesh and is
  reported as G6 reports an unknown shape. The test
  `Kit_shape_files.every_file_registers` fails for a shipped file.
- Editing: the Level Kit window's Edit Shape opens the Geometry Graph
  window on a scratch graph that holds one instance of the shape's file
  and enters it. The author edits as in any entered group; the instance
  value rows are the parameter rows.
- Live registration (GS10): the record hook that turns each edit of an
  entered group into a `Group_edit_operation` (G9) also hands the shape's
  `Group_content` after the step to `Level_kits`, on execute, undo and
  redo. `Level_kits` builds the definition and the pool again, raises the
  revision in the shape's instance holder, which the definition's
  `get_mesh_revision` gives to `get_mesh_key()`, clears the record
  connector cache, and gives every piece of the shape in every open scene the
  brush of the new key through the refresh queue (`refresh_scene()`); the
  thumbnail is made again. A drag step of a node's value gives the same
  parameters to that node of each pool instance, without an undo entry
  and with preview tangents. Save writes the file; a discard registers
  the file's content again.
- A step that leaves the graph unregistrable (D1, D3) keeps the last
  registered definition; the window shows the message on the node it
  names. This is the author's graph in work, not the load of GS11.
- An edit that changes the shape's interface while pieces of it are
  placed (any difference of the declaration: parameters, fields of
  `shape_output`, handles, slots, connector names, which inputs are
  linked) is live editing: it registers a new definition object and
  carries each piece's values by name with the rules of Replace
  (`Level_kits::make_replace_values()`), in the undo entry of the graph
  edit (OB6). Definitions an edit replaced stay allocated until the
  editor closes, since values and operations of the undo history point at
  them, but keep one instance without payloads. Undo puts the former
  definition object back in the table. `Level_kits` sends one message with
  the old and the new definition; the holders of a definition pointer (the
  Level Kit window, the brush tool, inventory items, foliage strokes, the
  thumbnails) follow it. The pool alone is swapped only when the
  declarations compare equal, so the declaration part of
  `compare_kit_shapes()` moves out of the tests.
- A shape group is also an ordinary group: an instance of it in any
  geometry graph gives the mesh of `shape_output` to that graph.
- A definition object is never written after it is registered: its
  callbacks reach the pool through a holder, and an edit of the shape swaps
  the pool in it. A drag step visits every instance once all are free,
  clears their stored products and raises the mesh revision (review R0).
- The pool needs no instance per worker, since waiting in `evaluate()` is
  safe; B5 measures the time to register a shape and caps the count.

### D7 Handles

A `handle` node is a `Kit_parameter_handle` (overview F8, U5): it names a
float parameter in meters of its graph and has the entry's fields (kind,
side, span, place, start parameter, condition). The registration checks
what `add_face_handles()` and the other builders of `kit_shapes.hpp`
guarantee, and the entries become `Kit_shape_definition::handles`.
Nothing else is new: `Kit_piece_handle_tool` shows them for the selected
piece, a drag is a "Handle drags" drag, and the library tests
`faces_follow_bounds`, `grips_are_at_the_mesh` and `grips_are_apart` hold
a graph shape to its handles as they hold a C++ shape. The schematic's
handle nodes (plan A D8) are value sources of a scene's graph and are not
in a shape's node list.

### D8 What "matches" means

`compare_kit_shapes(reference, converted, values) -> std::string`
(`level/test/kit_shape_compare.*`) returns the first difference:

- the same vertices and facets in the same order (D2), positions within
  1e-5 m (OB3), the same slot, texture kind and periods per facet;
- the same texture coordinate 0 per corner (within 1e-4 of a tile) and
  the same corner normals at hard edges (within 1e-4);
- the same connectors by name, types, rail end, and frames within 1e-5;
- the same handles, collision kind, seam sides, light frames and check
  messages;
- the same parameter list, slots, property mappings and supply.

A converted shape's test runs it at the defaults, at every range corner
as the corner sweeps of the level tests visit them, at each enum value
at one interior value per ranged parameter, and at the seeds 1, 3 and 17
with the default mask.

### D9 Regeneration limit

A preview step of a graph shape (`editor.scene` trace line "preview
step") takes at most twice the step of its C++ original at the same
values in the same build, and at most 5 ms in a Debug build for a shape
within the kit triangle ceiling. The numbers are measured and written
into the current document at R5 and in the final pass; no script gates on
a time (`doc/agents/orchestration_harness.md` "Brief contents", item 6).

Estimate until then, from what the documents record: the builder work is
the generator's; the graph adds input pulls, a payload and a timer per
node that runs, about 5 to 20 us per node in a Debug build, so a shape of
30 nodes adds under 1 ms and a drag that reaches a few nodes less; a
geometry operator node adds its own `process_for_graph()`, about 0.5 to
1 ms at the stairs' size. "B1 results" has the
  measured node times.
Running independent nodes of one graph at the same time is "Later",
taken up only if a measured step exceeds the limit.

### D10 The first shapes

Ranked by what their generators and definitions use (G8). Five to start
with, each adding little to the one before:

| Order | Shape | Adds |
|---|---|---|
| 1 | `basic.block` (`kit_shapes_basic.cpp`) | parameters, `math`, `frame`, `box`, one slot, six generic connectors, face handles, `box` collision, constant seam sides, mirror planes |
| 2 | `architecture.wall` (`kit_shapes_architecture.cpp`) | typed connectors and the rail host end, property mappings and `supply` (`set_wall_run_flow()`); the mesh is a box |
| 3 | `basic.cylinder` | `prism` with an int count, a line handle, detail counts, the smooth normal style with its hard edge angle |
| 4 | `traversal.ladder` (`kit_shapes_extra_01_08.cpp`) | `repeat` on parts, leaning frames, a count from lengths, `triangle_mesh` collision |
| 5 | `architecture.pillar` | an enum parameter, `switch` on profiles and values, `profile` and `lathe`, `expression` (S5) for the ring rows, a conditional handle, collision and seam sides per values |

Next by rank, each for one feature the five lack: `basic.floor_slab` (a
`check` node of kind walkability on a box), `basic.wedge` (a part from an
outline, `add_extrusion()`), a light shape (light frames),
`traversal.trestle` and `industrial.truss` (more of `repeat`),
`prop.signpost` (`random`, after OB4). The pillar is the one shape of the
five that needs the `expression` node: its 13 or 15 ring rows are
formulas of the width and the height with limits, about four `math` nodes
per coordinate without it. B12 therefore builds S5 (U4), or R5 picks a
fifth shape that needs none. The pillar is also the test of readability:
if its graph needs more than about 40 nodes, R5 picks another fifth shape
and records why. The seeded shapes, the shapes with wind and every nature
shape wait for OB4 and for wind data.

## B1 results

Built on 2026-12-22: `editor_geometry_graph_tests`
(`src/editor/geometry_graph/test/`), with the node code's calls into the
editor behind `IGeometry_graph_services`
(`geometry_graph/geometry_graph_services.hpp`; null without an editor).

- A detached `Group_node` needs no `Graph_mesh`: `evaluate()` takes an
  empty `Geometry_graph`, then `clear_dirty()`. Instances are built on the
  main thread: a build reads the group file save serial, which a save
  writes without a lock (`geometry_group_file.cpp`).
- A run's product is the payload the instance keeps. A caller that
  processes or writes the mesh takes a copy, or the instance drops its
  reference first; otherwise it races with the next run.

| Node type | In two instances at once |
|---|---|
| value, `math`, `group_input` (float), `group_output`, `passthrough`, nested `group` | safe |
| the mesh sources, `join`, `transform`, `distribute`, `instance`, `realize` | safe |
| `subdivide`, `conway_*`, `triangulate`, `normalize`, `smooth_normals`, `reverse` | safe; chamfer waits on `geogram_lock()` |
| `bool`, `compare`, `random`, `frame`, `switch_*`, `repeat`, `box`, `transform_part`, `repeat_part`, `part_to_geometry` | safe |
| `mesh_boolean`, `repair` | serialized by `geogram_lock()`; geogram's own workers race inside, and equal inputs give the same solid in a different vertex and facet order each run |
| `sdf_*`, `group_input` of type material, scene-bound types | not traced or not safe: outside the list |

ThreadSanitizer reports nothing in erhe code; its reports are all inside
geogram's code under `mesh_boolean` and `repair`. These two stay out of
`is_kit_shape_node_type()` until B13 decides how a shape may use them (one
result kept per set of parameter values, or a repeatable order); boolean
output carries no corner texture coordinates.

Times of one evaluation after a change of one input, Debug: about 0.4 us
per value or math node, 0.1 ms per box, 5 - 6 ms per `join` of about 600
facets, 130 ms for a graph whose `join` has 20 links, because the merge is
pairwise and processes every intermediate mesh. The `part` payload (D2),
with one mesh written at the sink, is what keeps a drag step within D9.

## Units

Sizes and the unit of work: overview "Shared units"; what each unit
produces, consumes and writes, and the waves: overview "Data flow of the
units" and "Order". Tests are cases of `editor_geometry_graph_tests`
(graph shapes) and `editor_level_tests` (the pure kit code) run by
filter; editor checks are groups of `scripts/kit_shape_graph_verify.py`
(made by B7).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| B1 | Built: the test executable, the shared state table and the times ("B1 results") | M | opus | - |
| B2 | Built: the `part` pin, `Kit_part_list`, `box`, `transform_part`, `repeat_part`, `switch_part`, `part_to_geometry` (`doc/editor/level_kit_shapes.md` "Part lists"). For B10: `output` and the previews render with point normals, not the kit's corner normals | M | opus | B1, S4 |
| B3 | Built: the fields of `group_input`, `shape_output`, `Kit_shape_instances`, `make_kit_shape_definition()` | M | opus | B2 |
| B4 | Built: `connector`, `handle`, `supply`, `finish_kit_shape_definition()`, `compare_kit_shapes()`. Left out: `light_frame` and `check` nodes | M | opus | B3 |
| B5 | Built: the shape files, failed shapes, `get_reference_shape()`, the near miss check, which five C++ shapes do not pass (`get_kit_near_miss_shapes()`) | M | opus | B4 |
| B6 | Built: `basic.block`, `scripts/kit_shape_author.py`, the comparison over the directory. For B7: a save registers the shape, clears `m_record_connectors` and calls `Kit_thumbnails::on_shapes_changed()`; opening a shape keeps the author's node places. For B8: `get_static_connector_name()` keeps each text, so a rename applies at the commit | S | opus | B5 |
| B7 | Built (`doc/editor/level_kit_graph_shapes.md` "Editing a shape") | M | opus | B6, S3 |
| B8 | Built (`doc/editor/level_kit_graph_shapes.md` "Editing a shape"). For B14: `make_state()` takes any `Kit_graph_shape`; the id comes from the path in `find_shape_id()` alone | L | opus | B7 |
| B9 | Built: `architecture.wall` | M | opus | B6 |
| B10 | Built: `basic.cylinder`, `prism`, the normal style of payloads | M | opus | B6 |
| B11 | Built: `traversal.ladder` | M | opus | B10 |
| B12 | Built: `architecture.pillar`, `profile`, `lathe`, `switch_profile` | M | opus | B11 |
| B13 | Built: `geometry_part`, `kit_map`, repeatable booleans, `architecture.opening_wall` | M | opus | B5 |
| B14 | Built (`doc/editor/level_kit_graph_shapes.md` "New, copied and deleted shapes") | M | opus | B8 |
| B15 | After the shape's D9 baseline is in the current document. By U6, after R4 for the block and after R5 for the other four: the C++ generators and definitions of the converted shapes and their D8 tests are removed; the shapes' expectation rows and library tests stay | S | sonnet | the review |
| B16 | Final pass done on Linux with Vulkan and Box3D: every suite passes, and the OpenGL editor builds and starts. Open: the user's windowed test (overview "User's test") | - | the user | all |

B7 is the first usable step: a shape edited in the Geometry Graph window
changes the placed pieces at each save, and B8 at each edit. B1 - B6 come
before it because they settle the pool and the payload under tests.

## Harness

The roles, the brief rules, the build trees and the final pass are the
overview's "Harness". Coding models: the "Coder" column above. B6, B10
and B15 are `sonnet` units: a file written against an existing test
recipe, a shape whose one new part node wraps one block, and a removal.
The others decide threading, the payload, the library's storage or a
node's form.

Reviews (Fable, medium effort):

- R0 (overview) reads B1's table.
- R4 after B6: the pool against "B1 results", the part payload and its
  order, D8's comparison, the failed shape, the near miss check.
- R5 after B12: editing and live registration with its undo, the five
  conversions, D9's measurements, the pillar's readability (D10).
- R6 after B14: `geometry_part`, the home, the removals, the document.

Documents: B5 creates the current document (`Stability: experimental`)
and its index line; B1 - B4 and S3 - S5 add to
`doc/editor/geometry_nodes.md` (node types, "Groups: reference" for the
`group_input` fields, "Verification" for the test executable) and
`doc/testing.md`; each conversion moves its shape's section of
`doc/editor/level_kit_shapes.md` to "built from
`res/editor/kit_shapes/<file>`" and keeps the description; B5 and B8 add
to `doc/editor/level_tools.md` "Shapes", "Kit brushes" and "Shape
thumbnails".

## Verification

- Unit tests: the pool and the part payload in
  `editor_geometry_graph_tests` (`Kit_shape_instances*`, `Kit_part*`,
  `Kit_shape_files*`, the `Kit_shape_match` cases `<shape>_<part>` of each converted
  shape, D8), `Kit_mesh_check.near_miss*` in `editor_level_tests`. The
  library's tests over every shape (rows, collision, connectors, detail,
  the texture checks K1 - K7, the handle tests) run in
  `editor_geometry_graph_tests` too, with the graph shapes registered; a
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
- D9's numbers at R5 and B16.

## Non-goals

- Reading scenes and content made before a conversion as before (U2).
- Wind data, foliage shapes and the nature kit.
- Changing a shape's look: a conversion is exact by D8.
- A graph language for kit layouts
  (`doc/plans/kit_layout_composition.md`).
- A change of the async evaluation engine, and stored bakes of shapes.

## Open decisions

OB1, OB2 and OB7 are ruled (overview U7, U5, U6). The others are built as
recommended and wait for the user's review (U8).

- OB5 (B14) Where a user's shape lives. A shape is a group definition,
  and a definition is a file or an embedded entry of a `Graph_mesh` (G9).
  Recommended: group files in a kit shape directory (a setting, beside
  the shipped `res/editor/kit_shapes/`), registered at startup and at a
  save. The library is application wide, Save As writes such a file
  already, and a scene opened without a shape's file keeps its pieces'
  meshes (G6). Alternative: an embedded entry of a `Graph_mesh` of the
  scene, saved in the scene file; the scene is then self-contained, the
  shape exists only while that scene is open, and shape lookup takes the
  scene at each of the library's call sites.
- OB6 (B8) An interface edit carries the placed pieces' values by name
  (D6), as a group's reload carries links by pin name and type. The
  alternative leaves them on their mesh as G6 does for a record that does
  not fit. Recommended: carry.
- OB3 D8's tolerances (1e-5 m; 1e-4 tile, ruled on 2026-12-23). Graph math and C++ arithmetic
  can round differently, so bit equality is not reachable for every
  shape. Recommended as stated; with U2 the tolerance guards the
  conversion only.
- OB4 Ruled on 2026-12-23: a seeded graph shape may differ from its C++ original at
  a seed, and the original keeps its look ("Porting the remaining shapes",
  "Decisions" and unit 8).
- OB8 D9's numbers (twice the original, 5 ms Debug).
- OB9 While a graph value is dragged, every piece of the shape updates at
  each step (GS10). With many distinct parameter sets a step regenerates
  that many brushes; recommended: all of them, through the refresh queue,
  so a large scene follows a few frames behind the pointer.
- OB10 Built: the pin limit of `erhe::graph` is 32 for every graph, and a
  shape with more than 32 parameters, `shading` and `detail` included, is
  refused (D3). No shape has more than 13.

## Later

- Wind data per vertex; foliage shapes.
- Independent nodes of one graph evaluated at the same time (D9).
