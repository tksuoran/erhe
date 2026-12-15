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
  a character: `update(const Character_state&, float dt, Character_input&)`
  once per fixed step, where `dt` is the step about to run;
  `on_teleported()` and `on_navigation_changed()`, which a bot plans on
  ("Bots"); `describe()` and `get_path_corners()` for the report.
- `Scripted_driver` (`scripted_driver.hpp`): the driver of every character
  in play but the player's. It asks for the input last set with `set_input()` (MCP
  `character_set_input`) on every step until the next set; a set with
  `jump_pressed` requests one jump, which the next `update()` delivers as
  one press and then clears.
- `Player_driver` (`player_driver.hpp`): the player's driver, from the
  player's controls (`doc/editor/game.md` "Player input").
- `Bot_driver` (`bot_driver.hpp`): a bot's driver, from a path to its goal
  on the navigation mesh ("Bots"); `Bot_settings`, `Bot_state` and
  `Bot_failure` are in `bot_types.hpp`.
- `Character_controller` (`character_controller.hpp`): constructed from an
  `IWorld`, a `Character_settings`, the start feet position and yaw, an
  optional collision filter and an optional touch sensor margin (a bot's in a
  round, `doc/editor/game.md` "Rules"); it owns the `ICharacter` it creates in that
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
- `Character.bot_speed_scale` is the bot behaviour value
  (`Bot_settings::speed_scale`, default 1, not below 0, not inheriting): the
  speed scale a bot walks its path at ("Bots"). Properties show its row for a
  node of kind `bot` only; `resolve_bot_settings()` reads it.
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

`Scene_characters` (`scene_characters.hpp`) is the group's node system, and
the `Pickup` group's (`doc/editor/game.md` "Pickups")
(`doc/erhe/scene.md` "Node systems"), one per scene, owned by `Scene_root`
(`get_scene_characters()`) and driven by the scene's node-system change
sites: a node carrying the group that enters the scene gets an entry, one
that leaves loses it, and a change of the kind adds or removes the entry.
The entries keep registration order, so the steps visit the characters in
the same order on every run. A mutex guards them: the change sites run on
load workers too, and the render phase reads them for the visualization.

## Play

The play state belongs to the scene's `Scene_play` (`scene/scene_play.hpp`),
one per scene, owned by `Scene_root` (`get_scene_play()`): whether the scene
plays, the fixed step count and the recorded start poses of the characters
and the dynamic bodies. It drives `Scene_characters` through `begin_play()`,
`end_play()` and `abandon_play()`. `play()`, `stop()` and the node writeback
run on the main thread's prepare phase, which they assert. `Scene_characters`
calls `record_character()` and `restore_character()` under its mutex, so the
mutex of `Scene_play` is the inner one and no call into `Scene_characters`
holds it.

- `play()` records each character node's start pose - its world transform,
  once per play - and creates a `Character_controller` at the node's world
  position (the feet) and yaw (its -Z axis seen from above) with the
  resolved settings, gives it a `Scripted_driver` (the player's character a
  `Player_driver` unless the play's player driver is `bot`, `doc/editor/game.md`
  "Play and stop"; a bot's first goal replaces it, "Bots") and starts the fixed step count at 0. It records the dynamic bodies for the stop as well
  (`doc/editor/game.md` "Play and stop"). A node outside the active subtree (`Item_base::is_active()`
  false) gets no controller until it becomes active; a node deactivated
  during play loses its controller and keeps its start pose, and a
  reactivated one gets a new controller at its node's pose without
  recording another start pose.
- `play_scene()` is the entry point of `Game_play::play()` (MCP
  `game_play`, `doc/editor/game.md`): it
  refuses a scene without a physics world, with static physics off or
  already playing, and while a save, Export or navigation build runs or work is in flight
  (`doc/editor/physics.md` "Play"). A playing scene simulates whatever
  the scene's simulation setting (`doc/editor/game.md` "Play and stop").
- `stop()` destroys the controllers and drivers and, for a revert, writes
  each recorded start back: the node's local transform, or its world pose
  when its parent changed during the play, whether or not the character has a
  controller (`doc/editor/physics.md` "Play").
  `stop_scene()` (`Game_play::stop()`, MCP
  `game_stop`) refuses while a save, Export or navigation build reads the
  scene, since the stop writes the character nodes.
- A character added while playing (a create, an insert, the undo of a
  delete, a kind set) records its start pose and gets its controller at
  once. One removed while playing (a delete, its kind set to `none`) loses
  its controller and its node is written back to its start pose as it
  leaves, so an undo of the delete brings it back there.
- A scene that closes or is destroyed while playing ends play without
  writing its nodes (`Scene_play::abandon()`); a close is refused while a save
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
- `set_driver()` replaces a playing character's driver.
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
     the character's state; a bot's pending plan runs here ("Bots").
  2. Each controller's `update_fixed_step(input, dt)` composes the velocity,
     calls `ICharacter::set_linear_velocity()` and `ICharacter::update(dt)`,
     and refreshes its `Character_state`; the node of its ground body (a
     body of `Node_physics_system`) is recorded for `get_character_state`.
  3. `IWorld::update_fixed_step(dt)` steps the world, which integrates the
     pushes the characters gave dynamic bodies.
  4. `Scene_characters::after_world_step()` applies the round's rules to the
     step's trigger enters and bot stops (`doc/editor/game.md` "Rules").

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

## Bots

`Bot_driver` is the driver of a bot with a goal. It fills the same
`Character_input` as the scripted and the player's drivers, for the same
`Character_controller`; nothing in the controller knows a bot (R3 of
`doc/plans/simple_game.md`). That single controller type is the guarantee
that a bot walks as a player does; `character_verify.py --only-bots` shows it
by giving a scripted character a bot's input at every step, from the bot's
start, and getting the bot's trajectory bit for bit.

- The path: `Bot_path_source::find_path(start, goal, out_path)` fills the
  driver's own `Navigation_path_result` (`doc/editor/navigation.md` "Islands
  and queries"), whose corners vector is refilled, so a plan allocates
  nothing once it has grown; a step holds no container. Its first corner is
  the start snapped onto the mesh and its last the goal snapped onto it, so a
  goal off the mesh is reached at its snapped point; the report gives the
  distance to both. `get_cell_height()` gives the paths' height resolution.
  In a scene the source is `Scene_bot_path_source`: the installed navigation
  mesh's `find_path()` with the seed search extents (`seed_search_radius`,
  `seed_search_height`) and its build's `cell_height`, on the main thread,
  where the fixed steps run. Without an installed mesh, and in a build
  without `ERHE_USE_DETOUR`, it reports no navigation mesh.
  `editor_game_tests` passes hand-built paths.
- The driver's values come from the controller's `Character_settings`, the
  path source's cell height c and the bot speed scale s, with v =
  `walk_speed` times s (clamped to `[0, max_speed_scale]`, as the input's
  is), a = `ground_acceleration`, r = `radius`:
  - the arrival radius r, also the reach radius of a corner;
  - the reach height `max_climb` + r tan(`max_slope`) + c: how far the feet
    may lie above or below a corner the bot is within r of - a step beside
    it, the walkable rise over r, and the mesh's height resolution;
  - the fall height `max_climb` + c: a landing lower than this below the
    last ground is a fall, which no path of the mesh holds;
  - the stuck time 2v / a + r / (v cos(`max_slope`)), plus two fixed steps.
    It is the slowest progress of a character that follows: reversing its
    velocity at a corner (2v / a, the velocity moving through rest at the
    ground acceleration, with no net displacement) and then covering r up
    the steepest walkable ground (its horizontal speed there is v
    cos(`max_slope`)). Each part rounds up to whole steps, hence the two
    steps. It is infinite when v or a is 0. It does not cover a bot held up
    by something the navigation mesh does not hold: another character or a
    dynamic body ("Progress");
  - the leave distance r + v^2 / a: r plus the farthest a character drifts
    while its velocity turns onto a new segment.
- Each step: a landing lower than the fall height below the last ground
  asks for a plan; a pending plan runs, from the character's position. A
  following bot passes each corner it reaches - within the arrival radius
  seen from above and within the reach height - and asks for a move toward
  the next corner at speed scale s, facing it. A plan starts at the second
  corner when the bot reaches the first (the snapped start), else at the
  first: the walk onto the mesh is a leg of its own. Toward the path's end
  it asks for no move while braking from its speed toward the end (that
  speed squared over twice `ground_braking`) comes to rest within the
  distance left. It has arrived when it is within the reach height of the
  end and its distance seen from above plus the braking drift of its speed
  in any direction is within the arrival radius, so it comes to rest within
  the radius. A bot that is not following asks for no move and stands.
- States (`Bot_state`): `idle` (no goal), `following`, `arrived`,
  `no_path` with its `Bot_failure` (`no_navigation_mesh`,
  `no_start_polygon`, `no_end_polygon`, `different_islands`,
  `search_failed`, `partial_path_exhausted`) and `stuck`.
- A bot plans at these events only:
  - `set_goal()`: unless it follows (or has arrived by) a path planned for a
    goal within the arrival radius of the new one, so a goal set every step
    plans only when it has moved;
  - a change of the installed navigation mesh (`doc/editor/navigation.md`
    "Scene state", `Character_driver::on_navigation_changed()`), for a bot
    that follows, is stuck or found no path;
  - a teleport (`apply_pending_teleports()`,
    `Character_driver::on_teleported()`), for a bot with a goal;
  - a fall (the fall height), for a bot with a goal;
  - leaving its path: its distance from the current segment, seen from
    above, is over the leave distance; only a segment the bot has been on,
    which a corner index past the first means;
  - the end of a partial path, which it reaches as it arrives at a complete
    one: it plans from there, and when that plan's end is reached from where
    it stands it reports `no_path` (`partial_path_exhausted`).
- Progress: a following bot comes the reach radius closer to its current
  corner within the stuck time; the window starts again at each plan, each
  corner passed and each such progress. When the window runs out the bot
  reports `stuck` and stands, or it reaches the path's end as above when it
  is within reach of it. A stuck bot plans again only at the events above:
  the navigation mesh's query filter selects polygons by their flags, which
  every bot shares, so there is no query that leaves one segment out, and a
  plan from the same place returns the same path. A path over a ledge in
  (`max_climb`, `max_climb` + `cell_height`], which the navigation mesh may
  join (`doc/editor/character_test_level.md`), ends so, and so does a bot
  blocked by another bot or a dynamic body, until its next event (in a round
  the game's rules set goals, `doc/editor/game.md` "Rules").
- A `Bot_listener` given to the driver is told each stop - `arrived`,
  `no_path`, `stuck` - from `update()`, once per stop; the scene's bots tell
  `Scene_characters`, whose round reads the stops.

In the scene, `Scene_characters::set_bot_goal(node_id, goal)` (MCP
`character_set_goal`) sets or clears a playing bot's goal; it is refused for
a character whose kind is not `bot`, one without a controller and the play's
player, unless the play drives its player as a bot (`Player_driver_kind::bot`,
`doc/editor/game.md` "MCP"): then the player takes goals as a bot does, with
a `Bot_driver` that has no listener. The first goal replaces the bot's `Scripted_driver` with a
`Bot_driver` made from the controller's settings and the node's bot values;
until then a script drives the bot with `character_set_input`. A clear
leaves the bot driver idle. The bot driver lives as long as the controller:
the next play, or a reactivation, starts with the scripted driver again.
Every driver describes itself (`Character_driver::describe()`: its name and,
for a bot, its report) and gives the corners of a path it follows
(`get_path_corners()`), which `get_character_state` and the visualization
read.

## Visualization

The Debug Visualization popup's "Characters" toggle
(`Debug_visualizations_settings::characters`, per view, default on) draws
each character of the view's scene with the editor's line renderer: the
capsule (two rings, four side lines and the half sphere arcs) and a facing
line from mid height, `radius + 0.5` m long. Without play the capsule stands
at the node's pose with the resolved radius and height, in blue. While
playing it stands at the controller's feet, colored by ground state - green
grounded, yellow on steep ground, orange not supported, red in air - with a
0.5 m ground normal line from the feet. A bot with a path draws its
corners, lilac, or red while it is stuck or found no path, and a magenta
cross at the corner it walks toward with, while following, a line from the
bot to it. The render phase reads the controllers under the physics step
mutex.

## MCP

`src/editor/mcp/mcp_server_game.cpp`; positions in world space, yaw in
radians (yaw 0 faces -Z, "Types").

- `character_create {scene_name, name, position, yaw, kind, settings}`:
  inserts a character node under the scene root, executed at once and
  undoable; `kind` `player` (default) or `bot`; `settings` holds overrides by
  `Character_settings` field name (finite, not negative; an unknown field is
  refused); `bot_speed_scale` sets `Character.bot_speed_scale`. Returns
  `{scene_name, node, node_id, kind, overrides, settings, bot}` with the
  resolved settings and bot values (`{speed_scale}`).
- `game_play {scene_name, player_node_id, round, player_driver}` / `game_stop {scene_name}` /
  `get_game_state {scene_name}`: "Play"; each returns `{scene_name, playing,
  character_count, playing_count, step_count, simulation_running}` and the
  fields of `doc/editor/game.md` "MCP", plus `stopped` (it was playing) from
  `game_stop`. A refusal of either is a tool error naming its reason.
- `character_set_input {node_id, move, facing_yaw, speed_scale, jump}`:
  sets the scripted driver's input; `move` is `[x, z]`. Refused for a
  character whose scene is not playing and for one with another driver.
- `character_set_goal {node_id, goal}` / `{node_id, clear: true}`: "Bots";
  returns `{node_id, scene_name, goal, bot}`. A refusal names its reason.
- `get_character_state {node_id}`: `scene_name`, `node`, `node_id`, `kind`,
  `playing` (has a controller), `scripted`, `player`, `driver` (`none`,
  `scripted`, `player`, `bot`), `position`, `velocity`,
  `horizontal_speed`, `yaw`, `ground_state` (`on_ground`,
  `on_steep_ground`, `not_supported`, `in_air`), `ground_normal`,
  `ground_node_id` (null when the ground is no node's body), `grounded`,
  `steps_since_grounded` (null before the first grounded step),
  `step_count`, `teleport_count` (teleports since play), `overrides` and
  `settings` (the controller's while playing, the resolved ones otherwise),
  `bot_settings` (`{speed_scale}`, resolved from the node), `input` (what
  the driver asked for the last fixed step: `{move, facing_yaw, speed_scale,
  jump}`) and `bot`: null without a bot driver, else `{state, failure, goal`
  (as requested), `plan_pending, corner_index` (the corner it walks toward),
  `corner_count, corners, path_complete, path_length, remaining_length`
  (from the position along the corners left), `distance_to_goal,
  distance_to_path_end` (to the requested goal and to the snapped one),
  `plan_count, stuck_count, arrival_radius, reach_height, fall_height,
  stuck_time` (before the two steps of rounding; null when infinite),
  `leave_distance, speed_scale}`. Without play, `position`
  and `yaw` are the node's. A script waits on `step_count`, never on time.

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

Its `Bot_driver` cases run the driver with the controller on static boxes
against hand-built paths, each catching: following an L-shaped path's
corners and resting within the arrival radius (a skipped corner, an overshoot,
pushing after arrival); no path without a mesh and across islands, standing
(walking without a path, a lost failure); stuck at a wall within the stuck
time of being stopped, its derived values, then standing without a plan
(endless pushing, a late or self-repeating report); a goal moved within the
arrival radius planning nothing and one moved farther planning once into the
same corner storage (planning per goal set, a kept old path, a reallocated
path); a navigation change planning a following bot and not an arrived one,
and a teleport planning (a path of a replaced mesh, a path from the old
place); leaving the path planning again; a partial path's end planning once,
then `partial_path_exhausted` (stopping for good, or planning every step); a
snapped start beyond the leave distance at speed scale 0.5 and 1 walked onto
with one plan (planning every step and never moving); `arrived` only within
the arrival radius and the reach height, at speed scale 1 and 2 and fixed
steps of 1/240 and 1/60 s, on a path whose last segment is short and at a
right angle (arrival from the speed's magnitude, outside the radius); a bot
pushed off a raised walkway planning once on its landing and reporting the
floor's other island, never arrived (following seen from above only); and the
stuck time not firing up a ramp 1 degree under the slope limit at speed scale
0.5 and 1, nor at two sharp corners at ten times the ground acceleration (a
stuck time short of the slowest legitimate progress).

`scripts/character_verify.py` (`--editor <binary>`, default the macOS or
Linux headless Debug editor) launches the headless editor through
`prepared_asset_verify.Editor` (`doc/testing.md` "Verify scripts") and runs
its check groups in one editor, in the order below; without an `--only-*`
argument it runs all of them. Group `--only-basic`: in a new scene with a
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
outcome (R4).

Group `--only-bots` opens the test level, builds its navigation mesh and runs
bots under manual time, one fixed step per editor frame, every step of every
bot read. First, all at once in a play without a player, one bot per station
type at its station's start: `ramp_half`, `ramp_under` (the steepest
walkable ramp) and `stairs` up and back down, `bowl`, `ridge`, `bridge`,
`door_wide` (at bot speed scale 0.5), `ledge_climb` and `rock`, and a bot
from the bridge's island west to the stairs platform, whose path runs along
the terrain lanes' feet and turns at the foot corner of the 50 degree ramp
(`island_west`). Each leg
plans once; each arrives and rests, grounded, within the arrival radius of
its goal and within the characters' contact distance of its height
(`FOOT_HEIGHT` of the creation script); the walks down `ramp_half`,
`ramp_under`, `stairs`, `bowl` and `ridge` are grounded at every step, the
`stairs` and `bridge` bots stand on the `Stairs` and the `Bridge`, the rock's
path turns at a corner and is longer than the straight line, and the
half-speed bot's fastest speed is half the walk speed within the rounding of
a position difference over a step (two float ulps of its largest coordinate
over the step). The `door_narrow` bot's goal, on another island, reports
`no_path` (`different_islands`) and the bot does not move for 300 steps. A
bot sent onto `ledge_over` (when the navigation mesh joins it; otherwise a
bot whose own `max_climb` is under the `ledge_low` block) reports `stuck`
within the derived stuck time of being stopped at the face, then, once braked
(its speed over `ground_braking`), does not move, plan or report again.
Second, the rock bot's input at every step, given to a scripted character
from the same start in a play of its own, walks the bot's trajectory bit for
bit. Third, two bots in a play without a player: a goal change at half the
path plans once, from straight above the bot's position to the new goal; a
static box placed across the other bot's path and a navigation mesh rebuild,
made without a step between them, tell both bots to plan again, and the next
plan goes around the box; both arrive, each with one plan per goal set and
navigation change, and a bot at speed scale 1 walks at the walk speed. Last,
a play with the level's player and a bot following a goal reports the
drivers `player` and `bot`, and `character_set_input` is refused for the bot.
The group logs no warning or error, and `character_set_goal` is refused
before play and for a character of kind `player`. Both backends pass.

Groups `--only-game` and `--only-play` follow (`doc/editor/game.md`
"Verification"); the play group exits the editor, so it runs last.

## Future work

- [../plans/simple_game.md](../plans/simple_game.md)
