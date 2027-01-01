# Inset Faces on divided faces, sharp corners and too little room

Status: in progress

> The repair of `inset_faces()` is built (248ee420d to 950c3aad3) and waits for the user's review of its decisions. The sister of
> [bevel_edges.md](bevel_edges.md), part of [regions_tags_selections.md](regions_tags_selections.md). How it works:
> `doc/erhe/geometry.md` "Inset", "Inset limit". This page keeps what a right result is, the cases of the tests, what is left out, and
> the decisions.

## What a right result is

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
   depth * depth direction (the mesh tool builds at 0 and drags; `doc/editor/mesh_modeling.md` "Inset"). Only the clamp
   welds.
7. Below the room no facet is degenerate, crossed or turned over; over it the node gives the result of the room and says so.

The checks: `check_closed`, `check_facets`, `check_source_planes` (4) of the shared header, `check_rims` (2, 3, depth),
`check_moved_planes` (5), `tag_area` against `inset_area` (3), `expect_room` (7: sound at 0.98 of the room, unsound at 1.02),
`expect_fixed_topology` (6).

## Cases

The tests of `src/erhe/geometry/test/test_inset_cases.cpp`; those found later (B7, C2, C3, D5 - D7, E5 - E7, F5, F6) and the ones of the
review (`test_inset_review.cpp`) say in their comment what was wrong.

| Case | Situation | Right result |
| --- | --- | --- |
| A1 - A10 | one-facet faces: box, hexagon, L and cross tops in both modes; depth of both signs with and without thickness; two faces of a box (individual, region); outset; open box with boundary on and off; relative and uneven offset; pinch; collinear outline vertex; tags and sharpness | by formula; the reference set |
| B1 | individual, caps as fan and centre triangles (3 x 1, hexagon, L) | rim around the face only |
| B2 | individual, top with a hole as quads; cross as three rectangles | rims at outline and hole only |
| B3 | region, the same divided faces and a grid | as the face as one facet, attributes of the plane |
| B4 | individual, two tags across a flat edge; two of four squares of one plane | one face, each piece keeps its tag; the face ends with the selection |
| B5 | individual, a grid of 0.5 at 0.25 | rim along the outline |
| B6 | region with edge rail, a flat diagonal ends at an outline corner (3 x 1 fan) | a flat edge is no rail |
| C1 | 7 degree corner, both modes | every rim at the thickness |
| D1 | region over a fold of a box, depth alone | both planes move by the depth |
| D2 | the same, every face two triangles | same |
| D3 | region of the top and two sides of a hexagonal prism, depth alone | the vertex of three planes is at the depth from each |
| D4 | outset with depth, box top | the faces taken move (decision 5): a box higher by the depth |
| E1 | room of one-facet faces: 3 x 1 (0.5), L (0.5), a short edge between two 135 degree corners (length / 0.828) | sound below, unsound above |
| E2 | room of divided faces, region: fan, ring of quads (half its width), grid (0.5: the first vertex inside the face, where the face has room for 1) | same |
| E3 | the same, individual | same |
| E4 | over the room (3 x 1 at 0.7) | the result of the room, welded: no top left, closed, no facet without area |
| F1 | outline crosses a fold of the region, one sharp edge between, edge rail (hexagon top and side; outset of a frustum top) | vertex on the fold, faces planar |
| F2 | the same frustum with sides as triangles, edge rail | same: flat edges are no rails |
| F3 (no test) | F1 without edge rail | bent, as the option says (decision 3) |
| F4 (no test) | two sharp edges between (three sides at a pyramid apex) | see below |
| G1 | a face at an edge of four faces | as any face |
| S1 | second inset of the whole top (rim and panel have the tag) | rim along the outline inside the old rim; room = the first thickness |
| S2 | panel of an inset, inset again and sunk (the demonstration graph) | volume by formula |
| S3 | uprights bevelled by 0.05, then the top inset | as any face; room 0.0854 (the short edges) |
| S4 | sides inset, then the top rim bevelled | the bevel of the plain box |
| H1 | thickness and depth 0 against amounts, six option sets | same facets, vertices on their directions |

## Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| Thickness over the room but inside the face (S3, a rounded outline, a grid: E2, a second inset of a whole face: S1) | needs events, or the face divided anew: topology by amount | clamped to the room, with a warning. Decision 1 |
| A concave face divided into thin pieces (ear clipping) | the pieces fold before the face does | the same clamp, at less than the face's room; the editor's own divisions are not of this kind |
| Outline crosses a fold, edge rail off (F3) | the option's meaning | faces bent; the node warns and names edge rail |
| Two or more sharp edges between two outline edges (F4); rail with unequal slopes | no vertex keeps all faces planar; on a rail no point is at the thickness from both edges | one vertex: bent faces and the warning; on a rail the widths are the mean |
| The outline turns back over a fold (both outline edges at a vertex belong to one face left out, at a reflex edge: the top of an L with one side at its reflex corner, C2, C3) | no single vertex is at the thickness from both edges; two vertices would be exact, which is new topology | the vertex moves by (t1 + t2) / (1 - c), c the cosine of the two tangents: the rims narrow to (1 + c) / (1 - c) of the thickness there, to nothing at 270 degrees; faces bend unless the tangents are opposite; counted in `bent_vertices` |
| Four or more planes at a vertex of a region with depth | no common point | the normalized sum, as today |
| Depth past the solid, or into a concave fold until faces meet | a whole-mesh test; a limit in two amounts | not detected; `mesh_report` after the node |
| Relative offset on an outline with vertices in its edges | by definition it reads edge lengths | as today |
| Non-planar n-gons, coincident vertices | garbage in | as today |

What is left besides: two pairs of vertices that meet within 1e-4 of one thickness leave an edge of about 1e-5 of the size after a clamp
(86 of 32 thousand random insets); with a depth over a fold, or where faces bend, the limit is an estimate.

## Decisions

Taken by the orchestrator as recommended, for the user's review:

1. The limit alone, no events. If the warning on bevelled and rounded outlines is met often, events of the first kind follow as a
   step of their own.
2. Flat edges are inside a face for every caller, the mesh tool too, with no option, as in the bevel.
3. Edge rail stays an option with Blender's meaning; it is on in a new node, and the node warns where faces bend without it.
4. The exact miter replaces the clamp at 11.5 degrees for every caller.
5. Depth with outset moves the faces taken, not the rest of the mesh (as Blender does).
6. Over the limit the node clamps, welds and warns; the mesh tool stops its drag at the limit and commits with the clamp
   ([one_implementation.md](one_implementation.md) decisions 5, 7 and 10).
7. Depth has no limit of its own.
8. Where the outline turns back over a fold the rim narrows, and the node warns; no second vertex.
