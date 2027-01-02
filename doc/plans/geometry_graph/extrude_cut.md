# Extrude Faces with `cut`: faces that move into the solid take their swept volume out of it

Status: in progress

> The cut is built (84b41e17a to dccf1bfed) and waits for two things: the check of the part that was written without a review
> ([extrude_cut_check.md](extrude_cut_check.md)), and the user's review of the decisions below. The sister of
> [extrude_faces.md](extrude_faces.md), whose decisions 6 and 8 it takes up. How it works, its limits and its cost:
> `doc/erhe/geometry.md` "Extrude cut"; the node: `doc/editor/geometry_nodes.md` "Nodes that change a selection". This page keeps
> what a right result is, the cases, what was rejected, what is left out, and the decisions.

The user (2027-01-01): a "cut" option of the Extrude Faces node, a Boolean, off by default ("Proceed as recommended").

## What a right result is

1. The solid is the source, plus what the faces that move out sweep (with walls, as today), less what the faces that move
   in sweep. A face moves in where its vertices move against its normal (`region`, `individual`: a distance below 0; `vector`:
   by the side of each face that the direction points to).
2. Every facet of the result lies in a facet of the source (a piece of it, with its tags, slot, colours and the texture of
   its place), in a moved facet (the floor: the tags and attributes of the face taken, where it is now) or in a wall (the
   tag `side` alone, the texture of today's wall). No `seam`, no blended tags.
3. A facet that the cut does not touch is the facet of today's result: same corners, same values, to the bit. A flat face
   keeps its division into facets; nothing is merged. A piece is one facet where it has one outline.
4. A pocket that reaches nothing and has no wall on a neighbour is the result without `cut`, bit for bit (F3).
5. Equal inputs give equal meshes to the bit, in every `Boolean_mode`.
6. Closed stays closed; no facet without area, no two vertices at nearly one place, no two facets back to back.

The checks: `expect_solid` (closed, `check_no_leftovers`, volume, Euler number, the area of each tag), `check_tags`,
`check_textures`, counts, `expect_same` (to the bit), bounds.

## Cases

The tests are `CutCases.*` of `src/erhe/geometry/test/test_cut_cases.cpp`, each as built and turned off the axes, and
`CutSweep.turned_placements`, which runs them at 32 random turns. The S cases are sources of several parts and edges of four facets,
the T cases what the review found; their comments say what was wrong.

| Case | Situation | Right result |
|---|---|---|
| A1 | a panel of a box of 2 sunk 3 | a hole through, volume 6; the far panel of the same outline goes whole |
| A2 | a pocket sunk 0.75 into a tunnel; two of its sides in the planes of tunnel sides | opens into it, 5.5; its floor is gone |
| A3 | a pocket into an older pit made with walls | a way through from side to side, 6.375; the floor outside the pit stays |
| A4, A5 | the whole top sunk 0.5 (level with an edge of the sides) and 0.25 | a lower box, no wall left, shorter sides |
| A6 | two pits of one extrude that meet | joined, 6.25 |
| A7 | as A6 on two sides of a hexagon (edge against edge, which the reach does not see) | joined |
| B1, B2 | top and one side of a box, `individual` and `region`, sunk 0.5 | the box 1.5 x 2 x 1.5 |
| B3 | `vector`, a panel along a leaning direction, 3 | a leaning hole, 6 |
| B4 | `vector`, the top out and a side in, joined | the solid of the walls, 8 |
| B5 | `vector` straight down, top and bottom | the box, lower by the distance |
| B6 | 36 pits of one extrude that do not meet, through | 36 holes |
| C1 | the floor lands exactly on the far side (2) | a hole, no skin |
| C2 | the floor lands exactly on a tunnel wall | opens |
| C3 | the floor lands level with the floor of a pit beside it | one pit, the wall between gone |
| D1 | the sweep leaves the solid and enters it again (a U) | a window through one arm, a pocket in the other, 7.25 |
| D2 | a concave set (three cells as an L) through | an L hole |
| D3 | the inner sides of an L sunk as a region (every wall on a cap or an arm end) | thinner arms, 3.5 |
| D4 | all faces of a box sunk 0.5 | the smaller box of today |
| F1, F2 | the faces of A1 and A4: counts, all quads, tags, textures | 24 quads; 6 quads |
| F3 | a pocket that reaches nothing | today's mesh to the bit |
| F4 | material slots and sharpness through A5 | rule 2 |
| E1 | a mesh without a bottom | the result without `cut`, and the node says so |
| E2 | all faces of a box sunk past the room (1.5) | stops just short, as without `cut` |

## Rejected

- **A documented pair of nodes (`extrude_faces`, then `mesh_boolean`), or the whole as `difference()` inside the node.**
  Faces, textures, slots and sharpness of the whole mesh are lost, tags blend, turned solids keep skins, and
  overlapping sweeps are wrong. Repairing `difference()` for all its callers (origins, no coplanar merge) is a larger
  change with other users (`mesh_boolean`, kit shapes); the cut needs the origins of its own walls and floors anyway.
- **Cut only where a reach is met, walls otherwise.** The topology would change with the distance at the reach, and the
  reach is blind where the cut is wanted most (A7, bent walls). Rule 4 gives the same faces without it.
- **Own clipping of walls and floor against the solid.** A Boolean of polygons with holes, coplanar cases and tolerance
  of its own: the part geogram does exactly. The near contacts it would
  solve are solved by the lean and the weld.
- **Shortening the neighbours** (extrude_faces.md, decision 6): right up to the room of the neighbours only.

## Out of scope

- Uniting parts that meet outside the solid (`mesh_boolean` after the node), and a cut in the mesh tools.
- The losses of `difference()` and `mesh_boolean`: they triangulate every flat group of the whole mesh anew, no attribute
  survives, tags blend over flat faces, and a turned solid keeps skins where surfaces meet.
- A cut where the whole solid is far from the origin for its size (`doc/erhe/geometry.md` "Extrude cut", "Far from the origin").

## Decisions

Taken as recommended, for the user's review:

1. `cut` is an option of `extrude_faces()` and a checkbox of the node, not a separate node and not a pair of nodes.
2. It runs geogram's intersection itself and keeps faces, attributes, tags and order by origins; `difference()` and
   `mesh_boolean` stay as they are.
3. With `cut` the Boolean always runs; a pocket that reaches nothing comes out as today's mesh by rule 4, not by a test
   that skips the cut.
4. The room stays a limit; the reach is reported, not warned of; turned walls give no warning.
5. A floor at its reach goes through. A floor level with another floor joins it.
6. Faces that move out keep walls, also in one extrude with faces that move in.
7. An open source, and a result that is not sound, give the mesh without `cut` and a warning.
8. Not offered in the editor's Extrude (Group Normal).
9. The cost on the whole mesh is accepted, since it is paid with `cut` on alone; no skip for pockets that reach nothing.
10. (Opus, after the review) The coordinates given to Geogram are put on a grid of 30 bits over the largest one.
11. (Opus) A wall on its neighbour leans out by 0.1 of the weld distance; what the cut leaves closer than 10 weld distances, or than
    half the height of its lowest wall where that is less, is a fault and gives the walls.
12. (Opus) A part inside another that faces out as it does is refused where the cut meets it, instead of being made a hole.
13. (Opus) In `individual`, faces beside each other that move to one place are one volume without the walls between them.
