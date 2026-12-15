# Game play

Stability: experimental

Playing a scene with a player inside the editor: the player's input
commands, `Player_driver`, the follow camera, the round of the collection
game (ruling G2 of `doc/plans/simple_game.md`) with its pickups and HUD, and
what a stop gives back. The
characters, their controllers and the play state they share with every play
(`Scene_play`) are [character_controller.md](character_controller.md); the level that proves
them is [character_test_level.md](character_test_level.md). The code lives in
`src/editor/game/`; `Game_play` (`game_play.hpp`) is the editor part that
owns the player's side of play.

## Play and stop

A scene plays with a player or without one, and one player plays at a time.

- A playing scene's physics steps while it plays, whatever the scene's
  simulation setting (`Physics_config::dynamic_enable`, ruling G7 of
  `doc/plans/simple_game.md`); every other open scene steps as its own
  setting says. `App_scenes::is_simulating()` is the one rule the steps, the node
  -> body pass, the writeback edges, the Physics tool's and the Transform
  tool's physics drags and MCP `physics_drag` read. Play and stop do not write
  the setting; the Physics window shows a playing scene that simulates with
  the setting off next to its checkbox. The setting itself is read only where
  it is shown or edited (the Physics window, MCP `toggle_physics` and
  `get_game_state`'s `simulation_setting`) and where startup clears the
  default of new scenes without static physics.
- `Game_play::play(scene, options)` starts play through
  `play_scene()` (`doc/editor/character_controller.md` "Play").
  `Play_options` holds `player` (a character node, or none), `round` (`Round_rules::on`, the default: with a player
  a round runs, "Rules") and `player_driver` (`Player_driver_kind::input`, the
  default, or `bot`: a script gives the player goals, "MCP"). With
  a player it is refused while a player plays in any scene, while the scene
  plays without a player, for a node that is not a character of the scene and
  for an inactive one; then the player's character gets a `Player_driver`
  instead of the `Scripted_driver`, `Game_play` becomes the scene's
  `Play_observer`, the game's commands take the input ("Player input") and
  the follow camera takes a viewport camera of the scene ("Follow camera").
  The player is remembered by node id for the play: a player character
  deactivated and reactivated, or deleted and restored by an undo, gets a
  `Player_driver` again.
- `Scene_play::play()` records, besides the characters' start poses,
  every node with a dynamic rigid body (`Node_physics_system::get_bodies()`,
  intended motion mode dynamic): its parent, its local and world transforms
  and the body's linear and angular velocity. A body created or made dynamic
  during play is not recorded and stays as play left it.
- `Game_play::stop(scene)` stops through `stop_scene()`. The stop
  (`Scene_play::stop()`) destroys the controllers under the mutex of
  `Scene_characters` and takes the recorded poses out under its own; the
  writes run with both released, since the scene's transform propagation
  takes the item host mutex, which the change sites hold when they take
  these two. The recorded bodies are restored in three
  passes, so no restore moves another restored node and none reads a stale
  world transform:
  1. Each node under its recorded parent, or with no parent (taken out by a
     delete, which an undo puts back under the recorded parent), gets its
     recorded local transform; then `Scene::update_node_transforms()`
     propagates them (a plain node between two bodies included).
  2. Each node under another parent gets its recorded world transform,
     parents before children, each followed by the propagation.
  3. Each body still in the scene takes its node's pose: a dynamic body at
     once through `Node_physics_system::apply_node_pose()` (its activation
     kept) with the recorded velocities; a body a selection holds kinematic
     through `teleport_to_node()`, without velocity. A node an undo holds out
     of the scene gets a body from its pose when it returns.

  Then the characters' start poses are written through their current
  parents, and each pickup the round collected gets back its visibility from
  before the collect ("Pickups"). A body asleep at play and
  woken during it is restored awake with its recorded velocities, and the
  simulation puts it back to sleep. With a player the stop gives the input
  back and the camera node its local transform from play (its world
  transform when its parent changed). A refused stop changes nothing.
- The player's side ends in `Game_play::end_player_play()`, the one place
  that gives the input focus back and clears the scene's `Play_observer`: at
  the stop, at the scene's close (`Close_scene_message`, camera not
  restored), when the scene is destroyed while playing
  (`Play_observer::on_play_abandoned()` from
  `Scene_characters::abandon_play()`, called by `Scene_play::abandon()`) and at editor exit, where the teardown
  of `Editor` calls `Game_play::shutdown()` before any part is destroyed (the
  focus change walks every command). The destructor of `Game_play` verifies
  that nothing is left to release. An undo that removes the camera node
  drops it (`Items_removed_message`), and the follow camera then drives no
  node.
- The UI affordance is `Game.toggle_play`: F6, or Commands > Game > Play or
  Stop. It stops the player's play when one runs; otherwise it plays the
  scene of the hovered viewport (else the last hovered one) with that scene's
  first character of kind `player` in registration order, and logs the
  refusal as a warning when there is none or play is refused. The game has
  no XR or controller bindings: in a headset session play stops by the
  keyboard or the menu.

While any scene plays:

- Undo and redo are refused (`Operation_stack::get_play_refusal()`, the
  shared `get_scene_play_refusal()` text), from every entry point: the menu,
  the Operations window, the keys and MCP `undo` / `redo`.
- A save, Export, Bake World-Space Meshes or glTF export of the playing scene
  is refused (`doc/editor/character_controller.md` "Play").
- With a player, keys, mouse and controller input reach only the game's
  commands ("Player input").
- The ImGui windows and menus keep their input: Hierarchy and Properties
  edits, menu commands and deletes run. A deleted body node is restored by
  the stop as pass 1 states.

Operations executed during play (a delete, a property edit, an MCP
`set_node_transform`) stay on the undo stack. Undoing one after the stop puts
back the state it recorded during play: a delete's undo inserts the node with
the transform the stop gave it (a recorded body or character is back at its
pose at play), and a transform edit's undo writes the pose the node had in
play when the edit was made.

## Player input

The game's commands are registered by `Game_play`, which is their
`Command_host`, and bound by default to:

| Command | Default binding | Effect while a player plays |
|---|---|---|
| `Game.move_forward` / `move_backward` / `move_left` / `move_right` | W / S / A / D, press and release | held moves, relative to the camera's yaw |
| `Game.jump` | Space, press and release | one jump per press |
| `Game.look` | right mouse drag | turns and pitches the follow camera |
| `Game.toggle_play` | F6, and the menu entry | "Play and stop" |

- While a player plays, `Game_play` is the input focus host of
  `erhe::commands` (`Commands::set_input_focus_host()`,
  `doc/erhe/commands.md`): key, mouse and controller events reach only the
  game's commands. Taking the focus gives every other command's both-edge key
  binding the release of each held key (the fly camera's held moves end) and
  ends a press waiting for its gesture and the running mouse gesture; giving
  it back does the same for the game's commands.
- The move, jump and look commands are focus-only
  (`Command::is_focus_only()`): without the focus they take no input, so
  their keys reach the fly camera and the tools, and the Input Bindings
  window lists no conflict between them and other hosts' bindings.
  `Game.toggle_play` takes input with and without the focus.
- `Game_play` suspends the fly camera when it takes the camera
  (`Fly_camera_tool::suspend_camera_control()`: its motion ends and it writes
  no camera node) and resumes it when it gives the input back
  (`resume_camera_control()`).
- `Game_play` keeps the controls (`Player_controls`) and hands every change
  to `Scene_characters::set_player_controls()`, which keeps a copy for a
  controller made later in the same play and gives it to the player's
  `Player_driver` under the system's mutex; nothing is polled.
- A key released while ImGui has the keyboard never reaches the commands, so
  the held moves and the held jump key end at each hover change of the
  viewports (`Hover_scene_view_message`), the notification the fly camera's
  movement ends on.
- A jump is a press of a released key: `Game.jump` sees both edges and a key
  repeat of the held key (the platform window delivers repeats as presses)
  does not jump again.
- The look drag holds the cursor in the hovered viewport, as the fly
  camera's turn does; a pixel turns the camera by `look_radians_per_pixel`,
  right turns right and down looks down.

`Player_driver` (`player_driver.hpp`, in `editor_game_tests`) is a
`Character_driver` filled from `Player_controls`:

- The move is `forward_axis * direction_of_yaw(camera_yaw) + right_axis *
  right`, with right `direction_of_yaw(camera_yaw - pi/2)` and each axis the
  held key toward it less the one away, scaled to length 1 when longer (a
  diagonal walks at the walk speed); opposite keys cancel.
- While it moves the facing is the move's yaw; without a move the facing is
  kept. The speed scale is 1.
- `set_controls()` latches a `jump_pressed` request and the next `update()`
  delivers it as one `Character_input::jump_pressed` edge, as
  `Scripted_driver` does.

## Follow camera

`Follow_camera` (`follow_camera.hpp`, in `editor_game_tests`) is a third
person orbit (ruling G4 of `doc/plans/simple_game.md`):

| `Follow_camera_settings` | Default | Meaning |
|---|---|---|
| `boom_length` | 4 m | pivot to camera in the open |
| `probe_radius` | 0.2 m | radius of the sphere cast along the boom |
| `pivot_height_fraction` | 0.9 | pivot above the feet, times the character's height |
| `initial_pitch` | -0.35 rad | the pitch at play, below the horizon |
| `min_pitch` / `max_pitch` | -1.4 / 1.0 rad | the look's clamp |
| `look_radians_per_pixel` | 0.005 | the look's rate |

- At play the yaw is the player character's and the pitch the initial one.
  The camera's rotation is the yaw about +Y times the pitch about +X; it
  looks along its -Z at the pivot.
- `compute_pose()` sweeps the probe sphere from the pivot backward along the
  boom (`IWorld::cast_shape()`, `doc/erhe/physics.md` "Scene queries") and
  stands the camera at the hit's distance, or at the boom length without a
  hit, so level geometry does not come between the camera and the
  character; on Box3D the probe ends 3.75 to 5 mm into the surface it hits
  (`doc/erhe/physics.md` "Box3D backend"). Only level geometry shortens it
  (D5 of `doc/plans/simple_game.md`): its filter ignores every
  character's body (`Query_characters::ignore`, `doc/erhe/physics.md`
  "Characters"), the player's own and the bots' passing behind it. The boom returns to full length at the first pose without a hit.
- `Game_play` drives an existing viewport camera node of the scene: the
  hovered viewport's camera, else the last hovered one's, else that of the
  first viewport showing the scene; with none, the follow camera computes
  its pose and drives no node.
- The pose is computed and written to the camera node (`set_world_from_node`
  with the node's world scale kept) at play, when a look drag turns it, and
  when the fixed steps' writeback changed the player's pose:
  `Scene_characters::write_node_transforms()` marks the change and
  `Scene_root::after_physics_simulation_steps()` calls
  `notify_player_moved()` after the writeback's owner-writes scope, which
  calls `Game_play::on_player_moved()`. An idle player costs no cast. While
  a save, Export or navigation build reads the scene, the camera node is not
  written.

## Rules

A round of the collection game runs while a player plays with
`Play_options::round` on: the player collects the scene's pickups, every bot
chases the player, and a bot that touches the player sends it back to its
start; collecting every pickup wins. There is no lost state and no lives: a
touch costs the walk back. A new round is a stop and a play.

`Game` (`game.hpp`, in `editor_game_tests`) is the round: its state
(`Round_state`: `none`, `playing`, `won`), the score (pickups collected), the
pickup count, the caught count and the player's start point. It knows no
scene; `Scene_characters` owns one per scene and tells it what the trigger
events and the play changes mean, under the system's mutex.

- Start, in `Scene_characters::begin_play()` before the controllers are made: each
  pickup node that is active and visible gets its sensor ("Pickups") and
  counts; the player's start point is its node's pose at play. Each bot (kind
  `bot`, not the player) then gets a controller with a touch sensor 0.05 m
  larger than its capsule (`Character_create_info::touch_sensor_margin`) and
  the player's position as its goal, through the call `character_set_goal`
  uses. A bot that joins a playing round (a create, a reactivation) does the
  same.
- Enters: the scene's trigger callback hands each enter to
  `Scene_characters::on_trigger_enter()` inside the world's step, which keeps
  it; `after_world_step()`, which `Scene_root` calls right after the world's
  step in the same fixed step, reads them. An enter of a pickup's sensor
  counts toward the pickup's `player_enter_count` or `other_enter_count`
  (`get_game_state`). Only an enter whose other character is the player's
  is a round event: a pickup not collected yet (once per step), or a bot's
  touch sensor. A bot in a pickup, a dynamic body in a sensor and every exit
  change nothing.
- One step's events apply in a fixed order, whatever order the world
  reported them in (Jolt reports them from its job threads):
  `Game::apply_step()` collects every pickup of the step first, then counts
  at most one catch if the round still plays. So the last pickup and a touch
  in one step win the round, and no catch follows. A catch teleports the
  player to its start point (`Character_controller::teleport()`, a teleport
  of `get_character_state`'s `teleport_count`; the writeback writes the node
  there).
- Goals: a bot's goal follows the player at two events, never per frame: the
  player moved (`Scene_characters::write_node_transforms()`, the change site
  of the player-moved notification), and a bot stopped
  (`Bot_listener::on_bot_stopped()` of `Bot_driver`: arrived, no path or
  stuck, kept during the driver's update and read by `after_world_step()`).
  `Game::should_retarget_bot()`, which `Scene_characters` asks, gives a
  stuck bot the player's position at once (a retry from where it stands,
  which plans again, so a bot blocked by another one tries again after each
  stuck time). At the other events the goal follows only when its shift to
  the player exceeds both the arrival radius and a quarter
  (`c_retarget_remaining_fraction`) of the bot's remaining path length
  (`Bot_driver::get_remaining_length()`). A shift under a quarter of the
  remaining path turns the bot's last leg by at most 14 degrees (asin 0.25)
  and lengthens its walk by at most the shift, which the next plan takes
  back; near the player the threshold falls to the arrival radius. On the
  test level the bots' goals change 0.45 to 0.6 times a second while the
  player walks (`--only-game`); one per arrival radius would be 13 a second
  at the 4 m/s walk speed.
- The last pickup wins the round: every bot's goal is cleared and the bots
  stand; touches no longer count. The round stays won until the stop.
- The player leaving the play during a round - its node deleted or
  deactivated, its kind set to `none` - ends the round while play goes on
  (`abort_round()`): `Round_state::none`, the sensors removed, every bot's
  goal cleared, and the collected pickups' visibility given back after the
  steps; the HUD goes with it.
- A pickup added while a round runs is not part of it. A pickup that leaves
  the scene or is deactivated during the round loses its sensor and, when not
  collected, the count, and does not come back by a reactivation; a deleted
  collected one keeps its score and gets its visibility back as it leaves.
- The stop ends the round (`Round_state::none`, the counts 0), removes the
  sensors and resets the play options; the next play starts a clean round.

The trigger enters, the round events and the bot stops of a step are kept in
persistent vectors, cleared at their use, so a steady-state step allocates
nothing.

## Pickups

A pickup is the `Pickup` value group of a node (`pickup_properties.hpp`;
`doc/erhe/property_system.md` section 4.31): `Pickup.enabled` is the key, and
`Pickup.radius` (default 0.5 m, not below 0.05 m) is the radius of its sensor,
a kinematic sensor sphere at the node's world origin that a round creates
(`Scene_characters::start_round()`) and the stop removes. The radius is read
when a round starts. `Scene_characters` is the group's node system: it keeps
the pickups in registration order.

A collected pickup's node is hidden after the steps:
`Scene_characters::apply_pickup_visibility()`, which
`Scene_root::after_physics_simulation_steps()` calls outside the physics step
mutex. The node's visibility before the collect (its local value, or none) is
recorded at the collect and written back by the stop, outside the system's
mutex. A pickup that is hidden when a round starts is not in the round. The test level's
pickups are icosahedron meshes without a body that carry `pass_through`, so
they are no navigation input (`doc/editor/navigation.md` "Input") and hiding
them leaves the navigation mesh current.

## HUD

`Game_play::draw_hud()`, called by `Viewport_window::imgui()` for each
viewport, draws over a viewport of the player's scene while a round runs: a
box at the top left with "Pickups n / N   Left l   Caught c" and a line of
help, which after the win says the round is won and that F6 stops (play
again for a new round). It reads `Scene_characters::get_round_report()` where
it draws, so it keeps no copy of the round, and formats with
`fmt::format_to_n()` into a stack buffer.

## MCP

`src/editor/mcp/mcp_server_game.cpp`, as in
`doc/editor/character_controller.md` "MCP":

- `game_play {scene_name, player_node_id, round, player_driver}` plays
  through `Game_play::play()`; `player_node_id` names the player's character,
  and without it play has no player. `round` (default true) runs the round
  ("Rules"). `player_driver` `bot` makes the player a scripted player: it
  starts with the scripted driver, and `character_set_goal` gives it goals
  that a `Bot_driver` without a listener walks, as a bot's; the game counts it
  as the player all the same. `game_stop` stops through `Game_play::stop()`.
- `get_game_state` and the play and stop replies carry `simulation_running`
  (the scene steps: `App_scenes::is_simulating()`), `simulation_setting`
  (the scene's `Physics_config::dynamic_enable`), `player_node_id` (null
  without a player), `input_focus` (the game's commands hold the input) and
  `camera`: null without a player, else `{node_id` (the camera node driven,
  or null), `position`, `rotation_xyzw`, `target` (the pivot),
  `boom_length`, `full_boom_length`, `shortened`, `yaw`, `pitch}`, and
  `round`: `{state, score, pickup_count, pickups_left, caught_count,
  start_position, player_driver, pickups: [{node_id, name, position,
  in_round, collected, player_enter_count, other_enter_count}], bots:
  [{node_id, name, playing, position, driver, state, goal, plan_count,
  plan_pending, remaining_length, arrival_radius}]}`.
- `get_character_state` reports `player`; `character_set_input` is refused
  for the player's character driven by the input.

A script drives the player with the input gesture tools over the viewport
(`key_press`, `mouse_drag`, `inject_input_events`; `doc/agents/mcp_ui_driving.md`):
the events enter as window input events and take the editor's path through
ImGui and `erhe::commands` to the game's commands, `Game_play` and the
`Player_driver`. The platform window layer is not on that path;
`inject_input_events` stands in for its key repeats with repeated presses.

## Verification

- `editor_game_tests`: `Player_driver.moves_relative_to_the_camera_yaw`
  (forward, right, left, back and a diagonal at four camera yaws, the facing,
  opposite keys cancelling), `Player_driver.delivers_each_jump_press_as_one_edge`;
  `Follow_camera_fixture.*` on the backend's world: the full boom in the
  open, looking at the pivot from behind at the initial pitch; the boom
  shortened by a wall behind (the probe's center a radius from the face on
  Jolt, 3.75 to 5 mm closer on Box3D, with float rounding the only slack) and
  full again after a half turn; a character's body on the boom, which a
  query that hits characters hits, does not shorten it
  (`characters_do_not_shorten_the_boom`); the
  look's turn direction and pitch clamp.
- `editor_game_tests`: `Game.*`, each catching: a win before the last pickup
  or never, a pickup counted twice and counting after the win
  (`collecting_every_pickup_wins_and_each_counts_once`); a round without
  pickups won at its start; a catch counted outside a playing round and a
  stop that leaves counts for the next round
  (`a_catch_counts_while_playing_and_a_new_round_starts_clean`); a deleted
  pickup that keeps the round from being won (`a_dropped_pickup_leaves_the_count`);
  a step's outcome that depends on the order of its enters - the last pickup
  and a touch in either order win with no catch, a pickup and two touches in
  either order give one pickup and one catch
  (`a_steps_outcome_does_not_depend_on_the_order_of_its_enters`); and,
  through `Game::should_retarget_bot()` with a real `Bot_driver`, a goal that
  follows within the arrival radius or within a quarter of the remaining
  path, a stuck bot that never retries, and a goal that falls behind: a
  player walking from 2 m to 22 m away from a standing bot moves its goal at
  most 1 + log(11) / log(1.25) times, one plan each, where one per arrival
  radius would be 67
  (`a_bot_goal_follows_the_player_by_its_shift_against_the_remaining_path`).
  `Bot_driver.tells_its_listener_each_stop_once`: an arrival, a stuck stop and
  a no-path stop each told once, for the right driver.
- `erhe_commands_tests`: `Binding_overrides.input_focus_host_takes_the_input_while_set`
  and `Binding_overrides.focus_only_command_takes_input_only_with_the_focus_and_conflicts_with_its_host_only`.
- `scripts/character_verify.py --only-play` (doc/editor/character_controller.md
  "Verification" for the script): a second open scene with a dynamic box in
  the air, then the character test level, with the simulation setting off; a
  player 1.375 m east of the Slide Wall facing +X, a scripted pusher at
  `push_light`, and a dynamic box under a moved and turned parent; real input
  events over the viewport. It checks that play takes the input and simulates
  the level while the setting stays off and the other scene's box does not
  move; that a click and the Delete key do not reach the selection tool and
  undo and redo are refused; that the follow camera drives the viewport's
  camera node, looks at the pivot, and its boom ends the probe at the wall's
  face within the backend's cast range; that a right drag of -314 px turns
  the yaw by 1.57 rad and the boom is full length; that W and D walk within
  0.5 degrees of the camera's forward and right; that a W held while the
  pointer leaves the viewport for another shown ImGui window (the largest that
  lies inside the OS window and does not overlap the viewport, from
  `get_imgui_windows` and `get_imgui_hosts`; none is a failure)
  stops moving the player, with `get_input_state`'s `hovered_scene` no longer
  the level; that Space jumps to
  the jump height (within 3 cm), a held Space jumps once and repeated
  presses of a held Space jump once; that a save is refused; and that
  `game_stop`, read in the same frame, gives back the pushed and the
  untouched box's node transform and body position and velocities, the
  camera node's transform and both characters' start poses bit-exactly with
  the setting still off; after which the Delete key and a click reach the
  selection tool again, and an undo brings the box deleted during play back
  at its pose at play. With the setting on, a falling box's node and body
  pose and its non-zero velocity at play come back bit-exactly. A body -
  plain node - body chain that play moves is at its world poses at play on
  the stop frame. The group ends with `request_exit` while a player plays:
  the editor exits with code 0 and logs no error. It plays without the round
  (`round` false); the exit plays with it. Both backends pass.
- `scripts/character_verify.py --only-game`, on the character test level with
  its navigation mesh built, under manual time with four fixed steps per
  editor frame and every frame read: the level's five pickups are Pickup items
  out of any round before play; a play with the level's player
  (`player_driver` `bot`) starts a round of all five from the player's start,
  with every bot's goal at the player and the follow camera's boom at full
  length through the player's own body. With the bots standing (bot speed
  scale 0), a bot teleported into a pickup is reported by that pickup's
  sensor (`other_enter_count` 1) within the sensor's reach and does not
  collect it. The player walks to each pickup in turn - from the bridge's
  island to the stairs platform past the 50 degree ramp's foot corner - and
  collects it, the score counting one per pickup, and the last one wins. At
  every read every bot's goal lies within its retarget threshold of the
  player, a changed goal is the player's position for a shift beyond the
  threshold, and each bot's goal changes lie between the bounds the walk and
  the thresholds give (float rounding: 8 float32 ulps of the coordinates);
  after the win the bots stand idle and the collected pickups are hidden. A
  collected pickup deleted then leaves the round with its score kept. The
  stop, read in the same frame, ends the round; after an undo of the delete
  brings that pickup back as a Pickup item, every pickup has its visibility
  from before the round, and the player, the bots and the pickup nodes are at
  their poses at play bit-exactly. A second round starts clean; a pickup
  deactivated in it leaves it; the player walks 4 m from its start and
  stands, the bots (speed back to the default) chase it, and the first touch
  sends it back exactly to its start (one catch, one teleport) while the round
  goes on, the bots then taking the start as their goal. The player deleted
  then ends the round and the bots stand. The second stop and the undo of the
  player's delete restore every node bit-exactly, and the group logs no
  warning or error. Both backends pass.

## Future work

- [../plans/simple_game.md](../plans/simple_game.md)
