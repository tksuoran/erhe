# Extrude Faces on divided faces, sharp folds, faces along the direction and too little room

Status: in progress

> Plan. The problem cases of `extrude_faces()`, their causes, and the repair in steps. The sister of
> [inset_faces.md](inset_faces.md) and [bevel_edges.md](bevel_edges.md), whose face rule, limit and clamp it takes over. Part of
> [regions_tags_selections.md](regions_tags_selections.md).

The user (2027-01-01): "We want still to apply similar fixes to Extrude Faces as well".

Line numbers are of `src/erhe/geometry/erhe_geometry/operation/extrude_faces.cpp` at c658fe8ba. The cases are tests in
`src/erhe/geometry/test/test_extrude_cases.cpp`; those that fail before their step have the prefix `DISABLED_`. Of 28 cases
c658fe8ba passes 18. No kit shape and no graph under `res/` uses `extrude_faces`.

## 1. What a right result is

1. A **face** is a maximal set of the facets taken that lie in one plane and are joined by flat edges without sharpness
   (`doc/erhe/geometry.md` "Flat faces"). It ends where the selection ends.
2. `region` and `vector` move the facets taken joined where they share an edge; `individual` moves each face by itself. A wall is
   one quad on a whole edge of the outline of what moves together; no wall stands on an edge inside a face, and no vertex lies
   inside an edge of another facet.
3. In `region` and `individual` the plane of every face is at the distance from where it was, at folds of any angle (one, two or
   three planes at a vertex have a common point). In `vector` every vertex moves by the distance along the direction; a face along
   the direction would slide in its own plane, so it stays and is not part of the region.
4. Facets that are not taken do not change. A moved facet keeps its tags and its attributes, a wall has the tag `side` alone, and
   the texture keeps its size: a facet that grows or shrinks (a region over a fold) has as much texture for its area as before, and
   a wall as much as its facet, folded over the edge.
5. The topology does not depend on the distance, and every vertex is at its place plus the distance times its direction (the mesh
   tool builds with `detach_facets_with_walls()` and drags). Only the clamp, which the node alone asks for, welds.
6. Below the room (section 4) no facet is degenerate, crossed or turned over, and nothing goes through the far side of the solid;
   over it the node gives the result of the room and says so.

The checks: `check_closed`, `check_facets` of the shared header; `check_no_crossing`, `check_no_folds` (no two facets at an edge
back to back), `check_not_turned`, `check_walls`, `check_moved_planes` (3, 4), `check_textures` (4), volumes by formula,
`expect_room` (6: sound at 0.98 of the room, not at 1.02).

## 2. Cases

| Case | Situation | Right result | HEAD |
|---|---|---|---|
| A1 - A6 | one-facet faces: box top in every mode; L and cross tops; a frustum top sunk (distance below 0, direction against the face); top and side of a box as a region; a leaning direction; a top with a hole; two faces that touch in a point | by formula; the reference set | ok |
| B1 | individual, caps as fan and centre triangles (3 x 1, hexagon, L) | walls at the outline of the face only | FAIL: three walls per triangle (6 for 4, 12 for 6), back to back inside the face |
| B2 | individual, a top with a hole as quads; a cross as three rectangles, sunk | walls at outline and hole | FAIL: 16 walls for 8 and for 12 |
| B3 | individual, two tags across a flat edge; two of four squares of one plane | one face, each piece keeps its tag; the face ends with the selection | FAIL: 8 walls for 6 |
| B4 | a grid of 0.5 as the top, both modes | 16 walls | region ok; individual FAIL: 64 walls |
| B5 | individual, a sharpness on the flat edge | two faces, 8 walls (two of them back to back: turned walls, section 6) | ok |
| B6 | individual, top and side of a box, out | a prism on each | ok |
| C1 | the region of A4, every face two triangles | as A4 | ok |
| C2 | region of two faces at an edge of 7 degrees | both planes at the distance (the edge moves 16.4 distances) | FAIL: planes at 0.0305 for 0.05 |
| C3 | the outline crosses a fold whose neighbour is not square to it (hexagon top and one side) | planes at the distance; the walls at the fold's ends are not planar (section 6) | ok (walls bent by 0.055 at 0.25) |
| C4 | textures of the region of A4; of the inner sides of an L at 0.9 of their width | the texture keeps its size on moved facets and walls | FAIL: faces stretched (0.25 for 0.3125), walls 0.045 for 0.070; at the L the walls have 100 times their texture |
| D1 | vector straight up, top and one side of a box | the side stays: a box higher by the distance, 4 walls | FAIL: 6 walls, 2 without area |
| D2 | vector in the plane of the only face taken | nothing moves, no wall | FAIL: 4 walls, 2 without area, 1 flat on the top |
| E1 | room, region out of a fold that turns in (the inner sides of an L, width 1) | 1; volume by formula below it | ok (the formula holds) |
| E2 | room, all faces of a box of 2, in | 1 | ok |
| E3 | room of a sunk panel of a box of 2: straight (2, the bottom), leaning (5 / 6, a side) | same | ok |
| E4 | room of two panels sunk against each other | 1: they meet halfway | ok |
| E5 | over the room with the clamp (E1 at 1.5) | the result of the room, welded: a box | FAIL: sides turned around, walls cross themselves, volume 7.5 for 8 |
| E6 | sunk over the room with the clamp (E3 at 3) | the floor stops just short of the bottom (0.999 of the reach) | FAIL: the walls go through the bottom, volume 5 for 6 |
| S1 - S3 | a second extrude; the panel of an inset sunk, and an inset of a moved top; the moved top's rim bevelled; uprights bevelled, then the top out | sound, volumes by formula | ok |
| H1 | distance 0 against 0.25 and 0.5, three modes | same facets, vertices on straight lines | ok |

Probes (not kept). 1414 random frusta with facet sets at a distance of 0.03: region out is sound on every valid input; the failures
are B1 (individual on divided caps, 630) and walls beside a neighbour at less than 90 degrees when sunk (section 6). Time, Debug,
a sheet of 160 x 160 quads: region 103 ms, individual 559 ms (128 thousand facets), linear in the facets from 40 x 40 up.

## 3. Root causes (HEAD)

- **R1. Individual mode knows facets, not faces.** 176 asks for `Extrude_sharing::none`; 108 then puts a wall on every edge of every
  facet, and `group_facets_at_vertex()` (`surface_tools.cpp` 44) gives every facet its own copy of a vertex. B1 - B4.
- **R2. The miter is cut at 10** (32, used at 197): an edge under 11.5 degrees does not reach its planes; `is_limited` is dropped. C2.
- **R3. Vector mode moves faces that lie along the direction** (197 takes the direction for every vertex): their walls have no area
  or lie on them. D1, D2.
- **R4. Textures.** A moved facet keeps the texture coordinates of its corners though the corners moved in its plane (no code).
  `fill_wall_attributes()` measures the wall against the length of the moved edge (77 - 86) but takes the texture vector of the
  source edge (72): wrong by their ratio, without bound when the moved edge is used up. C4.
- **R5. Nothing limits the distance.** 204 places every vertex at `position + distance * direction`. E5, E6; the rooms of E1 - E4
  are reported nowhere.
- No cause in the library: turned and bent walls (section 6) follow from what an extrusion is.

## 4. Approaches

**Recommended: faces by flat edges, exact directions, a room in two parts, and a count of the walls no distance makes right.**

- **Faces.** A new `Extrude_sharing::face`: the facets taken are joined across edges that are flat (`is_flat_edge_angle()` of
  `selection_rule.hpp`, two facets in opposite directions) and have no sharpness; walls stand on the other edges. The direction of
  a face is the normal of its summed vector areas. `none`, `fan` and `vertex` stay as they are.
- **Room of the moved facets** (local, exact, linear in the corners of the facets taken): the least distance of the sign asked at
  which a moved facet degenerates, by `get_polygon_limit()` on the facets whose corners move differently (a region over a fold:
  E1, E2). A wall shares its moved edge with such a facet and needs no test of its own. The clamp welds there with
  `weld_at_limit()`, as the inset does.
- **Reach of sunk faces** (not local): only when the distance moves a face against its normal. A ray from every moved vertex along
  its direction against the facets of the source that do not hold the vertex, the facets taken where the distance puts them (E4)
  and the walls as they grow; every vertex that stays against the facets taken; every edge that stays against the walls. Box
  trees over the facets that stay, the facets taken and the walls, as `mesh_clearance.cpp` builds one, make it `F log F` once plus
  `log F` a query. Exact for everything that stays. Late where two pits of one extrude meet edge against edge at a skew angle;
  that stays undetected. Outward nothing is looked for: two parts that overlap outward look united, and uniting them is Boolean's
  work.
- **Turned walls** (local, one pass over the walls, independent of the distance but for its sign): a wall must leave its edge on the
  side where the distance puts it. Seen around the edge, with the face beside it at angle 0 and the moved face at the inner angle
  `a`: out, the wall lies beyond `a`; in, between 0 and `a`. Else it lies flat on the face beside it or goes through it; in
  `individual` the same test runs against the wall of the face across the edge. No distance repairs it, so it is counted, not
  limited.

Rejected:

- **Shortening the neighbours instead of a wall on them** (Blender's Extrude Manifold: the top of a box sunk gives a lower box).
  Topology by the sign of the distance and by the angle of every neighbour, for every caller. A plan of its own if the warning of
  section 6 is met often. Decision 6.
- **A test of the whole result for crossings** (`has_self_intersections()`): all pairs of triangles, and blind to a box (walls that
  pass the bottom along its edges touch it only). Gives no number to clamp to.
- **Edges of one pit against edges of another, both moving**: a sweep of two segments for pits that meet at a skew angle, which
  box-aligned solids do not have.
- **Merging the facets of a face before the move**: holes, tags across flat edges (B3), as in the bevel and inset plans.

`surface_tools` is shared with `shell()` and `mirror()`: `group_facets_at_vertex()` gains the case `face`, which they do not ask
for, and `get_offset_direction()` does not change (the miter limit is the caller's), so both keep their results bit for bit.

## 5. Steps

Each step is one commit, checked by its cases alone (`--gtest_filter=ExtrudeCases.<ids>:Extrude_faces.*`), then the proof of
section 7. Step 1 also brings the tests in: `facets_of`, `both`, `triangulated`, `tapered`,
`make_two_tag_box` and `make_four_square_plate` move from `test_inset_cases.cpp` to `solid_case_tools.hpp`, and
`test_extrude_cases.cpp` joins `src/erhe/geometry/test/CMakeLists.txt`. Each step removes the prefix of its cases.

1. **Faces, directions, textures.** `Extrude_sharing::face` for `individual` (R1). The miter limit becomes 1000 and
   `Extrude_faces_result::limited_vertex_count` counts what it holds short (R2). `vector` leaves out the facets whose normal is
   square to the direction within the slack of a flat edge; `along_facet_count` counts them, and with all of them left out the
   destination is the source (R3). A moved facet whose corners moved differently gets its corner attributes anew at the places the
   corners have in its source plane (mean value weights of the source facet, as the inset's `interpolate`; they are exact for a
   linear function outside the facet too); a wall is measured against its source edge, length and texture vector both (R4).
   Green: B1 - B4, C2, C4, D1, D2.
2. **The room of the moved facets, the clamp, turned walls.** `Extrude_faces_result`: `distance_limit` (0 or more, for the sign of
   the distance asked, infinity without one), `distance_used`, `limit_cause`, `limit_edge`, `limit_edge_length`, `limit_facet`,
   `turned_wall_count`. `Extrude_faces_options::overlap` (`Extrude_overlap::allow`, the default, and `clamp`): from 0.99999 of the
   limit up the result of the limit, welded; `wall_facets` leaves out what the weld removed. `expect_room()` gains the check of
   `distance_limit` for E1 and E2, `clamped()` sets the option. Gate: random regions over folds, the limit from both sides.
   Green: E5.
3. **The reach.** `Limit_cause::reach` and the rays; `distance_limit` is then the lesser of the two, and `limit_facet` the facet
   reached. The clamp of a reach stops at 0.999 of it, so a thin sound wall is left and no two surfaces lie on each other;
   nothing is welded there. `expect_room()` checks E3 and E4. Green: E6.
4. **Node, documents.** The node asks for `clamp` and warns as the inset node does: the distance used with the edge, the face
   without room or the face reached; turned walls ("N side faces lie on the faces beside them or go through them: ... inset the
   faces first, or take the mode region"); facets left out in `vector`; vertices held short. It refuses when every face lies along
   the direction and when a closed input does not stay closed. Tooltips, node tests for each warning, the smoke test's extrude
   section. `doc/erhe/geometry.md` "Extruding facets" and a new "Extrude limit", `doc/editor/geometry_nodes.md`,
   `doc/editor/mesh_modeling.md` (the tool has no limit), `CHANGELOG.md`; this page reduced to results, cases and decisions; the
   final pass (both deviceless suites, the smoke test, `ctest`).

Harness: every step by one Fable coder, fresh context, this plan and `test_extrude_cases.cpp` as the brief; the orchestrator reads
each diff and runs section 7 before the commit. A Fable review at medium effort after step 3.

## 6. Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| A face sunk straight down a neighbour that is square to it (the whole top of a box); out of a fold that turns in, beside the face taken; a direction that leans into a neighbour | the wall lies flat on the neighbour, which is not cut: a rim without thickness. Cutting it is a new topology (decision 6) | closed, right volume, looks right; `turned_wall_count` and the node's warning |
| A face sunk under a neighbour at less than 90 degrees (an overhang, the side of a frustum) | the pit leaves the solid at once: no distance is right | the wall goes through the neighbour; the same warning |
| Individual: two faces of a fold sunk, or out of a fold that turns in; pieces divided by a sharp flat edge (B5) | the two prisms overlap or touch at any distance; uniting them is Boolean's work | walls cross or lie back to back; the same warning, which names the mode region |
| The outline crosses a fold whose neighbour is not square to it (C3) | no single vertex keeps both walls planar | the two walls at each end are bent (0.055 at 0.25 on a hexagon); no warning (decision 7) |
| Four or more planes at a vertex without a common point (a pyramid over a 2 x 1 rectangle: off by 0.05 to 0.07 at 0.25) | none exists | the best fit, as today |
| Two pits of one extrude that meet edge against edge at a skew angle; faces that meet another part outward | section 4 | not detected; `mesh_report` or `mesh_boolean` after the node |
| Over the room of moved facets that are thin pieces of a face | the limit sees facets, as the inset's | clamped at the room of the pieces, with the warning |
| Distance 0; normals that cancel; an edge of four faces; non-planar n-gons | by definition, or garbage in | as today: the node refuses 0 and counts vertices that stay |

## 7. What stays bit for bit, and the proof

Unchanged by construction: `detach_facets_with_walls()` for `vertex`, `fan` and `none` (the mesh tool, which has no individual
mode and no limit), `shell()` and `mirror()`. `extrude_faces()` with default options keeps positions and facets where no two
facets taken in `individual` share a flat edge without sharpness, no fold is under 11.5 degrees and no face taken in `vector` lies
along the direction; corner attributes besides where no moved facet changes its shape (every `individual` and `vector` result, flat
regions); wall texture coordinates are equal to 1e-6 there (another edge measures them). Steps 2 and 3 are behind an option whose
default is today's.

Proof, run by the orchestrator after every step: `extrude_probe`, a throw-away program built twice (the head and the working tree,
as `inset_probe` was) that writes positions with `%a`, facets, corner attributes, tags, sharpness and the result lists of: the
cases A, C1, E1 - E4, S1 of this file, the meshes of `test_extrude_faces.cpp`, box, sphere, torus, cone and Conway results with
random facet sets (fixed seed), three modes, distances of both signs; `detach_facets_with_walls()` with each sharing; `shell()` and
`mirror()` on the same meshes. Equal, but for the wall texture coordinates (1e-6) and the sets named above, which are read.
`Extrude_faces.*`, `Shell.*`, `Mirror.*` unchanged and green; after step 2 `InsetCases.*`, `BevelCases.*` too.

## 8. Decisions

Taken as recommended, for the user's review:

1. `individual` takes flat faces for every caller, with no option, as bevel and inset do; a sharpness on a flat edge divides a face.
   The mesh tool has no individual mode and does not change.
2. The miter is exact up to 1000 distances instead of 10.
3. In `vector` a face along the direction stays, and the node refuses when all do.
4. Textures keep their size on faces that change shape and on walls (today they stretch).
5. Over the room of the moved facets the node clamps, welds and warns; the mesh tool does not, since it drags at fixed topology.
6. A wall that lies on its neighbour or goes through it is counted and warned of, also for the whole top of a box sunk; the
   neighbours are not shortened.
7. Bent walls where the outline crosses a fold get no warning and no second vertex.
8. Sunk faces have a reach, exact against everything that stays; the node stops at 0.999 of it, so the
   solid stays sound (a hole through it is Boolean's work). Outward contacts are not looked for.
