# Game play

Stability: experimental

Playing a scene with a player inside the editor: the player's input
commands, `Player_driver`, the follow camera and what a stop gives back. The
characters, their controllers and the play state they share with every play
are [character_controller.md](character_controller.md); the level that proves
them is [character_test_level.md](character_test_level.md). The code lives in
`src/editor/game/`; `Game_play` (`game_play.hpp`) is the editor part that
owns the player's side of play.

## Play and stop

A scene plays with a player or without one, and one player plays at a time.

- A playing scene's physics steps while it plays, whatever the editor's
  simulation setting (`Physics_config::dynamic_enable`, ruling G7 of
  `doc/plans/simple_game.md`); every other open scene steps as the setting
  says. `App_scenes::is_simulating()` is the one rule the steps, the node
  -> body pass, the writeback edges, the Physics tool's and the Transform
  tool's physics drags and MCP `physics_drag` read. Play and stop do not write
  the setting; the Physics window shows a playing scene that simulates with
  the setting off next to its checkbox. The setting itself is read only where
  it is shown or edited (the Physics window, MCP `toggle_physics` and
  `get_game_state`'s `simulation_setting`) and where startup clears it
  without static physics.
- `Game_play::play(scene, player)` starts play through
  `play_scene_characters()` (`doc/editor/character_controller.md` "Play"). With
  a player it is refused while a player plays in any scene, while the scene
  plays without a player, for a node that is not a character of the scene and
  for an inactive one; then the player's character gets a `Player_driver`
  instead of the `Scripted_driver`, `Game_play` becomes the scene's
  `Play_observer`, the game's commands take the input ("Player input") and
  the follow camera takes a viewport camera of the scene ("Follow camera").
  The player is remembered by node id for the play: a player character
  deactivated and reactivated, or deleted and restored by an undo, gets a
  `Player_driver` again.
- `Scene_characters::play()` records, besides the characters' start poses,
  every node with a dynamic rigid body (`Node_physics_system::get_bodies()`,
  intended motion mode dynamic): its parent, its local and world transforms
  and the body's linear and angular velocity. A body created or made dynamic
  during play is not recorded and stays as play left it.
- `Game_play::stop(scene)` stops through `stop_scene_characters()`. The stop
  destroys the controllers under the system's mutex and takes the recorded
  poses out; the writes run after the mutex is released, since the scene's
  transform propagation takes the item host mutex, which the change sites hold
  when they take the system's. The recorded bodies are restored in three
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
  parents. A body asleep at play and
  woken during it is restored awake with its recorded velocities, and the
  simulation puts it back to sleep. With a player the stop gives the input
  back and the camera node its local transform from play (its world
  transform when its parent changed). A refused stop changes nothing.
- The player's side ends in `Game_play::end_player_play()`, the one place
  that gives the input focus back and clears the scene's `Play_observer`: at
  the stop, at the scene's close (`Close_scene_message`, camera not
  restored), when the scene is destroyed while playing
  (`Play_observer::on_play_abandoned()` from
  `Scene_characters::abandon_play()`) and at editor exit, where the teardown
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
  (`doc/erhe/physics.md` "Box3D backend"). Its `ignored_body` takes the
  character's own body; a character has no body in the world yet
  (`doc/plans/simple_game.md` step 9 gives it one), so `Game_play` passes
  none. The boom returns to full length at the first pose without a hit.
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

## MCP

`src/editor/mcp/mcp_server_game.cpp`, as in
`doc/editor/character_controller.md` "MCP":

- `game_play {scene_name, player_node_id}` plays through
  `Game_play::play()`; `player_node_id` names the player's character, and
  without it play has no player. `game_stop` stops through
  `Game_play::stop()`.
- `get_game_state` and the play and stop replies carry `simulation_running`
  (the scene steps: `App_scenes::is_simulating()`), `simulation_setting`
  (the editor's `Physics_config::dynamic_enable`), `player_node_id` (null
  without a player), `input_focus` (the game's commands hold the input) and
  `camera`: null without a player, else `{node_id` (the camera node driven,
  or null), `position`, `rotation_xyzw`, `target` (the pivot),
  `boom_length`, `full_boom_length`, `shortened`, `yaw`, `pitch}`.
- `get_character_state` reports `player`; `character_set_input` is refused
  for the player's character, which is not scripted.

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
  full again after a half turn; an ignored body that does not shorten it; the
  look's turn direction and pitch clamp.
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
  pointer leaves the viewport stops moving the player; that Space jumps to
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
  the editor exits with code 0 and logs no error. Both backends pass.

## Future work

- [../plans/simple_game.md](../plans/simple_game.md)
