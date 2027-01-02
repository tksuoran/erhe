# Round corners between bevels

Status: in progress

> Built, for the Bevel tool, `bevel_mesh_edges` and the Bevel Edges node: `doc/erhe/geometry.md` "Round corners" has the rules,
> `src/erhe/geometry/test/test_bevel_round_corner.cpp` the cases (R1 - R8), `scripts/mesh_modeling_verify.py` section
> `bevel_corner` the tool. This page keeps the decisions and what is left. Part of `doc/plans/mesh_modeling.md` section 3.2.

## Decisions for the user's review

- A setting of the bevel, sharp by default, also in the node, so that graphs keep their result.
- Spread is a ratio to the amount, not a length as in Blender: every new vertex stays linear in the amount, which the live drag
  and the limit rest on. The default 1 halves the amount that an edge with a round corner at both ends has room for.
- The join is a fillet of the crease by a formula, not a subdivision scheme as in Blender: it is tangent to both strips and
  the face, and its quads are flat.
- Corners that turn by less than 30 degrees stay sharp, so that the rim of a cylinder does not get a patch at every side.
- With round corners the strips of a corner of three bevels end in a plane across their edge, so the corner is a sphere.

## Left

- Review by Fable (medium effort) before a push, as one unit: the library, its tests, the tool and the node.
- A choice per corner; a second radius down the third edge; a round join of two bevels that share no face.
- A grid for four and more bevels at a vertex, and for three that do not turn the same way.
- Settings panel (`doc/editor/mesh_modeling.md`): a slide and a loop cut that can be changed after their end.
