# One implementation of each mesh operation for the geometry graph and the editor's own tools

Status: in progress

> Plan. Every mesh operation the editor offers outside the geometry graph, through MCP or as a node, which code each runs, the
> real duplicates, and the steps that leave one library function per operation. Follows [extrude_faces.md](extrude_faces.md),
> [inset_faces.md](inset_faces.md) and [bevel_edges.md](bevel_edges.md), whose limits and clamps the tools take over.

The user (2027-01-01): "see if we could use single implementation for each operation", then "proceed as recommended unification".

Line numbers are of 863e06591; the library is taken as step 5 of the extrude plan leaves it (a source facet for every facet of a
welded result; the clamp never leaves an empty or open mesh). The cases are `src/erhe/geometry/test/test_unify_cases.cpp`
(`UnifyCases.X1` .. `X7`): 17 of 17 pass at 863e06591, and `X7` waits for step 1.

## 1. What one implementation means

1. An operation has one function in `erhe::geometry::operation`. A tool, an MCP tool and a node differ in how they pick elements,
   show the result and undo it, never in where vertices go, which facets are made, or what attributes, tags and sharpness they get.
2. A drag keeps its topology: the step that starts it builds the mesh once, and each step writes positions (`doc/editor/transform.md`
   "Live vertex writes"). Its value stops at the limit of the operation, which is told in the node's words: what is shown is committed.
3. The commit runs the library function again with the final value and its clamp. Where the clamp welds, what was shown on one
   place becomes one vertex (X2); the selection is what the library says is left (X3); the undo entry is one.
4. The free gizmo move stays: any translation, rotation and scale of the moved vertices, with no limit.

## 2. Every operation

T: Operations window button or key (MCP tool). N: node. "same" means both sides call one library function.

| Operation | T | N | Library function | Code | What differs; the more complete side |
|---|---|---|---|---|---|
| Extrude faces | transform modes `extrude`, `extrude_group_normal`, `extrude_vertex_normal` (`set_transform_mode`) | `extrude_faces` | T `detach_facets_with_walls()` + own directions, N `extrude_faces()` | **two** | section 7. N: flat faces, planes keep the distance, limit, clamp, turned walls, textures, wall attributes, sharpness. T: free move, selection carried on, undo |
| Extrude edges, vertices | same modes in edge and vertex mode | - | `mesh_component_extrude.cpp` 327-352, 195-280 | tool only | a quad on an edge, a 2-gon on a vertex; no attributes |
| Inset | I, "Inset" (`inset_mesh_faces`) | `inset_faces` | `inset_faces()` | same | T `allow`, N `clamp`: T has no limit, folds past it. T has `interpolate`; N `edge_rail` on by default. N more complete |
| Bevel | Ctrl+B, "Bevel" (`bevel_mesh_edges`) | `bevel_edges` | `bevel_edges()` | same | T `allow`, `one_vertex`, loop slide on; N `clamp`, `planar`, loop slide off, warnings of skipped edges. N more complete |
| Delete | "Delete Vertices / Edges / Faces / Only ..." (`delete_mesh_components`) | `delete_faces` | `delete_components()` | same | T all contexts, remap; N faces alone |
| Dissolve, merge faces | "Dissolve Faces / Edges / Vertices", "Limited Dissolve", "Merge Faces" (`dissolve_mesh_components`, `dissolve_limited`, `merge_faces`) | - | `dissolve_*()`, `merge_faces()` | tool only | |
| Merge vertices | "Merge at Center / Cursor / First / Last / Collapse" (`merge_mesh_vertices`) | - | `merge_vertices()` | tool only | |
| Merge by distance | "Merge by Distance" (`merge_mesh_by_distance`) | - (`mirror` welds at its plane) | `merge_by_distance()` | tool only | |
| Weld | "Weld" | - | `weld()` (`repair.cpp` 416) | tool only | whole mesh, Geogram; beside merge by distance: section 3 |
| Subdivide edges | "Subdivide Edges" (`subdivide_mesh_edges`) | - | `subdivide_edges()` | tool only | |
| Loop cut | Ctrl+R (`loop_cut_mesh`) | - | `walk_edge_ring()`, `subdivide_edges()` | tool only | |
| Knife | K (`knife_cut_mesh`) | - | `Knife_cut` | tool only | |
| Edge slide, vertex slide | G, transform modes (`slide_mesh_components`) | - | `mesh_component_transform.cpp` | tool only | positions alone |
| Split, rip, separate | "Split", "Rip", "Separate" (`split_mesh_components`, `rip_mesh_vertices`, `separate_mesh_selection`) | - | `split_*()`, `rip_vertices()`, `extract_facets()` | tool only | |
| Fill, connect, bridge | "Fill", "Connect", "Bridge Edge Loops" (`fill_mesh_selection`, `connect_mesh_vertices`, `bridge_mesh_loops`) | - | `fill_selection()`, `connect_selection()`, `bridge_loops()` | tool only | |
| Flip, recalculate normals | "Flip Normals", "Recalculate Outside / Inside" (`flip_mesh_facets`, `recalculate_mesh_normals`) | `reverse` (whole mesh) | `flip_facets()`, `recalculate_facet_normals()`; `reverse()` | same for the whole mesh | T by selection |
| Smooth vertices | "Smooth Vertices" (`smooth_mesh_vertices`) | - | `smooth_vertices()` | tool only | by selection |
| Smooth | "Smooth" (`smooth`) | - | `smooth()` (`remesh.hpp` 28) | tool only | whole mesh, Taubin; section 3 |
| Move, rotate, scale components | gizmo, transform mode `move` | `transform` (whole mesh) | live writes; `copy_with_transform()` | apart by nature | section 5 |
| Normals and frames | rotate modes, weld / unweld / reset / flatten / align (`*_mesh_normals`, `set_mesh_corner_frames`) | `smooth_normals` | `Normal_reset`, corner frames; `smooth_normals()` | apart | T corners of a selection, N vertex normals of a mesh |
| Crease | crease value of the component tool (`set_edge_sharpness`) | `set_crease` | `Geometry::set_edge_sharpness()` | same | |
| Material | (`assign_mesh_material`) | `set_material` | material of a primitive; facet attribute `kit_slot` | apart | two things: a scene material, a slot of a kit shape |
| Tags | - | `tag_faces`, `select_*` | facet tags | node only | tools keep tags through operations |
| Subdivide | "Catmull-Clark", "Sqrt3" | `subdivide` | `catmull_clark_subdivision()`, `sqrt3_subdivision()` | same | T selected facets and remap; N iterations |
| Conway | "Join", "Kis", "Meta", "Ortho", "Gyro", "Chamfer", "Dual", "Ambo", "Truncate" | `conway` | `join()` .. `truncate()` | same | T selected facets and remap |
| Triangulate, normalize, reverse, repair | buttons | nodes of the same names | same four functions | same | |
| Remesh | "Isotropic / Anisotropic Remesh" (`remesh`) | - | `remesh()` | tool only | |
| Decimate | "Decimate" | `decimate` | T `decimate()` (`remesh.hpp` 20), N `decimate_by_simplification()` | **two** | T vertex clustering by bins, drops attributes. N ratio or error, keeps shown normals, slots, seams; warns. N more complete |
| Boolean | menu "Union", "Intersection", "Difference" | `mesh_boolean` | `union_()`, `intersection()`, `difference()` | same | T `Boolean_mode::fast` alone |
| Merge meshes | "Merge" | `join` | `merge_with_transform()` | same | |
| Bake transform | "Bake Transform" | `transform` | `copy_with_transform()` | same | |
| Lattice | lattice tool (`lattice_deform`) | `lattice` | `lattice_deform()` | same | |
| Texture coordinates, tangents | "Generate UVs", "Generate Texture Coordinates", "Gen Tangents" (`project_texcoords`) | - | `project_texcoords()`, `make_atlas()`, `generate_tangents()` | tool only | |
| Shell, mirror, bend, twist, taper | - | `shell`, `mirror`, `bend`, `twist`, `taper` | `shell()`, `mirror()`, `deform_simple()` | node only | |
| Parts of kit shapes | C++ builders of `level/kit_shapes*.cpp` | `extrusion`, `extrude_region`, `lathe`, `loft`, `sweep`, ... | `Kit_mesh_builder`, `add_extrusion()` and the other blocks | same | the nodes pass part lists to the same blocks; they build meshes, none changes one |

## 3. Real duplicates, by weight

1. **Extrude faces.** `src/editor/transform/mesh_component_extrude.cpp` 132-194 (direction of a group: the mean of unit normals),
   372-374 (the tag `side`), 415-443 (wall normals), and `mesh_component_transform.cpp` 594-646 (the move, in world space) against
   `extrude_faces.cpp` 628-661 (directions), 56-103 (`fill_wall_attributes()`), 694-697 (tags), 701-713 (sharpness). The tool's
   walls have no attributes and no texture, and moved edges lose their sharpness (X6).
2. **Decimate.** `operations/geometry_operations.cpp` 866-876 against `geometry_graph/nodes/modifier_nodes.cpp` 639-690: two algorithms.
3. Lesser, both on the tool side alone: "Smooth" (`remesh.hpp` 28) beside "Smooth Vertices" (`smooth_vertices.hpp` 29), "Weld"
   (`repair.cpp` 416) beside "Merge by Distance" (`merge_vertices.cpp` 529). Each pair differs in what it takes: they stay.

Inset and bevel are one code with other options: what is missing is the limit in the tool (section 8). No level kit builder and no
MCP tool has code of its own for an operation of the table: every MCP tool calls the function of its button.

## 4. Operations of one side

- **Tools alone.** The graph would gain from merge by distance, limited dissolve, fill and bridge as nodes with a selection input
  (library functions with a remap); loop cut, knife and slides are gestures. **Nodes alone.** The tools would gain from shell and
  mirror as buttons and, after step 3, from `individual` and `vector` as extrude modes (`doc/plans/mesh_modeling.md` R9). None is planned here.

## 5. What stays different, and why

- **Fixed topology of a drag.** A tool builds at amount 0 and moves vertices, so it asks `allow` for the drag and `clamp` for the
  commit; a node builds at its amount and asks `clamp` once.
- **Selection carried on.** A tool selects what it made (`Mesh_component_selection::set_after_operation()`); a node has tags.
- **The free gizmo move** of extrude and of plain components has no single amount, so no limit and no clamp: the drag is the
  commit. **The vertex normal mode** reads the stored normals of the vertices, hand-set ones included, which the library does not.
- **Values of the last operation.** The Operations window keeps the numbers of its buttons, a drag starts from the library
  defaults; no panel changes an operation after its commit. **Undo**: tools queue operations, a graph undoes parameter edits.

## 6. Approaches

**Recommended: the tool drags the mesh that `extrude_faces()`, `inset_faces()` or `bevel_edges()` built at amount 0, with the
directions and the limit of its result, and commits a second run with the clamp.** Inset and bevel work so but for the limit and the
selection after a weld. Extrude along normals becomes such an edit; its free mode keeps `detach_facets_with_walls()`, with the library's walls.

Rejected:

- **The library takes directions from the caller** (`Extrude_faces_options::directions`, by source vertex): keeps the mean normal
  of a group exactly and gives it the limit, but widens the library for the result that is the fault to repair (decision 3).
- **A rebuild at every step of a drag**: textures too, but an operation and a primitive build per pointer move.
- **A free drag past the limit, clamped at the commit**: the commit jumps back (a drag shows the committed result at every step).
- **Edge and vertex extrude into the library now**: no second caller; they stay in `mesh_component_extrude.cpp`.

## 7. Extrude: what is settled

| Transform mode (face mode) | Today | After |
|---|---|---|
| `extrude` | `detach_facets_with_walls(vertex)`, gizmo delta | the same; at the commit the walls get attributes, texture, tag and sharpness from `finish_detached_walls()` |
| `extrude_group_normal` | each joined group along the mean of its unit normals, in world space | `extrude_faces()` mode `region`: directions of its result, in mesh space; limit, clamp, turned walls |
| `extrude_vertex_normal` | each vertex along its stored or mean normal | the same directions; walls as for `extrude`; no limit |

- **What changes for the user in `extrude_group_normal`** (names and MCP ids stay). A flat group moves as before (X5a). A group
  over a fold no longer moves as one piece along its mean normal: every face keeps the distance (top and side of a box: planes at
  1 distance for 0.71, X5b). Two faces that touch in a point get a copy of it each (X5c). Under a node scale that is not uniform the
  faces move along mesh normals. The rigid move of a bent group is the mode `extrude` with a typed move or a reference node turned
  that way: no gizmo axis lies along its mean normal. Edge and vertex mode stay.
- **The drag.** The first real move runs `extrude_faces()` at distance 0 with `allow` (the selection keeps its facets). Each step:
  the gizmo translation on the mean direction, over the node's mean scale, is the distance. It stops at `distance_limit` of its
  sign, at 0.999 of it where the cause is a reach (a second report gives the other sign when the value first crosses 0; several
  mesh primitives take the least). Vertices go to place + distance x direction in mesh space, and the gizmo stops with them.
- **What is shown.** In the drag readout of the transform tool, under the value: `limit 1: an edge 1 long is used up`, `face 12
  has no room left`, `face 3 is reached`, and `4 side faces lie on the faces beside them` for turned walls, which stop nothing.
  The same line goes to the status line, which the headset shows in Scene Control (the readout is desktop only). MCP
  `get_transform_state` gains `component_edit` (kind, value, limit, cause, turned walls), so a script reads a drag mid-way.
  Headset and desktop share `Mesh_component_transform::apply()`: the controller ray drives the same gizmo.
- **Textures while dragging.** Walls and faces that change shape show the texture of distance 0 until the commit, as inset, bevel
  and slides do (`doc/editor/transform.md` "Live vertex writes"). Positions and normals are the committed ones.
- **The commit.** `extrude_faces()` from the before geometry with the final distance and `clamp`: below the limit the drag bit for
  bit (X2a, X2e), at the room the weld (X2b). The selection is the facets whose source facet was taken and that are no wall. A
  value of 0 cancels and queues nothing (X4b). One `Fork_geometry_operation` "Extrude (Group Normal)".

## 8. Bevel and inset: what is settled

- The topology step already returns `amount_limit` and `thickness_limit`, which no amount changes (X1b). The drag stops its value
  there; an option key that runs the step again reads the new limit, and the inset reads it again when the depth changes (one
  `inset_faces()` into scratch per depth step; the depth changes the limit of a region over a fold alone, X1c).
- Readout and status line as for extrude (`Inset 0.5, limit 0.5: an edge 1 long is used up`): both tools show a value for the first time.
- The commit asks `clamp`. `Scalar_topology_step::rebuild` returns the geometry with the selection of its remap, since a weld
  renumbers what `copy_components()` copies today (`mesh_component_transform.cpp` 707-711; X3a, X3b). A face used up as a whole
  leaves no selection. An inset of 0 and 0 is the source (X4a), a bevel of 0 is told by its value: both cancel.
- The numeric forms (`Mesh_component_selection_tool::inset()`, `bevel()`: the buttons, `inset_mesh_faces`, `bevel_mesh_edges`)
  ask `clamp` too; the replies gain the amount used, the limit, its cause and its edge or facet, and the button tells a limited
  result in the status line. The tool keeps loop slide on, `Bevel_between::one_vertex` and `interpolate` (decision 6).

## 9. Steps

1. **Library.** `Extrude_faces_result::moved_vertices` and `move_directions` (per unit distance, for `allow`).
   `finish_detached_walls(source, io_geometry, detached)`: what `extrude_faces()` gives its walls after the move (attributes, normal,
   texture, tag `side`, sharpness of moved edges), used by it too. The cases join the tests. Green: X7; X6 turns to sharpness and texture kept.
2. **Extrude, free and vertex normal modes.** The commit calls `finish_detached_walls()`; the tool's own tag and wall normal code
   goes (`finalize_extrude_normals()` stays for edge and vertex mode). Checks: `mesh_modeling_verify.py --only extrude` (new: a box top
   in each mode; walls with texture and tag, a sharpness kept, one undo entry, cancel), `mcp_extrude_normal_test.py`, `normal_edit_verify.py --only move --only held`.
3. **Extrude along normals by the library.** Section 7; the face case of `compute_subset_directions()` goes. Checks, section
   `extrude`: top and side of a box at 0.5 (both planes at 0.5, mid-drag and committed); the inner sides of an L dragged to 1.5
   (value 1 mid-drag; the commit is the node's mesh: counts, bounds, closed); a panel sunk to -3 (stops at -1.998); a whole top
   sunk (4 turned walls told, nothing stopped); undo, redo and the selection after each.
4. **Inset.** Section 8. Checks, `--only inset`: the top of an L of arms 1 and 2, by I and by `inset_mesh_faces` at 2 (stops at
   0.5, the wide arm selected, closed, one undo entry); a 2 x 1 top (used up, no selection); Enter without a move (no entry);
   O, I, B, E, R each with the new limit in `component_edit`.
5. **Bevel.** Section 8. Checks, `--only bevel`: the uprights of a box by Ctrl+B and by `bevel_mesh_edges` at 3 (stops at 1,
   closed, the edge facets left selected); segment and profile changes keep the stop.
6. **Decimate.** The button runs `decimate_by_simplification()` with a ratio; `decimate()` by bins and its operation class go.
   Check: the button on a sphere leaves a closed mesh with corner normals and one undo entry.
7. **Documents and the final pass.** `doc/editor/mesh_modeling.md`, `transform.md`, `mesh_component_selection.md`, `operations.md`,
   `doc/erhe/geometry.md`, `CHANGELOG.md`; this page reduced to table, results and decisions; both deviceless suites, the three scripts, the smoke test, `ctest`.

Each step is one commit, checked by its own cases and then by section 10. Harness: every step by one Fable coder with a fresh
context, this plan and `test_unify_cases.cpp` as the brief; the orchestrator reads each diff. A Fable review at medium effort after step 5.

## 10. What stays bit for bit, and the proof

- The three library functions for every caller of today: step 1 moves code and adds members. Proof: `extrude_probe` of the extrude
  plan, built at the head and at the step, equal; `ExtrudeCases.*`, `InsetCases.*`, `BevelCases.*`, `Extrude_faces.*` unchanged.
- Every node: nothing under `geometry_graph/` changes. Proof: `editor_geometry_graph_tests`, smoke section `selection_consumers`.
- Tool results below the limit: inset and bevel keep positions, facets and attributes (X2e), so `mesh_modeling_verify.py` keeps its
  values; the free extrude gains wall attributes alone. Not kept: `extrude_group_normal` over a fold and under non-uniform scale
  (section 7); results over a limit; "Decimate".

## 11. Out of scope

Textures written during a drag (all scalar edits; `Live_vertex_writer` has no texture stream). A way past the limit in the tools. A limit
for the free and the vertex normal extrude. New transform modes, nodes and buttons (section 4). A panel for the values of the last operation.

## 12. Decisions, taken as recommended for the user's review

1. `extrude_group_normal` takes the directions of `region`; its name, label and MCP id stay. Bent groups change (section 7).
2. `extrude` and `extrude_vertex_normal` keep their moves and get no limit; their walls come from the library.
3. The rigid move of a bent group along its mean normal is the free mode, without a gizmo axis of that direction (the orientation
   Selection takes the first face); with a limit it needs the first rejected approach.
4. Extrude along normals moves in mesh space, by the gizmo translation over the node's mean scale, as inset and bevel do.
5. A drag stops at the limit and tells why, with no way past it. A commit at 0 queues nothing. The inset reads its limit at every depth step.
6. Each side keeps its defaults for bevel and inset (loop slide, `one_vertex` / `planar`, edge rail); only the clamp is shared.
7. The numeric forms and MCP tools clamp as the drags do and report the amount used.
8. Textures of walls and reshaped faces appear at the commit, as for inset and bevel today.
9. One "Decimate": the node's. "Smooth" and "Weld" stay beside "Smooth Vertices" and "Merge by Distance".
