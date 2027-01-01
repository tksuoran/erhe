# Inset Faces on divided faces, sharp corners and too little room

Status: in progress

> Plan. The problem cases of `inset_faces()`, their causes, and the repair in steps. The sister of
> [bevel_edges.md](bevel_edges.md), whose face rule, limit and clamp it takes over. Part of
> [regions_tags_selections.md](regions_tags_selections.md).

The user (2027-01-01): "Fix Inset Faces the same way, use fable".

Line numbers are of `src/erhe/geometry/erhe_geometry/operation/inset_faces.cpp` at 39c5873b4. "Attempt" is the local branch
`local/bevel-attempt`. The cases are tests in `src/erhe/geometry/test/test_inset_cases.cpp`; those that fail before their step have
the prefix `DISABLED_`. Of 33 cases 39c5873b4 passes 20.

## 1. What a right result is

From geometry, independent of how a face is divided into facets:

1. A **face** is a maximal set of facets of one plane joined by flat edges without sharpness (`doc/erhe/geometry.md` "Flat faces").
   In individual mode a face is such a set of the facets taken: it ends where the selection ends.
2. Region mode puts one rim around the facets taken together, individual mode one rim around each face. A rim facet lies between an
   outline edge, which stays, and its copy; no rim facet has an edge inside a face.
3. With even offset and depth 0 every inner corner of a rim facet is at the thickness from the line of its outline edge, measured in
   the face, at corners of any angle. The face loses `P t - C t^2` of its area (P its perimeter, C the sum of cot(corner / 2)).
4. With depth 0 every facet stays in its plane and keeps its side, its tags and the per-plane function of its attributes; a rim
   facet has the tags of its face and the tag `rim`.
5. Depth moves every face taken by the depth along its own normal, whatever its division and whatever the number of faces at a
   vertex (one, two or three planes have a common point). The volume changes by `depth * (A(0) + 4 A(t / 2) + A(t)) / 6`.
6. The topology does not depend on thickness and depth, and every vertex is at its place plus thickness * direction plus
   depth * depth direction (the mesh tool builds at 0 and drags; `doc/editor/mesh_modeling.md` "Inset"). Only the clamp of step 3,
   which the node alone asks for, welds.
7. Below the room of section 5 no facet is degenerate, crossed or turned over; over it the node gives the result of the room and says so.

The checks: `check_closed`, `check_facets`, `check_source_planes` (4) of the shared header, `check_rims` (2, 3, depth),
`check_moved_planes` (5), `tag_area` against `inset_area` (3), `expect_room` (7: sound at 0.98 of the room, unsound at 1.02),
`expect_fixed_topology` (6).

## 2. Cases

| Case | Situation | Right result | HEAD |
|---|---|---|---|
| A1 - A10 | one-facet faces: box, hexagon, L and cross tops in both modes; depth of both signs with and without thickness; two faces of a box (individual, region); outset; open box with boundary on and off; relative and uneven offset; pinch; collinear outline vertex; tags and sharpness | by formula; the reference set | ok |
| B1 | individual, caps as fan and centre triangles (3 x 1, hexagon, L) | rim around the face only | FAIL: a rim in every triangle (6 rim facets for 4), face area 1.74 for 2.24 |
| B2 | individual, top with a hole as quads; cross as three rectangles | rims at outline and hole only | FAIL: 24 rim facets for 12; 16 for 12 |
| B3 | region, the same divided faces and a grid | as the face as one facet, attributes of the plane | ok |
| B4 | individual, two tags across a flat edge; two of four squares of one plane | one face, each piece keeps its tag; the face ends with the selection | FAIL: 8 rim facets for 6 |
| B5 | individual, a grid of 0.5 at 0.25 | rim along the outline | FAIL: 64 rim facets for 16, every cell used up |
| B6 | region with edge rail, a flat diagonal ends at an outline corner (3 x 1 fan) | a flat edge is no rail | FAIL: slides along the diagonal, rims 0.05 and 0.15 wide for 0.1 |
| C1 | 7 degree corner, both modes | every rim at the thickness | FAIL: 0.0305 for 0.05 (factor clamped at 10 where it is 16.4) |
| D1 | region over a fold of a box, depth alone | both planes move by the depth | ok |
| D2 | the same, every face two triangles | same | FAIL: planes off by 0.02 and 0.04 of 0.1 |
| D3 | region of the top and two sides of a hexagonal prism, depth alone | the vertex of three planes is at the depth from each | FAIL: off by 0.0125 and 0.025 of 0.1, facets bent by up to 0.023 |
| D4 | outset with depth, box top | the faces taken move (decision 5): a box higher by the depth | FAIL: everything else moves, volume 12.45 for 8.8 |
| E1 | room of one-facet faces: 3 x 1 (0.5), L (0.5), a short edge between two 135 degree corners (length / 0.828) | sound below, unsound above | ok (the formulas hold) |
| E2 | room of divided faces, region: fan, ring of quads (half its width), grid (0.5: the first vertex inside the face, where the face has room for 1) | same | ok |
| E3 | the same, individual | same | FAIL: rims cross at any thickness |
| E4 | over the room (3 x 1 at 0.7) | the result of the room, welded: no top left, closed, no facet without area | FAIL: top turned over, rims crossed, no warning |
| F1 | outline crosses a fold of the region, one sharp edge between, edge rail (hexagon top and side; outset of a frustum top) | vertex on the fold, faces planar | ok |
| F2 | the same frustum with sides as triangles, edge rail | same: flat edges are no rails | FAIL: two "rails", none used; sides leave their planes, rim 0.03 off |
| F3 (no test) | F1 without edge rail | bent, as the option says (decision 3) | sides off plane, cosine 0.992 |
| F4 (no test) | two sharp edges between (three sides at a pyramid apex) | section 6 | faces bent by 0.018, rail or not |
| G1 | a face at an edge of four faces | as any face | ok |
| S1 | second inset of the whole top (rim and panel have the tag) | rim along the outline inside the old rim; room = the first thickness | FAIL: 20 rim facets for 4 |
| S2 | panel of an inset, inset again and sunk (the demonstration graph) | volume by formula | ok |
| S3 | uprights bevelled by 0.05, then the top inset | as any face; room 0.0854 (the short edges) | ok |
| S4 | sides inset, then the top rim bevelled | the bevel of the plain box | ok |
| H1 | thickness and depth 0 against amounts, six option sets | same facets, vertices on their directions | ok |

A probe (not kept): 1102 random outlines of 4 to 12 corners as n-gon and as ear-clipped triangles, region mode. Below the smaller
room all 2192 results are sound with equal areas and right texture coordinates: a piece samples its corners rightly from itself. The
room of the triangles is that of the n-gon for every convex outline (413); of 689 concave ones 144 have less than 0.9 of it and 64
less than half (least 0.04: thin ears). With the divisions the editor makes itself (`region_triangulate()`,
`region_convex_pieces()`) L, cross, U, T, a gear of 8 teeth, a rounded and a chamfered rectangle have the room of the n-gon; the
ear-clipped gear has 0.004 for 0.156.

## 3. Root causes (HEAD)

- **R1. Individual mode knows facets, not faces.** `build_individual()` 510 - 556 gives every facet taken copies of all its
  vertices (533 - 535) and a rim per edge (546 - 553), whatever lies across the edge. B1, B2, B4, B5, E3, S1.
- **R2. A flat edge counts as a rail.** 341 - 357 collects every edge between two region facets, 427 - 437 takes the vertex along
  it when it is the only one (B6) and gives up when there are two (F2).
- **R3. Cosines are clamped at 0.1** (27, 40 - 43; used at 415, 440, 506, 528): a corner under 11.5 degrees (or over 348.5) gets
  less than the thickness. C1.
- **R4. Nothing limits the thickness.** 563 - 568 place every vertex at `origin + thickness * direction`. E4; the rooms of E1 - E3
  are reported nowhere.
- **R5. The depth direction is summed per facet and scaled by a mean cosine** (484 - 508). Two triangles of one face count twice
  (486 - 492: D2); the mean cosine is the right factor for one plane, two planes and symmetric corners only (503 - 506: D3).
- **R6. Outset moves the wrong side by the depth.** The region of an outset is every facet not taken (229 - 233), and depth moves the
  region (300 - 310): the rest of the mesh. D4.
- **R7. Cost.** `split_vertex()` scans every boundary edge for every fan (383 - 387), `is_boundary_edge()` again (471 - 478). A
  checkerboard of 160 x 160 (51200 rim facets) takes 1530 ms in region mode and 423 ms in individual mode (80 x 80: 176 and 98).
- No cause in the library: F3 (the option's meaning, as Blender) and the smaller room of badly divided concave faces (section 6).

## 4. Approaches

**Recommended: individual mode as regions by face, fixed topology, exact directions, plus a limit.** A face is found by joining the
facets taken across flat edges; each face is inset as a region of its own with the existing fan rules. Flat edges stop being rails,
depth directions are solved per vertex from the planes of its faces, the cosine clamp goes, and the least thickness at which a
moved facet degenerates is reported and, on request, clamped to and welded at.

Why the limit looks at the moved facets alone: they tile what is left of the faces, so the first thing that can go wrong as the
outline moves in is a corner of a moved facet reaching another corner or an edge of the same facet. Rim facets follow.

**Events (vertices that vanish as the thickness grows): not in this plan.** The room of a well divided face is the first event of
its straight skeleton, so the limit stops where a real inset would drop an edge. That is far for plain faces (half the width) and
near for outlines with short edges: a top whose uprights were bevelled by 0.05 has room for 0.0854 (S3), a rectangle rounded with
radius 0.25 for 0.245, where the faces as a whole have room for 1 and 0.5. All current users (`prop.crate_open`, the demonstration
graph: quads, 0.1 and 0.06) are far inside, and the order inset, then bevel gives the wanted solid (S4). So the limit is useful, but
a frame wider than the rounding of its panel is ordinary modelling, and the warning will be seen there. Events of the first kind
(an outline edge is used up, its two vertices become one and move on along the miter of the neighbours) are a small addition to step
3, for the node only since they make topology depend on the thickness; events of the second kind (a corner reaches an edge across
the face, which splits it) and vertices inside a face need the face divided anew. Decision 1.

Rejected:

- **The attempt's repair** (`Flat_faces::repair()` inside `inset_faces()`: divide the folded faces anew, `crossing_face_count`).
  Topology by amount for every caller, against result 6; a count is no number the user can act on. Its `add_face()` with
  `is_outline` (faces end where the region ends) is what step 1 does.
- **Merge the facets of a face, inset, divide again.** Holes, tags and seams across flat edges (B4), and a division that depends
  on the amount, as in the bevel plan.
- **The attempt's choice of the piece to sample attributes from** (`choose_record`). The probe shows no wrong attribute below the
  room; above it the pieces fold anyway.
- **Planar corners where the outline crosses a fold** (a second vertex and a rim triangle, as the bevel's `planar`): new topology
  for a case that edge rail solves where one sharp edge lies between (F1). Section 6 for more edges.

What `bevel_edges.cpp` shares, by moving it out (line numbers at 39c5873b4; step 5b of the bevel changes the file first):

- `Limit_point`, `Limit_event`, `get_positive_roots()`, `get_polygon_limit()` (262 - 414) to `operation/polygon_limit.hpp / .cpp`.
- `weld_at_limit()` (2012 - 2166) as a function of the `Edit_mesh`, the new vertices and the tolerance, in the same file.
- The flat test (`is_flat()` 858 - 871 with `get_facet_area()` 832 - 856) as a small class on an `Edit_mesh`,
  `operation/flat_edges.hpp`, with the rule "no sharpness" in it.
- In the editor: `describe_room()`, `describe_limit()` and `is_closed()` of `selection_consumer_nodes.cpp` for both nodes.
- Tests: the shapes and checks of `test_bevel_cases.cpp` up to its "running" part, and `make_box_of_grids()`, to
  `solid_case_tools.hpp` (namespace `solid_case`); `check_bevel_tags`, `check_offset` and
  `check_vertex_facets_in_bevel_planes` stay.

Not shared: rings, sectors and chain assignment (a fan around one vertex; the inset needs sets of facets), the corner rules of
`Bevel_between`, `get_edge_facet_limit()` of step 5b.

## 5. Steps

Each step is one commit, checked by its cases alone (`--gtest_filter=InsetCases.<ids>:InsetFaces.*`), then the proof of section 7.
Before step 1, one commit without a change of the library: the shared header, `test_inset_cases.cpp` in
`src/erhe/geometry/test/CMakeLists.txt`, and `BevelCases.*` green as before. Each step removes the prefix of its cases.

1. **Faces**: Done, a7ed8cfe1. Green: B1, B2, B4, B5, B6, E3, F2, S1. `inset_probe`: 14330 of 16308 cases equal; the others are the 1458 individual ones
   where two facets taken share a flat edge and 176 region ones whose rail was a flat edge, and nothing else. For step 2: a face of several facets in
   individual mode still takes its depth direction from the region arithmetic.
2. **Directions**: Done, 270dee61b. Green: C1, D2, D3, D4, and C2, C3, D5 - D7, F3 (new). `inset_probe`: 2727 cases differ, each from the floor, the depth
   directions, outset with depth or the turn-back rule (section 6). D3: two rims beside the region bend, as their vertices move with one plane and
   with two. For step 3: where the outline turns straight back (C2) the copy lies on its vertex at depth 0, so a rim has an edge without length or
   no area; `clamp` welds these too, at any thickness, and they set no limit.
3. **The limit**: Done, 7654d466f, and 793841f06 (a rail is taken only inside the faces of its outline edges). How it works: `doc/erhe/geometry.md`
   "Inset limit". Green: E4, and B7, E5 - E7, F5, F6 (new). Rims set the limit too: with uneven or relative offset a rim crosses itself before the face
   has no room. `bevel_probe` is equal. Gate, 53760 insets of random outlines: right from both sides but for 20 of 2240 with depth and edge rail over a
   fold, where the limit is an estimate, and three outlines at the edge of float. For step 4: where vertices are bent the cause can name an edge as
   used up that still has length in space, so the warning of the bend comes with it.
4. **Node, documents**: Done, 5ce7c65ef. `prop.crate_open` and `selection_bevel_inset` come out of their author scripts byte for byte.
5. **Findings of the review** of steps 1 to 3 (434 thousand insets), and what step 4 left: Done, 950c3aad3. Cases: `test_inset_review.cpp`. Attributes at the
   limit, a limit near 0 on turned grids, rails along an outline edge, long moves with boundary off, turned rims, pieces of the weld. The weights and
   the limit are shared with the bevel: seven false limits of it went too. Left: two pairs of vertices that meet within 1e-4 of one thickness leave an
   edge of about 1e-5 of the size after a clamp (86 of 32 thousand); welding it would take a tolerance above the measure of the limit.

Harness: every step by one Fable coder (the user's word), fresh context, this plan and `test_inset_cases.cpp` as the brief; the
orchestrator reads each diff and runs section 7 before the commit. A Fable review at medium effort after step 3.

## 6. Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| Thickness over the room but inside the face (S3, a rounded outline, a grid: E2, a second inset of a whole face: S1) | needs events, or the face divided anew: topology by amount | clamped to the room, with the warning of step 4. Decision 1 |
| A concave face divided into thin pieces (ear clipping) | the pieces fold before the face does | the same clamp, at less than the face's room; the editor's own divisions are not of this kind |
| Outline crosses a fold, edge rail off (F3) | the option's meaning | faces bent; the node warns and names edge rail |
| Two or more sharp edges between two outline edges (F4); rail with unequal slopes | no vertex keeps all faces planar; on a rail no point is at the thickness from both edges | one vertex: bent faces and the warning; on a rail the widths are the mean |
| The outline turns back over a fold (both outline edges at a vertex belong to one face left out, at a reflex edge: the top of an L with one side at its reflex corner, C2, C3) | no single vertex is at the thickness from both edges; two vertices would be exact, which is new topology | the vertex moves by (t1 + t2) / (1 - c), c the cosine of the two tangents: the rims narrow to (1 + c) / (1 - c) of the thickness there, to nothing at 270 degrees; faces bend unless the tangents are opposite; counted in `bent_vertices` |
| Four or more planes at a vertex of a region with depth | no common point | the normalized sum, as today |
| Depth past the solid, or into a concave fold until faces meet | a whole-mesh test; a limit in two amounts | not detected; `mesh_report` after the node |
| Relative offset on an outline with vertices in its edges | by definition it reads edge lengths | as today |
| Non-planar n-gons, coincident vertices | garbage in | as today |

## 7. What stays bit for bit, and the proof

Unchanged by construction, for every caller with default options: individual mode where no two facets taken share a flat edge;
region mode where no flat edge ends at an outline vertex while edge rail is on; both where no outline corner is under 11.5 degrees
and, with a depth, today's depth direction is at one distance from the planes at its vertex (every flat region, every fold of two
one-facet faces, every box corner). Outset with depth changes (decision 5). Step 3 is behind an option whose default is today's.

Proof, run by the orchestrator after every step (same machine, same compiler):

- `inset_probe`: a throw-away program built twice with `gen_build.py` (HEAD archive and the working tree) that runs
  `inset_faces()` over a fixed set and writes positions with `%a`, facets, corner attributes, tags and the result lists: the cases
  A, D1, G1, S2 of this file, the meshes of `test_inset_faces.cpp`, box / sphere / torus / cone / Conway results of
  `erhe::geometry::shapes` with random facet sets (fixed seed), thickness 0, small and large, depth 0 and of both signs, both
  modes, every option. `cmp`: equal. Meshes with flat edges (discs, triangulated shapes) are run too and read as differences.
- `erhe_geometry_tests --gtest_filter=InsetFaces.*` unchanged and green (11 cases); after step 3 `BevelCases.*`, `BevelEdges.*`
  and `bevel_probe` equal.
- Final pass only: `kit_shape_graph_verify.py --compare-editor` against the editor of the commit before (expected equal:
  `prop.crate_open` and the demonstration graph inset quads), `kit_shape_files_verify.py` both halves, the selection section of
  `geometry_nodes_smoke_test.py`, the three suites in 12 shards.

## 8. The first attempt: keep, change, drop

- **Keep**: faces that end where the region ends; the face normal from summed vector areas; flat = the selection rule's flat and
  no sharpness.
- **Change**: `crossing_face_count` becomes `thickness_limit`.
- **Drop**: `repair()` in the inset, `Concave_facets` as an option, `choose_record`.
- **It lacks**: R2, R3, R5, R6, R7.

## 9. Decisions

Taken by the orchestrator as recommended, for the user's review:

1. The limit alone, no events. If the warning on bevelled and rounded outlines is met often, events of the first kind follow as a
   step of their own after step 3.
2. Flat edges are inside a face for every caller, the mesh tool too, with no option, as in the bevel.
3. Edge rail stays an option with Blender's meaning; it is on in a new node, and the node warns where faces bend without it.
4. The exact miter replaces the clamp at 11.5 degrees for every caller.
5. Depth with outset moves the faces taken, not the rest of the mesh (as Blender does).
6. Over the limit the node clamps, welds and warns; the mesh tool does not clamp, since it drags at fixed topology.
7. Depth has no limit of its own.
8. Where the outline turns back over a fold the rim narrows, and the node warns; no second vertex.

## 10. Risks

- Order: a face of several facets goes through the region code, whose vertices come in another order than `build_individual()`
  makes them. A selection with both kinds must keep the one-facet faces first and in today's order, or the proof fails.
- The limit sees moved facets one at a time in the plane of their face; where faces bend (F3, F4) it is an estimate.
- A piece samples its attributes from itself, outside of it when a corner moves past its own edges: exact for what is linear on
  the face, in double precision if the probe of step 1 finds a float case.
- The weld was written for the bevel's new vertices: here an outline edge used up leaves a rim triangle, and a corner that
  reaches an edge divides a facet. E4 and the random gate decide whether it moves out unchanged.
- Step 5b of the bevel rewrites parts of `bevel_edges.cpp`: steps 1 and 3 start from the file as it is then.
