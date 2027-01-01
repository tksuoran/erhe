# Geometry graph: mesh report, 2D regions (Clipper2), tags and selections

Status: in progress

This plan extends `doc/editor/geometry_nodes.md`. Orchestrator: Opus. The ideas
come from Sculta (https://github.com/wrong-nebula/sculta, read as inspiration;
nothing of it is linked or ported) and the 2D work uses Clipper2
(https://github.com/PolyClipping/Clipper2, a new dependency).

## Start here (session handoff)

- The state is the Done lines under "Steps"; a step without one is not finished.
- The session that picks this up is the orchestrator: read "Read first", then
  "Harness", then start step A1. A step is Done when its line under "Steps"
  says so with its figures and commit.
- Rulings of the user (2027-01-01): "Work independently, proceed with your
  recommended choices, I'll review later. For demonstration / level kit work,
  use fable". So the defaults under "Questions for the user" are built, the
  orchestrator decides what the plan leaves open and lists it under "Decisions
  for review", and demonstration graphs, kit shapes, the creation script and
  the gallery are units of their own with Fable as the coder.
- Ruling of the user (2027-01-01): "Clipper2 is very good reference for
  offsetting. Use it and accept platform result difference - we will make a
  fork and apply fixes for trig difference there later". So `region_offset()`
  uses `ClipperOffset`; a `tksuoran` fork with repeatable trigonometry is later
  work, outside of this plan.
- `memory-bank/local/context.md` says where the Sculta and Clipper2 clones and
  the build tree of the machine are.

## Read first (orchestrator and every coder)

- `AGENTS.md`, `doc/agents/orchestration_harness.md`, `doc/agents/linux.md`, `doc/testing.md`.
- `doc/editor/geometry_nodes.md` (Architecture, Node types, Verification), `doc/erhe/geometry.md`, `doc/erhe/geogram.md`.
- `doc/editor/level_kit_graph_shapes.md` and `doc/editor/level_kit_shapes.md` for the steps marked "kit".
- `doc/cmake_conventions.md` for B1.
- Reference to read, never to copy: `<sculta clone>/crates/sculta-core/src/` (`invariants.rs`, `selector.rs`, `sketch2d.rs`, `spatial.rs`, `deform.rs`) and `<Clipper2 clone>/CPP/Clipper2Lib/include/clipper2/clipper.h`.

## Requirements

### R1 Mesh report
- R1.1 For any `Geometry` with edges: closed (yes / no), boundary edge count, non-manifold edge count, component count, genus per closed component, signed volume, area, bounds, count of facets without area.
- R1.2 `get_geometry_graph` gives the report for every geometry output of every node; the cost is paid only when asked or when a node shows it.
- R1.3 The Output node and `shape_output` have an option "require closed": an open or non-manifold mesh gives a warning and publishes nothing.
- R1.4 Nodes `mesh_measure` (volume, area, size x / y / z, closed as bool) and `mesh_clearance` (least distance between two meshes, overlap as bool).

### R2 2D regions
- R2.1 A region is a set of outer loops with holes, in the xy plane of a frame; no self-intersection after any operation.
- R2.2 Sources: rectangle (corner radius), circle, ellipse, slot, regular polygon, from a `profile`, from a closed scene Curve.
- R2.3 Operations: union, difference, intersection, xor (b takes several links); offset (miter, round, bevel joins); fillet and chamfer of corners; transform; simplify.
- R2.4 Solids from a region: `extrude_region` (holes, both caps, taper), `lathe` and `sweep` accept a region; `extrusion` accepts a region in place of hand-written convex `pieces`, and existing shapes with `pieces` keep their meshes to the bit.
- R2.5 `region_to_sdf2d` gives the same outline to the SDF function path.
- R2.6 Equal inputs give equal outputs to the bit, on every thread count, and on every platform but for offsets (ruling below).
- R2.7 Curved edges have a stated tolerance parameter (chord error), not a hidden segment count.

### R3 Tags and selections
- R3.1 Facets carry a set of named tags that survive transform, join, subdivide, boolean, bevel, inset and extrude; new facets of an operation get that operation's tag (`bevel`, `rim`, `seam`, `cap`, `side`).
- R3.2 Region solids tag caps (`top`, `bottom`), sides, and holes (`hole`); a region source may name its edges, and the side facets inherit the name.
- R3.3 A `selection` value: facets or edges by tag, normal direction with tolerance, slope range, dihedral angle (`sharp`), boundary, `between(a, b)`, with and / or / not. It is a description, evaluated against the mesh it is applied to.
- R3.4 Consumers: bevel edges, inset faces, extrude faces, set material, set crease, delete faces. An empty selection gives the input unchanged and a warning.
- R3.5 The Geometry Spreadsheet shows the tags of a facet.

### R4 Modifiers
- R4.1 Nodes: shell / solidify (thickness, open faces by selection), bend, twist, taper (axis, amount, limits), mirror (plane, weld at the plane), decimate (ratio or error).
- R4.2 Shell of a closed mesh gives a closed mesh; mirror with weld of a mesh cut at the plane gives a closed mesh (checked by R1).

### R5 Tests, demonstrations and kit shapes (every feature step delivers these)
- R5.1 Unit test cases for each library function and each node (`erhe_geometry` tests, `editor_geometry_graph_tests`).
- R5.2 A section per feature in `scripts/geometry_nodes_smoke_test.py` (node row in the sweep, parameter undo / redo, save and load), selectable with `--only`.
- R5.3 A demonstration graph file per feature group under `res/editor/graphs/demo/`, loadable in the editor, and one creation script `scripts/creations/creation_28_region_workshop.py` that builds a scene from all of them and saves images.
- R5.4 New level kit shapes as graphs in `res/editor/kit_shapes/`, written by an author script in `scripts/kit_shape_authors/`, that need the new features (list under "Kit shapes"); each passes `kit_shape_graph_verify.py` and `kit_shape_files_verify.py`, with "require closed" on.
- R5.5 `scripts/level_kit_gallery.py` shows the new shapes; its images are the user's review material.
- R5.6 Documents: `doc/editor/geometry_nodes.md`, `doc/erhe/geometry.md`, a new document `region_2d.md` in `doc/erhe/` (with its line in `doc/README.md`), `CHANGELOG.md`, the licence row.

### R6 Constraints
- No lock-free code; no allocation rules broken (graph evaluation is off the frame path; the report uses caller-owned scratch).
- No band-aids: a Clipper2 or Geogram result that breaks R2.1 is a failed evaluation with a warning, never a silent repair.
- No asset back compatibility work beyond R2.4; a changed kit shape file bumps its version.
- Tests wait on reported state, never on time.

## Design

### D1 Mesh report (R1)
- `erhe_geometry/mesh_report.{hpp,cpp}`: `class Mesh_report` (plain values) and `compute_mesh_report(const Geometry&, Mesh_report_scratch&, Mesh_report&)`. One pass over the edge table for the edge counts, union-find over facets for components, genus from V - E + F per closed component, volume by signed tetrahedra in double.
- Graph: `Geometry_payload` keeps a lazily computed report beside the geometry pointer (computed on the worker when a consumer or `get_geometry_graph` asks; shared by pass-through nodes, as the render geometry is).
- `mesh_clearance`: BVH of one mesh through the existing ray tracing / octree helpers, exact triangle-triangle distance on candidate pairs; overlap = any intersection (reuse `self_intersection.hpp` pair test).

### D2 Region library (R2.1 - R2.3, R2.6, R2.7)
- Dependency: Clipper2 by CPM, upstream `PolyClipping/Clipper2` at a fixed commit, `CLIPPER2_UTILS / EXAMPLES / TESTS / USINGZ` off (edge names are found by position). Row in `cmake/third_party_licenses.json` (BSL-1.0).
- `erhe_geometry/region_2d.{hpp,cpp}`: `class Region_2d` holds `Paths64` on a fixed scale (1 unit = 2^-20 m, stated in the document: range about +-4000 km, far beyond need) plus per-vertex edge name indices. No Clipper2 type in the public header (pimpl or own point type), so only `erhe_geometry` links it.
- Functions: as `doc/erhe/region_2d.md` describes them. For the solids: `region_offset()` gives the source edge of each result edge, `region_shared_points()` the points that loops share.
- Triangulation: Geogram's constrained Delaunay in 2D, which is repeatable.

### D3 Region nodes and solids (R2.2 - R2.5)
- Payload alternative `shared_ptr<const Region_2d>`, pin key `Geometry_pin_key::region`, own pin colour; multi-link accumulation is a union.
- Nodes in `src/editor/geometry_graph/nodes/region_nodes.{hpp,cpp}`: `region_rectangle`, `region_circle`, `region_ellipse`, `region_slot`, `region_polygon`, `region_from_profile`, `region_from_curve` (captured on the main thread as `sdf2d_from_curve` does), `region_boolean`, `region_offset`, `region_fillet`, `region_transform`.
- Preview: the triangulated region as a flat mesh through `Brush_preview`.
- `extrude_region`: side quads per loop edge, caps from `region_triangulate`, taper as a second offset region when its loop structure is equal (else refuse with a warning). Gives a `part` when used in a kit shape (block call on `Kit_mesh_builder`, texture coordinates and hard edges as `add_extrusion()` gives) and a geometry through `part_to_geometry`.
- `extrusion`: a `region` input pin; when linked, the convex pieces come from the triangulation merged into convex polygons, and the `pieces` field is ignored with a note on the node.
- `region_to_sdf2d`: one `sdf2d` polygon function per loop, holes subtracted.

### D4 Tags (R3.1, R3.2, R3.5)
- Storage: one facet attribute `tags` of type `uint64` (bit per tag) plus a per-geometry table of up to 64 names; merging two geometries merges the tables and remaps bits. Chosen over string attributes: Geogram copies and interpolates plain attributes, and a join stays cheap.
- Carry: operations built on `Geometry_operation` / `Edit_mesh_operation` already record the source facet of each destination facet: copy the bits there, in one place, then OR the operation's own tag onto its new facets.
- Booleans: step C1 starts by testing what the Geogram boolean keeps of a facet attribute. If it keeps the operand facet id, map through it; if not, classify each result facet against the operand planes (coplanar and inside the source facet) in `erhe::geometry`, and tag facets on the cut with `seam`.

### D5 Selection (R3.3, R3.4)
- `geometry_graph/selection.{hpp,cpp}`: an immutable expression tree shared by `shared_ptr` (leaves: tag, normal, slope, sharp, boundary, all; nodes: and, or, not, between), `evaluate_facets()` and `evaluate_edges()` filling caller-owned index vectors. Pin key `selection`.
- Nodes: `select_tag`, `select_normal`, `select_slope`, `select_sharp`, `select_boundary`, `select_between`, `select_combine` (and / or / not). Consumers: `bevel_edges`, `inset_faces`, `extrude_faces`, `set_material`, `set_crease`, `delete_faces`, each calling the existing library operation.
- A preview of a selection consumer highlights the selected elements (reuse the component selection overlay of the mesh tools).
- The planned field system stays possible: a float field thresholded at 0.5 becomes one more selection leaf.

### D6 Modifiers (R4)
- `erhe_geometry/operation/`: `shell.{hpp,cpp}` (offset copy along angle-weighted vertex normals with miter clamp, reversed, rim quads on boundary or on deleted selection), `deform_simple.{hpp,cpp}` (bend / twist / taper on positions, after an optional edge subdivision), `mirror.{hpp,cpp}` (reflect, reverse, weld on the plane with `merge_by_distance`), `decimate.{hpp,cpp}` (meshoptimizer simplify on the triangulated mesh, tags by source facet).
- One node per operation in `geometry_graph/nodes/modifier_nodes.{hpp,cpp}`.

### Kit shapes (R5.4)
- `architecture.window_row`: a wall region minus arched window regions, extruded; parameters width, height, window count, arch radius. Needs B.
- `prop.gear`: region polygon teeth by formula, filleted roots, centre bore, extruded; top rim bevelled by selection. Needs B and C.
- `prop.bracket`: L region with filleted corners and slot holes, extruded, bolt holes; outer vertical edges bevelled. Needs B and C.
- `architecture.gutter`: an open-top channel: region swept along a path, shelled. Needs B and D.
- `prop.crate_open`: box, top face deleted by selection, shell, inset panels on the sides by selection. Needs C and D.
Each has slots, connectors and collision as the kit rules ask, and a seed-free mesh.

### Demonstration graphs (R5.3)
`res/editor/graphs/demo/`: `mesh_report.json` (open against closed mesh with `mesh_measure`), `region_booleans.json`, `region_offset_fillet.json`, `region_extrude_holes.json`, `tags_and_selection.json`, `selection_bevel_inset.json`, `modifiers.json`.

## Steps

Each step ends with: its unit tests, its smoke section, its documents. Demo graphs and the shapes marked "kit" are separate units after the feature they need (fable): A3 the demo of A1 and A2, B4 the demos and kit shape of B, C4 those of C, D2 those of D.

- **A1 Mesh report library and graph report**: Done, e1d97fa06. `Mesh_report.*` 12 of 12, `editor_geometry_graph_tests` 945 of 945, smoke `mesh_report` 15 of 15, `kit_shape_files_verify.py` 18 of 18 and 326 of 326. Of the 105 shipped kit shapes, all but `nature.water` (a surface by design) are closed.
- **A2 `mesh_measure`, `mesh_clearance`**: Done, 671cce2e3. `erhe_geometry_tests` 405 (one skipped, it needs a dump variable), `editor_geometry_graph_tests` 950, smoke sections 1408 of 1408. Two unit boxes 0.5 apart give 0.5.
- **A3 Demonstration graph of A1 and A2**: Done, f929e2517. `res/editor/graphs/demo/mesh_report.json`, `scripts/graph_demo_author.py` (a later demo adds a module to `graph_demo_authors/`), `scripts/graph_demos_verify.py` 74 of 74.
- **B1 Clipper2 and `Region_2d`**: Done, 654c99b3b, reviewed by Fable. 35 region cases, `erhe_geometry_tests` 440, all targets build; refusals in random tests: 0 at 10 cm and above (`doc/erhe/region_2d.md` "Refusals").
- **B1b Offset by `ClipperOffset`**: Done, 7e5a95806. A taper is made by shrinking the larger outline, as growing can leave extra short edges (`doc/erhe/region_2d.md` "Offset").
- **B2 Region nodes and preview**: Done, 1eb46707c. `editor_geometry_graph_tests` 968, smoke `region_nodes` 36 of 36, `kit_shape_files_verify.py` 18 and 326. A profile holds at most 256 points, which limits a gear outline made by one formula.
- **B3 Region solids**: Done, f427de241, reviewed by Fable. `erhe_geometry_tests` 448, `editor_geometry_graph_tests` 992, `editor_level_tests` 1341, `kit_shape_files_verify.py` 18 and 326; `--compare-editor` against the editor of 671cce2e3: 0 of 1818 kit meshes differ.
- **B4 Region demonstrations and the window wall**: Done, eda0b1025 and 3b691348c. The shape is `architecture.window_row`, as `architecture.window_wall` is a shipped shape. `graph_demos_verify.py` 344 of 344, `editor_level_tests` 1343, `kit_shape_graph_verify.py --only-region` 13 of 13.
- **C1 Tags**: Done, a2b65e3fa. `erhe_geometry_tests` 463, `editor_geometry_graph_tests` 998, `editor_level_tests` 1341, gltf 165, kit meshes against the earlier editor 0 of 1818 differ. Geogram's boolean keeps no facet attribute, so a cut with tags makes the same calls and carries them (`doc/erhe/geometry.md` "Facet tags").
- **C2 Selection values and nodes**: Done, 1f0da5e64, reviewed by Fable. `erhe_geometry_tests` 481, `editor_geometry_graph_tests` 1008, smoke `tags,selections,every_node_type,linked_inputs` 1545 of 1545. The next nodes derive from `Selection_consumer_node`.
- **C3 Selection consumers**: Done, 9221318a5 (bevel, inset, delete) and 587d7c70c (extrude, material, crease, highlight). `erhe_geometry_tests` 488, `editor_geometry_graph_tests` 1019, smoke `selection_consumers,linked_inputs,every_node_type` 1568 of 1568, `kit_shape_files_verify.py` 18 and 326, `normal_edit_verify.py --only move --only held` 359.
- **C4 Selection demonstrations and shapes**: Done, 94ce5ff1b and bc05b2963. The gear is `prop.cog_wheel`, a cast wheel with spokes, as `machine.gear` is the gear that meshes. `graph_demos_verify.py` 638 of 638, `kit_shape_graph_verify.py --only-selection` 14 of 14, `kit_shape_files_verify.py` 18 and 326, `editor_level_tests` 1347.
- **C5 Bevel on triangulated solids**: `bevel_edges` and its neighbours treat the faces around a flat edge as one face: uneven bevels with `loop_slide`, spikes and notches after two bevels in a row, end faces that `geometry_part` refuses, a collinear point that a union of regions keeps. The user (2027-01-01): "identify problematic cases, prepare simple tests for those, and use fable". So: a list of cases with the smallest mesh and a test for each, a plan built on them, then the repair step by step. (fable) A first attempt that solves a part of them is the local branch `local/bevel-attempt`. The cases and the plan: `doc/plans/geometry_graph/bevel_edges.md`, whose decisions wait for the user's review.
- **C6 Inset on divided faces** (the user, 2027-01-01: "Fix Inset Faces the same way, use fable"): its own plan, [inset_faces.md](inset_faces.md). Before F2.
- **D1 Modifiers**: Done, 69e5979a9 (shell, mirror) and 321197996. `erhe_geometry_tests` 506, `editor_geometry_graph_tests` 1025, smoke `every_node_type,linked_inputs,modifiers` 1624 of 1624, `kit_shape_files_verify.py` 18 and 326, all targets build.
- **D2 Modifier demonstration and shapes**: Done, f2e62b9ee and 2e504326c. `graph_demos_verify.py` 809 of 809, `kit_shape_graph_verify.py --only-modifier` 15 of 15, `editor_level_tests` 1351.
- **D3 Decimate**: Done, 0dec26d40. A mesh of 65 000 triangles takes 0.3 to 1.2 s in a Debug build.
- **F1 Demonstration scene and gallery**: Done, f7897ffcc. `scripts/creations/creation_28_region_workshop.py` (`doc/agents/creations.md`), `level_kit_gallery.py --images`. The user looks at the scene: run the script with `--windowed`.
- **F2 Final pass.** Whole `geometry_nodes_smoke_test.py` (also `--jobs 3`), `kit_shape_graph_verify.py`, `kit_shape_files_verify.py`, `sdf_function_verify.py`, `ctest`, builds of editor, example, hello_swap, power_deluxe, bfxr; `check_doc_links.py`, `check_source_rules.py`. Then this plan is reduced to what is left, or deleted.

Order: A1, A2, A3, B1, B2, B3, B4, C1, C2, C3, C4, D1, D2, F1, F2. B and C do not depend on each other; they run in sequence because one coder runs at a time.

## Harness

- Orchestrator: Opus. It writes each brief from this plan's requirement and design ids, reads the whole diff, re-runs the step's riskiest check itself, commits with explicit paths (trailer `Co-Authored-By` only), marks the step Done here with its figures, and starts the next step without asking.
- Coders: the model named per step, a fresh agent each, one at a time. The brief states: read the "Read first" list items of the step; commit and stage nothing; spawn nothing; run only the step's own checks (`--gtest_filter`, `--only <section>`); scripted editors `--headless` from a scratch working directory; stop only own process ids; leave `config/editor/` and untracked files alone; report in under 50 lines with what was not done.
- Reviews by Fable (medium), given the diff and the requirement ids, not the coder's report: after B1 (dependency, API, repeatability), B3 (kit mesh identity), C2 (selection language before consumers build on it).
- The orchestrator decides these itself and records them under "Decisions for review": the B1 triangulation fallback, a C1 finding that tags cannot pass a boolean by either route. A kit shape file that changes its mesh is a defect to fix (R2.4).
- Build tree: a Debug tree with tests on, as the platform's topic document names it; one build at a time; header edits gathered per build.

## Left out

Text-to-graph MCP tool, localized booleans, the content-keyed result cache (step C2 of `evaluation_speed.md`), analytic surface tags and STEP export, print / FEM / sheet metal. Each can be a later plan.

## Questions for the user

Asked on 2027-01-01; the user chose the defaults for now and reviews later.

- The fixed-point scale of regions: default 2^-20 m, fixed. Alternative: a parameter.
- Tags: default 64 bits per geometry with a name table. Alternative: free text attributes.
- The five kit shapes and their kits: default as listed under "Kit shapes".
- Clipper2 source: default upstream at a fixed commit. Alternative: a `tksuoran` fork from the start.
- `extrusion`: default keeps both forms (pieces and region).

## Decisions for review

- `get_geometry_graph` gives the mesh report only with the argument `mesh_report: true`, because scripts call the tool as an evaluation barrier.
- `closed` also asks for consistent orientation: an edge used twice in the same direction has its own count, `inconsistent_edge_count`.
- `require_closed` does not check the ghost of the Output node, and overlapping closed parts of a kit shape count as closed.
- Meshes that touch overlap (distance 0), and so does a mesh inside a closed one.
- A demonstration graph is a group file with mesh and value outputs, as a file the graph editor loads cannot hold an Output node.
- Regions snap: an input edge within 1 unit (about 0.001 mm) of an input point goes through it. Without the rule a graph that uses a region twice was refused in 1837 of 2000 random cases at 10 m.
- Fillets and chamfers work on each corner, not by offsetting; a corner whose edges are too short stays sharp and is counted.
- Regions with loops that touch at a point are valid, and a solid of one is closed and manifold, with two vertices at the same place. The kit's mesh check refuses that, so the loops of a kit shape keep apart.
- The taper of `extrude_region` is a length in meters, made by shrinking the wider end.
- `region_to_sdf2d` takes up to 64 points per outline, the limit of the function node.
- An operation adds its own tag (`bevel`, `seam`, `cap`) only to a mesh that has tags already; `mesh_box` and region solids have them, `tag_faces` gives them to any other mesh.
- Where a cut joins flat faces of two meshes, a triangle can have the tags of both.
- No selection of edges takes an edge inside a flat face, also where two tags meet in it, so that tagging a face never changes what "all" means.
- A selection of faces, as edges, is all edges of those faces; the outline is a node of its own, `select_outline`.
- A linked selection without a value refuses the node that reads it; an unlinked one means all, but for `delete_faces`.
- The file format of the selection nodes (names, parameters, pins) is fixed from the first saved file on.
- `architecture.window_row` refuses a sill and window too high for the wall, as `architecture.window_wall` does, and adapts the count and width of windows to the length.
- `set_material` sets the kit's material slot of the faces. The Output node still publishes one material per mesh: several need a primitive and a material per slot in the published products, the bake and the node push, and a list of materials on the Output node. Bevel, inset, subdivide and boolean drop the slots, so materials are set last, by tag.
- The preview of a node with a selection shows the result with what was taken in the highlight colour; without a link nothing is highlighted.
- The Extrude tool keeps one copy of a vertex where two groups of faces touch only in that point, which makes a non-manifold edge; the node makes separate copies.
- A bevel, inset or extrusion too large for the faces makes them cross, and no node tells it.
- `shell` marks the surface at the inner side of the material `inner` and the rim `rim`, so that "outer" is `not` of both; it tells edges that turn back, and not distant parts that meet. `mirror` does not cut a mesh that crosses the plane: it warns.
- `bend`, `twist` and `taper` are one node class with three types. `decimate` is not for level kit shapes, as meshoptimizer's result is not equal on every platform.
- `kit_map` maps each face in its own plane, so a round part made of a region solid and bevelled is flat shaded in a kit shape. A mode that unrolls a run of faces would allow smooth ones.
- `decimate` checks the topology of meshoptimizer's result and asks for more triangles when a closed mesh was pinched, with a warning. Meshoptimizer has no option to keep topology; a check of the link condition in a fork of it, or a simplifier of our own, would reach lower counts.
