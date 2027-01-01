# Level kit shapes as geometry graphs

Stability: experimental

A level kit shape can be a geometry graph group in place of C++ code. It works
in the Level Kit window, pieces, layouts, save, load and MCP as every other
shape. The units still to build are in `doc/plans/level_kit_graph_shapes.md`.

## The graph of a shape

A shape is a geometry graph group (`doc/editor/geometry_nodes.md` "Groups")
with one `shape_output` node.

- Parameters are the `group_input` nodes of type `float` and `int`, by their
  `order`. A `group_input` may state a description, unit, range, default scale,
  derive rule, value labels and text presence; a parameter needs a range or
  labels. An int input `seed` is needed when a value derives from the seed or a
  `random` node or a `draw()` is used. An input with a derive rule has a pin `seed`, which
  takes a link from the input `seed`; without it the shape is refused. `finish_kit_shape_definition()` adds `shading` and
  `detail`, for C++ shapes too, so no input has these names. A shape has at
  most 32 parameters, `shading` and `detail` included, as its schematic node has
  a pin for each.
- `shape_output` states the id, kit, texts, slots, normal style and the other
  constant fields; `require_closed` among them refuses a mesh that is not
  closed (`doc/editor/geometry_nodes.md` "Mesh report"). Its inputs are the mesh (a `part`), the collision kind, the
  ceiling scale and six seam sides; an unlinked input is the constant of its
  field. Its preview is the mesh of the shape.
- The members of a shape are nodes linked to `shape_output`, each kind to a pin
  of its own; a member without that link is not of the shape, and says so.
  `connector`, `handle` and `supply` declare what a C++ shape declares with
  `Kit_connector`, `Kit_parameter_handle` and `Kit_shape_supply`,
  `map_property` a `Kit_property_mapping`, `detail_count` a
  `Kit_detail_count`, `light_frame` a `Kit_light_frame` and `check` a message
  of `check_combination()` or `check_walkability()`. No value flows over these
  links.
- What a member refers to is a link too, never a name: a handle, a mapped
  property and a detail count take their parameter from a `group_input` itself
  (another node is refused, since a drag writes the parameter), a supply takes
  its connector. So a renamed input or connector needs no other edit. The
  `order` field alone gives the place of a connector or handle in its list, and
  equal orders are refused. Records name connectors, so their names are part of
  the shape's interface.
- A `check` fails when its value `a` is `less`, or `greater`, than `b`, and
  only if its input `only if` is true or unlinked. Its message shows the values
  where it has `{a}` to `{d}`, with 3 decimals for metres, or as many as stated:
  `{a:2}` for degrees, `{a:0}` for a count; other braces are refused. The condition is
  that of the values themselves. Where `a` and `b` print alike, `a` shows one unit of the
  last digit beyond `b`, so a message reads "0.799 m is narrower than 0.800 m", never as
  if the check held. The C++ shapes print by the same functions
  (`level/kit_check_text.hpp`). The first check by
  `order` that fails gives the message, those of the kind `combination` before
  the error an evaluation gives at the same values. Several conditions at once
  are a bool row of `formulas` linked to `only if`.
- A `light_frame` is the light at its position and direction, there only if its
  input `only if` is true or unlinked: several with one name and the opposite
  conditions are one light that changes its kind. Two of one name at the same
  values are an error at those values; at the defaults the shape is refused.
- A `connector` is there only if its input `only if` is true or unlinked. Where
  it is not, `get_connectors` leaves it out, its frame is not looked at and a
  supply over it gives nothing; the others keep their order. A name is one
  connector: two of one name are refused, whatever their conditions, and one
  whose place follows the values takes it from `select`.
  - The shape declares all its connectors
    (`Kit_shape_definition::connector_declarations`: name and types), so a new
    name or type of one that the defaults have not is a changed declaration, and a
    new condition is not.
  - A piece whose values have not a connector keeps the records that name it, as
    for a C++ shape: a connection waits (`dormant`) and the switch stays listed, and
    both work again with the connector. An edit of the shape drops them only when
    no connector of the name is declared.
- `agent` gives the values of the `Kit_agent` a walkability check is asked for,
  with the clear width and height it needs. Only a check of the kind
  `walkability` may depend on it, since the mesh is of the parameters alone.
- `detail` gives a count scaled by the detail of the piece
  (`kit_detail_count()`), and the factor. It is for a count that is no
  parameter; `detail_count` is for one that is. Its use makes the shape's
  detail response `scaled`. `agent` and `detail` belong in the graph of the
  shape itself, not in a nested group.
- The definition and its instances take the members from one function,
  `find_shape_members()`. A supply names a connector of the shape: one that is
  linked to the supply alone is refused.
- The order of the links to `shape_output` says nothing: property mappings are
  listed by property, detail counts by parameter and supplies by connector and
  property. Two detail counts on one input and two equal mappings are refused.
- `box`, `prism`, `lathe`, `extrusion`, `loft`, `sweep`, `bored_plate`, `ring_wall`, `faces`, `weld`,
  `transform_part`, `repeat_part` and `switch_part` make the mesh
  (`doc/editor/level_kit_shapes.md` "Part lists"), and so do the nodes of trees, leaves, rocks and wind
  (`doc/editor/geometry_nodes.md` "Trees, leaves, rocks and wind", "Rock faces, ground and lattices").
- `shape_output` states the wind: the foliage radius, and in `wind` the flexibility and the taper of the
  piece and of its branches, the leaf flutter and the data (`level0_only` or `branches`). A part on a wind branch
  in a shape without the data `branches` is refused.
- `extrusion` takes a concave outline with its convex `pieces`, each a list of
  points counted from 0. A point may be a formula without spaces over `n`, the
  points of the outline, and `i`, from 0 to the `piece count`, for which the pieces
  repeat: `i i+1 n-2-i n-1-i` are the quads of a band whose outline runs along
  one side and back along the other, and `0 i+1 i+2` a fan.
- The region nodes but `region_from_curve` may be used (`doc/editor/geometry_nodes.md` "Regions"), and make parts by `extrude_region` and the
  `region` pins of `extrusion`, `lathe` and `sweep` ("Solids from regions" there): an outline with holes that needs no pieces. Their
  chord errors decide the triangle count, as a smaller one gives more points.
  - Collision is of the whole mesh, as for every part. A plate with a hole collides as its hull with `convex_hull`, which fills the hole, and as its
    bounds with `box`; `triangle_mesh` keeps the hole open.
  - A `lathe` of a region with a hole off the axis has a closed hollow, which the checks refuse too: it is for geometry, not for a shape.
  - A region whose loops touch in a point makes a closed mesh with two vertices at one place, which the checks of a kit mesh refuse: a shape keeps
    such loops apart.
- `tag_faces`, `bevel_edges`, `inset_faces`, `delete_faces`, `extrude_faces`, `set_material`, `set_crease`, `shell`, `mirror`, `bend`, `twist`, `taper` and the selection nodes may be used
  (`doc/editor/geometry_nodes.md` "Selections"). `set_material` gives faces a slot, which `geometry_part` takes with `slots` `of_facets`.
  - They work on a mesh: `part_to_geometry` before them, `kit_map` and `geometry_part` after them.
  - An end of a region solid is made of convex faces. A bevel of its rims moves their corners, which can leave a corner straight
    or turned inward. `geometry_part` divides such a face, so the bevel goes to `kit_map` and `geometry_part` as it is
    (`prop.cog_wheel`).
  - `kit_map` maps each face in its own plane, which is continuous across a flat edge alone. A part with round faces therefore has
    `edges` `hard`, as the texture checks ask for continuous coordinates across every smooth edge.
  - `shell` keeps the texture coordinates of its source on both surfaces, so the inner one is mirrored, which the texture checks
    refuse: a `kit_map` goes after a shell (`architecture.gutter`, `prop.crate_open`).
  - Parts that stand in one another, such as a post in a box, have no face in the plane of a face of the other: a post ends over
    the rim and under the floor, and a strap begins inside the sheet it holds.
- `formula_points` makes the points of a `loft` or a `sweep` by formulas
  (`doc/editor/geometry_nodes.md` "Formula points"). A value that goes on from one
  index to the next, such as a length summed over stations, is a named row there or
  in `formula_profile`; the runs of a for-each group share none. `point_at` gives its
  last value as a number, for a length or a count of another node.
- `faces` makes facets over the points of one `formula_points`, and `weld` joins
  parts to one skin (`doc/editor/geometry_nodes.md` "Faces"). Without a weld parts
  that meet keep points of their own, which the checks accept at different places
  alone: two parts of one shape need the weld where they share a point.
- `geometry_part` takes the mesh of ordinary geometry nodes as a part, once it
  passes the checks of a kit mesh; what it fails is told on the node. The part
  holds a copy no later run writes. Its edges are hard by angle, all hard, or as
  the mesh's normals say.
  - A flat face with a corner that is straight or points inward is no face of a kit mesh. The node puts convex faces in
    its place, over the same points and with its slot, tags and texture coordinates (`divide_concave_facets()`,
    `doc/erhe/geometry.md` "Dividing concave facets"), and checks the result. A mesh without such a face is taken as it
    is. A face that cannot be divided (not flat, an outline that crosses itself) is refused as before.
- `kit_map` gives a mesh metric texture coordinates: `planar`, each flat face in
  its own plane, or `projected` from six sides, which has seams on a round form.
- `mesh_boolean` may be used: in a graph with a `shape_output` it runs repeatably
  (`doc/erhe/geogram.md`). Its result has no slots and no texture coordinates.
  `repair` may not, as its order changes each run.
- A shape with more triangles at its defaults than the kit's ceiling is refused.
- `is_kit_shape_node_type()` lists the node types a shape may hold: those that
  give the same result in two instances at once. None of them calls a callback
  of a shape. A nested group is an embedded one, not a file named by path, and
  may run for each index (`doc/editor/geometry_nodes.md` "For each index"): the
  teeth of a gear are one. `for_each_index` is allowed in such a group alone.

### The mesh of a shape in other graphs

A shape is an ordinary group in any other geometry graph. An instance has an
output `mesh`: the parts linked to the pin `mesh` of `shape_output`, as one mesh
with the hard edges and the corner normals of the shape's smooth shading. It is
also the preview of the instance. A shape needs no `part_to_geometry` and no
`group_output` for it.

- `read_geometry_group_interface()` adds the output, after those of the
  `group_output` nodes. A shape may have `group_output` nodes for other values.
- A `group_output` of the type `geometry` or `part`, or with the name `mesh`,
  takes the place of the output: the instance has the outputs of the
  `group_output` nodes alone. So a shape file that gives its mesh by
  `part_to_geometry` and `group_output` has the outputs it always had. The kit
  reads `shape_output` in any case.
- Take both nodes out of such a file to have the output of `shape_output`.
  Links on an instance follow the name and the type of the output, so those of
  a `group_output` named `mesh` stay.
- `Group_node::evaluate()` asks for the mesh (`Shape_output_node::get_mesh_output()`),
  which is kept until the parts or the hard edge angle change. The kit runs the
  nodes of its instances without the group node, so it never makes this mesh.
- Ungroup of an instance puts a `part_to_geometry` where the output was linked.

### Refusals and errors

`make_kit_shape_definition()` turns the group into a `Kit_shape_definition` or
says why not. An evaluation that fails at some values gives the message in
`check_combination()`, and the generator logs an error and leaves the mesh
empty, which `check_kit_mesh()` reports.

## Evaluation

The callbacks of the definition run detached instances of the group
(`Kit_shape_instances`, at most `c_kit_shape_instance_limit` per shape).
`evaluate()` works on any thread: it gives the products of inputs that ran before
without a run, else the free instance with the most equal inputs runs, and with
none free the caller waits. The products of the `c_kept_kit_shape_products_limit`
value sets used last are kept: a drag step asks for its values, for those of the
start and for its own again, and a placement checks all its pieces twice before it
makes the first. The detail and the agent are
inputs of a run too, of a shape that reads them. A run calls no shape
callback, so the wait ends. Products are immutable and shared; the generator
runs their part list on a builder of its own. Each instance has the nested
groups of its own too, built with it on the main thread, so runs on several
threads share no node.

The callbacks reach the instances through `Kit_shape_instances_holder`.
`swap()` puts other instances in place while calls finish on the old ones.
`Kit_shape_instances::apply()` changes a node of every instance once the runs
of the moment have ended, and forgets the kept products but not the inputs, so the next run evaluates
what depends on the change.

## Shape files

`Level_kits::load_shape_files()` reads the shape files at startup, sorted by
name: the shipped ones of `res/editor/kit_shapes/`, then the user's of the
setting `level_kit.user_shape_directory` (default `config/editor/kit_shapes`,
not in git; made with the first shape). A file is a geometry graph group file as Save As
writes it, with its nested groups embedded, and its name is the shape's id.

- A field no node reads, or that a node reads as another value, refuses the
  file, naming the node and the field. Pins, enum values and material slots are
  only ever appended; `math.operation` is saved by index.
- A file takes the table place of the C++ shape with its id.
  `Kit_shape_library::get_reference_shape()` still gives the C++ one, for the
  comparison.
- The id of a user's shape is `user.<name>`, in any kit, and no shipped shape
  has that prefix. A file whose id is not of its directory changes nothing and
  is listed with the holder of the id (`refused_files`).
- A kit exists as long as a shape names it.
- A file that gives no shape makes a failed shape: one error line in the
  `editor.scene` log, a line in the Level Kit window under Failed Shapes and in
  `failed_shapes` of `level_get_kits`. No C++ shape stands in for it. Pieces of
  it keep their record and mesh, save unchanged and work again once the file is
  fixed.
- The library keeps each definition at its address until it ends, also one that
  another has replaced, since values, brushes and undo entries point at it.

## Editing a shape

Edit Shape in the Level Kit window, or the MCP tool `level_edit_kit_shape`,
opens a file's group in the Geometry Graph window; it is disabled with the
reason for a C++ shape. `Kit_shape_edits` owns the graph, which is in no scene.

The previews in the graph are of the defaults a new piece gets: in the default
scale of a parameter, at the module and wall height of the scene the Level Kit
window shows, and from the seed where that is the default. They follow a change of
these lengths and of that scene. An instance of the shape in another graph takes
the number of an input as it is stated.

Every edit is live; Save writes the file alone. `Kit_shape_edits` follows the
graph edits:

- A recorded edit builds the shape from the open group in the follow-up of its
  undo entry (`doc/editor/operations.md` "Follow-up of an entry") and adds a
  `Kit_shape_change_operation` to that entry. With equal declarations
  (`is_same_kit_shape_declaration()`) the instances are swapped in the holder,
  else a new definition goes into the table. Undo puts the former definition
  object back.
- `Level_kits::on_shape_changed()` sends `Kit_shape_changed_message` to the
  holders of definitions and queues the placed pieces and the thumbnail; at
  most one brush is made per frame. The mesh revision is part of the mesh key
  and in no file. Pieces joined to or resting on a changed piece follow in the
  same entry.
- A changed declaration carries the placed pieces by name, as Replace does.
  Values the new shape refuses take its defaults, with a warning in the log. A
  parameter or connector is renamed when the same node states another name;
  values, connector switches, connection records, layout items and schematic
  links go with it. A slot is renamed when it is the one difference between
  lists of equal length; a renamed enum label takes the default.
- A drag of a value (`Kit_shape_drag`, the `IParameter_preview` of the graph)
  shows at every step on the pieces, the thumbnail, connectors, handles and
  joined pieces. Selected pieces change first, then those in view, then the
  rest, 3 ms per frame. Collision bodies, and what changes the declaration
  (names, input defaults, most `shape_output` fields), wait for the release.
- A graph that gives no shape leaves the last good one in use, with the message
  on the node it names, in the graph window and in the Level Kit window. Save
  writes it all the same. At the next start such a file is a failed shape,
  which Edit Shape opens; Read File Again registers a file changed outside.
- Pieces that rest on another or carry one show first in their rank, and the
  followers are placed again when the last of them came late.
- Nothing registers while a scene plays or a save runs. Exit writes unsaved
  edits.
- A scene save or export first writes the graphs of the shapes its pieces and
  layouts name whose version in use is not the file's. One that cannot be
  written, or gives no shape, is named by a warning in the log, the status line
  and `get_save_status`; the scene is saved all the same.
- Layout spacing does not follow a changed extent, and a group file nested in a
  shape reaches it at its next edit.
- Prepared scenes key kit meshes by their triangles, so an edited shape reads
  as "does not match" there until the next export.

A drag step with blocks (Debug, median): 0.9 ms with one piece, 4.5 ms with 500
of one size and 4.4 ms with 500 sizes; after the release all are final in
0.08 s and 1.9 s.

`scripts/kit_shape_graph_verify.py` checks this in the headless editor. Its
groups `geometry`, `region`, `selection` and `modifier` are of the shapes
without a C++ original: one made by geometry nodes, one by region nodes, two
whose edges a selection takes for a bevel, and two made with `shell` and
`mirror`.

## New, copied and deleted shapes

New Shape in the Level Kit window (`level_edit_kit_shape` action `new`) writes a
file for a name, a start (a box, or the saved file of a graph shape) and a kit,
and opens its graph. This is no undo entry, so no placed piece lacks its file.
New and Save As refuse an id that is taken and name a free one.

- A shipped shape is edited in place, and the windows say so; where its files
  cannot be written the button makes a copy.
- Delete Shape asks first. It moves the file into the directory `deleted` of the
  user shapes, under a number when the name is taken there; undo moves it back,
  until a scene closes or the editor ends. It is refused for a shipped shape,
  while an open scene has pieces of the shape, and while its graph is open. The name is a field of the graph; the id never changes.
- Pieces of a shape without a file keep mesh and record. The Level Kit window
  lists such shapes with the piece count and the expected file, and Read File
  takes the file once it is there.
- On Android the shipped files are read from the APK and only copies can be
  edited (by reading; not run).

## Converting a C++ shape

`scripts/kit_shape_author.py <id>` makes the shipped files (on any failure it
exits non-zero and says the file was not written) with the editor's
MCP tools (the entries are in `scripts/kit_shape_authors/`, one module per kit):
it builds the graph, places the nodes and saves; `--image` writes
images of the graph and of each group in it. The methods of its `Shape_author`
make what shapes have in common: inputs by kind, `formulas()`, `for_each()`,
parts with their links, connectors, handles and supplies. The test
`Kit_shape_match` has the cases `<shape>_<part>` for each file with a C++ shape of its id
(`--gtest_filter=*Kit_shape_match*basic_block*`), one for each part of the sweep
(`get_kit_sweep_parts()`: the defaults, each other label, the pairs of labels, the seeds), and compares the two through
`compare_kit_shapes_over_sweep_part()`: mesh with its wind attributes, declarations, connectors, handles,
collision, supply and the messages of both kinds of checks. The sweep runs the
defaults and each other enum label, one parameter at a time, through the range
corners, a value inside each range, multiples of each default, lengths at and one
bit beside a multiple of another length, and sets of values spread over the
ranges; those sets for several seeds too, and the insides and the sets for each pair
of other labels of two enums. Beside each set of the defaults and of a label it looks for two
kinds of places, by halving an interval of one parameter at a time:

- where the C++ shape steps, so a count changes or a point jumps by a millimetre or more. Both
  shapes are compared at the two neighbouring floats on the sides of it, whatever formula the count or the
  place comes from: the file rounds as the C++ does or fails there.
- where a check starts to fail, by a parameter or by a field of the agent. The file's check
  passes and fails 1e-5 (of the unit) before and after it too, so a limit that is off by a
  millimetre is found though both messages print alike.

The number of tiles around a round form is a rounded length as well, which the sweep does not look for: at
half a tile a last bit may give the file one tile more or less than the C++ shape.

Walkability is asked for the default
agent and for four that are stricter in one field each. Two check messages are
equal when their texts and numbers are; numbers that both print two or more
decimals, as many as the other, may differ by one unit of the last digit, since
formulas compute in double and the C++ in float (`is_same_check_message()`). So no
formula needs `single()` for a number that a message prints.
`editor_level_tests` loads the shipped files too, so its cases check the file's
shape. Mesh keys are the id and the parameter text, so a conversion with equal
meshes leaves prepared scenes valid. `scripts/kit_shape_files_verify.py` checks
loading, failure and the switch from C++ to a file in the headless editor;
`--shapes <id>` compares the named shapes alone, and `--measure` prints the
drag step and placing times. A shape marked `near` there is compared
within 1e-5 m for positions and 1e-4 for texture coordinates and normals, with equal
facets, and prepared anew; its tangents and `texcoord_1` are compared within 1e-3 (they come from the edges
of a facet, so a small facet far from the origin rounds more; a corner group of a smooth vertex has equal normal
bits in both, so both have the same tangent seams), but not its bitangents, nor the tangents of the pipe and the
tower: MikkTSpace splits a quad along its shorter diagonal, and where the two are equal a last bit chooses, which turns
them without a seam (shaders make the bitangent from the normal and the tangent). Every other one has the bytes of its C++
shape, and an export finds all its meshes prepared. The hull of a body is compared
by its reach along 26 directions and its point count (`hull_reach` and `hull_points`
of `level_get_pieces`), not by the count of points it was made of, which depends on
the last bit of points that nearly coincide.

The wind attributes are compared at each vertex: the root and the tip of the branch within 1e-5 m, the
weight and the leaf coordinate within 1e-4, the phase and the flexibility to the bit.

A seeded shape is compared as every other one, its mesh at each seed too. A generator draws
from one stream in order, and draw n of a stream is what a `random` node gives at the index n, so its
graph takes the same draws by `draw(seed, n)` in a
formula (`drawn()` in `scripts/kit_shape_authors/common.py`) or by a `random` node without a stream name: in a loop of k draws the
index is `first + k * i + j`. What a generator carries over its drawn indices, or the highest of them, is a row of a
list ("Formula profile" in `doc/editor/geometry_nodes.md`), as in `ruin.broken_wall`, `ruin.rubble` and
`traversal.rope_bridge`. A piece keeps its look at its seed when its shape becomes a file. Where a last bit shows,
the generator computes in double and rounds where the rows of the formulas do: `ruin.cracked_floor` in all, the
break of `ruin.broken_wall` (steep in a high wall), the angle of a tumbled block of `ruin.rubble` (up to 19 turns), the angles of the
drums of `ruin.broken_pillar` (metres from the origin), the sine and cosine of the columns of `nature.hill` and `nature.land_mass` and of the capital leaves of `architecture.column` (small facets
high up; `get_rounded_around_y()`: Apple's float sine is not always the rounded double one), and the plan angle of a point of `architecture.tower`.
Elsewhere a formula that decides a count, a comparison or a rounded place has the roundings of the C++ by `single()`, of
each constant that is no float too: `single(single(0.2) + gap)`. A hard edge angle is one that no count of equal sides
meets at, such as 50 degrees, else a last bit chooses which edges are hard. This holds while the number of a draw is a formula of the parameters. A shape for which it is not may
draw otherwise than its C++ shape.
A node that draws a run inside takes the number of its first draw and gives the next one; the author entry
states the count as a formula ("Trees, leaves, rocks and wind" in `doc/editor/geometry_nodes.md`). A named stream, such as the `wind` of `nature.tree`,
comes from a `random` node with that stream and index, from the `stream` of such a node, or in a formula from
`stream_draw('wind', seed, n)` (`Stream` in `common.py`). A generator that draws a number only where an earlier draw lets it,
such as the cracks of `nature.cliff`, is a carried row that counts the draws taken; `point_at` gives the count to what draws after it.
A drag of a proportional handle writes the bits of the shape's bounds into the parameter, so the points that bound such a shape
need the roundings of the C++: `mul()`, `add()`, `sine()`, `cosine()`, `constant()` and `float_drawn()` in
`scripts/kit_shape_authors/common.py` write them, and `rounded()` and `rounded_rows()` round every operation of a formula written plainly. So
do the forms whose facets are slivers at a corner of the ranges, since their normals show the last bit of a point: a shore, a dune 5 cm high, a land
mass 128 m wide and 5 cm high, a log 8 m long and 0.1 m thick.
`float_rows()` does so too and takes the sines of a float (`single_sin()`): a palm and a bamboo stand far enough from the origin
of their leaves that a last bit of an angle shows in a normal.
So does the rolled leaf of the plants: MikkTSpace joins the two triangles of a flat cell where their normals have the same bits.
`Kit_shape_seeds.every_seed_gives_a_shape_of_its_own`
checks each seeded file at 100 seeds, with every derivable value from the seed: another seed gives
another mesh, the mesh passes `check_kit_shape()` within the triangle ceiling, and all
equals the C++ shape. The bodies are made in the editor alone, so the switch check covers them at its few seeds.

`architecture.arch`, `architecture.battlement`, `architecture.bridge_deck`, `architecture.buttress`, `architecture.column`, `architecture.door_wall`,
`architecture.entablature`, `architecture.pediment`, `architecture.pillar`, `architecture.railing`,
`architecture.roof`, `architecture.spiral_stairs`, `architecture.stairs`, `architecture.stepped_platform`, `architecture.stone_lantern`, `architecture.timber_bay`, `architecture.torii`, `architecture.tower`, `architecture.tunnel`,
`architecture.wall`, `architecture.window_wall`, `basic.block`, `basic.cylinder`, `basic.floor_slab`, `basic.stairs`, `basic.wedge`, `harbour.boat`, `harbour.buoy`, `harbour.cargo`, `harbour.crane`,
`harbour.lighthouse`, `harbour.mooring`, `harbour.pier`, `harbour.quay_wall`, `industrial.antenna`, `industrial.container`, `industrial.pipe`,
`industrial.tank`, `industrial.truss`, `industrial.vent`, `light.fire`, `light.garland`, `light.lamp_post`, `light.lantern`,
`machine.bearing`, `machine.bevel_gear`, `machine.bolt`, `machine.cam`, `machine.camshaft`,
`machine.connecting_rod`, `machine.crankshaft`, `machine.cylinder`, `machine.follower`,
`machine.gear`, `machine.nut`, `machine.pillow_block`, `machine.piston`, `machine.pulley`,
`machine.rack`, `machine.spring`, `machine.washer`, `machine.worm`, `nature.bamboo`, `nature.basalt_columns`, `nature.blocky_tree`, `nature.boulder_cluster`, `nature.bush`,
`nature.cliff`, `nature.dune`, `nature.grass_tuft`, `nature.ground_patch`, `nature.hill`, `nature.land_mass`, `nature.leaf_plant`, `nature.log`, `nature.palm`, `nature.palm_clump`, `nature.palm_shrub`,
`nature.rock`, `nature.rock_arch`, `nature.rock_spire`, `nature.shell`, `nature.shore`, `nature.stepping_stone`, `nature.succulent`, `nature.tree`, `nature.water`, `prop.barrel`, `prop.cart`,
`prop.crate`, `prop.market_stall`, `prop.pot`, `prop.signpost`, `prop.table`, `prop.well`, `ruin.broken_arch`,
`ruin.broken_pillar`, `ruin.broken_wall`, `ruin.cracked_floor`, `ruin.rubble`, `traversal.ladder`, `traversal.rope_bridge`,
`traversal.scaffold` and `traversal.trestle`
are the files with a C++ shape; `architecture.gutter`, `architecture.opening_wall`, `architecture.window_row`, `prop.bracket`, `prop.cog_wheel` and `prop.crate_open` are files without one. Block, floor slab, wall, wedge and
`basic.cylinder` equal their C++ shape to the bit; the others within 1e-5 m and 1e-4 of
a tile, so prepared scenes make their meshes anew. A handle drag step in ms (Debug, one run of two alike).
The file runs its graph once at a step. The stone lantern, the arch and the tower are measured so; the other rows are of
three runs at a step, so the file takes less than they say:

| Shape | C++ | File |
|---|---|---|
| block | 1.64 | 1.69 |
| floor slab | 1.72 | 1.71 |
| quay wall | 2.82 | 2.80 |
| wall | 3.77 | 3.94 |
| cylinder | 2.76 | 2.78 |
| ladder | 4.43 | 4.59 |
| pillar | 5.61 | 5.74 |
| lighthouse | 17.8 | 18.2 |
| gear | 20.1 | 20.6 |

The props and the timber bay, measured in a run of their own, each at the values
its edit in `scripts/kit_shape_files_verify.py` gives it:

| Shape | C++ | File |
|---|---|---|
| table (stool) | 2.41 | 3.79 |
| pot | 4.52 | 4.70 |
| timber bay | 5.23 | 5.69 |
| crate | 5.49 | 5.95 |
| market stall | 5.55 | 5.89 |
| well | 14.2 | 14.3 |
| cart | 17.5 | 18.2 |

The industrial shapes and the machine elements after the gear, measured the
same way:

| Shape | C++ | File |
|---|---|---|
| gear rack | 4.83 | 5.44 |
| follower | 5.46 | 5.72 |
| connecting rod | 10.3 | 11.1 |
| pulley | 10.5 | 11.4 |
| tank | 12.1 | 12.6 |
| piston | 14.5 | 15.3 |
| machine cylinder | 25.3 | 25.6 |

The container has no handle.

The light, traversal and machine bearing shapes and the truss and vent,
measured the same way:

| Shape | C++ | File |
|---|---|---|
| trestle | 2.71 | 2.77 |
| vent | 3.08 | 4.08 |
| lantern | 8.27 | 8.61 |
| truss | 9.59 | 10.7 |
| pillow block | 10.2 | 10.4 |
| lamp post | 11.2 | 11.4 |
| scaffold | 14.2 | 14.7 |
| bearing | 16.5 | 16.6 |

The buttress and the crane, measured the same way:

| Shape | C++ | File |
|---|---|---|
| buttress | 4.19 | 4.36 |
| crane | 17.1 | 17.8 |

The crankshaft has no handle.

The washer, nut, cam, camshaft, spring and barrel, measured the same way (the
bevel gear and the worm have no handle):

| Shape | C++ | File |
|---|---|---|
| nut | 4.76 | 4.47 |
| washer | 5.11 | 6.05 |
| spring | 9.47 | 10.8 |
| cam | 11.5 | 10.8 |
| barrel | 15.2 | 15.6 |
| camshaft | 30.0 | 22.5 |

The stepped platform, torii, railing, bridge deck and broken arch, measured the
same way:

| Shape | C++ | File |
|---|---|---|
| broken arch | 3.23 | 4.09 |
| stepped platform | 5.51 | 5.85 |
| torii | 7.11 | 7.47 |
| railing | 9.30 | 10.4 |
| bridge deck | 35.2 | 37.5 |

The door wall and the stone lantern, measured the same way:

| Shape | C++ | File |
|---|---|---|
| door wall | 18.3 | 21.7 |
| stone lantern | 42.6 | 42.9 |

Without the preview (`Kit_shape_timing.DISABLED_drag_step`) the door wall takes
1.8 ms in C++ and 3.2 ms from its file, the stone lantern 4.4 ms and 6.8 ms.

The stairs, the battlement, the pediment and the entablature, measured the same way:

| Shape | C++ | File |
|---|---|---|
| basic stairs | 3.05 | 3.12 |
| stairs with side walls | 14.8 | 17.0 |
| battlement | 10.1 | 11.2 |
| pediment | 13.4 | 14.4 |
| entablature | 33.3 | 34.7 |

The wedge and the bolt (a round head on a helical thread), measured the same way:

| Shape | C++ | File |
|---|---|---|
| wedge | 1.22 | 1.30 |
| bolt | 13.4 | 16.8 |

The arch and the spiral stairs, the mean of two runs:

| Shape | C++ | File |
|---|---|---|
| spiral stairs | 10.3 | 11.6 |
| arch | 19.2 | 17.6 |

The window wall (a round head), the garland (paper lanterns) and the roof (a hip
roof), the mean of two runs or more:

| Shape | C++ | File |
|---|---|---|
| window wall | 16.7 | 18.2 |
| garland | 21.8 | 23.2 |
| roof | 21.2 | 25.4 |

The boat (a skiff), the tower (a square one) and the tunnel (a round head), the mean of two runs:

| Shape | C++ | File |
|---|---|---|
| boat | 18.0 | 23.2 |
| tower | 40.8 | 38.1 |
| tunnel | 3.6 | 3.7 |

The first seeded shapes (a cone buoy, a pile cluster with a rope, a mixed cargo of three layers, an antenna of
four dishes and a signpost of four boards), the mean of two runs:

| Shape | C++ | File |
|---|---|---|
| signpost | 2.37 | 2.56 |
| pier | 7.80 | 7.98 |
| antenna | 8.10 | 8.37 |
| buoy | 8.75 | 8.65 |
| mooring | 12.5 | 12.4 |
| cargo | 17.0 | 16.9 |

The fire, the broken pillar, the broken wall, the rubble, the rope bridge and the cracked floor, the mean of two
runs:

| Shape | C++ | File |
|---|---|---|
| cracked floor | 3.66 | 3.69 |
| broken pillar | 3.74 | 3.76 |
| broken wall | 4.45 | 5.05 |
| rubble | 5.93 | 5.92 |
| fire | 7.42 | 7.40 |
| rope bridge | 39.8 | 39.8 |

The rock, the tree and the column, the mean of two runs:

| Shape | C++ | File |
|---|---|---|
| rock | 5.33 | 5.39 |
| tree | 23.2 | 23.6 |
| column | 24.0 | 23.9 |

The bush, the rocks and the cliff, one run (the basalt columns and the cliff in a run of their own):

| Shape | C++ | File |
|---|---|---|
| stepping stone | 2.63 | 2.54 |
| rock arch | 7.49 | 7.21 |
| basalt columns | 11.2 | 12.3 |
| cliff | 13.7 | 14.1 |
| rock spire | 14.0 | 12.7 |
| boulder cluster | 16.7 | 16.9 |
| bush | 18.6 | 19.0 |

Terrain, water, log, shell and blocky tree, one run (the blocky tree in a run of its own):

| Shape | C++ | File |
|---|---|---|
| water | 1.31 | 1.32 |
| ground patch | 3.08 | 3.13 |
| dune | 5.66 | 5.62 |
| blocky tree | 5.84 | 6.34 |
| log | 8.35 | 8.32 |
| land mass | 9.75 | 9.77 |
| shell | 9.95 | 10.1 |
| hill | 10.4 | 10.4 |
| shore | 11.9 | 8.77 |

The grass, the succulent and the plants with an arc, two runs:

| Shape | C++ | File |
|---|---|---|
| leaf plant | 15.7 | 15.1 |
| succulent | 23.7 | 23.7 |
| grass tuft | 24.3 | 24.3 |
| palm shrub | 44.5 | 42.8 |

The bamboo and the palms, one run:

| Shape | C++ | File |
|---|---|---|
| palm | 37.8 | 33.2 |
| palm clump | 39.1 | 39.3 |
| bamboo | 50.9 | 58.5 |

The graph of the bamboo with its mesh takes 6.8 ms, and its C++ generator 3.7 ms.

The pipe, a tee, takes 6.26 ms in C++ and 6.64 ms from its file, the mean of two
runs.

Gear and lighthouse differ from the others in their meshes, not in their graphs:
the run of the gear's graph takes 0.35 ms and that of the lighthouse 0.21 ms,
making the mesh 2.1 ms and 1.2 ms (`Kit_shape_timing.DISABLED_drag_step`), and
the rest is the preview of a mesh of that size, the same for the C++ shape.

`architecture.opening_wall`, a wall with an opening at any place, has no C++
original. Its step takes 5.6 ms with one piece and 10.8 ms with 500 sizes, most
of it in its two booleans.

`architecture.window_row`, a wall with a row of windows, has no C++ original
either (`doc/editor/level_kit_shapes.md` "Window row"). It is made of region
nodes and asks for a closed mesh. A file without a C++ shape has its values in
`GRAPH_SHAPES` of `scripts/kit_shape_files_verify.py`, for `--compare-editor`,
and its rows in `src/editor/level/test/kit_shape_rows_graph.cpp`.

`prop.cog_wheel` and `prop.bracket` have no C++ original either
(`doc/editor/level_kit_shapes.md` "Cog wheel", "Angle bracket"). Both are
solids of regions that become meshes, since a selection takes edges of them
for `bevel_edges`; the holes of the bracket are cut by `mesh_boolean` with
cutters made of regions. Both ask for a closed mesh.

`architecture.gutter` and `prop.crate_open` have none either
(`doc/editor/level_kit_shapes.md` "Gutter", "Open crate"). Their meshes are
made by the modifiers: a swept region and a box with its top deleted, each
shelled; the sides of the crate inset by selection, its posts mirrored, and
the brackets of the gutter instances on a list of points. Both ask for a
closed mesh.
