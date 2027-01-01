# Bevel on triangulated and crowded corners

Status: in progress

> The repair of `bevel_edges()` is built (1bfae3171 to 07f03dc91) and waits for the user's review of its decisions. Part of
> [regions_tags_selections.md](regions_tags_selections.md). How it works: `doc/erhe/geometry.md` "Bevel edges" to "Dividing concave
> facets". This page keeps what a right result is, the cases of the tests, what is left out, and the decisions.

## What a right result is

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
6. The topology does not depend on the amount below the limit, and every new vertex is at its bevelled
   vertex plus amount * direction (the mesh tool builds at amount 0 and drags; `doc/editor/mesh_modeling.md`
   "Topology step", "Slide").
7. The solid of the result does not depend on how the faces were divided (n-gon, fan, grid): cases B and C4 / C5 compare
   against the n-gon solid.

The checks of `test_bevel_cases.cpp` are these: `check_closed` (every edge twice, opposite), `check_facets` (no repeated
vertex, no zero edge or area, planar, not self-crossing), `check_source_planes` (3: plane, side, texture coordinates, by
one tag per source plane), `check_bevel_tags` (4), `check_convex` and `check_inside_convex` (5), `check_offset` (2),
volumes by formula, and H1 for 6.

## Cases

The tests of `src/erhe/geometry/test/test_bevel_cases.cpp`; those found later (C9 and on, E3 - E5) and the ones of the review
(`test_bevel_review.cpp`) say in their comment what was wrong. B13 alone is `DISABLED_`: it needs events.

| Case | Situation | Right result |
| --- | --- | --- |
| A1 - A8 | box, hexagon and L prisms with n-gon caps: uprights, rim, both, one upright, width type, segments 4 with profile 0 / 0.5 / 1 | by formula; the reference set |
| B1 | rim, flat edge on the bisector (square, fan caps) | solid of A2 |
| B2 | rim, flat edge off the bisector (3 x 1 box, fan caps), slide on | solid of the n-gon box, even width |
| B3 | rim, 1 and 3 flat edges at a vertex (hexagon fan) | same |
| B4 | uprights end at 1 - 3 flat edges (fan and centre caps) | cap loses the corner triangle; nothing of the cap tagged `bevel` |
| B5 | rim + uprights, fan caps (3 bevelled + flat edges at a vertex) | solid of A3 |
| B6 | ring prism (hole), rims of top by tag, flat edge per rim vertex (script x2) | even bevels, volume by formula |
| B7 | collinear vertex with a flat edge (T vertex) in a bevelled edge | bevel runs through |
| B8 | collinear vertex with two edges only in a bevelled edge | bevel runs through |
| B9 | bevel ends mid-crease at a T vertex | a choice (decision 4); sound |
| B10 | bevel ends mid-crease at a two-edge vertex | a choice (decision 4) |
| B11 | two tags across a flat edge of the top (`foot` / `leg`) | solid of A2, each piece keeps its tag and area |
| B12 | box of 0.5 grids (collinear rim vertices, flat vertices inside), 0.1 and 0.3 | solids of A1 / A2 |
| B13 | the same at 0.6 (past a grid line, inside the face) | solid of the plain box; needs events (see below) |
| C1 | pyramid apex (4 sharp edges): 1, 2 adjacent, 2 opposite, 3, 4 bevelled | planar faces, inside |
| C2 | frustum corner, 2 rim edges, unequal slopes | slide: source faces planar, widths give. No slide: decision 3 |
| C3 | tetrahedron all edges; 4 degree roof ridge; offset and width | sound, convex |
| C4 | box of triangles: rim, uprights, all | solids of the plain box |
| C5 | L prism, caps as two quads (flat edge ends at the reflex vertex) | solids of A5 / A6 |
| C6 | rim edge(s) ending at the reflex vertex of the L | ends in the next side's plane (which runs on into the solid) |
| C7 | L prism rim + uprights, n-gon and fan | sound, even |
| C8 | blade (7 degree edge), offset and width | sound; width clamps at 5 amounts (documented) |
| D1 | segments 4, bevel ends at flat edges | profile in the cap's plane; no cap piece tagged `bevel` |
| D2 | segments 3 on a rim with flat edges | volume of the n-gon case |
| E1 | amounts at and above the room (slab, narrow top, hexagon uprights at 0.5 and 0.7) | a choice (decision 5); never zero-area, flipped or crossed facets |
| E2 | short edge beside the bevelled one (0.1 wide side, amount 0.25) | same |
| F1 | uprights, then rim: `between(top, side)` (x3 d) and tag `top` (x4); n-gon and fan caps | convex, inside |
| F2 | the same with a hole (x4 "hole") | sound |
| G1, G2 | open box (rim skipped, upright ends at the boundary); two boxes sharing an edge | skipped edges reported, rest sound |
| G3 | open box of triangles | solid of G1 |
| H1 | amount 0 against 0.05: same facets, vertex = place + amount * direction | holds |

## Out of scope, and what the user sees

| Situation | Why no full answer | What happens |
|---|---|---|
| Amount past the limit but inside the face (B13, F1 `between`, a rim closer to a hole than two widths) | the right solid needs edges and points to vanish as the width grows (events): topology by amount, against result 6 | clamped to the limit with a warning. Events are a later plan, for the node only |
| Bevel ends in the middle of a straight crease (B9, B10) | constant width needs a face with an inward corner; convex faces need a taper | decision 4 |
| One sharp edge between two bevelled ones, slopes unequal (C2) | no point on the edge is at the amount from both | slide: planar, widths give; no slide: decision 3 |
| Boundary, non-manifold edge, vertex that is not one fan (G1, G2) | no two faces to offset into | skipped, counted in the node's warning (as today) |
| A selected flat edge, a vertex flat all around | only the tool can select it | it is bevelled as any edge |
| Bevels that meet across the solid (a wall thinner than two offsets on unrelated faces) | needs a whole-mesh intersection test | not detected; `mesh_report` after the node is the check |
| Profile 1, non-planar source n-gons, coincident vertices | by definition / garbage in | as today |

What is left besides: places where two bevels end up to about one percent apart still give a thin triangle, whose edges a following
bevel can take only narrowly; the limit depends on how a face is divided (down to two thirds), the solid does not.

## Decisions

Taken by the orchestrator as recommended, for the user's review:

1. Flat edges are inside a face for every caller, the mesh tool too, with no option: a tool on a triangulated mesh is as wrong as the
   node (C4), and the selection rules already say that a flat edge is no edge.
2. The planar corners are an option that the node uses; the mesh tool keeps the single vertex, which looks better on
   smooth quad meshes.
3. No loop slide at one sharp edge: two vertices and a triangle in the plane of one of the two bevels, so that planes and widths are exact.
4. A bevel that ends in the middle of a straight crease has the hip end of B9.
5. Over the limit the node clamps the width and warns, so that a dragged number keeps giving a mesh.
6. Steps 2 and 3 change the results of every caller where they were wrong (attributes of C6) or missing (skipped edges of B8).
7. In the geometry graph new facets get their tag also on a mesh without tags (`Tag_new_facets_scope`); the mesh tools and the C++ kit builders keep their bytes.
8. Two places within 0.1 degrees of turn are one vertex, so a bevel facet is out of its plane by at most that, and its width off by at most one percent.
