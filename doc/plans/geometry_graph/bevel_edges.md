# Bevel on triangulated and crowded corners

Status: in progress

> Plan. The problem cases of `bevel_edges()`, their causes, and the repair in steps. Part of step C5 of
> [regions_tags_selections.md](regions_tags_selections.md).

The user (2027-01-01): "Bevel repair may be very hard to get it fully correct. It may need fable and good plan - identify problematic
cases, prepare simple tests for those, and use fable".

Line numbers are of `src/erhe/geometry/erhe_geometry/operation/bevel_edges.cpp` at c876dc35f. "Attempt" is the local branch
`local/bevel-attempt` (8790bebd9). The cases are tests in `src/erhe/geometry/test/test_bevel_cases.cpp`; those that fail before their
step have the prefix `DISABLED_`. Of 39 cases c876dc35f passes 18 and the attempt 29.

## 1. What a right result is

From geometry, independent of how a face is divided into facets:

1. A **face** is a maximal set of facets of one plane joined by flat edges (the flat edge of the selection rules,
   `selection_angle_slack_degrees`). A bevelled edge always bounds a face, also when it is flat itself.
2. Each bevelled edge becomes a bevel face between two lines parallel to it, one in each of its two faces, at the offset
   (`offset`: the amount; `width`: amount / (2 sin(phi / 2))).
3. Every face of the source stays in its plane, keeps its side, tags and the per-plane function of its attributes
   (texture coordinates linear in position); it only loses (convex edge) or gains (concave edge) the strip up to the line.
4. No facet with the tag `bevel` lies in a plane of the source (except profile 1, whose strips lie on the faces by
   definition).
5. A convex source gives a convex result inside the source; volume falls by the formula where one exists
   (uprights of a prism: height * sum of 0.5 d^2 sin(corner); whole rim: A d - P d^2 / 2 + sum cot(corner / 2) d^3 / 3).
6. The topology does not depend on the amount below the limit of section 5, and every new vertex is at its bevelled
   vertex plus amount * direction (the mesh tool builds at amount 0 and drags; `doc/editor/mesh_modeling.md`
   "Topology step", "Slide").
7. The solid of the result does not depend on how the faces were divided (n-gon, fan, grid): cases B and C4 / C5 compare
   against the n-gon solid.

The checks of `test_bevel_cases.cpp` are these: `check_closed` (every edge twice, opposite), `check_facets` (no repeated
vertex, no zero edge or area, planar, not self-crossing), `check_source_planes` (3: plane, side, texture coordinates, by
one tag per source plane), `check_bevel_tags` (4), `check_convex` and `check_inside_convex` (5), `check_offset` (2),
volumes by formula, and H1 for 6.

## 2. Cases

Result columns: HEAD / attempt. "ok" = the case's test passes. Dimensions crossed: bevelled edges at a vertex (1, 2, 3,
4), unbevelled sharp and flat edges between them (0, 1, 2, more), convex / concave / mixed corners, flat edges ending at
a bevelled vertex or lying beside the bevelled edge, collinear vertices, n-gons / triangles / concave faces / holes,
sharp and nearly flat folds, widths below / at / above the room, offset and width, loop slide on and off, segments and
profile, a second bevel, open and non-manifold meshes, thin faces.

| Case | Situation | Right result | HEAD | Attempt |
|---|---|---|---|---|
| A1 - A8 | box, hexagon and L prisms with n-gon caps: uprights, rim, both, one upright, width type, segments 4 with profile 0 / 0.5 / 1 | by formula; the reference set | ok | ok |
| B1 | rim, flat edge on the bisector (square, fan caps) | solid of A2 | ok (by symmetry) | ok |
| B2 | rim, flat edge off the bisector (3 x 1 box, fan caps), slide on | solid of the n-gon box, even width | FAIL: slides along the diagonal, width off by 0.2 of 0.2, bevel faces bent (defect 1) | ok |
| B3 | rim, 1 and 3 flat edges at a vertex (hexagon fan) | same | FAIL where one flat edge: as B2 | ok |
| B4 | uprights end at 1 - 3 flat edges (fan and centre caps) | cap loses the corner triangle; nothing of the cap tagged `bevel` | FAIL: a fan of cap pieces gets `bevel` (root of defect 3) | ok |
| B5 | rim + uprights, fan caps (3 bevelled + flat edges at a vertex) | solid of A3 | FAIL: both of the above | ok |
| B6 | ring prism (hole), rims of top by tag, flat edge per rim vertex (script x2) | even bevels, volume by formula | FAIL: slide, off by 0.007 of 0.05 | ok |
| B7 | collinear vertex with a flat edge (T vertex) in a bevelled edge | bevel runs through | ok | ok |
| B8 | collinear vertex with two edges only in a bevelled edge | bevel runs through | FAIL: both halves skipped ("not one fan") | FAIL same |
| B9 | bevel ends mid-crease at a T vertex | a choice (decision 4); sound | ok (hip end) | ok |
| B10 | bevel ends mid-crease at a two-edge vertex | a choice (decision 4) | FAIL: skipped | FAIL same |
| B11 | two tags across a flat edge of the top (`foot` / `leg`) | solid of A2, each piece keeps its tag and area | ok | ok |
| B12 | box of 0.5 grids (collinear rim vertices, flat vertices inside), 0.1 and 0.3 | solids of A1 / A2 | ok | ok |
| B13 | the same at 0.6 (past a grid line, inside the face) | solid of the plain box; needs events (section 6) | FAIL: crossed faces | FAIL same |
| C1 | pyramid apex (4 sharp edges): 1, 2 adjacent, 2 opposite, 3, 4 bevelled | planar faces, inside | FAIL for 2 adjacent: one point for two unbevelled edges, 0.095 outside at 0.1 | FAIL same |
| C2 | frustum corner, 2 rim edges, unequal slopes | slide: source faces planar, widths give. No slide: decision 3 | FAIL without slide: sides bent and width off by 0.008 | FAIL same |
| C3 | tetrahedron all edges; 4 degree roof ridge; offset and width | sound, convex | ok | ok |
| C4 | box of triangles: rim, uprights, all | solids of the plain box | FAIL uprights: the end lands on the side's diagonal, bevel bent by 0.07 | ok |
| C5 | L prism, caps as two quads (flat edge ends at the reflex vertex) | solids of A5 / A6 | FAIL: `bevel` tag on cap pieces | ok |
| C6 | rim edge(s) ending at the reflex vertex of the L | ends in the next side's plane (which runs on into the solid) | FAIL: texture coordinate off by 0.05 (geometry right) | FAIL same |
| C7 | L prism rim + uprights, n-gon and fan | sound, even | FAIL fan: as B5 | ok |
| C8 | blade (7 degree edge), offset and width | sound; width clamps at 5 amounts (documented) | ok | ok |
| D1 | segments 4, bevel ends at flat edges | profile in the cap's plane; no cap piece tagged `bevel` | FAIL fan | ok |
| D2 | segments 3 on a rim with flat edges | volume of the n-gon case | FAIL: slide | ok |
| E1 | amounts at and above the room (slab, narrow top, hexagon uprights at 0.5 and 0.7) | a choice (decision 5); never zero-area, flipped or crossed facets | FAIL: flipped faces | FAIL same |
| E2 | short edge beside the bevelled one (0.1 wide side, amount 0.25) | same | FAIL: end passes the next upright | FAIL same |
| F1 | uprights, then rim: `between(top, side)` (x3 d) and tag `top` (x4); n-gon and fan caps | convex, inside | FAIL: all `between` (no flat edge needed: each end wants 0.08 of a 0.069 edge, 0.00536 outside = defect 2); fan + `top` (selection broken by B4) | FAIL `between` only |
| F2 | the same with a hole (x4 "hole") | sound | FAIL (B4) | ok |
| G1, G2 | open box (rim skipped, upright ends at the boundary); two boxes sharing an edge | skipped edges reported, rest sound | ok | ok |
| G3 | open box of triangles | solid of G1 | FAIL: as C4 | ok |
| H1 | amount 0 against 0.05: same facets, vertex = place + amount * direction | holds | ok | FAIL: L prism with fan caps, facets differ |

Not written as tests, stated in section 6: a selected flat edge (the tool only), a vertex with all edges flat, coincident
vertices, whole-mesh self-intersection, non-planar n-gons.

## 3. Root causes (HEAD)

- **R1. A flat edge of the ring is treated as the border of a face.** `place_boundary_vertices()`:
  - 665 - 681: `middle` counts flat edges, so with loop slide the point slides along a flat edge (B2, B3, B6, D2);
    with two edges between, one flat and one sharp, it does not slide where it should.
  - 619 - 638: at the end of a bevel the offset line is met with the next ring edge whatever it is - a diagonal of the
    side (C4, G3) - and every further edge, flat ones too, gets a vertex "at the amount along it"; 701 - 706 and 1015 then
    make a vertex facet of them in the cap's plane with the tag `bevel` (B4, B5, C5, C7, D1). That tag breaks
    `select_tag top` as edges for the next bevel (F1 fan, F2 = defect 3).
  - 647 - 654, 688 - 695: the same at the ends of an open fan (G3).
- **R2. Nothing limits the amount.** Every new vertex is `place + amount * direction` with no test against the length
  of the edge it runs along or the room of the facet (585 - 593, 628, 678, 683). E1, E2, B13, and defect 2 (F1
  `between`): after bevelled uprights the top has short edges (2 d sin(theta / 2)) which `between(top, side)` does not
  take; each rim bevel ends on one and needs d / sin(pi - theta) of it, from both ends.
- **R3. Two offset lines of different planes are "met" at the midpoint of their closest approach** (172 - 181, used at
  683). Right only when they intersect. Two or more sharp unbevelled edges between two bevelled ones (C1; the attempt's
  case J: inset, then rim): the point is in no face's plane. One sharp edge and no slide (C2): the same, smaller.
- **R4. A closed fan of two facets is refused** (447: `ring.wedges.size() < 3`). A collinear vertex on a crease between
  two n-gons has exactly that (B8, B10).
- **R5. Corner attributes of a vertex on the extension of an edge.** `interpolate_corner()` 783 - 786 takes
  t = |position - corner| / length, clamped to 0 .. 1: a point behind the corner (reflex face corner, C6) gets the
  attributes of the mirrored point.
- Defect 4 (concave facets after a bevel) is no bevel fault: a face whose outline gains an inward corner (the two
  225 degree corners of a bevelled reflex upright, A5) is concave whatever the bevel does. It belongs to a shared
  "divide concave facets" step of the node's finish, see section 5, step 7.

## 4. Approaches

**Recommended: the ring by faces, fixed topology, plus a limit.** Around a bevelled vertex the flat unbevelled edges
leave the ring; the wedges between two remaining edges are one sector. The existing placement rules run on the sectors
unchanged (so without flat edges every float operation is the one of today). A sector's chain goes to its wedges: each
flat edge inside re-attaches to the chain end nearer to it, the wedge between gets the whole chain. No new vertex, no
vertex facet in a face's plane, tags and attributes per piece kept, topology independent of the amount. This is the
core of the attempt (`Face_ring`, `make_face_ring()`, `assign_sector_chain()`), reached here independently, and it turns
11 cases green.

Rejected:

- **Merge the facets around flat edges into one facet, bevel, divide again.** `join_facets()` needs one boundary loop
  (a cap with a hole has two); pieces with different tags, materials or texture seams across a flat edge (B11) cannot be
  one facet; the new division differs from the author's everywhere in the face, not only at the bevel; and a division
  that depends on positions depends on the amount, which breaks result 6 (the tool drags at fixed topology and commits
  by a re-run: the mesh would jump at commit). The attempt does this locally (`Flat_faces::repair()`, constrained
  Delaunay of the faces whose pieces fold, skipped at amount 0) and fails H1 for that reason.
- **Offset planes solved per vertex** (each new vertex as the meet of three planes). Exact at a three-valent corner of
  three sharp edges, which the current rules already get right; over- or under-determined at every other valence; it
  needs the face grouping anyway (two wedges of one plane give a singular system); it has no meaning for loop slide; and
  it changes the bits of every existing result. Its one good part, "a new vertex lies on the line where two face planes
  meet", is what step 5 uses.
- **A rebuild of the corner handling** after Blender (boundary vertices, vertex meshes, miters, the adjacent-pattern
  grid). Large, changes every result, and none of the defects needs it. Steps 4 and 5 are the two local extensions that
  are needed.
- **New vertices where the flat edges cross the chamfer's end.** Keeps every piece convex with no choice, but puts
  straight corners into the edge facet (or T-junctions), which `geometry_part` refuses.

## 5. Steps

Each step is one commit, checked by its cases alone (`--gtest_filter=BevelCases.<ids>`), then the proof of section 7.
Before step 1: add `test_bevel_cases.cpp` to `src/erhe/geometry/test/CMakeLists.txt` with the cases that fail at HEAD
under `DISABLED_`; each step removes the prefix of the cases it turns green.

1. **Ring by faces**: Done, 1bfae3171. How it works: `doc/erhe/geometry.md` "Flat faces". Line numbers of this plan are of the code before it.
   `bevel_probe`: 3960 cases on meshes without flat edges are equal. Of 1860 that differ, 30 are worse: the flat end rings of a torus with
   segments, which is C12. What it found for the later steps:
   - C12 (fails at c876dc35f too): a rim edge and the upright at the reflex vertex of the n-gon L. The two offset lines reach the edge
     between them on opposite sides of the vertex, so the new vertex lands on the vertex: bevel facets bent by 0.042, width off by the
     whole 0.1, slide on and off. It belongs with C2 in step 5.
   - For step 4: the choice of the chain end that a flat edge is joined to sets the limit. At 10 to 100 % of the room 6 to 19 of about 800
     random plates get a concave piece or a wrong top area, and none an open or moved face. Pick the end with the larger limit, and count the
     corners at the far vertices of the flat edges. Fan triangles are pieces of the face: they are in neither `edge_facets` nor `vertex_facets`.
2. **Attributes behind a corner**: Done, c9975648b. A vertex past the far corner extrapolates too, which the limit of step 4 keeps from happening.
3. **Two-facet fans**: Done, e503df2f3, with the hip end of decision 4, which is a fan of triangles from its tip when the bevel has segments.
   For step 4: the tip runs the full amount along the crease, so the length of that edge limits it, and two tips that face each other on one
   edge have half of it each. Open: a selected flat edge together with a sharp edge where the flat one starts bends faces by up to 0.09 (the mesh
   tool only); profile 1 with segments on rim and uprights of a box gives bevel facets without area in the corner (section 6: as today).
4. **The limit**: Done, 072a5dee1. How it works: `doc/erhe/geometry.md` "Bevel limit". 11128 limits on random plates and 1644 on the probe meshes are right
   from both sides. For the later steps:
   - Step 5: new vertices and facets go through `get_rebuilt_corners()`, or the limit does not see them. C13 (`DISABLED_`, fails at c876dc35f too): a
     7 degree blade, its sharp upright and one rim edge, segments 3, slide: a strip facet crosses itself at any amount.
   - Step 6: a solid that is used up as a whole at its limit (a tetrahedron with a path of three bevelled edges) leaves one facet: the node
     refuses when a closed mesh does not stay closed. Measure the cost on large n-gons and caps: it is quadratic in the corners of a facet.
   - Step 7: a weld into an edge leaves a straight corner in the facet across it.
5. **Sharp edges between two bevelled ones**: Done, 903056971. How it works: `doc/erhe/geometry.md` "Bevel corners". The corner of decision 3 is not the pair of
   vertices on the edge, which makes a ridge: one bevel cuts the end of the other, which at a convex vertex is the solid behind the two bevel planes.
   Left, as `DISABLED_` cases:
   - C13, E5: with loop slide the one vertex can be at 4.5 amounts where the lines reach the edge at 1 and 8, so an edge facet twists, crosses itself
     with segments, or turns over below the limit, which looks at the rebuilt facets alone.
   - C17: a vertex facet of more than three corners is in no plane, and at star apexes crosses itself seen along its normal. `one_vertex` has the same.
   - Slivers: on a round hole whose wall slopes the triangle at every vertex is a thousandth to a hundredth of the amount wide without slide.
   Step 5b. **Findings of the review** of steps 1 to 5 (about 70 000 bevels of random solids; no other solid for triangulated faces, no crossing of
   the whole mesh below the limit but by loop slide, mirrored, rotated and scaled input alike):
   - Loop slide gives crossed edge facets below the limit, also under `clamp`, on a plain tetrahedron with four edges in a ring. The limit looks at the
     edge facets (and the strips of their segments) too, and with `planar` slide gives way to the planar corner when the two places are far apart
     (E5, C13).
   - Two places that are almost one: the vertex goes on the edge between, with its attributes and sharpness; places within a hundredth are one
     place. Slivers below that limited a following bevel to a thousandth of its width. The edge facets then leave their plane by about 1.5e-4 of
     the size at most.
   - `clamp` welds by the measure with which the limit calls two vertices met.
   - A vertex facet that is in no plane is divided: along convex diagonals at a convex vertex, else as a fan around a centre (C17).
   - New facets have the tag `bevel` also when the source has no tags.
   - Two or more edges between (found in step 6): the vertex on an inner edge "at the amount along it" leaves a point sticking out when the sides are
     inset before the rim is bevelled. It goes where the plane of a bevel cuts that edge.
   - The limit depends on how a face is divided (down to two thirds), the solid does not.
6. **Node, documents**: Done, 0d2040ad4. `loop_slide` is off for a new node. The library call takes 73 ms for the top rims of a plate with 100 round holes and
   187 ms for an n-gon of 1000 corners. Left: the rules in `bevel_edges.hpp` move to `doc/erhe/geometry.md` (with step 5b), and counts of skipped edges
   by reason in `Bevel_edges_result`, which the node now counts itself.
   Inset Faces: `individual` takes each piece of a divided face for itself, thin pieces fold, and neither mode has a limit or a warning.
7. **Concave facets of a result** (defect 4), outside the bevel: the attempt's `Flat_faces` division and
   `planar_mesh.*` as a function of its own (`divide_concave_facets(geometry)`), called by the nodes' finish for what goes
   to `geometry_part`, never inside `bevel_edges()`. `inset_faces` gets the ring-by-faces treatment in a plan of its own
   (the attempt's `inset_faces.cpp` change is the draft).

Harness: steps 1 - 5 by one Fable coder each, fresh context, this plan and `test_bevel_cases.cpp` as the brief; the
orchestrator reads each diff and runs section 7 before the commit; step 6 Opus; step 7 Fable. A Fable review at medium effort after step 5.

## 6. Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| Amount past the limit but inside the face (B13, F1 `between`, a rim closer to a hole than two widths) | the right solid needs edges and points to vanish as the width grows (events): topology by amount, against result 6 | clamped to the limit with the warning of step 4. Events are a later plan, for the node only |
| Bevel ends in the middle of a straight crease (B9, B10) | constant width needs a face with an inward corner; convex faces need a taper | decision 4 |
| One sharp edge between two bevelled ones, slopes unequal (C2) | no point on the edge is at the amount from both | slide: planar, widths give; no slide: decision 3 |
| Boundary, non-manifold edge, vertex that is not one fan (G1, G2) | no two faces to offset into | skipped, counted in the node's warning (as today) |
| A selected flat edge, a vertex flat all around | only the tool can select it | as today (step 1 keeps it) |
| Bevels that meet across the solid (a wall thinner than two offsets on unrelated faces) | needs a whole-mesh intersection test | not detected; `mesh_report` after the node is the check |
| Profile 1, non-planar source n-gons, coincident vertices | by definition / garbage in | as today |

## 7. What stays bit for bit, and the proof

Unchanged by construction for every caller with default options: all results on meshes where no bevelled vertex has a
flat unbevelled edge, except (a) C6-type attributes (step 2: only a corner behind its vertex), (b) two-facet fans that
were skipped and are now bevelled (step 3). Steps 4 and 5 are behind options whose defaults are today's.

Proof, run by the orchestrator after every step (same machine, same compiler):

- `bevel_probe`: a throw-away program built twice with `gen_build.py` (HEAD archive and the working tree) that runs
  `bevel_edges()` over a fixed set and writes positions with `%a`, facets, corner attributes and tags: the cases A1 - A8,
  C3, C8, G1, G2 of this file, the meshes of `test_bevel_edges.cpp`, box / sphere / torus / cone / Conway results of
  `erhe::geometry::shapes` with random edge sets (fixed seed), amounts 0, small, half the limit; offset and width, slide
  on and off, segments 1, 2, 3, 6, profiles 0, 0.5, 1. `cmp` of the two outputs: equal. Meshes with flat edges are run
  too and listed as differences to read, not to match.
- `erhe_geometry_tests --gtest_filter=BevelEdges.*` unchanged and green (18 cases).
- Final pass only: `kit_shape_graph_verify.py --compare-editor` against the editor of the commit before
  (`demo_bin/editor`), `kit_shape_files_verify.py` both halves, `normal_edit_verify.py --only bevel`, the three suites in
  12 shards. Expected differences: shapes whose bevels touch flat edges (the attempt: 4 meshes of `prop.cog_wheel`).

## 8. The first attempt: keep, change, drop

- **Keep**: the ring by faces and chain assignment (step 1); flat = the selection rule's flat and no sharpness; the
  fallback for a vertex flat all around; double precision mean value weights; its tests A - G of
  `test_flat_faces.cpp` (random plates with holes are a good soak) and its claim "no mesh without flat edges changed
  (1438 compared)", to be repeated with `bevel_probe`.
- **Change**: `Flat_faces::repair()` out of `bevel_edges()` into step 7's function: inside the bevel it makes the
  topology depend on the amount (H1 fails; the tool's drag and its commit would differ). `crossing_face_count` becomes
  `amount_limit` (a number the user can act on, and it exists at amount 0). `meet_in_plane()` must not replace `meet()`
  where a sector is one wedge (bits).
- **Drop**: `Concave_facets` as a bevel option.
- **It lacks**: R2 as a limit (its H, I, K), R3 (its J), R4, R5 (new here).

## 9. Decisions

Taken by the orchestrator as recommended, for the user's review:

1. Flat edges are inside a face for every caller, the mesh tool too, with no option: a tool on a triangulated mesh is as wrong as the
   node (C4), and the selection rules already say that a flat edge is no edge.
2. The planar corners of step 5 are an option that the node uses; the mesh tool keeps the single vertex, which looks better on
   smooth quad meshes.
3. No loop slide at one sharp edge: two vertices and a triangle in the plane of one of the two bevels, so that planes and widths are exact.
4. A bevel that ends in the middle of a straight crease has the hip end of B9.
5. Over the limit the node clamps the width and warns, so that a dragged number keeps giving a mesh.
6. Steps 2 and 3 change the results of every caller where they were wrong (attributes of C6) or missing (skipped edges of B8).

## 10. Risks

- Chain assignment at reflex corners and in faces with inner vertices near the corner: the limit of step 4 must include
  the re-attached pieces, or a piece folds below the reported limit. Gate: random plates of the attempt's case C with
  `check_facets` at 0.99 of the limit.
- The limit is local to rebuilt facets; see section 6 for what it cannot see.
- Float: the sector normal of several thin wedges differs from a single facet's by rounding; offsets must use the wedge
  beside the bevelled edge when the sector is one wedge (bits) and the summed vector area otherwise.
- `Bevel_edges_result::boundary_directions` must stay exact under `clamp` (directions unchanged, amount reduced) and
  undefined only for welded vertices; the tool does not use `clamp`.
- Step 5 adds vertex facets at vertices that had none: the profile and cutoff code (1018 - 1062) falls back to one
  polygon when a side has no profile; cases with segments > 1 for C1 are to be added in that step.
