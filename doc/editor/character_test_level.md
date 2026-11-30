# Character test level

Stability: experimental

A level that proves the character controller (`doc/editor/character_controller.md`)
against the real terrain and level kit collision, and the navigation mesh
against the controller (`doc/plans/simple_game.md` R1, R2, R4, R5 and "Test
level"). File: `res/editor/assets/character_test_level/character_test_level.glb`
with its terrain container `character_test_level.glb.erhe_terrain` beside it,
built by `scripts/creations/creation_27_character_test_level.py`. The navigation
mesh lives in the editor asset beside the file, a build product that is not
committed; `scripts/character_verify.py --only-stations` builds it again.

## Layout

`make_level()` of the creation script makes the whole layout from the scene's
navigation agent values (`agent_radius`, `agent_height`, `agent_max_slope`,
`agent_max_climb`, `cell_size`, `cell_height`; `doc/editor/navigation.md`
"Settings"): the terrain heights, the kit pieces, the boxes, the markers and
the `stations` table, which the verify script imports, so the level and its
checks are one definition. The margins around the agent's limits are 5
degrees for slopes and 0.1 m for ledges, ceilings, the narrow doorway and the
slot.

- Terrain (x 0 .. 64 m, z -32 .. 0 m, 0.25 m samples, flat at y = 0): the
  start area at x = 3 and one lane per terrain station toward -Z. Each sample
  height is set exactly by a raise or lower stroke of a 0.1 m hard-edged
  circle brush, one stroke per height, so the ramps are planar.
- Kit area (x -60 .. 0 m): one floor slab with its top at y = 0. Nine
  dead-end lanes 3 m apart (box walls, one back wall), so the only way to each
  lane's goal is through its feature; then the slot, the slide wall, the rock
  and the two push boxes in the open.
- Game content: `Player` at (3, 0, -8), `Bot 1` .. `Bot 3` further down the
  start area, the navigation seed `Navigation Seed` at (3, 0, -4), and the
  pickups `pickup_1` .. `pickup_5` under `Pickups`, 0.5 m above reachable
  goals (the ramp_half plateau, the bowl's bottom, the island behind the
  bridge, the stairs platform and the ledge_low block): each carries the
  `Pickup` group with radius 0.5 m (`doc/editor/game.md` "Pickups") and is a
  yellow icosahedron of radius 0.25 m without a body, flagged `pass_through`
  so it is no navigation input.

Every station walks toward -Z unless its move says otherwise. Values below
are at the default agent (radius 0.3, height 1.8, slope 45, climb 0.4).

| Station | Proves | Geometry | Expected outcome |
|---|---|---|---|
| `ramp_half` | walks up to the slope limit, stays grounded walking down | terrain ramp 22.5 degrees, 2 m onto a plateau | reaches the plateau; walks back down grounded every step |
| `ramp_under` | as `ramp_half` | terrain ramp 40 degrees | as `ramp_half` |
| `ramp_over` | does not walk up steeper ground | terrain ramp 50 degrees | stays at the foot, its feet on the floor (within the characters' 0.02 m contact distance) |
| `ramp_over_slide` | slides down steeper ground | halfway up the 50 degree ramp, no input | slides to the foot and stands there on the ground |
| `bowl` | stays grounded walking down and up | cosine bowl, radius 4 m, steepest 22.5 degrees | crosses through the bottom, grounded every step |
| `ridge` | stays grounded over a crest and down | ridge 1 m high, flanks 22.5 degrees | crosses the crest and walks down the far flank, grounded every step |
| `cliff_wall` | is stopped by a steep terrain wall | terrain cliff 2 m | stops at the foot, its feet on the floor |
| `cliff_fall` | falls under gravity | walking off the 2 m cliff's top | rolls over the edge, falls from at most a radius below the top for the free fall time at g and lands grounded |
| `bridge` | walks a kit piece's triangle mesh over a terrain gap | bridge deck over a 2 m moat around an island | crosses onto the island, standing on the bridge over the moat |
| `door_wide` | fits through a doorway | door wall, opening 1.2 m (the navigation mesh erodes a radius off each side) | walks through |
| `door_narrow` | is stopped by a narrower one | opening 0.5 m | stopped at the doorway |
| `ceiling_high` | passes under a ceiling above its height | slab underside 1.9 m | walks under it |
| `ceiling_low` | is stopped by a lower one | slab underside 1.7 m | stopped at the slab's edge |
| `ledge_low` | steps up a ledge under the climb | block 0.3 m | steps up and walks to the goal on it |
| `ledge_climb` | steps up a ledge of the climb (ruling G9, `doc/erhe/physics.md` "Characters") | block 0.4 m | steps up and walks to the goal on it |
| `ledge_over` | is stopped by a ledge just above the climb | block 0.42 m | stopped at the face; no navigation expectation (inside the mesh's height resolution) |
| `ledge_nav_over` | is stopped by a ledge the navigation mesh does not join | block 0.52 m, `max_climb` plus a cell height plus 0.02 m | stopped at the face; the navigation mesh does not join it |
| `stairs` | steps up and down a kit stairs | stairs layout, five 0.2 m steps onto a 1 m platform | climbs onto the platform; walks back down grounded every step |
| `ramp_piece` | walks a kit ramp (convex hull) | wedge 22.5 degrees onto a 1 m platform | walks up; walks back down grounded every step |
| `slot` | walks along a slot narrower than the capsule, jumps out | slot 0.5 m wide between two 0.3 m blocks | rests on the two edges on the ground, walks along it, a jump leaves it |
| `wall_slide` | is stopped by a wall and slides along it | box wall along z, walked into at 45 degrees | slides along at the walk speed's component along the wall |
| `rock` | is turned aside by a convex hull | angular rock, size 3 | slides along its slanted face, around it, to the goal's line |
| `push_light` | pushes a dynamic body | dynamic box 0.6 m, 10 kg | pushes it ahead along -Z |
| `push_heavy` | the push force is bounded | dynamic box 1 m, 1000 kg | stopped; the box does not move |

Navigation (R4): each walking station names whether the navigation mesh joins
its start and goal (`navigation_find_path` complete) and whether both lie on
the area the seed reaches. Where the two differ by design the station carries
the reason: `cliff_fall` (the navigation mesh has no drop-down links) and
`push_heavy` (dynamic bodies are not navigation input). The rock's path goes
around it, longer than the straight line.

## Rebuilding and opening

`python3 scripts/creations/creation_27_character_test_level.py [--editor
<binary>]` launches the headless editor (default the macOS or Linux headless
Debug editor), builds the level, builds its navigation mesh, renders
`logs/creations/character_test_level_overview.png` and saves the file; it
first removes the previous file's terrain container and editor asset, since a
rebuild is a new scene whose terrain store refuses another scene's container
(`doc/editor/terrain.md` "Storage"). `--reuse` builds in an editor already
running on `--port`; `--no-save` skips the save. Rebuild after a change of a
kit shape, the terrain or the station tables, and commit the `.glb` with its
`.glb.erhe_terrain`.

To look at it: File > Load Scene, pick the file; Mesh > Build Navigation Mesh
draws the walkable area. MCP `character_create` at a station's start and
`game_play` / `character_set_input` drive a character there.

## Automated checks

`python3 scripts/character_verify.py --only-stations [--editor <binary>]
[--trace <station>]` opens the file, builds its navigation mesh, creates a
character per station at its start, plays, and runs the editor's clock in
manual mode with one queued fixed step per frame, so it reads every step of
every character in one `batch` per frame. It checks each station's outcome
from those states (a station starts once its character rests, grounded and
still), that every character's node stands at its controller's position,
the navigation expectations, and that the group logs no warning or error;
`--trace` prints every step of a station. Both backends pass every check.
`--only-bots` walks bots across the stations with goals instead of inputs
(`doc/editor/character_controller.md` "Verification").

Controller and navigation mesh agree on ledges except in the band
(`max_climb`, `max_climb` + `cell_height`]: the navigation mesh resolves
heights to one cell, so it may join a ledge there that the character does
not climb (`ledge_over`, whose navigation is not checked). A bot sent over
such a ledge reports `stuck` (`doc/editor/character_controller.md` "Bots");
`character_verify.py --only-bots` sends one onto `ledge_over`, which the
navigation mesh of the default agent joins.
