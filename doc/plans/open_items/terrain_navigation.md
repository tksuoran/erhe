# Open items: Terrain, navigation mesh, bots, simple game

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/terrain.md` or `doc/editor/navigation.md` (the
sections an item names), `memory-bank/topics/terrain.md`.

## An agent can close

- **14.** Triangle classification from walkable sample points: a plan to write,
  then build (`doc/plans/navigation_mesh.md` "Triangle classification from
  walkable sample points"; the navigation mesh it reads is built).
- A bot blocked by another bot reports `stuck` and stays until its next
  planning event (`doc/editor/character_controller.md` "Bots"); in a
  round the game's rules give it the player's position again after each
  stuck time, outside a round nothing does. Local avoidance is in
  `doc/plans/simple_game.md` "Later".
- The navigation mesh may join a ledge in (`max_climb`, `max_climb` + the
  cell height], which the character does not climb; a bot sent over one
  ends `stuck` (`doc/editor/character_test_level.md`).
- `scripts/terrain_verify.py --only-uv`: the check "a cancelled job ...
  background_idle" failed once on 2026-11-29 and passed on every rerun; a
  timing dependence in the cancel path of the texture coordinate job or in
  the check, not looked into.
- `terrain_verify.py`, "uv: undo removes the coordinates and the checker is the planar image bit for bit" failed in one run on
  Windows (287 of 288, the groups after `save`; not repeated). Supposed: the two images are drawn with a generic and a
  specialized shader variant, which differ slightly; `settle()` of `normal_edit_verify.py` waits for the variants.

## Needs the user

- **29.** Terrain: built, tested by the user and through its final pass
  (`doc/plans/terrain_design_2_3.md` "Final pass"); unpushed. The user
  decides the two points at the end of that section and the push.
- **30.** Navigation mesh on terrain: steep ground as an area, a smooth
  automatic border, polygon painting (the Navigation Paint tool), the
  visualization's depth bias and the span tops. All built; the user's
  windowed test is under way, then the user's ruling on the terrain's
  walkability layer and the final pass
  (`doc/plans/navigation_walkable_paint.md` "Build order" and "State on
  2026-11-30").
- **31.** Terrain surface materials, first round (tint and wetness painting,
  macro variation): built on the planner's recommendations (user,
  2026-11-30: "Work independently, i'll review later"); the user reviews
  the answers M1 - M12 and tests windowed, then the final pass
  (`doc/plans/terrain_materials.md` "Build order of the first round").
- **32.** Content placed on a terrain follows the sculpted height: built on
  the planner's recommendations, as item 31; the user reviews the
  answers F1 - F10 and tests windowed
  (`doc/plans/terrain_content_follow.md` "Build order").
- **33.** Simple game: built through step 10; waits for the user's windowed
  test and review of rulings G1 - G10 (`doc/plans/simple_game.md`
  "User's windowed test", "Rulings").
