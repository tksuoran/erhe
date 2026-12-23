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
  `random` node is used. `finish_kit_shape_definition()` adds `shading` and
  `detail`, for C++ shapes too, so no input has these names. A shape has at
  most 16 inputs.
- `shape_output` states the id, kit, texts, slots, normal style and the other
  constant fields. Its inputs are the mesh (a `part`), the collision kind, the
  ceiling scale and six seam sides; an unlinked input is the constant of its
  field.
- `connector`, `handle` and `supply` nodes declare what a C++ shape declares
  with `Kit_connector`, `Kit_parameter_handle` and `Kit_shape_supply`. The
  `order` field alone gives the place of a connector or handle in its list, and
  equal orders are refused. Records name connectors, so their names are part of
  the shape's interface.
- `box`, `prism`, `lathe`, `transform_part`, `repeat_part` and `switch_part` make the mesh
  (`doc/editor/level_kit_shapes.md` "Part lists").
- `is_kit_shape_node_type()` lists the node types a shape may hold: those that
  give the same result in two instances at once. None of them calls a callback
  of a shape. A nested group is an embedded one, not a file named by path.

`make_kit_shape_definition()` turns the group into a `Kit_shape_definition` or
says why not. An evaluation that fails at some values gives the message in
`check_combination()`, and the generator logs an error and leaves the mesh
empty, which `check_kit_mesh()` reports.

## Evaluation

The callbacks of the definition run detached instances of the group
(`Kit_shape_instances`, at most `c_kit_shape_instance_limit` per shape).
`evaluate()` works on any thread: an instance that last ran the same inputs
gives its products without a run, else the free instance with the most equal
inputs runs, and with none free the caller waits. A run calls no shape
callback, so the wait ends. Products are immutable and shared; the generator
runs their part list on a builder of its own.

The callbacks reach the instances through `Kit_shape_instances_holder`.
`swap()` puts other instances in place while calls finish on the old ones.
`Kit_shape_instances::apply()` changes a node of every instance once the runs
of the moment have ended, and forgets the stored products but not the inputs, so the next run evaluates
what depends on the change.

## Shape files

`Level_kits::load_shape_files()` reads `res/editor/kit_shapes/<id>.json` at
startup, sorted by name. A file is a geometry graph group file as Save As
writes it, with its nested groups embedded, and its name is the shape's id.

- A field no node reads, or that a node reads as another value, refuses the
  file, naming the node and the field. Pins, enum values and material slots are
  only ever appended; `math.operation` is saved by index.
- A file takes the table place of the C++ shape with its id.
  `Kit_shape_library::get_reference_shape()` still gives the C++ one, for the
  comparison.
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

A save writes the file and registers its shape:

1. The file is read, its instances are built and the placed pieces checked.
2. With equal declarations (`is_same_kit_shape_declaration()`) the instances
   are swapped in the holder, else a new definition goes into the table. The
   mesh revision goes up; it is part of the mesh key and in no file.
3. `Level_kits::on_shape_changed()` sends `Kit_shape_changed_message` to the
   holders of definitions, and queues the placed pieces and the thumbnail. At
   most one brush is made per frame. A piece that an undo gives back with an
   old mesh is queued too.

- A valid group is always written, also one that gives no shape. The shape in
  use then stays for the session, the graph window shows why
  (`kit_shape_problem`), and the Level Kit window lists the file with Edit
  Shape and Read File Again. At the next start such a file is a failed shape.
- Placed pieces that a changed parameter or slot list does not fit keep the
  shape in use, with a message; Read File Again takes the file once they fit.
- Undo is that of group edits (`doc/editor/geometry_nodes.md` "Undo of group
  edits"); a save is no step. The exit writes unsaved edits.
- Pieces joined to an edited shape do not follow a moved connector, and an open
  foliage stroke keeps the former shape.
- Prepared scenes key kit meshes by their triangles, so an edited shape reads
  as "does not match" there until the next export.

`scripts/kit_shape_graph_verify.py` checks this in the headless editor.

## Converting a C++ shape

`scripts/kit_shape_author.py <id>` makes the shipped files with the editor's
MCP tools: it builds the graph, places the nodes and saves. The test
`Kit_shape_files.every_file_matches_the_code_shape_of_its_id` compares each
file with the C++ shape of its id through `compare_kit_shapes_over_sweep()`:
mesh, declarations, connectors, handles, collision and supply at the defaults,
the range corners, a value inside each range, multiples of each default, lengths at and one bit
beside a multiple of another length, sets of values spread over the ranges,
the enum values and several seeds. `editor_level_tests`
loads the shipped files too, so its cases check the file's shape. Mesh keys are
the id and the parameter text, so a conversion with equal meshes leaves
prepared scenes valid. `scripts/kit_shape_files_verify.py` checks loading,
failure and the switch from C++ to a file in the headless editor.

`architecture.wall`, `architecture.pillar`, `basic.block`, `basic.cylinder` and
`traversal.ladder` are files. Block, wall and cylinder equal their C++ shape to
the bit; ladder and pillar within 1e-5, so prepared scenes make those two
meshes anew. A handle drag step in ms (Debug, one run of two alike):

| Shape | C++ | File |
|---|---|---|
| block | 1.43 | 1.53 |
| wall | 3.04 | 3.16 |
| cylinder | 2.45 | 2.61 |
| ladder | 4.20 | 4.31 |
| pillar | 5.37 | 5.42 |
