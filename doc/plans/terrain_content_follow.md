# Terrain: content follows the sculpted height

Status: in progress

Requirements questions and a design proposal for content that stands on a
terrain and follows it when the height under it is sculpted. The document
extends `doc/plans/terrain.md` (G7, T8, "Ready to work on"),
`doc/plans/terrain_design_2_3.md` (E2, E3, "Rulings on increments 2 and
3"), `doc/plans/level_kit_surface_attachment.md` (S-numbers) and
`doc/editor/terrain.md` "Content on the terrain". The user promoted the
item on 2026-11-29: "Content placed on a terrain follows the terrain when
the height under it is sculpted". The build order is written after the
user's answers to "Questions for the user".

## What exists

- Nothing records a terrain as a support: `Level_kits::find_surface_support()`
  accepts a kit piece or a kit layout's generated mesh, and a chunk takes no
  child. A kit piece, a Brush tool shape and a foliage item (one node each,
  no instances) placed on a terrain are world-space nodes under the scene
  root; a navigation seed is a flagged node. A sculpt stroke, a region
  remove, a resample and a move of the terrain leave all of them at their
  world poses; a height change makes the navigation mesh stale.
- Dynamic bodies follow by the lift rule of `doc/editor/terrain.md`
  "Collision" at every collision build (a stroke's end, its undo and redo,
  region operations, a resample); the lift is physics state, recomputed at
  each side and in no undo entry. A lowered or removed surface wakes them.
- `Terrain_stroke::end()` runs one `Terrain_stroke_operation` in the
  stroke's live edit; its record holds both sides of the changed 32 x 32
  sample tiles. Height reads: `Terrain::get_world_height()`,
  `get_world_normal()`, `intersect_world_ray()` (MCP `terrain_get_height`,
  `terrain_raycast`).

## Terms

- Standing content: a node the follow rule of the ruled option moves.
- Rise: the terrain's height after a change minus its height before it, at
  one horizontal position; negative where the ground was lowered.

## Design options

### A The terrain as a support of surface attachment records

The content node carries a record naming the terrain, with its rest point
in the terrain's local (x, z), its height offset and the snap's `orient`
and `rest`. A height change rests every recorded node again.

- Takes: a second record form, since S1.2 makes a record active only under
  the parent it names and a terrain takes no child (`terrain_child_refusal()`),
  and since `target` is a glTF uid while a terrain is `session_only` and
  named by its storage id; a write of the record in every path that snaps
  (Brush tool, Transform tool release, `snap_to_surface()`, foliage
  strokes, MCP, Replace); copy, paste, save and load rules; a status and a
  Properties row; a Detach.
- Gives: an exact answer to "is this on the terrain", the tilt of an
  oriented piece onto the new normal (the record knows `orient`), a kept
  offset, and a base for carrying content with a moved terrain.
- Costs: content placed before the feature has no record and stays until
  it is snapped again or a one-time adoption pass writes records; foliage
  adds one record per item (1,000 at the working size of
  `doc/plans/foliage_paint_tool.md` F12.1); T3 of the attachment plan
  ("content that is no kit piece is not a support now") is reopened; a
  Brush tool shape that is no kit piece needs a record property of its own.

### B A derived follow at the change, without records

At a stroke's end the scene's nodes are tested against the stroke's
record: a node whose origin lies over a changed sample and that stood on
the surface before the stroke moves along the terrain's up axis by the
rise under its origin. The moves are `Node_transform_operation`s executed
with the stroke's live edit token before `end_live_edit()`, so the stroke
and the moves are one undo entry and undo and redo replay stored poses.

- Takes: a read of a before height from the record (an accessor on
  `erhe::terrain::Tile_record`; a sample outside the record reads the
  present height), one walk over the scene's nodes at the stroke's end, a
  standing test (F3), the kit follow operation at the entry's end as every
  node move has it (F9).
- Gives: content placed before the feature follows like new content;
  floated or sunk content keeps its offset, since it moves by the rise;
  no new saved state, no placement path changes.
- Costs: "stood on the surface" is a judgement by position, so a mesh that
  happens to cross the surface under its origin follows too (the opt-out
  of F8 answers it); a wide piece moves by the rise under its origin
  alone; tilt has no recorded intent to read (F4).
- Scale: the walk reads each node's world bounds and, for the nodes over
  the record's bounds, two heights; the cost for a scene of some thousand
  nodes is an estimate to measure in the first step. The foliage index's
  box query narrows foliage only, so the walk covers every node anyway.

### C Parenting content under the terrain

Content becomes a child of the terrain item or of a chunk.

- A child of a terrain moves with a moved terrain and nothing else: the
  scene graph carries no height change, so a sculpt stroke still needs A
  or B.
- It breaks the sealed unit of `doc/editor/terrain.md` "Structure": the
  terrain is `session_only`, so its subtree is left out of the scene file
  and the content would not be saved; chunks are replaced by a resample
  and removed with a region, taking their children; delete of the terrain
  keeps its subtree, so the content would leave with it; `copy_refusal()`
  refuses an item whose subtree holds a part; `get_selectable()` resolves
  below a terrain to the terrain. G7 states the terrain holds no content.

### Points every option answers

- Orientation: upright (the pose's rotation kept) or tilted to the new
  normal as Snap To Surface orients. A knows which pieces were oriented; B
  can only compare the node's up axis with the old normal.
- Live or at the end: the collision surface and the body lift follow at
  the stroke's end (E2). Following per dab moves nodes on every frame of a
  drag (transform observers, the foliage index queue, raytrace instances)
  and needs the cancel to put them back.
- Undo and redo: stored poses in the stroke's entry are exact and cost one
  transform pair per moved node; recomputing at undo needs the same
  candidate set on both sides and gives the same result only while the
  rule is a pure rise.
- Chains: a node below a node that follows rides the scene graph (S3.1),
  so the walk tests a node and descends only where the node does not
  follow. A crate on a table on the terrain rides the table.
- Physics: a node with a dynamic body is moved by the lift rule and by
  the simulation alone; a node with a static or kinematic body follows as
  a node and its body with it.

## Recommendation

Option B, at the stroke's end, upright, with stored poses. It is the
smallest thing that makes the promoted sentence true: no record format,
no change to a placement path, no saved state, and content already
standing on a terrain follows. Its weakness, the judgement by position,
is what F3 and F8 rule on, and option A remains the growth path when the
user asks for tilt or for exact membership.

The first increment:

- A height stroke's end (the Terrain tool's release and MCP
  `terrain_stroke`) moves the standing content of F1 - F3 by the rise
  under each node's origin, in the stroke's undo entry; undo and redo put
  the stored poses back with the heights. A cancelled stroke moves
  nothing, since nothing moved during it.
- The Terrain tool's Tool Properties gain the switch Move Content, on by
  default; `terrain_stroke` takes `move_content` and replies with the
  moved node count.
- User test, windowed: place a kit crate, a Brush tool shape and painted
  foliage on a terrain, a vase on a table on the terrain, a rock sunk a
  little into the ground, a lamp hovering 3 m above it and a dynamic box
  with physics on. Raise, lower, smooth and flatten under them: at each
  release the crate, the shape, the foliage, the table with its vase and
  the rock stand as before relative to the ground, the lamp stays, the
  box rests on the new surface as it does today. Undo and redo each
  stroke. Switch Move Content off and sculpt: the content stays.

## Questions for the user

- F1 Which content follows.
  - a: kit pieces and foliage items.
  - b: every content mesh node (kit pieces, foliage, Brush tool shapes,
    imported meshes).
  - c: every node, also empties, lights, cameras and navigation seeds.
  - Recommended: b. One rule for everything the placement tools put on a
    terrain, and a mesh has the bounds the standing test of F3 reads.
- F2 Which content counts as on the terrain.
  - a: content standing on it by position at the stroke's begin, whenever
    and however it was placed.
  - b: content attached from now on by a snap or a placement on the
    terrain (a record, option A); existing content joins when it is
    snapped again.
  - c: b plus a one-time adoption of the content standing on a terrain
    when a scene opens.
  - Recommended: a. The terrains the user has built on already follow, and
    nothing new is saved.
- F3 What "standing" means under F2 a.
  - a: the surface under the node's origin, before the stroke, lies
    within the node's world bounds in height, grown by 0.1 m: content
    resting on the ground or sunk into it follows, content floating clear
    of it stays.
  - b: the node's origin is within 0.1 m of that surface: only content
    whose origin is its base follows.
  - c: any node over the changed samples and above the surface follows,
    at any height.
  - Recommended: a. Kit shapes and foliage rest by their base, sunk rocks
    and roots keep following, and a bridge or a lamp above the ground
    stays.
- F4 Upright or tilted.
  - a: height only; the rotation is kept.
  - b: content turned onto the surface at placement turns onto the new
    normal; upright content stays upright (needs the record of option A).
  - c: all following content turns by the change of the normal.
  - Recommended: a. Trees, crates and walls stay upright under a sculpt,
    and b is the reason to grow into option A later.
- F5 Live or at the stroke's end.
  - a: at the release, with the collision surface and the body lift.
  - b: at each dab, during the drag.
  - Recommended: a. One code path for the tool and MCP, a cancel with
    nothing to put back, and the same moment the bodies follow.
- F6 A terrain moved with the transform tool.
  - a: the content stays in the world, as ruled for foliage on
    2026-11-29; following covers height changes.
  - b: the standing content moves with the terrain at the release, in the
    move's undo entry.
  - c: as b, and live during the drag.
  - Recommended: a for the first increment, b as the next step when asked.
    The promoted sentence names sculpting, and a move goes through the
    Transform tool's own entry and previews.
- F7 A removed region under content.
  - a: the content stays at its pose; undo of the remove puts the ground
    back under it.
  - b: the content over the region is removed in the remove's undo entry
    and comes back with its undo.
  - c: the content drops to the next terrain surface or support below it.
  - Recommended: a. A region remove is a data edit of the terrain, and
    authored content leaves the scene only by the author's own delete.
- F8 The way to keep one item from following.
  - a: the Move Content switch of the Terrain tool (all content, per
    stroke) and the item's existing Y translation lock
    (`Item_flags::lock_translation_y`) per item.
  - b: a new per item flag with a Properties row, saved with the node.
  - c: the tool switch alone.
  - Recommended: a. The lock flag exists and already means "this stays
    where it is" to the transform tools; whether Properties shows it or
    only MCP `lock_items` sets it is checked in the first step.
- F9 Kit pieces joined by connectors over a sculpted area.
  - a: a piece that follows a connector join is placed by its join; the
    pieces no join places follow the ground, and the entry ends with the
    existing `Kit_attachment_follow_operation`, so a row of walls moves
    with its first wall.
  - b: every piece follows the ground under its own origin, and a join
    that no longer holds is detached with its info line.
  - Recommended: a. It is the rule every other move of a piece follows,
    and a sculpt stroke keeps the author's joins.
- F10 Kit layout nodes on a terrain.
  - a: a kit layout node and its elements stay in the first increment;
    the author regenerates the layout, which snaps its elements again
    (S2.6).
  - b: a surface-snapped layout over the changed samples regenerates at
    the stroke's end, in the stroke's entry.
  - c: the layout node moves as one node by the rise under its origin.
  - Recommended: a now and b next. A layout spans more ground than one
    rise describes, and b reuses the generation that already snaps each
    element.

## Rulings

User, 2026-11-30: "Work independently, i'll review later". The questions
are therefore answered with the recommendations, each open to the user's
review: F1 b, F2 a, F3 a, F4 a, F5 a, F6 a, F7 a, F8 a, F9 a, F10 a. The
mechanism is option B.

## Build order

One step is one commit and one coder brief; a step runs its own test
cases and verify group only.

Step 1 is built (`doc/editor/terrain.md` "Following a height stroke"). As
built, where it adds to the rulings:

- F9 a: the pieces joined by connector records, transitively, are one
  unit that moves rigidly by the rise under its root, the piece no join
  places (of several, the lowest item id). A raise under a middle piece
  alone moves nothing and buries that piece by the rise. The author's own
  vertical move of one joined wall still parts the joins (the wall fit).
- F8 a: `lock_translation_y` and `lock_edit` each keep the node itself
  where it is; the walk still tests its children. Properties shows the Y
  lock under Channel Locks.
- A prefab instance follows as one node by the rise under its carrier's
  origin; no sealed part moves on its own.
- Measured in a scene of 2,156 nodes: the walk 1.4 to 2.1 ms, the moves
  of 42 nodes 1.2 to 1.9 ms.

Whole suites at e3be6088e (2026-11-30, the headless Vulkan Release
tree): the build of every target clean; `ctest` without the gpu and
editor labels 3267 of 3267, `-L editor` 109 of 109, `-L gpu` 4 of 5 (the
known RADV failure); `scripts/terrain_verify.py` whole 710 of 710; the
other verify scripts pass but the known failures of
`doc/plans/open_items.md` "Verify scripts"; Box3D physics tests 117 of
117 and the collision and follow groups 95 of 95; a Vulkan validation run
over a textured palette, tint, wetness, macro variation, height blending
on and off and the terrain debug modes: no error.

2. The user's windowed test ("Recommendation") and review of the
   rulings; a fix it leads to runs its own group.

## Later

- Tilt onto the new normal, and exact membership, through records with
  the terrain as a support (option A, F4 b).
- Content carried by a moved terrain (F6 b, c).
- Following at the other height changes: a downsample, a region add over
  standing content, their undo and redo.
- Live following during the drag (F5 b).
- Regeneration of surface-snapped kit layouts over a changed terrain
  (F10 b).
- Navigation seeds, lights, cameras and empties (F1 c).
- A wide piece resting on several points of the ground: a rest by the
  support lines of Snap To Surface in place of the rise under the origin.
- Foliage drawn as instances (`doc/plans/foliage_paint_tool.md` F12.2):
  the follow then moves instance transforms.
