# Extrude Faces on divided faces, sharp folds, faces along the direction and too little room

Status: in progress

> The repair of `extrude_faces()` is built (ed10cdba0 to 3ad7b15bc) and waits for the user's review of its decisions. The sister of
> [inset_faces.md](inset_faces.md) and [bevel_edges.md](bevel_edges.md), part of [regions_tags_selections.md](regions_tags_selections.md).
> How it works: `doc/erhe/geometry.md` "Extruding facets", "Walls of detached facets", "Extrude limit"; the node:
> `doc/editor/geometry_nodes.md` "Nodes that change a selection"; the tool: [one_implementation.md](one_implementation.md). This page
> keeps what a right result is, the cases of the tests, what is left out, and the decisions.

## What a right result is

From geometry, independent of how a face is divided into facets:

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
5. The topology does not depend on the distance, and every vertex is at its place plus the distance times its direction (a drag
   builds at distance 0 and writes places). Only the clamp welds.
6. Below the limit no facet is degenerate, crossed or turned over, and nothing goes through the far side of the solid; over it
   the clamp gives the result of the limit, and the caller says so.

The checks: `check_closed`, `check_facets` of the shared header (`solid_case_tools.hpp`); `check_no_crossing`, `check_no_folds` (no
two facets at an edge back to back), `check_not_turned`, `check_walls`, `check_moved_planes` (3, 4), `check_textures` (4), volumes
by formula, `expect_room` (6: sound at 0.98 of the limit, not at 1.02).

## Cases

The tests of `src/erhe/geometry/test/test_extrude_cases.cpp`; those found later (T, L, R) and the ones of the review
(`test_extrude_review.cpp`) say in their comment what was wrong.

| Case | Situation | Right result |
|---|---|---|
| A1 - A6 | one-facet faces: box top in every mode; L and cross tops; a frustum top sunk; top and side of a box as a region; a leaning direction; a top with a hole; two faces that touch in a point | by formula; the reference set |
| B1 | individual, caps as fan and centre triangles (3 x 1, hexagon, L) | walls at the outline of the face only |
| B2 | individual, a top with a hole as quads; a cross as three rectangles, sunk | walls at outline and hole |
| B3 | individual, two tags across a flat edge; two of four squares of one plane | one face, each piece keeps its tag; the face ends with the selection |
| B4 | a grid of 0.5 as the top, both modes | 16 walls |
| B5 | individual, a sharpness on the flat edge | two faces, 8 walls, two of them back to back and counted as turned |
| B6 | individual, top and side of a box, out | a prism on each |
| C1 | the region of A4, every face two triangles | as A4 |
| C2 | region of two faces at an edge of 7 degrees | both planes at the distance (the edge moves 16.4 distances) |
| C3 | the outline crosses a fold whose neighbour is not square to it (hexagon top and one side) | planes at the distance; the walls at the fold's ends are bent (0.055 at 0.25) |
| C4 | textures of the region of A4; of the inner sides of an L at 0.9 of their width | the texture keeps its size on moved facets and walls |
| D1 | vector straight up, top and one side of a box | the side stays: a box higher by the distance, 4 walls |
| D2 | vector in the plane of the only face taken | nothing moves, no wall |
| E1 | room, region out of a fold that turns in (the inner sides of an L, width 1) | 1; volume by formula below it |
| E2 | room, all faces of a box of 2, in | 1 |
| E3 | reach of a sunk panel of a box of 2: straight (2, the bottom), leaning (5 / 6, a side) | same |
| E4 | reach of two panels sunk against each other | 1: they meet halfway |
| E5 | over the room with the clamp (E1 at 1.5) | the result of the room, welded: a box |
| E6 | sunk over the reach with the clamp (E3 at 3) | the floor stops at 0.999 of the reach |
| S1 - S3 | a second extrude; the panel of an inset sunk, and an inset of a moved top; the moved top's rim bevelled; uprights bevelled, then the top out | sound, volumes by formula |
| H1 | distance 0 against 0.25 and 0.5, three modes | same facets, vertices on straight lines |
| T1, T2 | corners moved far outside their facet (16 widths); values that are not linear in the place | a linear texture is exact; a colour stays within those of its facet |
| T3, T4 | normals, tangents, colours; sharpness | moved facets keep them; a wall has its flat normal and the colours of its edge; sharpness goes with the moved edge |
| T5, T6 | two squares of one plane with one between them that is not taken, an edge of three facets, a facet without area; the counts | two faces, no face over the edge, closed; `along_facet_count`, `limited_vertex_count` |
| L1 - L3 | the limit of each sign, what sets none, a mesh far from the origin | one limit per sign at every distance; none by accident |
| L4, L5 | the clamp at the room | welded, order, tags, attributes and sharpness kept, closed; where the weld would leave nothing, 0.999 of the room |
| L6 | turned walls | a count for what no distance makes right; none in ordinary use |
| R1 - R7 | the reach: the far side at its edges; in and out along one direction; faces taken and their walls where the distance puts them; steps and holes; what stays against a floor; sheets and inward facets; the clamp | exact against everything that stays |
| G1, G2 | random regions over folds, random panels sunk into random solids | sound just below the limit, not above it |

## Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| A face sunk straight down a neighbour that is square to it (the whole top of a box); out of a fold that turns in, beside the face taken; a direction that leans into a neighbour | the wall lies flat on the neighbour, which is not cut: a rim without thickness. Shortening the neighbour (Blender's Extrude Manifold) is topology by the sign of the distance and the angle of every neighbour | closed, right volume, looks right; `turned_wall_count` and a warning, nothing stops. Decision 6 |
| A face sunk under a neighbour at less than 90 degrees (an overhang, the side of a frustum) | the pit leaves the solid at once: no distance is right | the wall goes through the neighbour; the same warning |
| Individual: two faces of a fold sunk, or out of a fold that turns in; pieces divided by a sharp flat edge (B5) | the two prisms overlap or touch at any distance; uniting them is Boolean's work | walls cross or lie back to back; the same warning, which names the mode region |
| The outline crosses a fold whose neighbour is not square to it (C3) | no single vertex keeps both walls planar | the two walls at each end are bent, without a warning (decision 7), and what they meet is met late |
| Four or more planes at a vertex without a common point (a pyramid over a 2 x 1 rectangle: off by 0.05 to 0.07 at 0.25) | none exists | the best fit |
| Two pits of one extrude that meet edge against edge at a skew angle | a sweep of two moving segments, which box-aligned solids do not need | not detected: the result goes through itself below the reach; `mesh_report` after the node |
| Faces that meet another part outward | uniting them is Boolean's work | not looked for: the parts overlap; `mesh_boolean` after the node |
| A hole through the solid, a pocket that opens into a tunnel | a new topology | the floor stops at 0.999 of the reach; the node's `cut` ([extrude_cut.md](extrude_cut.md)) makes the hole |
| Over the room of moved facets that are thin pieces of a face | the limit sees facets, as the inset's | clamped at the room of the pieces, with the warning |
| A texture mapping that is not a similarity (stretched along one axis, sheared) | a wall has the scale of its edge in both directions | the texture of a wall is 10 to 30 % off square to its edge |
| Distance 0; normals that cancel; an edge of four faces; non-planar n-gons | by definition, or garbage in | the node refuses 0 and counts vertices that stay |

What is left besides: about 2 % of random curved or slanted shapes are unsound right at the limit (sound at 0.98 of it); a corner
that reaches an edge close to its end leaves an edge under 1e-4 of the size after a clamp (0.5 % of random regions).

## Decisions

Taken by the orchestrator as recommended, for the user's review:

1. `individual` takes flat faces for every caller, with no option, as bevel and inset do; a sharpness on a flat edge divides a face.
2. The miter is exact up to 1000 distances instead of 10.
3. In `vector` a face along the direction stays, and the node refuses when all do.
4. Textures keep their size on faces that change shape and on walls.
5. Over the room of the moved facets the clamp welds and the node warns. Where the weld would leave no sound mesh (every face of a
   box sunk) it stops at 0.999 of the room instead, so a clamp always gives a closed mesh with facets.
6. A wall that lies on its neighbour or goes through it is counted and warned of, also for the whole top of a box sunk; the
   neighbours are not shortened.
7. Bent walls where the outline crosses a fold get no warning and no second vertex.
8. Sunk faces have a reach, exact against everything that stays; the clamp stops at 0.999 of it, so a thin sound floor is left (a
   hole through the solid is Boolean's work). Outward contacts are not looked for.
