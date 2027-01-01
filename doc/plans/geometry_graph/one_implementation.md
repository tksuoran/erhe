# One implementation of each mesh operation for the geometry graph and the editor's own tools

Status: in progress

> The unification is built (a08c8d503 to 93f9a6d1c) and waits for the user's review of its decisions. Follows
> [extrude_faces.md](extrude_faces.md), [inset_faces.md](inset_faces.md) and [bevel_edges.md](bevel_edges.md), whose limits and
> clamps the tools take over. How it works: `doc/editor/transform.md` "Live vertex writes", "Extrude along normals", "Limit of a
> drag", "Scalar edits"; `doc/editor/mesh_modeling.md` "Inset", "Extrude", "Bevel"; `doc/erhe/geometry.md` "Walls of detached
> facets". This page keeps what one implementation means, every operation with the code it runs, what stays different, what is left
> out, and the decisions.

The user (2027-01-01): "see if we could use single implementation for each operation", then "proceed as recommended unification".

## What one implementation means

1. An operation has one function in `erhe::geometry::operation`. A tool, an MCP tool and a node differ in how they pick elements,
   show the result and undo it, never in where vertices go, which facets are made, or what attributes, tags and sharpness they get.
2. A drag keeps its topology: the step that starts it builds the mesh once, and each step writes positions. Its value stops at the
   limit of the operation, which is told in the node's words: what is shown is committed.
3. The commit runs the library function again with the final value and its clamp. Where the clamp welds, what was shown on one
   place becomes one vertex; the selection is what the library says is left; the undo entry is one.
4. The free gizmo move stays: any translation, rotation and scale of the moved vertices, with no limit.

## Every operation

T: Operations window button or key (MCP tool). N: node. "same" means both sides call one library function.

| Operation | T | N | Library function | Code | What differs |
|---|---|---|---|---|---|
| Extrude faces along normals | transform mode `extrude_group_normal` | `extrude_faces` | `extrude_faces()` | same | T mode `region` alone, drag and commit |
| Extrude faces, free and by vertex normals | transform modes `extrude`, `extrude_vertex_normal` (`set_transform_mode`) | - | `detach_facets_with_walls()`, `finish_detached_walls()`, which `extrude_faces()` runs too | **two** moves, one wall code | T moves by the gizmo or the stored vertex normals, without a limit |
| Extrude edges, vertices | the three modes in edge and vertex mode | - | `mesh_component_extrude.cpp` | tool only | a quad on an edge, a 2-gon on a vertex; no attributes |
| Inset | I, "Inset" (`inset_mesh_faces`) | `inset_faces` | `inset_faces()` | same | T has `interpolate`; N `edge_rail` on by default |
| Bevel | Ctrl+B, "Bevel" (`bevel_mesh_edges`) | `bevel_edges` | `bevel_edges()` | same | T `one_vertex`, loop slide on; N `planar`, loop slide off, warnings of skipped edges |
| Delete | "Delete Vertices / Edges / Faces / Only ..." (`delete_mesh_components`) | `delete_faces` | `delete_components()` | same | T all contexts, remap; N faces alone |
| Dissolve, merge faces | "Dissolve Faces / Edges / Vertices", "Limited Dissolve", "Merge Faces" (`dissolve_mesh_components`, `dissolve_limited`, `merge_faces`) | - | `dissolve_*()`, `merge_faces()` | tool only | |
| Merge vertices | "Merge at Center / Cursor / First / Last / Collapse" (`merge_mesh_vertices`) | - | `merge_vertices()` | tool only | |
| Merge by distance | "Merge by Distance" (`merge_mesh_by_distance`) | - (`mirror` welds at its plane) | `merge_by_distance()` | tool only | |
| Weld | "Weld" | - | `weld()` | tool only | whole mesh, Geogram; beside merge by distance |
| Subdivide edges | "Subdivide Edges" (`subdivide_mesh_edges`) | - | `subdivide_edges()` | tool only | |
| Loop cut | Ctrl+R (`loop_cut_mesh`) | - | `walk_edge_ring()`, `subdivide_edges()` | tool only | |
| Knife | K (`knife_cut_mesh`) | - | `Knife_cut` | tool only | |
| Edge slide, vertex slide | G, transform modes (`slide_mesh_components`) | - | `mesh_component_transform.cpp` | tool only | positions alone |
| Split, rip, separate | "Split", "Rip", "Separate" (`split_mesh_components`, `rip_mesh_vertices`, `separate_mesh_selection`) | - | `split_*()`, `rip_vertices()`, `extract_facets()` | tool only | |
| Fill, connect, bridge | "Fill", "Connect", "Bridge Edge Loops" (`fill_mesh_selection`, `connect_mesh_vertices`, `bridge_mesh_loops`) | - | `fill_selection()`, `connect_selection()`, `bridge_loops()` | tool only | |
| Flip, recalculate normals | "Flip Normals", "Recalculate Outside / Inside" (`flip_mesh_facets`, `recalculate_mesh_normals`) | `reverse` (whole mesh) | `flip_facets()`, `recalculate_facet_normals()`; `reverse()` | same for the whole mesh | T by selection |
| Smooth vertices | "Smooth Vertices" (`smooth_mesh_vertices`) | - | `smooth_vertices()` | tool only | by selection |
| Smooth | "Smooth" (`smooth`) | - | `smooth()` | tool only | whole mesh, Taubin; beside smooth vertices |
| Move, rotate, scale components | gizmo, transform mode `move` | `transform` (whole mesh) | live writes; `copy_with_transform()` | apart by nature | "What stays different" |
| Normals and frames | rotate modes, weld / unweld / reset / flatten / align (`*_mesh_normals`, `set_mesh_corner_frames`) | `smooth_normals` | `Normal_reset`, corner frames; `smooth_normals()` | apart | T corners of a selection, N vertex normals of a mesh |
| Crease | crease value of the component tool (`set_edge_sharpness`) | `set_crease` | `Geometry::set_edge_sharpness()` | same | |
| Material | (`assign_mesh_material`) | `set_material` | material of a primitive; facet attribute `kit_slot` | apart | two things: a scene material, a slot of a kit shape |
| Tags | - | `tag_faces`, `select_*` | facet tags | node only | tools keep tags through operations |
| Subdivide | "Catmull-Clark", "Sqrt3" | `subdivide` | `catmull_clark_subdivision()`, `sqrt3_subdivision()` | same | T selected facets and remap; N iterations |
| Conway | "Join", "Kis", "Meta", "Ortho", "Gyro", "Chamfer", "Dual", "Ambo", "Truncate" | `conway` | `join()` .. `truncate()` | same | T selected facets and remap |
| Triangulate, normalize, reverse, repair | buttons | nodes of the same names | same four functions | same | |
| Remesh | "Isotropic / Anisotropic Remesh" (`remesh`) | - | `remesh()` | tool only | |
| Decimate | "Decimate" (`decimate`) | `decimate` | `decimate_by_simplification()`, through `decimate_shown_mesh()` | same | T a ratio alone; N ratio or error, `lock_borders` |
| Boolean | menu "Union", "Intersection", "Difference" | `mesh_boolean` | `union_()`, `intersection()`, `difference()` | same | T `Boolean_mode::fast` alone |
| Merge meshes | "Merge" | `join` | `merge_with_transform()` | same | |
| Bake transform | "Bake Transform" | `transform` | `copy_with_transform()` | same | |
| Lattice | lattice tool (`lattice_deform`) | `lattice` | `lattice_deform()` | same | |
| Texture coordinates, tangents | "Generate UVs", "Generate Texture Coordinates", "Gen Tangents" (`project_texcoords`) | - | `project_texcoords()`, `make_atlas()`, `generate_tangents()` | tool only | |
| Shell, mirror, bend, twist, taper | - | `shell`, `mirror`, `bend`, `twist`, `taper` | `shell()`, `mirror()`, `deform_simple()` | node only | |
| Parts of kit shapes | C++ builders of `level/kit_shapes*.cpp` | `extrusion`, `extrude_region`, `lathe`, `loft`, `sweep`, ... | `Kit_mesh_builder`, `add_extrusion()` and the other blocks | same | the nodes pass part lists to the same blocks; they build meshes, none changes one |

Every MCP tool calls the function of its button, and no level kit builder has code of its own for an operation of the table.

## Cases

The tests of `src/erhe/geometry/test/test_unify_cases.cpp`; the editor side is `scripts/mesh_modeling_verify.py` (`--only extrude`,
`inset`, `bevel`, `stops`, `decimate`).

| Case | Situation | Right result |
|---|---|---|
| X1 | the limit of extrude (each sign), inset and bevel at amount 0; the depth of a flat inset | that of every amount: the step that builds the topology tells the limit of the drag |
| X2 | a drag stopped at the limit against the commit: extrude at a reach and at the room, inset, bevel; below the limit | the places of the drag, with what met welded; below the limit bit for bit |
| X3 | the selection after a weld | the facets that are left; none where a face is used up |
| X4 | a commit at amount 0 | inset: the source. Bevel and extrude: told by the value; nothing to queue |
| X5 | the mean normal of a group against `region`: flat, over a fold, two faces that touch in a point | flat alike; over a fold both planes at the distance (the fold moves 1.41); a copy of the point each |
| X6, X7 | sharpness of moved edges and wall textures of the tool; moved vertices and directions | as `extrude_faces()`; place of 0 plus distance times direction |
| W1 - W8 | walls of moves that `extrude_faces()` never makes: turned and scaled, crossed, in the plane of the face, back at the start, at a boundary, four walls at one edge, no attributes, vertex attributes of copies | a normal where the wall has area, attributes of the edge, texture, tag |
| R3 | a value that only some corners of a facet have | not blended: the corner shows what corners without it show |
| R4 | inset and bevel where the weld at the limit leaves no sound mesh | 0.999 of the limit, nothing welded |

## What stays different, and why

- **Fixed topology of a drag.** A tool builds at amount 0 and moves vertices, then commits a second run with the clamp; a node
  builds at its amount and asks the clamp once.
- **Selection carried on.** A tool selects what it made (`Mesh_component_selection::set_after_operation()`); a node has tags.
- **The free gizmo move** of extrude and of plain components has no single amount, so no limit and no clamp: the drag is the
  commit. **The vertex normal mode** reads the stored normals of the vertices, hand-set ones included, which the library does not.
- **Edge and vertex extrude** have no second caller and stay in `mesh_component_extrude.cpp`.
- **Textures while dragging.** Walls and faces that change shape show the texture of amount 0 until the commit:
  `Live_vertex_writer` has no texture stream.
- **Defaults.** Each side keeps its own for bevel and inset (decision 6).
- **Values of the last operation.** The Operations window keeps the numbers of its buttons, a drag starts from the library
  defaults; no panel changes an operation after its commit. **Undo**: tools queue operations, a graph undoes parameter edits.
- **Pairs of the tool side.** "Smooth" beside "Smooth Vertices" and "Weld" beside "Merge by Distance" differ in what they take.

## Out of scope

- Textures written during a drag. A way past the limit in the tools. A limit for the free and the vertex normal extrude.
- `Extrude_faces_options` with directions from the caller, which would give the rigid move of a bent group a limit (decision 3).
- New nodes for what the tools alone have (merge by distance, limited dissolve, fill, bridge, with a selection input) and new
  buttons or modes for what the nodes alone have (shell, mirror, the extrude modes `individual` and `vector`:
  `doc/plans/mesh_modeling.md` R9). A panel for the values of the last operation.

What is left besides:

- A depth step of an inset over a fold costs one `inset_faces()` (85 ms in a Debug build for 3362 of 10086 facets).
- At a weld, vertices joined on a smooth mesh show one vertex normal, where the drag showed one for each.
- Several primitives in one mesh and the headset are not tried.
- An inset with `outset` at an edge that four facets share tears the mesh at every thickness (older than this work).

## Decisions

Taken by the orchestrator as recommended, for the user's review. 1 to 9 are of the plan, 10 to 15 were taken during the work.

1. "Extrude (Group Normal)" on faces is the Extrude Faces node in its mode `region`; name, label and MCP id stay. A group over a
   fold no longer moves as one piece: every face keeps the distance (top and side of a box: the fold moves 1.41 distances).
2. `extrude` and `extrude_vertex_normal` keep their moves and get no limit. Their side faces come from the library: they gain
   texture, the tag `side`, the attributes of their edge, and the moved edges keep their sharpness.
3. The rigid move of a bent group along its mean normal is the mode `extrude` with a typed move: no gizmo orientation gives the
   mean normal of a bent group (Selection takes the first face).
4. Extrude along normals moves in mesh space, by the gizmo translation over the node's mean scale, as inset and bevel do: under a
   scale that is not uniform the faces move along mesh normals, and a node with a scale of 0 is refused.
5. A drag stops at the limit and tells why beside the pointer, in the status line and in `get_transform_state`; there is no way
   past it. A commit at 0 queues nothing. The inset asks its limit again at every depth step of a region over a fold.
6. Each side keeps its defaults for bevel and inset (loop slide, `one_vertex` / `planar`, edge rail); only the clamp is shared.
7. The buttons and MCP tools of inset and bevel clamp as the drags do, where they folded the mesh before, and report the amount
   used, the limit and its cause. `transform_selection` is refused while an inset, bevel or loop cut mode runs.
8. Textures of walls and reshaped faces appear at the commit, as for inset and bevel.
9. One "Decimate": the node's. It takes a ratio (0.5 at first) and keeps slots, tags, texture coordinates and hard edges; the MCP
   tool refuses `bins`, and a hotbar slot that held Decimate runs at 0.5. "Smooth" and "Weld" stay beside "Smooth Vertices" and
   "Merge by Distance".
10. A limit whose weld leaves no sound mesh stops at 0.999 of it, for inset, bevel and extrude: two opposite edges of a box
    bevelled to the limit leave a solid a thousandth thick, not one quad. The nodes warn (`the faces stop just short of it`) where
    the bevel node refused.
11. `interpolate_attribute()` gives a value only where every source has one. A corner that had a value blended from some of its
    sources (an inset at the poles of a UV sphere) now shows its vertex or facet normal.
12. "Extrude (Group Normal)" keeps the frames of the operation in drag and commit, so a release changes no normal that was drawn.
13. A release at the start is told by the travel of the gizmo, not by moved vertices: at a node scale of 0.001 and far from the
    origin a move of a unit in the last place is none, and nothing is queued.
14. A stopped value is written as its limit is (`Inset 0.5, limit 0.5`), also where it stopped at 0.999 of it.
15. A bevel whose weld leaves no edge facet is still a change and is queued.
