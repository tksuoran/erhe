# Extrude Faces with `cut`: faces that move into the solid take their swept volume out of it

Status: in progress

> Plan. The cases of an optional `cut` of `extrude_faces()` and of the Extrude Faces node, what the Boolean of today does on
> them, the approach, and the steps. Extends `doc/erhe/geometry.md` "Extruding facets" and "Extrude limit" and
> `doc/editor/geometry_nodes.md`; the sister of [extrude_faces.md](extrude_faces.md), whose decisions 6 and 8 it takes up.

The user (2027-01-01): a "cut" option of the Extrude Faces node, a Boolean, off by default ("Proceed as recommended"). Without
`cut` nothing changes, bit for bit.

The cases are tests in `src/erhe/geometry/test/test_cut_cases.cpp` (26 cases, each as built and turned off the axes: 52 tests).
Until step 1 its `cut_extrude()` composes `extrude_faces()` and `difference()`, which is what a user can do today with two
nodes: 12 of 52 pass. A throw-away prototype of the approach of section 4 passes 46; the other 6 need the library (section 2).

## 1. What a right result is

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

## 2. Cases

"Today" is the composition with `difference()`, "proto" the prototype; each as built / turned. `tags`: closed and the
right volume, but tags blended over flat faces. `skin`: leftovers of surfaces that met (slivers, skins, open edges).

| Case | Situation | Right result | Today | Proto |
|---|---|---|---|---|
| A1 | a panel of a box of 2 sunk 3 | a hole through, volume 6; the far panel of the same outline goes whole | tags / skin | ok / ok |
| A2 | a pocket sunk 0.75 into a tunnel; two of its sides in the planes of tunnel sides | opens into it, 5.5; its floor is gone | the tag selects the whole side: 3.5 / skin | ok / ok |
| A3 | a pocket into an older pit made with walls | a way through from side to side, 6.375; the floor outside the pit stays | ok / skin | ok / ok |
| A4, A5 | the whole top sunk 0.5 (level with an edge of the sides) and 0.25 | a lower box, no wall left, shorter sides | tags / skin of 2.7 area | ok / ok |
| A6 | two pits of one extrude that meet | joined, 6.25 | open, 6.5: one operand keeps what two sweeps share | ok / ok |
| A7 | as A6 on two sides of a hexagon (edge against edge, which the reach does not see) | joined | open | ok / ok |
| B1, B2 | top and one side of a box, `individual` and `region`, sunk 0.5 | the box 1.5 x 2 x 1.5 | B1 open, 5; B2 ok / skin | ok / ok |
| B3 | `vector`, a panel along a leaning direction, 3 | a leaning hole, 6 | tags / skin | ok / ok |
| B4 | `vector`, the top out and a side in, joined | the solid of the walls, 8 | ok / skin | ok / ok |
| B5 | `vector` straight down, top and bottom | the box, lower by the distance | ok / skin | ok / ok |
| B6 | 36 pits of one extrude that do not meet, through | 36 holes | ok / skin | ok / ok |
| C1 | the floor lands exactly on the far side (2) | a hole, no skin | ok / skin | ok / ok |
| C2 | the floor lands exactly on a tunnel wall | opens | as A2 | ok / ok |
| C3 | the floor lands level with the floor of a pit beside it | one pit, the wall between gone | ok / open | ok / ok |
| D1 | the sweep leaves the solid and enters it again (a U) | a window through one arm, a pocket in the other, 7.25 | ok / skin | ok / ok |
| D2 | a concave set (three cells as an L) through | an L hole | ok / skin | ok / ok |
| D3 | the inner sides of an L sunk as a region (every wall on a cap or an arm end) | thinner arms, 3.5 | ok / skin | ok / ok |
| D4 | all faces of a box sunk 0.5 | the smaller box of today | ok / ok | ok / ok |
| F1, F2 | the faces of A1 and A4: counts, all quads, tags, textures | 24 quads; 6 quads | 32 and 12 triangles, no texture | ok / ok |
| F3 | a pocket that reaches nothing | today's mesh to the bit | triangles | ok / ok |
| F4 | material slots and sharpness through A5 | rule 2 | none survive | not built |
| E1 | a mesh without a bottom | the result without `cut`, and the node says so | empty mesh | not built |
| E2 | all faces of a box sunk past the room (1.5) | stops just short, as without `cut` | garbage | not built |

Chained nodes are A2, A3 and C2. Placements: the turned column is one turn about (1, 2, 3) and a move of 13. At 64 random
turns with moves of up to 20 the prototype leaves leftovers in 38 of 1472 runs (2.6 %; 1 % with ten times the weld
distance), all closed but one: D3 15, C2 9, A2 5, B6 3, four others 6, and F1 has a face in pieces in 21. Section 7 has the causes.

## 3. What the Boolean of today does (measured)

- **Faces.** `simplify_coplanar_facets()` joins every flat group of the whole mesh and triangulates it anew: A1 turns 22
  facets into 32 triangles, a box of 10,086 quads with a block of 441 sunk into 28 triangles. Panels, grids and rims are gone,
  also far from the cut.
- **Attributes.** None survive: no texture coordinates (96 of 96 corners), no colours, no `kit_slot`, no sharpness, no
  corner normals.
- **Tags.** `Coplanar_tag_carry` gives a new triangle the tags of all it covers: each side of the box has `p1` and `s1` on
  all its area, so a later `select_tag` of the panel takes the whole side (A2: volume 3.5 for 5.5). Walls and floor have
  `seam` beside their own.
- **Coplanar faces.** With planes that are exact in float (box-aligned solids, prisms along an axis) the mouth, a floor on
  the far side and sides in one plane are right: exact arithmetic, 11 of 20 solids as built. Turned off the axes the same
  contacts are off by the rounding of float, and every one leaves slivers, doubled vertices or a skin: the whole top sunk
  leaves the old sides standing as a skin of 2.7 area, and 19 of 20 turned solids fail.
- **One operand.** Sweeps that overlap in one mesh (A6, A7, B1) keep their common part: geogram counts inside by parity.
- **Order.** `fast`: 40 runs give 40 meshes; the same set of triangles as built, two sets turned, so the triangulation
  differs too, not only the order. `repeatable`: 1 mesh, at four times the time.
- **Cost** (Debug, 10,086 facets, 441 taken): walls with the clamp 32 to 40 ms; the composition 730 ms `fast`, 2,900 ms
  `repeatable`, with or without tags. geogram's intersection and classification alone, as section 4 calls it: 400 to 430 ms
  for 22,104 triangles.
- **Open meshes.** A box without a bottom and a sheet give an empty mesh, without an error.

## 4. Approaches

**Recommended: geogram's intersection called by `extrude_faces()` itself, with the facet each triangle comes from, and the
faces built again from those origins.** `mesh_boolean`'s code, as the open item says, but not `difference()`:

- **Operands.** The solid is the source with the faces that move out extruded as today. Each set of faces that move in
  joined (one face in `individual`) gives one swept volume: the faces where they are (the cap), today's walls, and the faces
  where the distance puts them (the floor), turned to face out. Each volume is an operand of its own, so that sweeps that
  overlap unite (A6, B1); volumes whose boxes are apart share an operand, since geogram has 31 (B6).
- **The mouth, and everything else of a swept volume that lies on the solid by construction**, is what decides it:
  - The cap is given as the same triangles as the facets of the solid, at the same float places, from one triangulation
    function used for both (and for both ways around). Equal triangles are one facet of two operands to geogram, with no
    arithmetic: the mouth is exact at every placement.
  - A wall that lies on the face beside it (the walls `turned_wall_count` counts as lying on a neighbour, and a wall at an
    edge to a face that moves out, which lies on that face's wall) leans out of the solid through that face: its moved
    corners go out by a margin, each by the least move that keeps the planes of its floor and of the walls that stay. The
    neighbour is then cut by the floor alone, in general position. Without it the lower box of A4 keeps a skin at every
    turned placement. The margin is below the weld distance and above the measured flatness of the face beside (section 7).
  - A floor within the margin of its reach (`get_extrude_reach()`) goes through by the margin: C1 and C2 are holes by rule,
    not by rounding.
- **Origins.** A facet attribute names the source facet, floor or wall of every input triangle; geogram copies it to the
  pieces. `simplify_coplanar_facets()` is not called. A triangle that is in the solid and in a volume is the solid's.
- **Rebuild.** Vertices within the weld distance (1e-5 of the largest coordinate) become one. The triangles of one origin
  joined by edges become one facet where they have one outline; a vertex that is straight in every outline goes; a piece
  with a hole is divided by `triangulate_planar()`. A piece that is its whole origin facet is copied with all it holds
  (rule 3); a cut piece gets its corner values from the linear fit of its origin facet (`Facet_reshaper`), its facet
  attributes, `kit_slot` and tags from the origin, and the sharpness of the source edges its edges lie on. Facets in the
  order of today's result (source facets, a floor in the place of its face, walls), the pieces of one facet and the new
  vertices sorted by place: rule 5 holds with geogram's workers, so no single thread scope and a quarter of the time.
- **Soundness.** The result is checked as `is_sound_weld()` checks a weld. A result that fails is not given: the node
  gives the mesh without `cut` and says why (section 5). The step gates count these (section 6).

Rejected:

- **A documented pair of nodes (`extrude_faces`, then `mesh_boolean`), or the whole as `difference()` inside the node.**
  Section 3: faces, textures, slots and sharpness of the whole mesh are lost, tags blend, turned solids keep skins, and
  overlapping sweeps are wrong. Repairing `difference()` for all its callers (origins, no coplanar merge) is a larger
  change with other users (`mesh_boolean`, kit shapes); the cut needs the origins of its own walls and floors anyway.
- **Cut only where a reach is met, walls otherwise.** The topology would change with the distance at the reach, and the
  reach is blind where the cut is wanted most (A7, bent walls). Rule 4 gives the same faces without it.
- **Own clipping of walls and floor against the solid.** A Boolean of polygons with holes, coplanar cases and tolerance
  of its own: the part geogram does exactly. It would solve the near-coincident contacts of section 7 by plane identity;
  kept as the way out if step 3 does not reach its gate.
- **Shortening the neighbours** (extrude_faces.md, decision 6): right up to the room of the neighbours only.

## 5. What `cut` means

- **Option.** `Extrude_faces_options::inward` (`Extrude_inward::walls`, the default, and `cut`). The node: `cut`, a
  checkbox, false; a file without the key reads false.
- **Room.** Faces that move joined still use each other up: the room is a limit as today, and with `cut` a distance over
  it stops at 0.999 of it and welds nothing (E2). `distance_limit` is then the room alone and `limit_cause` never `reach`.
- **Reach.** No limit: the result names it (`Extrude_faces_result::reach`, infinity without one), and the node shows
  "opens through face 3 of the input at 2" as text, with no warning.
- **Turned walls.** Not counted and not warned of with `cut`: a wall on its neighbour shortens it, a wall through its
  neighbour opens the pit to that side.
- **`vector`.** Faces that move out keep their walls; rule 1. Faces along the direction stay, as today.
- **Outward.** Parts that meet outside the solid still overlap: uniting them stays `mesh_boolean`'s.
- **Not closed, no inside, unsound.** A source that is not closed, or whose result fails the soundness check, gives the
  mesh without `cut` and a warning ("Cut needs a closed mesh", "Cut left faces that lie on each other near face 12: the
  faces are extruded with side faces").
- **Result.** `wall_facets` is the pieces of walls left, `facet_sources` the source facet of every piece, `corner_sources`
  none at a new corner; `moved_vertices` and `move_directions` are empty, since the topology depends on the distance. The
  node's `Made::taken_facets` is the pieces of the floors, empty when they are gone.
- **The editor's Extrude (Group Normal)** drags a fixed topology by `move_directions`, which a cut does not have. Not
  offered there. It would take a rebuild of the mesh at every step of the drag (about ten times the walls) and a selection
  that follows the pieces; a cut at the commit alone would break the rule that a drag shows its result.

## 6. Steps

Each step is one commit by one Fable coder with a fresh context, briefed with this plan, `test_cut_cases.cpp` and the
prototype of the planning session as a reading; it runs its own cases and the sweep, not whole suites. The orchestrator
reads each diff and runs section 7's proof. A Fable review at medium effort after step 3.

1. **Cut in general position.** `erhe_geometry/operation/extrude_cut.hpp` / `.cpp`: operands, cap, origins, the call of
   geogram, the rebuild, order; `Extrude_inward`; `test_cut_cases.cpp` joins the tests with `cut_extrude()` calling the
   option. Green: every case as built but E1 and E2 (their planes are exact); rule 5 by 40 runs in each `Boolean_mode`.
2. **Walls on their neighbours, floors at their reach, the room, open meshes.** The lean, the reach margin,
   `Extrude_faces_result::reach`, E1, E2. Green: all 52, at the one turned placement of the tests.
3. **Near-coincident contacts.** The soundness check and what the sweep still finds (section 7): vertices onto edges within
   the weld distance, faces without volume between them, the margin from the measured flatness. Gate: a sweep test of all
   cases at 64 random placements (fixed seeds) with no unsound result given and at most 1 % of runs falling back to walls;
   the cost line of section 3 measured again.
4. **Node.** The checkbox, texts, warnings, `taken_facets`, shown normals by `corner_sources`; node tests for A1, A4, E1,
   the unsound fallback and a chain with `select_tag`; smoke test section `selection_consumers`; the demonstration
   `selection_extrude.json` gains a fourth solid: a block with a tunnel, a pocket that opens into it and a top sunk to a
   lower block (parameters `depth`, `lower`; author script `scripts/graph_demo_authors/selection_extrude.py`).
5. **Documents and the final pass.** `doc/erhe/geometry.md` (a new "Extrude cut", a row of "Facet tags"),
   `doc/editor/geometry_nodes.md`, `CHANGELOG.md`, the open item removed, this page reduced to results, cases and
   decisions; both deviceless suites, the smoke test, `kit_shape_files_verify.py`, `ctest`.

### Harness

Steps 1 to 4 by Fable, one coder at a time in the main clone (each makes design decisions in geometry); step 5 by the
orchestrator or a Sonnet coder; a scout on Sonnet for call sites. The review after step 3 gets the code and the sweep log,
not this plan's conclusions. Step 3 is the one that can fail its gate: then the orchestrator takes "own clipping" of
section 4 to the user with the sweep figures, and steps 4 and 5 go on with the fallback to walls.

## 7. Risks, and what stays bit for bit

- **Near-coincident contacts** are the risk. Where two planes agree within the rounding of float but not exactly (a turned
  grid whose lines a wall runs along, a pocket flush with a tunnel), geogram sees two planes. The prototype's weld of
  vertices removes most of it; left are a vertex within the weld distance of an edge that does not hold it (A2, C2, B6), and
  an island of 4e-6 area at a corner where two leaning walls meet, which goes with a margin ten times larger: the margin
  has to follow the flatness of the face beside, which is 10 times worse than a rounding of its corners (D3). Level kit
  shapes are built along the axes, where all of it is exact.
- **Cost.** About ten times the walls, on the whole mesh, since geogram classifies closed operands. It is paid only with
  `cut` on.
- **Without `cut`** no code path changes: `extrude_faces()` branches on `inward` after its result is built. Proof:
  `extrude_probe` of extrude_faces.md built at the head and at each step, equal; `ExtrudeCases.*`, `Extrude_faces.*`,
  `UnifyCases.*`, `Selection_consumers.*` unchanged.
- **Out of scope:** uniting outward overlaps; a cut in the mesh tools; repairing `difference()` and `mesh_boolean` (step 5
  writes their loss of faces and attributes and the blended tags into the open items); bent walls and curved faces beyond
  what the cases hold.

## 8. Decisions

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
