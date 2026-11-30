# Character controller

Stability: experimental

The level that proves it is [character_test_level.md](character_test_level.md);
playing with a player, its input and the follow camera are
[game.md](game.md).

The character controller moves a game character, the player's or a bot's,
through a scene's physics world. It is the game-facing layer over
`erhe::physics::ICharacter` (`doc/erhe/physics.md` "Characters"): it turns a
`Character_input` into the velocity the character is given at each fixed
step. The code lives in `src/editor/game/`. A character in a scene is a
value group of a node, and the scene's play state steps the controllers in
the physics fixed step ("Scene", "Play").

## Types

All in namespace `editor`. They depend on `erhe::physics`, glm and the
standard library only, so `editor_game_tests` (`src/editor/game/test/`)
builds them without the rest of the editor.

- `Character_input` (`character_input.hpp`): what a driver asks for one
  fixed step.
  - `move_direction`: the wanted move direction in world space on the
    ground plane; its y is ignored and a length over 1 is clamped to 1, so a
    shorter vector walks slower.
  - `facing_yaw`: the wanted facing in radians; empty keeps the facing.
  - `speed_scale`: 1 walks at `walk_speed`; clamped to
    `[0, max_speed_scale]`.
  - `jump_pressed`: true on the one step the jump is asked for. It is an
    edge: a driver whose button is held sets it on the step the button goes
    down, and a held button gives one jump.
- `direction_of_yaw()` / `yaw_of_direction()`: yaw 0 faces -Z, and a
  positive yaw turns counterclockwise seen from above (about +Y).
- `Character_settings` (`character_settings.hpp`): the values of one
  character ("Settings").
- `Character_state` (`character_state.hpp`): the character after its last
  step - the feet position, the achieved velocity (`ICharacter`'s), the
  facing yaw, `ICharacter`'s ground state, ground normal, ground velocity
  and ground body, and `steps_since_grounded` ("Ground"). `is_grounded()`
  is `steps_since_grounded == 0`, `is_airborne()` its negation.
- `Character_driver` (`character_driver.hpp`): the interface of who drives
  a character, with one call, `update(const Character_state&,
  Character_input&)`.
- `Scripted_driver` (`scripted_driver.hpp`): the driver of every character
  in play but the player's. It asks for the input last set with `set_input()` (MCP
  `character_set_input`) on every step until the next set; a set with
  `jump_pressed` requests one jump, which the next `update()` delivers as
  one press and then clears.
- `Player_driver` (`player_driver.hpp`): the player's driver, from the
  player's controls (`doc/editor/game.md` "Player input").
- `Character_controller` (`character_controller.hpp`): constructed from an
  `IWorld`, a `Character_settings`, the start feet position and yaw, and an
  optional collision filter; it owns the `ICharacter` it creates in that
  world and must be destroyed before the world. `update_fixed_step(input,
  dt)` runs one step; its precondition is `dt > 0`, `teleport(position, yaw)` places the feet without
  sweeping and stops the character, `get_state()`, `get_settings()` and
  `get_character()` read it.

## Scene

A character is the `Character` value group of a node
(`character_properties.hpp`; `doc/erhe/property_system.md` sections 4.23 and
4.30): the node is where the character starts, and its values say who drives
it and how it moves.

- `Character.kind` is the key: `none` (the default), `player` or `bot`. The
  node is a character exactly while its kind is not `none`
  (`carries_character()`), and Add Property offers the key on every other
  node. The kind does not inherit.
- One float per `Character_settings` field (`Character.radius` ..
  `Character.terminal_fall_speed`), none inheriting. A local value is an
  override; without one, `radius`, `height`, `max_slope` and `max_climb`
  take the scene's navigation agent values (`agent_radius`, `agent_height`,
  `agent_max_slope`, `agent_max_climb` of the scene's export settings,
  `doc/editor/navigation.md` "Settings"; the navigation defaults without
  export settings) and every other field the "Settings" default. Each value
  is clamped to its minimum (radius 0.05 m, height 0.2 m, mass 0.1 kg, the
  rest 0) and `max_slope` to 89 degrees; `resolve_character_settings()`
  reads the effective record and raises the height to at least twice the
  radius plus 1 cm. The visualization's capsule without play uses the
  radius and height resolved at the entry's change sites: a value change of
  the group and `Scene_root::on_export_settings_changed()`, the change site
  of the navigation settings.
- The node's Properties show the group's rows under "Character" while the
  node carries it; an edit there is an undoable property edit.
- The Create window's "Player" and "Bot" buttons
  (`Scene_commands::create_new_character()`) insert an Xform named "Player"
  or "Bot" with that kind under the Create parent, as one undoable insert;
  MCP `character_create` does the same at a position and yaw ("MCP").
- The values ride the node's `ERHE_node` `properties` map by their
  qualified names, so a scene save and open keeps the character and its
  overrides, as the generic local property values of every group do
  (`doc/gltf_extensions/ERHE_node.md`); the USD writer writes them as it
  writes every serialized local value.

`Scene_characters` (`scene_characters.hpp`) is the group's node system
(`doc/erhe/scene.md` "Node systems"), one per scene, owned by `Scene_root`
(`get_scene_characters()`) and driven by the scene's node-system change
sites: a node carrying the group that enters the scene gets an entry, one
that leaves loses it, and a change of the kind adds or removes the entry.
The entries keep registration order, so the steps visit the characters in
the same order on every run. A mutex guards them: the change sites run on
load workers too, and the render phase reads them for the visualization.

## Play

The play state belongs to the scene's `Scene_characters`; `play()`,
`stop()` and the node writeback run on the main thread's prepare phase,
which they assert.

- `play()` records each character node's start pose - its world transform,
  once per play - and creates a `Character_controller` at the node's world
  position (the feet) and yaw (its -Z axis seen from above) with the
  resolved settings, gives it a `Scripted_driver` (the player's character a
  `Player_driver`, `doc/editor/game.md` "Play and stop") and starts the fixed
  step count at 0. It records the dynamic bodies for the stop as well
  (`doc/editor/game.md` "Play and stop"). A node outside the active subtree (`Item_base::is_active()`
  false) gets no controller until it becomes active; a node deactivated
  during play loses its controller and keeps its start pose, and a
  reactivated one gets a new controller at its node's pose without
  recording another start pose.
- `play_scene_characters()` is the entry point of `Game_play::play()` (MCP
  `game_play`, `doc/editor/game.md`): it
  refuses a scene without a physics world, with static physics off, and a
  scene a save, Export or navigation build is reading
  (`Scene_save_service::is_read_only()`). A playing scene simulates whatever
  the editor's simulation setting (`doc/editor/game.md` "Play and stop").
- `stop()` destroys the controllers and drivers, restores the dynamic bodies
  (`doc/editor/game.md` "Play and stop") and writes each recorded
  start pose back as the node's world transform, through whatever parent
  the node has at the stop, whether or not the character has a controller.
  `stop_scene_characters()` (`Game_play::stop()`, MCP
  `game_stop`) refuses while a save, Export or navigation build reads the
  scene, since the stop writes the character nodes.
- A character added while playing (a create, an insert, the undo of a
  delete, a kind set) records its start pose and gets its controller at
  once. One removed while playing (a delete, its kind set to `none`) loses
  its controller and its node is written back to its start pose as it
  leaves, so an undo of the delete brings it back there.
- A scene that closes or is destroyed while playing ends play without
  writing its nodes (`abandon_play()`); a close is refused while a save
  reads the scene (`Scene_root::request_close()`), and a closed scene is
  never saved again.
- The settings are read when a controller is made: an override edited
  while playing applies from the next `play()`.
- A transform write to a playing character's node by anything other than
  the writeback (a gizmo drag, MCP `set_node_transform`, an undo, a move of
  an ancestor) is seen by the node's transform observer, which marks the
  entry. The next frame's `before_physics_simulation_steps()` compares the
  node's world pose with the pose the writeback last gave it and teleports
  the controller (`Character_controller::teleport()`) only when they differ
  (by more than 0.1 mm or 0.1 mrad): a propagation pass that leaves the node
  in place is no move. A character under an ancestor an animation moves
  keeps its world pose: the writeback, after the animation, writes the node
  back to the controller's pose.
- `set_driver()` replaces a playing character's driver; the bot driver of
  `doc/plans/simple_game.md` step 8 uses it.
- Every writer of the scene's node transforms to a file refuses a playing
  scene with `get_scene_play_refusal()` ("<action> of '<scene>' refused:
  the scene is playing; ..."), so a scene file never holds played poses:
  `Scene_save_service::start()` for Save Scene, Export and Bake World-Space
  Meshes (a status or navigation job writes no scene file and runs), MCP
  `export_gltf` and File > Save glTF (standard).

## Step order

In a scene, under `Scene_root::get_physics_step_mutex()` (`doc/editor/editor.md`
"Frame phases and the render thread"):

- `before_physics_simulation_steps()` (overlap phase, before the steps):
  `Scene_characters::apply_pending_teleports()`, after the bodies'
  node -> body pass.
- Each fixed step of length `dt` (`update_physics_simulation_fixed_step()`),
  after the drags and before the world steps:

  1. Each driver's `update()` fills its character's `Character_input` from
     the character's state.
  2. Each controller's `update_fixed_step(input, dt)` composes the velocity,
     calls `ICharacter::set_linear_velocity()` and `ICharacter::update(dt)`,
     and refreshes its `Character_state`; the node of its ground body (a
     body of `Node_physics_system`) is recorded for `get_character_state`.
  3. `IWorld::update_fixed_step(dt)` steps the world, which integrates the
     pushes the characters gave dynamic bodies.

- `after_physics_simulation_steps()` (prepare phase, in the owner-writes
  scope of the bodies' writeback): `Scene_characters::write_node_transforms()`
  writes the node world transform of each playing character a fixed step
  ran for since its last write - translation at the feet, rotation by the
  yaw about +Y, the node's world scale kept. The system's own transform
  observer ignores these writes, as `Node_physics_system`'s does its body
  writeback.

The steps run only while the scene's simulation runs
(`App_scenes::is_simulating()`, which a playing scene always does), and the
step count counts the steps since `play()`.

Every value the controller keeps between steps is a member, so a step
holds no container and allocates nothing. The floor probe of the character
("Ground") carries its collision filter, which the world compiled when it
created the character; a cast re-reads it without allocating.
Two controllers fed the same inputs in two equal worlds end in bit-equal
states.

## Ground

The controller is grounded after a step when its own vertical velocity is
not upward and `ICharacter::find_walkable_floor()` (`doc/erhe/physics.md`
"Characters") finds a floor: walkable ground under the character, or, on
steep ground, walkable ground within `max_climb` below the feet - the round
bottom rolling over a stair nosing or resting at the foot of a steep slope,
which the navigation mesh also counts as walkable. The walkable normal is
the floor's. The character's floor sticking uses the same rule, so the two
cannot disagree.

`steps_since_grounded` is 0 while grounded and counts the steps since the
last grounded step; it is `c_character_never_grounded` after construction or
a teleport away from walkable ground.

A grounded character that does not jump stays on the ground over crests at
walk speed (ruling G8 of `doc/plans/simple_game.md`): its velocity has no
part along the floor's normal, and floor sticking keeps every such velocity
on the floor; a jump's velocity leaves it. So a character is not launched by
a platform that stops moving up, stays on a platform that drops, and follows
a ramp's end or a crest down within `max_climb`. Resting in a slot narrower
than the capsule it stands on the two edges, on the ground: with a press
into them the capsule settles 1e-4 m into both, past the 1e-4 m contact
slack of `JPH::CharacterVirtual`'s solver for the two vertical planes Jolt
adds for steep contacts, and the solver cancels the rounding-level velocity
across the slot against one and then the other until its iterations run
out, moving the character no more. The highest ledge it steps up is
`max_climb` (ruling G9, `doc/erhe/physics.md` "Characters").

## Velocity model

Gravity is `IWorld::get_gravity()`, taken to point along -Y: its magnitude
`g` is `-get_gravity().y`, and the ground plane math treats +Y as up.

The controller keeps its own horizontal velocity and vertical velocity,
both relative to the ground it stands on. Each step:

- Facing: the yaw turns toward `facing_yaw` by at most `turn_rate * dt`,
  the short way round.
- Target: `move_direction` (y dropped, clamped to length 1) times
  `walk_speed` times the clamped `speed_scale`.
- Horizontal velocity: grounded, it moves toward the target by at most
  `ground_acceleration * dt` while there is a target and by at most
  `ground_braking * dt` toward rest without one. Airborne, it moves toward
  a target by at most `air_control * ground_acceleration * dt` and keeps its
  value without one.
- Steep ground: `ICharacter` (`doc/erhe/physics.md` "Characters") cancels
  the part of the given velocity that walks up steep ground, so the
  character slides down and does not walk up; the air rules below reset the
  own horizontal velocity to the achieved one once it leaves that ground.
- Jump: a request stays live for `jump_buffer_time` (rounded to steps) after
  the step it was pressed. It fires while live when the character is no more
  than `coyote_time` (rounded to steps) past its last grounded step and has
  not jumped since; the vertical velocity becomes `sqrt(2 * g *
  jump_height) - g * dt / 2`. The half step of gravity on the jump step
  keeps the apex at `jump_height` for any step length (within 0.005 m at
  30, 60 and 240 Hz).
- Vertical velocity: standing (grounded and `ICharacter` reports
  `on_ground`) it is 0; otherwise gravity lowers it by `g * dt` per step,
  down to `-terminal_fall_speed`.
- Composed velocity, standing: the horizontal velocity turned into the
  ground plane with its direction seen from above and its speed kept, so
  the speed along the surface is the walk speed uphill, downhill and
  across a slope, plus the ground velocity, with no part along the floor's
  normal: standing still it does not creep, and nothing presses it into
  what it stands on - pressed into both edges of a slot narrower than the
  capsule, `JPH::CharacterVirtual`'s solver gives up the move ("Ground").
  Otherwise: the horizontal
  velocity plus the vertical velocity, plus the ground velocity while
  grounded.

After `ICharacter::update(dt)`:

- Landing (grounded after an airborne step): the new ground's velocity is
  subtracted from the own velocities, so they are relative to it.
- Grounded on `on_ground`: the vertical velocity becomes 0.
- Leaving the ground: the ground velocity is added to the own velocities,
  so the character keeps the motion of what it stood on.
- Airborne after a step that started airborne, and not on steep ground: a
  vertical velocity the move did not achieve was taken by a ceiling or a
  floor, so the vertical velocity drops to the achieved one (never changing
  its sign); a horizontal velocity faster than the achieved one drops to the
  achieved one, the part a wall took. The step that leaves the ground moved
  in the ground plane (over an edge the walk velocity turns down along the
  round bottom), so it keeps the own velocities.

## Settings

`Character_settings`, meters, seconds and degrees unless named otherwise.
Radius, height, maximum slope and maximum climb default to the navigation
settings' agent values (`doc/editor/navigation.md` "Settings").

| Setting | Default | Meaning |
|---|---|---|
| `radius` | 0.3 | Capsule radius |
| `height` | 1.8 | Feet to the top of the capsule |
| `max_slope` | 45 | Steepest walkable ground, degrees from up |
| `max_climb` | 0.4 | Highest ledge stepped up, deepest step stuck to walking down, ground probe length |
| `mass` | 70 | kg; presses on what the character stands on |
| `max_push_force` | 100 | N; the most it pushes a dynamic body with |
| `walk_speed` | 4 | m/s at speed scale 1 |
| `max_speed_scale` | 2 | Upper clamp of `speed_scale` (running) |
| `ground_acceleration` | 20 | m/s^2 toward the target speed while grounded |
| `ground_braking` | 30 | m/s^2 toward rest while grounded without input |
| `air_control` | 0.25 | Fraction of `ground_acceleration` while airborne |
| `jump_height` | 1.0 | Apex of a jump from level ground |
| `coyote_time` | 0.1 | Seconds after leaving the ground a jump still fires |
| `jump_buffer_time` | 0.1 | Seconds a jump request waits for the ground |
| `turn_rate` | 720 | Degrees per second toward `facing_yaw` |
| `terminal_fall_speed` | 50 | m/s; the fastest fall |

## Visualization

The Debug Visualization popup's "Characters" toggle
(`Debug_visualizations_settings::characters`, per view, default on) draws
each character of the view's scene with the editor's line renderer: the
capsule (two rings, four side lines and the half sphere arcs) and a facing
line from mid height, `radius + 0.5` m long. Without play the capsule stands
at the node's pose with the resolved radius and height, in blue. While
playing it stands at the controller's feet, colored by ground state - green
grounded, yellow on steep ground, orange not supported, red in air - with a
0.5 m ground normal line from the feet. The render phase reads the
controllers under the physics step mutex.

## MCP

`src/editor/mcp/mcp_server_game.cpp`; positions in world space, yaw in
radians (yaw 0 faces -Z, "Types").

- `character_create {scene_name, name, position, yaw, kind, settings}`:
  inserts a character node under the scene root, executed at once and
  undoable; `kind` `player` (default) or `bot`; `settings` holds overrides by
  `Character_settings` field name (finite, not negative; an unknown field is
  refused). Returns `{scene_name, node, node_id, kind, overrides, settings}`
  with the resolved settings.
- `game_play {scene_name, player_node_id}` / `game_stop {scene_name}` /
  `get_game_state {scene_name}`: "Play"; each returns `{scene_name, playing,
  character_count, playing_count, step_count, simulation_running}` and the
  fields of `doc/editor/game.md` "MCP", plus `stopped` (it was playing) from
  `game_stop`. A refusal of either is a tool error naming its reason.
- `character_set_input {node_id, move, facing_yaw, speed_scale, jump}`:
  sets the scripted driver's input; `move` is `[x, z]`. Refused for a
  character whose scene is not playing and for one with another driver.
- `get_character_state {node_id}`: `scene_name`, `node`, `node_id`, `kind`,
  `playing` (has a controller), `scripted`, `player`, `position`, `velocity`,
  `horizontal_speed`, `yaw`, `ground_state` (`on_ground`,
  `on_steep_ground`, `not_supported`, `in_air`), `ground_normal`,
  `ground_node_id` (null when the ground is no node's body), `grounded`,
  `steps_since_grounded` (null before the first grounded step),
  `step_count`, `teleport_count` (teleports since play), `overrides` and
  `settings` (the controller's while playing, the resolved ones otherwise). Without play, `position` and `yaw` are the
  node's. A script waits on `step_count`, never on time.

## Verification

`editor_game_tests` (`src/editor/game/test/test_character_controller.cpp`)
runs the controller on the backend's character at the editor's 240 Hz fixed
step on shapes built in the test; it is built when `ERHE_PHYSICS_LIBRARY` is
`jolt` or `box3d`, and both backends pass the same cases. Its cases:
acceleration to the walk speed and braking to rest, the speed scale and its
clamp, the move direction clamp, walking up and down a
ramp under the limit at the walk speed along the surface, stopping at a
ramp over the limit, sliding down steep ground and leaving it without
uphill velocity, standing on a ramp without creeping (ground normal and
ground body), stepping up a ledge, staying grounded walking down a ramp and
down stairs, falling off an edge at `g` and landing, the terminal fall
speed, the jump height at 30, 60 and 240 Hz, no second jump in the air, one
jump per press with the landing inside the buffer, coyote time and jump
buffering at their exact step counts, reduced air control, the horizontal
velocity kept in the air without input, a wall stopping and sliding the
character on the ground and taking its velocity in the air, a ceiling
ending a jump, the turn rate, pushing a dynamic box, a moving kinematic
platform (carried along, jumping from it and landing at rest on it, walking
off it with its velocity), a triangle mesh floor, teleport, and two runs of
the same inputs giving bit-equal states, and walking off an edge keeping the
walk speed, staying on a platform that stops lifting without a hop and on a
dropping platform, and walking over a crest grounded every step. Its
`Scripted_driver` case checks the held input and the single jump edge.

`scripts/character_verify.py` (`--editor <binary>`, default the macOS or
Linux headless Debug editor) launches the headless editor through
`prepared_asset_verify.Editor` (`doc/testing.md` "Verify scripts") and runs
its check groups; it is extended by the later steps of
`doc/plans/simple_game.md`. Group `--only-basic`: in a new scene with a
static box floor, `character_create` makes a player with two overrides whose
capsule takes the navigation agent defaults, under a "Carrier" node;
`character_set_input` is refused before play; `game_play` starts one
controller; the character drops onto the floor and is grounded with the
floor's node as its ground and an upward normal; walking forward, with the
carrier's transform written in place every frame, it reaches the walk speed,
advances by the walk speed times the time of the steps along its facing
(within 1 %) and is never teleported, and its node's world transform equals
the controller's pose (read in one frame with `batch`); without input it
brakes to rest; a jump leaves the ground, reaches the jump height (within
3 cm), lands and jumps once; a `set_node_transform` of the character
teleports it once to the written pose and it falls onto the floor from
there; a save and an `export_gltf` while playing are refused and write no
file; `game_stop` restores the node's start pose; a character inactive at
the stop, one reactivated during play, one reparented during play and one
deleted during play (then stop and undo) all end at the start pose; a save,
close and open keep the character's kind, overrides and pose; the group logs
no warning or error but the refusals it provokes. Skipping the teleport's
pose comparison fails the walk.

Group `--only-stations` (`--level <file>`, `--trace <station>`) runs the
stations of the character test level (`doc/editor/character_test_level.md`):
every station's character at once, one fixed step per editor frame under
manual time, so every step is read, and the navigation mesh against each
outcome (R4). Group `--only-play` plays the test level with a player
(`doc/editor/game.md` "Verification").

## Future work

- [../plans/simple_game.md](../plans/simple_game.md)
