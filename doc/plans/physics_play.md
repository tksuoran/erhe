# Physics play

Status: in progress

Physics in the editor is off until the user plays a scene. Play is started
and ended from the viewport toolbar, the end either keeps what the simulation
did or reverts the scene to its state at the play's start, and while a scene
plays the editor refuses the edits that would conflict with the simulation.
A node has an animation or a rigid body, never both.

This plan extends `doc/editor/physics.md`, `doc/editor/game.md` "Play and
stop", `doc/editor/character_controller.md` "Play" and
`doc/editor/operations.md` "Live edits". It is a document of its own beside
`doc/plans/physics.md`: that plan is the backlog of the physics library and
its backends (Box3D sweeps, drag gaps), a list without steps, and this one is
one design with ordered steps and a harness. It closes the first agent item
of `doc/plans/open_items/editor_ui.md` (a rigid body on an animated node
rewrites the node's base transform) through E3.

Its sibling is `doc/plans/animation.md` (more animatable properties, the
scene sequence). The two are worked as one series: this plan owns the
exclusivity rule (E), what a play admits of animation (B) and the order of
both plans' steps ("Combined order with the animation plan"); the animation
plan owns channels, keying, playback and the sequence. A label of the other
plan is written "the animation plan's P1".

Labels: R rulings, F facts of the present code, A assumptions, P play state,
T toolbar and controls, V revert and keep, G gate, E exclusivity, B physics
play beside animation playback, M migration, Q decisions, S steps, O
combined order, H harness, X risks.

## Rulings

User, 2026-12-15:

- R1 Physics is disabled by default.
- R2 The toolbar has an enable physics toggle, with an option to revert to
  the state before the play started.
- R3 While physics plays, operations that would conflict with physics are
  refused.
- R4 For now an object has animation and no physics, or physics and no
  animation. Combining them is future work ("Out of scope").
- R5 The recommended answers of Q1 - Q5 ("Decisions").

## How it works today

Read from the source at `e17d2a6ad`; nothing was run. "Assumptions" lists
what was not read to the bottom.

- F1 Two switches, `Physics_config::static_enable` and `dynamic_enable`
  (`src/editor/config/definitions/physics_config.py`), both default true.
  `static_enable` decides whether a scene gets a physics world; the world is
  made from the editor's value when the scene is made (`editor.cpp`,
  `scene_commands.cpp`, `scene_open_operation.cpp`, `item_tree_window.cpp`),
  while consumers read the scene's own copy (`app_scenes.cpp`,
  `merge_operation.cpp`, `is_static_physics_enabled()` in
  `scene/scene_settings_defaults.cpp`) or the editor's (`brushes/brush.cpp`).
  `dynamic_enable` is a scene setting, written by every save
  (`doc/editor/settings_codegen_scene_reference.md` section 4), edited by the
  Physics window checkbox "Physics enabled" and by MCP `toggle_physics`, which
  records a `Scene_settings_operation`.
- F2 `App_scenes::is_simulating()` (`src/editor/app_scenes.cpp`) is
  `static_enable && (dynamic_enable || Scene_characters::is_playing())`. It
  gates the fixed steps, the node -> body pass and the body -> node writeback.
  `App_scenes::after_physics_simulation_steps()` calls
  `Scene_root::set_physics_simulation_running()` every frame and the callee
  detects the edge.
- F3 A play state exists already: `Scene_characters::play()` / `stop()`
  (`src/editor/game/scene_characters.cpp`), entered through
  `play_scene_characters()` / `stop_scene_characters()`, `Game_play`
  (`Game.toggle_play`, F6) and MCP `game_play` / `game_stop`. A scene plays
  with a player or without one. `play()` records every dynamic body
  (`Body_start`: node, parent, local and world transform, linear and angular
  velocity) and every character's start pose; `stop()` always restores them,
  in three passes (`restore_bodies()`). The record holds no xformOp stack and
  no activation state.
- F4 While any scene plays, undo and redo are refused
  (`Operation_stack::get_play_refusal()`, `get_scene_play_refusal()` in
  `scene/scene_root.cpp`) and every writer of the scene to a file refuses
  (`Scene_save_service::start()`, MCP `export_gltf`, the glTF export of the
  Operations window). Everything else runs: Hierarchy and Properties edits,
  deletes, MCP `set_node_transform`; their operations stay on the undo stack
  (`doc/editor/game.md` "Play and stop").
- F5 The body -> node writeback, `Node_physics_system::
  after_physics_simulation()` (`src/editor/scene/node_physics_system.cpp`),
  calls `Node::set_world_from_node()` for each dynamic body. With the
  animated layer present, `Xformable::set_parent_from_node()`
  (`src/erhe/scene/erhe_scene/node.cpp`) routes the write to
  `write_animation_base_transform()`, which sets the three authored
  components. So a simulated body on a node an applied animation drives
  overwrites the authored base each step, and a stop or a save yields the
  physics pose. The same function respawns a body that falls below y = -100
  at (0, 8, 0).
- F6 The animated layer exists only while `Animation_player` has applied an
  animation (`Animation::apply()` / `clear_applied()`,
  `doc/erhe/scene.md` "Animation playback"). The player is one object for the
  editor and holds one animation; `set_animation()`, `play()` and `seek()`
  each lead to an apply, `stop()` clears the layer. A channel names a target
  item and any animatable registered property of it; the editor's keying
  makes transform channels only (`key_nodes()`,
  `animation/animation_keying.cpp`).
- F7 Selecting a node with a body makes the body kinematic until the
  selection ends (`Scene_root`'s selection subscription,
  `m_physics_disabled_nodes`, `Node_physics_system::begin_interaction()`),
  except a dynamic body held by a live joint, which the Transform tool pulls
  through a constraint (`transform/physics_driven_drag.cpp`).
- F8 The node -> body pose pass (`apply_pending_node_poses()`) runs only
  while the scene simulates; writes made while it does not are applied by the
  first pass after it resumes. The shape scale pass
  (`apply_pending_shape_scales()`) runs every frame with a world.
- F9 `Operation_stack` has one admission rule,
  `get_operation_admission(request, save_hold, live_edit)`
  (`operations/live_edit.hpp`): a save holds everything, a live edit refuses
  `execute_now()` and holds `queue()`. `get_undo_block_reason()` feeds
  `begin_live_edit()`, undo, redo and the start of a save
  (`Scene_save_service::is_scene_quiescent()`). The MCP dispatcher runs only
  the tools of `Mcp_server::get_live_edit_tools()` while a live edit is open,
  a table checked against the dispatch table at startup.
- F10 Changes that reach a scene outside the stack: tools that apply a change
  live and record at the end (the Transform tool, the Properties rows' edit
  sessions, the Curve and Lattice tools, kit previews, terrain strokes), the
  animated layer, `Scene_commit_queue` commits of async loads and raytrace
  builds, the worker completions of `queue_from_thread()` (the mesh
  operations of `operations_window.cpp`), expression evaluation
  (`doc/erhe/property_system.md` D22) and the node systems.
- F11 `IWorld::save_state()` / `restore_state()`
  (`src/erhe/physics/erhe_physics/iworld.hpp`) snapshot the whole simulation
  on Jolt (transforms, velocities, activation, contacts) and need the same
  set of bodies at restore; Box3D has no snapshot and warns
  (`box3d/box3d_world.cpp`).
- F12 `Scene_view::viewport_toolbar()` (`src/editor/scene/scene_view.cpp`)
  draws the toolbar of every viewport window and of the headset view; a
  commented line there marks where the physics entry was meant to go.
- F13 `Node_transform_operation` records a node's local transform and its
  xformOp stack before and after and restores them with
  `Node::restore_local_transform()`.
- F14 Fourteen scripts call `toggle_physics` (list in M3), and
  `mcp_server_tests.cpp` does once. `scripts/character_verify.py` and
  `doc/editor/game.md` describe edits made during play (a character created,
  deleted or changed while playing).
- F15 While a player plays, the follow camera writes a viewport camera's
  node with `Node::set_world_from_node()` each frame and the stop restores it
  (`game/game_play.cpp`); the write takes the route of F5 when the camera
  node carries the animated layer.
- F16 Two writers change a node's authored transform without an operation:
  the fly camera (`scene/frame_controller.cpp`) on its camera node, and
  `adopt_playback_pose()` (`animation/animation_keying.cpp`), which makes a
  paused playback pose the authored one; the Transform tool calls it when a
  gesture starts, the fly camera when the user moves an animated camera.
- F17 The function keys F1 and F3 - F10 have default bindings; F5 is
  `create new rendertarget` (`scene/scene_commands.cpp`) and F6 is
  `Game.toggle_play`.

## Assumptions

Each is checked by the step that depends on it, before that step's code.

- A1 A scene's settings JSON passes the codegen reader, so a field with
  `removed_in` is dropped when an existing file loads
  (`migrate_scene_settings_json()` exists beside it and was not read). S7.
- A2 The writeback and the fixed steps mark no scene dirty and record
  nothing, so a reverted play leaves the save state as it was. S2.
- A3 `apply_pending_node_poses()` can place bodies without giving them a
  velocity when the scene is stopped (a teleport form of the write). Read in
  S6: false for the pass as it was, whose `set_world_transform()` gives a
  kinematic physical body a velocity and does not move it before a step; a
  stopped scene has a pass of its own, `place_pending_bodies()`, which
  teleports (`IRigid_body::teleport()`) and re-targets nothing.
- A4 Ctrl+F6 and Ctrl+Shift+F6 have no default binding, and a binding with a
  modifier does not also run the command bound to the bare key (F6,
  `Game.toggle_play`). S5.
- A5 The Transform tool's physics-driven drag records no operation, and so
  reaches no autokey, when it releases a body that stayed dynamic. Read in S3:
  false outside a play (the release records a transform entry and autokeys);
  during a play the release records nothing (`doc/editor/transform.md` "Edits
  while a scene plays").
- A6 Every MCP tool that changes a scene without an operation is found by
  reading the dispatch table (475 entries). Read in S3: the table of the tools
  that run is `Mcp_server::get_play_tools()`.
- A7 Geometry graph evaluation driven by a scene node (`transform_from_node`)
  commits through a path the gate holds. Read in S3: false, it writes the bound
  nodes directly, so the Geometry Graph window holds its runs itself.
- A8 The follow camera's write on a camera node that carries the animated
  layer rewrites the node's authored base, as F5's writeback does (F15; read,
  not reproduced). S10.

## Design

### Play state

- P1 One play state per scene, `Scene_play` (`src/editor/scene/
  scene_play.hpp`), owned by `Scene_root`: `Scene_play_state::stopped` or
  `playing`, the play's record (V1) and the entry points `play_scene(context,
  scene_root, options)` and `stop_scene(context, scene_root,
  Play_end::keep | Play_end::revert)`, which replace
  `play_scene_characters()` and `stop_scene_characters()`.
  `Scene_characters` keeps the characters, their controllers and the round,
  and is driven by `Scene_play`. A play with a player (`Game_play`) is a play
  whose options name the player; it ends with `Play_end::revert` only, as
  `doc/plans/simple_game.md` rules. In both plans "play", "stop", "keep" and
  "revert" of a scene name this state; animation has "playback" and a
  "transport" (B1).
- P2 A scene simulates exactly while it plays: `App_scenes::is_simulating()`
  becomes `scene_root.get_scene_play().is_playing()`. `dynamic_enable` is
  removed from `Physics_config` (M1). Play state is session state: no file
  holds it and no undo entry records it.
- P3 A stopped scene with a world keeps its bodies, shapes and joints, and
  they follow every edit: bodies come and go with their nodes, the shape scale
  pass runs, and the node -> body pose pass runs for stopped scenes too,
  placing each queued body at its node without velocity (A3). Both passes
  drain lists that the nodes' transform observers fill, so a frame without an
  edit does nothing. So collision queries used while editing (Align, the kit
  reports, brush placement, MCP queries) read current poses. Invariant: every
  body of a stopped scene has zero velocity; `stop_scene()` establishes it.
- P4 `static_enable` stays the editor's switch for "scenes get a physics
  world" (needs a restart). The one question code asks about a scene is
  `Scene_root::has_physics_world()`; the reads of the scene's and the
  editor's `static_enable` listed in F1 become that call, and the field
  leaves the scene's copy of the group.
- P5 Each scene plays or stops on its own, and several may play. One player
  plays at a time (`doc/editor/game.md`).
- P6 `play_scene()` refuses, with a text that names the cause, when the scene
  has no world, is already playing, is read by a save, Export or navigation
  build, when `Operation_stack::get_undo_block_reason()` names a reason (an
  open live edit, a Timeline drag among them), when work is in flight for
  the scene (queued operations, async operations, `Scene_commit_queue`
  commits, asset loads, a held row or slider: the test a save start makes; a
  PVS or lightmap bake), and when the scene
  holds an exclusivity conflict (E6). On success it ends the Transform tool's
  gesture, applies the pending node poses, takes the record, wakes every
  dynamic body (a created, loaded or kept body is asleep), sets the state,
  calls `Scene_root::set_physics_simulation_running(true)` and sends
  `Scene_play_message` on `App_message_bus`. `stop_scene()` calls it with
  false; the per-frame call of F2 is removed.
- P7 The selection's kinematic hold (F7) is removed: a stopped scene needs
  none, and in a playing scene a selected body stays dynamic. The
  physics-driven drag of a jointed dynamic body stays the Transform tool's
  response in a playing scene.

### Toolbar and controls

- T1 `Scene_view::viewport_toolbar()` shows the play controls of the view's
  scene under the label "Physics", so each viewport shows and controls its
  own scene, the headset view included:
  - stopped: Play. Disabled with the refusal of P6 as its tooltip when play
    would be refused.
  - playing without a player: Stop (keeps the result, V3) and Revert (V2).
  - playing with a player: Stop, which reverts.
  A view without a scene, or a scene without a world, shows the controls
  disabled. The controls start and end the physics play alone; the animation
  plan's Q6 holds the alternative that they also drive the sequence.
- T2 Which scene plays: the controls of a playing scene's viewports are drawn
  in the accent color the Autokey combo uses when armed, and the status bar
  (`Window_imgui_host::set_status_bar_callback`) names every playing scene
  and what plays it ("Physics: <scene>", with a player "Game: <scene>").
  Both read `Scene_play`; the status text is rebuilt on `Scene_play_message`.
  Animation playback is shown by its own windows (the animation plan's T2).
- T3 Commands, with entries under Commands > Physics and user-editable
  bindings (`doc/editor/input_bindings.md`): `Physics.toggle_play` (play the
  scene of the hovered viewport, else of the last hovered one; when it plays
  without a player, stop keeping the result) and `Physics.revert`. Defaults
  Ctrl+F6 and Ctrl+Shift+F6 (F17, A4). `Game.toggle_play` keeps F6.
- T4 MCP, with explicit scene names (`doc/agents/mcp_api_guidelines.md`):
  `physics_play {scene_name}`, `physics_stop {scene_name, result: "keep" |
  "revert"}`, `get_physics_play_state {scene_name}` (`scene_name`, `state`,
  `step_count`, `player_node_id`, `conflicts` as E6 lists them). A refusal is
  an error reply carrying the refusal text. `toggle_physics` and the
  `simulation_setting` field of `get_game_state` are removed (M2).
- T5 The Physics window shows the same controls in place of its "Physics
  enabled" checkbox, and the conflict list of E6.

### Revert and keep

- V1 The record, taken by `play_scene()`: for every node the simulation can
  write - each node with a dynamic body, in `Node_physics_system::
  get_bodies()` order, and each character node - the node (shared), its
  parent, its authored local transform as `Trs_transform`
  (`authored_parent_from_node_transform()`) and its xformOp stack
  (`copy_xform_op_stack()`). No velocity is recorded: P3 makes it zero. The
  game's record (pickup visibility, the follow camera's node) stays with
  `Scene_characters` and `Game_play`. The gate (G1) keeps the set of bodies,
  the parents and the shapes as they were, so the record covers everything a
  stop has to write.
- V2 Revert: release every physics drag of the scene, destroy the
  controllers, write each recorded node with `Node::
  restore_local_transform(local, stack)` - the call an undo of a transform
  uses (F13), so a reverted node is bit for bit the node an undo gives - run
  `Scene::update_node_transforms()` once, then place each body at its node
  with zero velocity. Parents are unchanged and local transforms do not
  depend on each other, so one pass in any order is exact for parent and
  child bodies; passes 2 and 3 of today's `restore_bodies()` go. Nothing is
  recorded on the undo stack and the scene's save state is as before the
  play (A2).
- V3 Keep: the same stop, without the node writes. The nodes whose local
  transform or xformOp stack differs bit for bit from the record become one
  undo entry, "Physics play", a compound of `Node_transform_operation`s with
  the record as "before" and the present state as "after", handed to the
  stack as an operation whose first execute changes nothing (the terrain
  stroke's precedent, `doc/editor/operations.md` "Live edits"). No difference
  records nothing. Undo of the entry gives the pre-play scene, redo the kept
  one, and the scene is unsaved as after any recorded edit. Bodies get zero
  velocity.
- V4 Undo and redo stay refused while any scene plays (F4), so the history
  under a play does not move.
- V5 A save, Export, Bake World-Space Meshes or glTF export of a playing
  scene stays refused (F4): a file never holds played poses.
- V6 A scene that closes while playing, and the editor's exit, end the play
  without writing a node (`abandon_play()`, F3): the result is discarded with
  the scene. The close itself is admitted (G3).

### Gate

- G1 The rule: while any scene plays, the recorded state of every scene is
  frozen. One function states it, `Operation_stack::get_play_refusal(action)`
  (it exists, F4), and the two funnels that already carry the live edit rule
  apply it (F9). Q1 holds the alternatives; the design keeps the function's
  inputs (action, later the operation's scene and class) so a narrower rule
  changes the function and no call site.
- G2 The stack, in `get_operation_admission()` with a third input
  `Play_hold::none | playing`:
  - `execute_now()`: refused, `Operation_outcome::refused`, the operation's
    error is the refusal text.
  - `queue()` from the main thread: refused the same way and dropped. It is
    not held: an edit made during a play must not land after the play's end.
  - `queue_from_thread()`: held until no scene plays. P6 starts a play with
    no work in flight and G3 starts none, so the hold is the rule for work of
    another origin, stated once here. A held operation is no work in flight:
    a second scene's play (P5) does not wait for it.
  - `begin_live_edit()`, undo, redo and the start of a save or status job:
    each asks `get_play_refusal(action)` beside `get_undo_block_reason()`. The
    latter never names a play: `get_play_refusal()` and `get_stop_refusal()`
    (`scene/scene_play.hpp`) read it, so a play named there would refuse its
    own keep and every second scene's play (P5).
  - The play's own entry (V3) is recorded by `stop_scene()` after the state
    is `stopped`, and is admitted while another scene still plays. The node
    writes of a revert are in the same position; the messages it sends for them
    (`node_touched`, the committed transform announcement) make no subscriber
    queue an operation.
- G3 MCP: the dispatcher runs only the tools of a table
  `Mcp_server::get_play_tools()` while a scene plays, checked against the
  dispatch table at startup as `get_live_edit_tools()` is. A tool is in the
  table when it reads, drives input, or changes session state only: the live
  edit table plus `physics_play`, `physics_stop`, `get_physics_play_state`,
  `game_play`, `game_stop`, `get_game_state`, the character tools
  (`get_character_state`, `character_set_input`, `character_set_goal`),
  `physics_drag`, `drag_selection` for the drag of P7, the physics, scene
  and animation read tools, `select_items` and the tools that only change a
  selection, the viewport and camera tools, `render_scene_image`,
  `advance_time`, the animation transport (`animation_playback`,
  `set_animation_target`), `close_scene` and `request_exit`. Every other tool
  is refused with the refusal text, `batch` when any of its calls is. A step
  of either plan that adds a tool of those kinds adds it to the table.
- G4 Tools that apply a change before they record it ask the same function
  when the gesture starts and do not start it: the Transform tool (gizmo,
  numeric fields, snaps; the refusal comes before its pose adoption, F16;
  its physics-driven drag of P7 is the exception and records nothing, A5),
  the Properties rows (drawn disabled through the one row path,
  `windows/dependency_property_rows.cpp`), the Hierarchy's drag, delete,
  paste, create and context menu entries, the Curve, Lattice, kit, terrain,
  foliage, paint and mesh component tools (those that open a live edit are
  refused by G2 already), the Animation window's keying and key drags, the
  menus' import, open, paste and delete entries. These are affordances: a
  path that misses one is still refused at G2 when it records, and restores
  its live change as `doc/editor/operations.md` "Live edits" requires of
  every such caller.
- G5 What stays available in a playing scene: selection and hover, viewport
  camera navigation and the fly camera (which writes its camera node as it
  does in a stopped scene, F16), viewport and debug visualization settings,
  the Physics tool (drag, push, pull) and MCP `physics_drag`, the Transform
  tool's physics-driven drag, the game's input, the animation transport
  (B3), render and screenshot tools, every read. Scene close and exit (V6).
- G6 What the freeze covers, by path, each refused at G2 or G3: node
  transforms (gizmo, numeric fields, MCP `set_node_transform`), property
  edits and expressions, hierarchy edits (create, delete, reparent, reorder,
  duplicate, paste, group), import and scene open, brush and kit placement,
  mesh, curve, terrain, foliage and paint edits, geometry and texture graph
  edits, material and physics value edits, scene settings, variant selection,
  animation, key, clip and sequence edits, undo and redo of earlier edits.
- G7 Derived state that follows the simulation or the playhead is not an
  edit and runs: transform propagation, bounds, raytrace instance
  transforms, expressions that read a simulated node, layout nodes, the
  animated layer. Geometry graph evaluation that a simulated node drives is
  held while the scene plays and runs once at the stop (A7), as a save holds
  it.
- G8 Reaching the user: a disabled control carries the refusal as its
  tooltip; a refusal that follows an action (a key command, a drop, a
  viewport drag) is logged as today and shown in the status bar until the
  next press of any device or the end of the last play. An MCP caller gets an
  error reply with the same text: "<action>
  of '<scene>' refused: the scene is playing; stop or revert the play first".

### Animation and physics exclusivity

This section is the one statement of the rule for both plans.

- E1 A node is physics-bound when it carries a rigid body of any motion mode
  (`Node_physics.motion_mode` other than none), a character
  (`Character.kind` other than none) or a pickup. Joints connect bodies and
  add no node to the set.
- E2 A node is animated when any channel of any animation of its scene names
  the node as its target, whatever the property and however many components:
  a transform component, `Item_base.visible`, a value of a light, camera or
  mesh prim (each is a node). A node is transform-animated when such a
  channel drives translation, rotation or scale (`get_animation_path()`
  classifies it; a scale-only channel counts, since the scale rebuilds the
  body's shape). A channel whose target is not a node (a material, the scene
  item) makes no node animated. Both are properties of the authored
  channels: they hold whether or not the animation is applied, placed on a
  sequence or playing. Q4 holds the narrower reading.
- E3 The rule: a physics-bound node is not animated and has no
  transform-animated ancestor. A descendant of a physics-bound node may be
  animated: its pose is relative to the body. Skin joints are nodes and fall
  under the same rule: a ragdoll's bones carry bodies and no channel. With
  the rule the writeback of F5 never meets the animated layer.
- E4 The properties of the physics value groups (`Node_physics.*`,
  `Character.*`, `Pickup.*`, joint, physics material and collision filter
  values) take no channel. The editor's keying makes no such channel today
  (F6), and the animation plan's N1 keeps it so: none of them is declared
  animatable. This plan adds a check of it and no code.
- E5 One predicate states E3, `get_exclusivity_refusal(scene, node, change)`
  with `Exclusivity_change::add_channel | add_body | reparent`
  (`src/editor/scene/animation_physics_exclusivity.hpp`), and one scan built
  on it lists a scene's conflicts, `collect_exclusivity_conflicts(scene,
  out_conflicts)`. They are applied:
  - at authoring, both ways. The editor's keying funnel
    (`animation/animation_keying.cpp`: `key_nodes()`, which the animation
    plan's K1 generalizes to `key_items()`) refuses a channel on a
    physics-bound node or on an ancestor of one, for every path into it
    ("+ Key", autokey, the Properties rows, MCP `animation_create_key`). The
    operations that give a node a body, a character or a pickup (brush and
    kit placement, MCP `create_physics_body`, the Properties rows of the two
    groups, `Character.kind`) refuse an animated node or one under a
    transform-animated ancestor. `Item_parent_change_operation` and paste
    refuse a move that would break E3. Each refusal names the node and the
    other side ("'<node>' has a rigid body; remove the body to key it").
  - at `play_scene()` (P6), through the scan. This is where the rule takes
    effect whatever path brought the data in.
- E6 A file that has both on a node (glTF with `KHR_physics_rigid_bodies`,
  USD, a prefab instance) is loaded whole: nothing is dropped, and a save
  writes back what was read. The conflict is reported when the load finishes
  (one warning per node in the log, one status bar line with the count), the
  scene's conflicts are listed in the Physics window and by MCP
  `get_physics_play_state`, each with its node and the animations that hold
  the channels, and until none is left the scene does not play (P6). Its
  animations and its sequence play as in any stopped scene: the simulation
  does not run, so nothing meets the animated layer, and the user sees what
  each side does before removing one. Each list entry offers the two
  resolutions as undoable operations: remove the body, or remove the node's
  channels (for an ancestor conflict, the ancestor's transform channels). Q3
  holds the alternatives.
- E7 The follow camera is a writer of the same kind (F15, A8): a play with a
  player refuses a viewport camera whose node is transform-animated (E2),
  with a text that names the camera.

### Physics play beside animation playback

What the two kinds of play do to each other in one scene. The animation
plan's playback state is its P1 - P4.

- B1 Two states. A scene's `Scene_play` (P1) and its `Scene_animation` (the
  animation plan's P1) are separate members of `Scene_root`; neither reads
  or writes the other, and no file holds either. Until the animation plan's
  S11 the editor-wide `Animation_player` stands for `Scene_animation` in
  every statement of this section.
- B2 E3 makes the two write disjoint sets of nodes, so neither can change
  what the other computes. Starting a play, and ending it with keep or with
  revert, leaves the playback state, the playhead and the animated layer as
  they are; the transport changes nothing of a play. Both advance once per
  frame, the playback by the frame advance (the animation plan's P2) and the
  simulation by that frame's fixed steps.
- B3 During a play the transport stays available - play, pause, stop, seek,
  scrub, the choice of source and of edit target, in the Animation and
  Timeline windows and through MCP `animation_playback` - because it changes
  session state only (G5). Every edit of an animation, a key, a clip or a
  sequence is a recorded edit and is frozen with the rest (G1, G6). Autokey
  keys nothing during a play: it runs at the end of a gesture or a row edit,
  and G4 starts none (A5 for the one drag that stays). Pose adoption (F16,
  the animation plan's K4) runs during a play only for the fly camera's own
  camera node.
- B4 Record, keep and save. The record (V1) holds simulated nodes, and by E3
  none of them is animated, so its authored transforms are also the shown
  ones. An animated node is in neither the record nor the "Physics play"
  entry (V3), and a revert writes none. A save is refused while the scene
  plays (V5); what a save writes of a property that holds an animated value
  is the animation plan's Z6.
- B5 A play with a player follows B1 - B4. A character is physics-bound
  (E1), so its node has no channel: a character moved by its controller and
  posed by a clip is "Out of scope". The follow camera's camera is E7.

## Behavior that ends

- The "Physics enabled" checkbox, `toggle_physics` and
  `Physics_config::dynamic_enable`; physics running in a scene that nobody
  played.
- Moving a selected body with the gizmo while the simulation runs (F7).
- Edits during a game play (F4, F14): a character created, deleted or changed
  while playing, and the restore passes that served them.

## Migration

- M1 `Physics_config` version 2 removes `dynamic_enable` (`removed_in=2`). An
  existing scene file opens stopped, with every body at its authored pose
  (A1). Files hold no other play state.
- M2 `toggle_physics` stays for the length of S7 - S9 as a call of
  `play_scene()` (`enabled: true`) and `stop_scene(Play_end::keep)`
  (`enabled: false`) with its present reply, so the scripts that only start
  and stop the simulation run unchanged across the default's change. S9
  removes it.
- M3 Scripts that call `toggle_physics`: `character_verify.py`,
  `joint_constraint_assets_verify.py`, `joint_visualization_verify.py`,
  `level_tools_verify.py`, `mcp_ragdoll_spider.py`,
  `physics_node_pose_gate.py`, `pvs_verify.py`, `scene_roundtrip_verify.py`,
  `shadow_fit_ab.py`, `shadow_fit_capture.py`, `terrain_verify.py`,
  `test_editor_mcp.py`, `creations/common.py`,
  `creations/creation_17_rock_piles.py`; `physics_drag_joint_sweep.py` needs
  a running simulation without calling it; `mcp_server_tests.cpp` reads
  `dynamic_enable` in one settings case. The skill reference
  `.claude/skills/erhe-creations/references/physics_rigs.md` and
  `doc/agents/mcp_server_usage.md` describe the tool.
- M4 What each kind of use becomes:
  - "off" at the start to keep the scene still (`pvs_verify.py`,
    `shadow_fit_*.py`, `joint_visualization_verify.py`): the call goes.
  - on, wait, off, then read poses (`level_tools_verify.py`, the creations):
    `physics_play`, the wait, `physics_stop` with `keep`.
  - an edit while the simulation runs, to see bodies react (`terrain_verify.py`
    groups around the static body wake, `physics_node_pose_gate.py`,
    `character_verify.py` edits during play): stop keeping, edit, play again,
    then observe; a check whose subject is an edit during play is removed
    with the behavior ("Behavior that ends").
  - scripts and tests that never call the tool and read poses of bodies that
    fell on their own are found by the pass after S8 (O4); each is given an
    explicit play.
- M5 `scripts/scene_roundtrip_verify.py` has a known failing check named
  physics drift (`doc/plans/scene_roundtrip_failures.md`); S8 re-reads it,
  since a stopped scene no longer moves between a save and a load.

## Decisions

Answered (user, 2026-12-15: "Proceed as recommended"): the recommendation of
each is the ruling, and the design labels above state it. The alternatives
stay listed as what a later request could pick up.

- Q1 Scope of the freeze. Recommended: G1, every recorded edit refused while
  any scene plays. It is one rule with no per-operation classification, undo
  is refused in that state already, and R3's "anything that would conflict"
  is inside it. Alternatives: (b) freeze only the playing scene, which needs
  every operation to name its scene (`collect_item_references()` is not
  complete for that today); (c) per operation class, admitting edits that
  cannot reach the simulation (material values, lights, keys of an animation
  that E3 keeps apart from every body), which needs a class on every
  operation and a flag on every property that feeds physics. Both are
  refinements of `get_play_refusal()` and can follow.
- Q2 A play with a player (`Game_play`) under the same gate. Recommended:
  yes; one play state, one rule. It ends the edits during a game play that
  `doc/editor/game.md` describes and `character_verify.py` checks.
- Q3 A loaded file with animation and physics on one node. Recommended: E6 -
  load whole, report, refuse the physics play until the user resolves it,
  and leave animation playback alone. Alternatives: (b) also refuse playback
  of an animation that holds a conflict, and of a sequence that places one,
  which adds a refusal to the transport and takes away the preview that
  shows which side to remove; (c) the loader drops the body, or the
  channels, and reports it, which loses data on the next save.
- Q4 What counts for R4. Recommended: E1 - E3 as written, the ruling's
  words: a body of any motion mode, any channel on the node itself,
  transform channels above it. Its cost: a value of the node that itself
  carries the body cannot be keyed (`Item_base.visible`,
  `Gprim.display_color`, a light or camera value when that prim carries the
  body); the same value on a child prim and every material value can. It is
  the widest refusal, and narrowing it later admits more without changing
  what a saved file means, while widening later would turn saved scenes into
  conflicts. Alternatives: (b) only a transform channel makes a node
  animated (E2's transform-animated, for the node as for its ancestors), and
  any other channel on a physics-bound node is admitted - no added code, the
  simulation and the clip never write one value, and it reads R4 as "one
  writer per transform" where the ruling says an object has one or the
  other; (c) admit static and kinematic bodies on animated nodes (an animated
  platform), the first piece of "Out of scope", which needs the kinematic
  body to follow the animated pose with a velocity.
- Q5 Placed objects and keying. The Brush tool's Physics option is on by
  default (`Brush_tool::m_with_physics`) and an instance's default motion
  mode is dynamic, so E5 refuses a key on most objects the user placed.
  Recommended: keep the default, and the refused Insert Key offers "Remove
  Body and Insert Key", one undo entry; autokey and MCP only refuse.
  Alternatives: (b) the Brush tool's Physics option is off by default, and a
  body is added on purpose; (c) the refusal alone, and the user removes the
  body in Properties first.

## Steps

One commit each; "Combined order with the animation plan" gives the order. A
step's checks are its own cases and script groups (`AGENTS.md` "When to run
the slow test suites"). New cases go into `editor_game_tests`, the admission
cases into the test beside `test_operation_group.cpp`, MCP cases into
`mcp_server_tests.cpp`, and a new `scripts/physics_play_verify.py`
(headless, `ERHE_DETERMINISTIC_CLOCK=1`, `ERHE_DEFAULT_LAYOUT=1`, waits on
MCP replies) with one group per step that names it.

- S1 Done: `Scene_play` (`scene/scene_play.*`) owns the play state, the
  records and the entry points (P1).
- S2 Done: the record, `Play_end::keep` and `revert`, the "Physics play"
  entry and the three MCP tools (V1 - V6, T4 without `conflicts`), described
  in `doc/editor/physics.md` "Play"; A2 holds. Not run: the xformOp stack
  case, which needs a USD-enabled tree (H5).
- S3 Done: the gate at its two funnels (G1 - G3, G7), described in
  `doc/editor/operations.md` "While a scene plays" and `doc/editor/transform.md`
  "Edits while a scene plays". Keyed on `Scene_play`, so a scene simulating
  through `dynamic_enable` alone is not gated yet. Paths of the user interface
  that change a scene without the stack are not refused by it and are S4's:
  the Create window's Create Brush, the lightmap and PVS windows' buttons,
  Generate LODs, the prefab reload, making an asset external or internal, and
  the numeric Transform fields of a jointed body.
  Also S4's: a PVS bake in flight reads the scene while a play moves it, so
  `get_play_refusal()` names it as the navigation build's read hold is named.
- S4 Done: affordances (G4, G5, G8), described in `doc/editor/operations.md`
  "Where the user meets the refusal" and `doc/editor/transform.md`. Checks that
  stay: `physics_play_verify.py --only-affordances`. Not covered by the gate yet
  and left to the owners of those windows: the hand-written group rows of the
  Properties window, the Terrain, Foliage and Curve windows' buttons (their edits
  are refused at the stack or at the stroke's `begin()`), the Operations window's
  scene-making buttons (Platonic Solids and the others make a new scene).
- S5 Done: `Scene_play_controls` (`scene/scene_play_controls.*`, T1 - T3,
  T5 without the conflict list of S11). Checks that stay:
  `physics_play_verify.py --only-controls`.
- S6 Done: the pose pass of stopped scenes (P3, A3), the simulation-running
  edge in `Scene_play` (P6) and no hold of a selected body (P7), described in
  `doc/editor/physics.md` "Bodies of a stopped scene" and "Play". Checks that
  stay: `Mcp_test.physics_stopped_*` and `physics_play_drops_a_selected_body`.
- S6b What a play starts from, three gaps S6 found; a play's start has the
  same result for a scene just edited and for the same scene saved and
  reloaded.
  - A joint side without a body is anchored in the world where its constraint
    was built, so a jointed body moved while stopped is pulled back by the
    play. The constraints with such a side are rebuilt from their nodes at the
    play's start, as a load builds them; confirm first that a reload does
    anchor at the new place.
  - `Node_physics.initial_linear_velocity` and `initial_angular_velocity` are
    given to the body at every play's start, after the record, and never to a
    body of a stopped scene (P3).
  - `Terrain_system::lift_buried_bodies()` raises a body and leaves its node.
    In a stopped scene a terrain stroke lifts nothing; a play's start lifts
    the buried dynamic bodies after the record, so a revert gives the nodes
    back.
  Files: `scene/scene_play.cpp`, `scene/joint_system.*`,
  `scene/node_physics_system.*`, `terrain/terrain_system.*`. Checks: MCP
  cases - each gap in a first play, a second play after a revert, and after a
  save and reload; the terrain script's groups of the lift. Coder: `opus`.
  Depends on S6.
- S7 The default (R1, P2, P4, M1, M2): `dynamic_enable` removed,
  `is_simulating()` is the play state, `has_physics_world()` replaces the
  `static_enable` reads, `toggle_physics` becomes the alias, the settings
  case of `mcp_server_tests.cpp`, `doc/editor/settings_codegen_scene_
  reference.md`. Checks: A1 with a scene file saved before the step; a new
  scene and a loaded scene report `stopped` and their bodies stay;
  `--only-default`; `character_verify.py --only-play`. Depends on S5 and S6.
  Also in the step: `toggle_physics` joins `get_play_tools()`, since as the
  alias it ends a play; `wake_physics_bodies` and `apply_physics_force` refuse
  a scene that does not play (P3); `Physics_driven_drag::
  is_pull_of_jointed_bodies()` and `take_back_node_edit()` ask the play state
  in place of `App_scenes::is_simulating()`.
  What S6 left for a scene that simulates through `dynamic_enable` alone, and
  S7 removes: the `set_physics_simulation_running()` call in
  `App_scenes::after_physics_simulation_steps()`; the `teleport_to_node()`
  calls of `Node_transform_operation` and `Transform_tool::cancel_node_drag()`,
  which the pose pass replaces (those of `Joint_system` stay); the kinematic
  hold of `Physics_driven_drag::begin()` / `release()` with
  `Node_physics_system::begin_interaction()` / `end_interaction()`.
- S8 Scripts and tests (M3 - M5): convert every use to `physics_play` /
  `physics_stop` by M4, in three commits - `terrain_verify.py`;
  `level_tools_verify.py` and `character_verify.py`; the rest with the
  creations and the skill reference. Checks: each script's groups that the
  commit touched (`--only-<group>`). Then the pass of O4. Depends on S7.
- S9 `toggle_physics` and `simulation_setting` removed (M2);
  `doc/agents/mcp_server_usage.md`. Checks: a grep finds no caller;
  `test_editor_mcp.py`'s tool list case. Depends on S8.
- S10 Exclusivity predicate and authoring (E1 - E5, E7; A8 first): the
  header, the refusals in the keying funnel, the body, character and pickup
  operations, reparent and paste, the follow camera's refusal. Files: new
  `scene/animation_physics_exclusivity.*`, `animation/animation_keying.cpp`,
  `operations/item_parent_change_operation.cpp`, the operations of E5,
  `game/game_play.cpp`; the "Remove Body and Insert Key" action of Q5 in the
  Animation window. Checks: that action is one undo entry and its undo
  brings the body back; unit cases for the predicate (self,
  ancestor, descendant, scale-only channel, non-transform channel, a channel
  on a material, each motion mode, a skin joint); MCP cases for each
  refusal's text; no keying path makes a channel on a physics value (E4);
  the open item's authoring half - a key on a node with a dynamic body, and
  a body on a keyed node, are refused and the authored transform is
  unchanged. `--only-exclusivity`. Depends on S1.
- S11 Conflicts in loaded data (E6): the scan at load finish, the report,
  the list in the Physics window and `get_physics_play_state`, the two
  resolve operations, the play refusal of P6. Checks: a glTF with
  `KHR_physics_rigid_bodies` and a transform channel on one node loads,
  reports one conflict, refuses the play, plays the animation while stopped
  with the authored transform unchanged after its stop, saves back both, and
  plays physics after each resolution (each undone and redone). Depends on
  S2 and S10.
- S12 Documents: `doc/editor/physics.md` (play, gate, exclusivity, a "Future
  work" link to this plan and to `doc/plans/physics.md`),
  `doc/editor/game.md`, `doc/editor/character_controller.md`,
  `doc/editor/operations.md`, `doc/erhe/scene.md` "Animation playback"
  (exclusivity and B), `doc/testing.md` (the new script); the item of
  `doc/plans/open_items/editor_ui.md` removed; this plan reduced to what is
  left. Then the final pass (H5).

## Combined order with the animation plan

The one statement of the order of both plans' steps; the animation plan
refers here. "P-S3" is S3 of this plan, "A-S9" is S9 of
`doc/plans/animation.md`. Each step is one commit, S8 three.

- O1 The order:
  1. A-S9: a save of a glTF-backed scene keeps every channel. It repairs a
     loss that exists today (the animation plan's F11) and comes before any
     step that lets the user key a property.
  2. P-S1, P-S2, P-S5: the play state, its two ends, the controls.
  3. P-S3, P-S4, P-S6, P-S6b, P-S7, P-S8, P-S9: the gate, the default, the scripts.
     These finish R1 - R3.
  4. P-S10, P-S11: exclusivity (R4).
  5. A-S1 - A-S8, A-S10: animatable properties, keying, the rows, the USD
     table.
  6. A-S11 - A-S19: per-scene playback, the sequence, the Timeline window.
  7. A-S20, then P-S12 and A-S21, the documents.
- O2 P-S12 may land earlier, once the other steps of this plan are in.
- O3 Dependencies across the plans, beside those each step names in its own
  plan:
  - A-S6 after A-S9: a keyed property channel is saved from the first commit
    that can make one.
  - P-S10 and A-S6 both edit the keying funnel, in either order: the one
    that lands second keeps the first one's refusal and its MCP case.
  - P-S4 and A-S7 both edit `windows/dependency_property_rows.cpp`, and P-S4
    and A-S17 - A-S18 add gestures: a gesture that exists when P-S4 lands is
    P-S4's, every later one is A-S20's (G4).
  - P-S1 and A-S11 each add a member to `Scene_root`; A-S11 removes
    `Animation_player`, whose name this plan uses only in F6 and B1.
  - P-S3 and A-S11, A-S14 meet in `mcp/mcp_server.cpp`: the step that lands
    second adds the other's transport and read tools to `get_play_tools()`
    (G3).
  - The scenes of `scripts/animation_verify.py` hold no dynamic body, so its
    images and poses are the same before and after P-S7, and the script
    calls a physics tool in A-S20's group alone.
  - P-S8 and A-S9, A-S15 add to `scripts/scene_roundtrip_verify.py`, each
    its own group.
- O4 Review checkpoints, each a fresh agent on Fable at medium effort, given
  the commit range and the labels named:
  - after P-S5 with A-S9: the record and the ends (V1 - V6, T1 - T5), the
    carrier (the animation plan's Z1, Z6, Z7);
  - after P-S4: the gate, against G1 - G8, B3 and the inventory of F10;
  - after P-S8, where the orchestrator first runs the pass that closes
    P-S1 - P-S8: `ctest` and the full scripts of M3. Its failures are M4's
    fourth kind and are fixed in commits of their own before P-S9;
  - after P-S11: exclusivity, against E1 - E7 and B1 - B5;
  - after A-S7: authoring, against the animation plan's N1 - N7 and K1 - K5;
  - after A-S15: the model, the evaluator, playback and the files, against
    its C1 - C8, P1 - P8 and Z1 - Z7;
  - after A-S19: the windows, against its T1 - T9; A-S20 is read by the
    orchestrator and by the final pass.
  The Box3D tree is built and `editor_game_tests` run in it at the
  checkpoints after P-S4 and P-S8; a USD-enabled tree is built at the one
  after A-S15 where one exists.
- O5 Pushes wait from P-S7 until the pass after P-S8 is clean (X1).
- O6 A second worktree (`doc/agents/orchestration_harness.md` "Parallel
  coders") may take A-S9, A-S10 and A-S15, which touch `src/erhe/gltf`,
  `src/erhe/usd`, `src/editor/parsers` and their documents, beside any step
  of this plan. Every other pair of steps shares editor files and runs one
  after the other.

## Harness

`doc/agents/orchestration_harness.md` applies; this section holds what is
specific to the two plans (H1, H7) and to this one.

- H1 The orchestrator is the interactive session. One coder at a time in the
  main checkout, on the session's Vulkan Debug tree with tests on
  (`memory-bank/local/context.md` names it); builds name their targets.
- H2 Models: `opus` for S1, S2, S3, S6, S7, S10 and S11 (ownership, the
  order of a stop, the admission rule, what a refusal leaves behind);
  `sonnet` for S4, S5, S8, S9 and S12, which this plan states down to the
  call sites. A sonnet coder that meets a script check whose subject is an
  edit during play stops on it and reports; the orchestrator decides by M4.
- H3 Scouts before the briefs: `sonnet` for A5, A6, A7 and A8 (one question
  each, answered with locations and a yes or no), `haiku` for A4 and for the
  call sites of `static_enable`.
- H4 Review checkpoints: O4.
- H5 Final pass after S12: `ctest`, the full scripts of M3,
  `physics_play_verify.py`, `scripts/check_doc_links.py`, in the Vulkan Debug
  tree and the Box3D tree; a USD-enabled tree runs the ends group on a node
  with an xformOp stack, and that check is reported as not run where no such
  tree exists. When the animation plan's S21 lands in the same series, one
  pass runs both plans' lists.
- H6 Every decision that shapes a step is answered ("Decisions").
- H7 A brief names the step and the labels to read and copies no rule text;
  it states that the coder runs the step's own checks only.

## Out of scope

- Animation and physics on one node (R4): a kinematic body that follows an
  animated node, a dynamic body blended with a clip, a ragdoll that takes
  over from an animation, a character posed by a clip, channels on physics
  values.
- An expression on a transform component of a physics-bound node: the
  simulation and the expression both write the component, today as after
  this plan.
- Exact replay after a revert. A revert restores poses and zero velocities;
  the bodies' activation and the contact cache stay as the play left them.
  `IWorld::save_state()` / `restore_state()` (F11) can carry them on Jolt.
- Pause and single step of a play.
- A narrower gate (Q1 b and c).
- One Play for physics and the sequence (the animation plan's Q6).
- Removing the respawn of F5 and the static body wake of
  `doc/editor/physics.md`, which keep working unchanged.

## Risks

- X1 Scripts and tests that depend on bodies falling without a call cannot be
  listed by reading; O4's pass finds them (O5).
- X2 A tool that applies a change live and does not restore it when its
  record is refused leaves a moved node in a playing scene. G4 closes the
  known tools; S3's review reads every caller of `queue()` for the rest.
- X3 The MCP table of G3 is a closed list: a tool left out is refused during
  play. `character_verify.py` and `physics_drag_joint_sweep.py` exercise the
  set; a missing tool shows as a refusal text, never as a silent no-op.
- X4 P3 changes when bodies take their nodes' poses. Align and the kit
  reports read body poses while stopped; S6's query case is the check.
- X5 Removing the selection hold changes how a jointed rig is edited while
  stopped: the gizmo moves the node directly and the joint does not pull.
  That is authoring; the pull is seen in a play.
- X6 The global freeze (Q1) also refuses edits of a second scene while the
  first plays, and keying while a play runs beside a sequence (B3): a key is
  set with the play stopped.
- X7 Until S11 a play of a scene with a body on an animated node still shows
  the defect of F5, as today; S10 and S11 close it.
