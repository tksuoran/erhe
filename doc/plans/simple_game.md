# Simple game: a character controller, a test level, a player and bots

Status: in progress

The plan for a small playable game inside the editor. Its key requirement
is one basic character controller that moves the player's character and the
bots alike. It extends [../editor/editor.md](../editor/editor.md) and builds
on [../erhe/physics.md](../erhe/physics.md),
[../editor/terrain.md](../editor/terrain.md),
[../editor/level_tools.md](../editor/level_tools.md) and
[../editor/navigation.md](../editor/navigation.md).

## Goal

A user opens the test level, enters play, and walks a character over a
height field terrain and level kit pieces while bots walk the same level
toward goals of their own. The game is deliberately small: its purpose is
to prove the character controller, the level content and the navigation
mesh against each other, and to give later gameplay work a base.

The game rule (ruling G2) is a collection game: the player gathers the
pickups placed on the level, the bots chase the player, and a bot that
touches the player sends the player back to the start.

## Requirements

- R1 (key): a basic character controller is designed and implemented. It
  moves an upright capsule through the scene's physics world from a
  `Character_input` (R3) at each fixed step:
  - walks on ground up to the maximum slope and slides down steeper ground;
  - steps up ledges up to the maximum climb (the steps of a kit stairs);
  - stays on the ground walking down slopes and stairs;
  - falls under the world's gravity and jumps;
  - is stopped by walls and slides along them;
  - pushes dynamic bodies with a bounded force;
  - reports its state: grounded or airborne, ground normal, ground body,
    velocity.
- R2: the controller collides with what the scene already collides with: the
  terrain chunks' triangle mesh bodies (`doc/editor/terrain.md`
  "Collision") and the kit pieces' bodies (triangle mesh, convex hull and
  box; `doc/editor/level_tools.md` "Kit brushes"). No collision data is
  authored for the game alone.
- R3: one controller, two drivers. `Character_input` holds the wanted move
  direction on the ground plane, the wanted facing, the speed scale, and the
  jump request. The controller reads a `Character_input` and nothing else
  about who drives it. The player's driver fills it from the input
  commands; a bot's driver fills it from its path. A player's character and
  a bot's character are the same `Character_controller` type with the same
  code path, and differ in their driver and their `Character_settings`
  values only.
- R4: the capsule and the walk limits come from one place. Radius, height,
  maximum slope and maximum climb default to the scene's navigation settings
  (`agent_radius`, `agent_height`, `agent_max_slope`, `agent_max_climb`;
  `doc/editor/navigation.md` "Settings"), so a path the navigation mesh
  offers is a path the controller can walk.
- R5: a test level holds a height field terrain and level kit shapes, laid
  out as stations that each exercise one item of R1 ("Test level"). A
  script builds it, so it is rebuilt when a shape or the terrain changes.
- R6: bots plan with the scene's navigation mesh
  (`Navigation_mesh::find_path()`, "Islands and queries") and follow the
  path's corners through `Character_input`.
- R7: the controller steps in the physics fixed step, under
  `Scene_root::get_physics_step_mutex()`, and with
  `ERHE_DETERMINISTIC_CLOCK=1` a run is the same on every run and machine.
  A steady-state step allocates nothing (`AGENTS.md` "Run-time Memory
  Allocation Discipline").
- R8: every requirement above has an automated check that runs on the
  headless build ("Verification").

## What exists and what is missing

| Need | State |
|---|---|
| Collision of the terrain and the kit pieces | Built: static bodies in the scene's physics world |
| Capsule shape | Built: `ICollision_shape::create_capsule_shape()` |
| Trigger volumes (pickups, the bot's touch) | Built: `IWorld::set_on_trigger_enter()` / `set_on_trigger_exit()` |
| Fixed step and deterministic clock | Built: `Time::for_each_fixed_step`, `ERHE_DETERMINISTIC_CLOCK` |
| Path queries | Built on desktop: `find_nearest_point()`, `find_path()`; absent on Android (`ERHE_USE_DETOUR` is off there) |
| Scene queries of the physics world | Built: `IWorld::cast_ray()` and `cast_shape()` (`doc/erhe/physics.md` "Scene queries") |
| A kinematic character | Built: `erhe::physics::ICharacter` on both simulating backends (`doc/erhe/physics.md` "Characters") |
| Play state of the editor | Built: play with a player, its input, the follow camera and the stop's restore (`doc/editor/game.md`) |
| A character's visual | A capsule mesh is enough for this plan; rigs, skins and animation playback exist for a later animated character |

## Design

- D1 Controller on the backend's character. `erhe::physics` gets
  `ICharacter`, created by `IWorld::create_character()` from a
  `Character_create_info` (capsule, maximum slope, maximum climb, mass,
  push force, collision filter). The Jolt backend implements it with
  `JPH::CharacterVirtual` and its extended update (stair stepping, stick to
  floor). `ICharacter` exposes: set the wanted velocity, step, read
  position, ground state, ground normal, ground body and ground velocity,
  and teleport. The Box3D backend implements it as `Box3d_character` on
  Box3D's mover queries (`b3World_CollideMover()`, `b3SolvePlanes()`,
  `b3World_CastMover()`) with erhe's stair stepping, floor sticking and
  pushing, and the null backend implements a character that moves by its
  wanted velocity without collision.
- D2 `Character_controller` is the game-facing layer over `ICharacter`. It
  turns a `Character_input` into the wanted velocity: acceleration and
  braking on the ground, reduced control in the air, gravity, the jump
  impulse, coyote time and jump buffering in fixed steps, the turn rate
  toward the wanted facing. Its types (`Character_input`,
  `Character_settings`, `Character_state`, `Character_controller`) depend on
  `erhe::physics` and glm only, so their unit tests build without the
  editor (the precedent is `editor_navigation_tests`).
- D3 Drivers. `Character_driver` is the interface whose `update(const
  Character_state&, float dt, Character_input&)` runs once per fixed step
  before the controller (`doc/editor/character_controller.md` "Types").
  `Player_driver` reads the game's input commands (move axes, look, jump;
  keyboard and mouse first) and the camera's yaw. `Bot_driver` owns a goal
  and its own `Navigation_path_result`, steers toward the next corner and
  requests a jump never (the navigation mesh has no jump links). It plans
  only at the events of `doc/editor/character_controller.md` "Bots", so no
  plan runs per step.
- D4 Characters in the scene. A character is an item on a node: its kind
  (player or bot), its `Character_settings` overrides and, for a bot, its
  behaviour values. The node is where the character starts; in play the
  controller writes the node's transform after the physics steps, where
  `Node_physics_system` writes the bodies' (`doc/editor/scene.md`). The item
  is saved with the scene like the navigation seeds are.
- D5 Play state. `Play` enters from the editor's edit state: it saves the
  transforms of the nodes the game moves and the dynamic bodies' node poses
  and velocities (per body, since Box3D has no world snapshot and the body
  set may change during play), creates the controllers and drivers, gives
  the game's commands the input exclusively (no tool command takes input
  while a player plays), and drives an existing viewport camera node of the
  scene as a follow camera (third person, an orbit boom shortened by a
  sphere cast of D6 so level geometry does not hide the character). `Stop`
  removes the controllers and restores the saved state. Edit state stays as
  it is today.
- D6 Scene queries. `IWorld` gets `cast_ray()` and `cast_shape()` with a
  collision filter, filling a caller-owned result. The follow camera, the
  bots' line of sight and the test level checks use them.
- D7 Game rules. Pickups and the bots' touch are sensor bodies read through
  the trigger events. A sensor detects rigid bodies only, so each character
  has a body the sensors see (`ICharacter::get_body()`, a kinematic capsule
  that follows it on both backends; on Jolt a body placed as the
  `CharacterVirtual` inner body is, `doc/erhe/physics.md` "Characters"), and
  the trigger event names its character. `Game` holds the score, the start
  point and the play result; `Game_play` draws a small ImGui HUD from it. It
  updates on the trigger events and on the play state changes.
- D8 MCP. `character_create`, `character_set_input`, `character_set_goal`,
  `get_character_state`, `game_play`, `game_stop`, `get_game_state` let a
  script drive and read everything a user can, which is what the verify
  script uses.

## Test level

`scripts/creations/` gets a script that builds the level through the MCP
server (`erhe-creations` skill) and saves it as a scene; a document under
`doc/editor/` lists the stations, as
`doc/editor/joint_constraint_test_asset.md` does for the joint stations.

- Terrain: one height field with a flat start area, a ramp at half the
  slope limit, a ramp just under the limit, a ramp just over it, a bowl,
  a ridge and a steep cliff.
- Level kit: a floor with walls and a doorway as wide as the capsule plus a
  margin, a stairs layout onto a platform, a ramp piece, a bridge over a
  terrain gap, a ledge under the maximum climb, one at it, one just above it
  and one above it by more than the navigation mesh's cell height, a low
  ceiling at the capsule height and one just under it, rocks (convex hull
  collision) to walk around, and a few dynamic boxes to push.
- Navigation: a seed at the start area and a built navigation mesh, so the
  stations a bot must reach lie on the reachable area and the ones it must
  not (over the slope limit, above the climb limit) lie off it.
- Game content: a player start, three bot starts, the pickups.

## Verification

- Unit tests (`erhe_physics` tests for `ICharacter`, a controller test
  executable for D2): on shapes built in the test - a plane, a slope under
  and over the limit, a step under and over the climb, a wall, a ceiling, a
  dynamic box - each item of R1 holds, and two runs of the same inputs give
  bit-equal positions.
- `scripts/character_verify.py`, on the headless build with
  `ERHE_DETERMINISTIC_CLOCK=1` and `ERHE_DEFAULT_LAYOUT=1`, opens the test
  level and, per station, drives a character with `character_set_input`
  and reads `get_character_state` until the awaited state or a timeout: it
  arrives where R1 says it does and stays out where R1 says it is stopped.
  Group `--only-bots`: each bot reaches a goal across the terrain and the
  kit pieces, and reports no path to an unreachable one. Group
  `--only-game`: a scripted play collects every pickup and ends in the win
  state; a second one is touched by a bot and returns to the start.
- The user's windowed test: play the level with keyboard and mouse ("User's
  windowed test").

## User's windowed test

What the headless runs cannot show, since the platform window layer, the
OS cursor and the user's judgment are not on their path (`doc/editor/game.md`
"MCP"). Open `res/editor/assets/character_test_level/character_test_level.glb`,
build its navigation mesh (Mesh > Build Navigation Mesh) and press F6 over
its viewport:

- Space held: the platform's key repeats jump once.
- W held, then the pointer moved over another window, or W released after
  an app switch: the player stops and does not walk on.
- Play started and stopped (F6, Commands > Game) with a move key or the
  right mouse button held: no move or look carries over into play or out of
  it.
- The look drag (right drag) holds the cursor in the viewport, also when F6
  stops play in the middle of the drag.
- Closing the window during play exits cleanly.
- Deleting the player during play ends the round while play goes on; F6
  then stops, and an undo brings the player back at its start.
- The HUD's look and placement over the viewport.
- Pickups disappear when collected and come back at the stop.
- The bots' chase: how they follow, turn and catch.
- The Characters debug visualization: the capsules' ground state colors and
  the bots' path corners.
- The Physics window's line for a playing scene that simulates with the
  simulation setting off.
- A second open scene stays still while the level plays.
- Rulings G1 - G10 ("Rulings") as they play.

## Build order

1. The rulings ("Rulings").
2. Built: `erhe::physics` `ICharacter` (D1) and the scene queries (D6),
   `doc/erhe/physics.md` "Characters" and "Scene queries". The Box3D
   backend has its own character and casts, and passes the same
   `erhe_physics_tests` and `editor_game_tests` cases in
   `build_xcode_metal4_box3d`.
3. Built: `Character_controller` and its types (D2), `Character_driver`
   (D3's interface), `editor_game_tests`, `doc/editor/character_controller.md`.
4. Built: scene integration (D4, the D8 tools of this step): the
   `Character` value group of a node, `Scene_characters` with play / stop,
   the fixed step drive and the node writeback, `Scripted_driver`, the
   "Characters" debug visualization, `character_create`,
   `character_set_input`, `get_character_state`, `game_play`, `game_stop`,
   `get_game_state`, and `scripts/character_verify.py --only-basic`;
   `doc/editor/character_controller.md` "Scene", "Play" and "MCP". A bot's
   behaviour values come with `Bot_driver` in step 8.
5. Built: the test level, `scripts/creations/creation_27_character_test_level.py`
   (`make_level()` derives every station from the navigation agent values),
   its scene `res/editor/assets/character_test_level/` and
   `doc/editor/character_test_level.md`. Its pickups are `Pickup` items
   (step 9).
6. Built: `character_verify.py --only-stations`, the controller stations
   with the navigation mesh against each outcome (R4), passing on both
   backends. The controller walks along the floor with no press into it and
   the characters stick to the floor by the set velocity (ruling G8), so a
   character walks along a slot narrower than itself; a stick that lands on
   a steep face with no floor below is undone, so a character walking off
   an edge falls; the step that leaves the ground keeps the own velocities;
   the highest ledge climbed is `max_climb` (G9); `Box3d_character` drops
   internal edge and seam contacts and follows Jolt's steep-slope and
   support rules; Jolt boxes have no convex radius (G10;
   `doc/erhe/physics.md`).
7. Built: the play state with a player, `Player_driver` and the follow
   camera (D3, D5), `doc/editor/game.md`: the player's `Game.*` commands take
   the input from the tools through `erhe::commands`' input focus host, the
   camera's sphere-cast boom drives a viewport camera, the playing scene
   simulates whatever the simulation setting (G7), and the stop restores the
   dynamic bodies, the characters and the camera;
   `character_verify.py --only-play` drives it with real input events on both
   backends.
8. Built: `Bot_driver`, `Character.bot_speed_scale`, `character_set_goal`
   and the `--only-bots` group (D3, R6; `doc/editor/character_controller.md`
   "Bots"): a bot plans at events and follows the corners through
   `Character_input`, and one that makes no progress for the stuck time
   derived from its settings reports `stuck` and stands, which is how a path
   over a ledge in (`max_climb`, `max_climb` + a cell] ends.
9. Built: the round of the collection game (D7, `doc/editor/game.md`
   "Rules", "Pickups", "HUD"): the characters' bodies and touch sensors in
   `erhe::physics`, the `Pickup` group, `Game`, the bots' goals following the
   player at events, and `character_verify.py --only-game` on both backends.
   The Jolt character slides past the foot corner of a ramp too steep to
   walk, where the navigation mesh routes with no margin against steep
   ground (`doc/erhe/physics.md` "Characters").
10. Run on 2026-12-01, Debug, Jolt in `build_xcode_metal_headless` and
    Box3D in `build_xcode_metal4_headless_box3d`: both trees build every
    target, and the null backend builds `erhe_physics` and `editor`; the
    unit test executables of the touched areas, `ctest` (deviceless and
    `editor`) and the full `character_verify.py` pass on both backends, as
    do `physics_drag_joint_sweep.py` and
    `joint_constraint_assets_verify.py`; `navigation_verify.py`,
    `viewport_context_menu_verify.py`, `viewport_input_focus_verify.py` and
    `level_tools_verify.py` pass on Jolt. The editor runs use the committed
    `config/` (`doc/plans/open_items.md` "Verify scripts" on the window set).
    The documents are `doc/editor/character_controller.md`,
    `doc/editor/game.md` and `doc/editor/character_test_level.md`, linked
    from `doc/editor/editor.md`, `terrain.md`, `level_tools.md`,
    and `navigation.md`. What remains is the user's
    windowed test ("User's windowed test").

Steps 2 - 6 deliver the key requirement on their own.

## Rulings

User, 2026-11-30: "You choose, work independently". Each ruling is the
planner's recommendation, built on; the user reviews them with the
windowed test.

- G1 Where the game lives. Recommended: a play state of the editor (D5),
  since the terrain, the level kit and the navigation mesh are editor code.
  Alternative: a separate executable beside `src/example`, which first
  needs the terrain item, the kit pieces and the navigation mesh moved into
  libraries.
- G2 The game rule. Recommended: the collection game of "Goal".
  Alternatives: tag (bots flee, the player catches them), or a race against
  the bots between two points.
- G3 The controller's collision core. Recommended: D1, the backend's
  character (Jolt `CharacterVirtual`), which brings stair stepping and
  floor sticking that are costly to get right. Alternative: only the
  queries of D6 in `erhe::physics` and a collide-and-slide loop of erhe's
  own on top, which runs the same on every backend and costs several steps
  more.
- G4 The camera. Recommended: third person with an orbit boom. Alternative:
  first person.
- G5 Input. Recommended: keyboard and mouse now; a gamepad and the Quest
  controllers in "Later".
- G6 The character's look. Recommended: a capsule mesh with a facing mark
  now; an animated rigged character in "Later".
- G7 Play and the simulation setting. Orchestrator's ruling, 2026-11-30,
  replacing the earlier one: play does not change the editor-wide setting
  (`Physics_config::dynamic_enable`); a playing scene's physics steps while
  it plays whatever that setting, and every other open scene steps as the
  setting says. Built (`App_scenes::is_simulating()`, `doc/editor/game.md`
  "Play and stop").
- G8 Staying on the ground. Orchestrator's ruling, 2026-11-30, awaiting the
  user's review: a grounded character that does not jump stays on the ground
  over crests at walk speed. Built: the controller asks for a velocity along
  the floor with no part along its normal (no press into the ground), and
  the characters stick to the floor whenever the set velocity has no part
  out of the floor's normal. So a character is not launched by a platform
  that stops moving up, stays on a platform that drops, and follows a ramp's
  end or a crest down within `max_climb`.
- G9 The climb. Orchestrator's ruling, 2026-11-30, awaiting the user's
  review: the highest ledge a character climbs is `max_climb`. Built: a
  stair walk is undone when the point the character then stands on lies
  more than `max_climb` above its feet at the step's start, on both
  backends; the lift and floor sticking keep `max_climb`.
- G10 Collision is the authored geometry. Orchestrator's ruling, 2026-11-30,
  awaiting the user's review: Jolt boxes have no convex radius, so boxes
  that meet leave no groove and a box's edges are where it is drawn. Cost:
  touching box pairs take Jolt's EPA penetration path instead of the cheaper
  convex-radius one.

## Later

- Bots on Android / Quest: needs Detour there
  (`doc/plans/navigation_mesh.md` U6), and play in the headset with the
  controllers as the player's driver.
- An animated character: a rig, walk / run / jump / fall animations blended
  from `Character_state`.
- Jump links and drop-downs in the navigation mesh (Detour off-mesh
  connections), so bots jump.
- Local avoidance between bots (Detour crowd).
- Gamepad input.
