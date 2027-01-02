# physics/

Stability: stable

## Purpose

Physics-related tools, UI, and collision shape generation for the editor.

## Key Types

- **`Physics_tool`** -- A `Tool` for interacting with physics objects. Three modes:
  - **Drag** -- grab and drag rigid bodies using a physics constraint (point-to-point)
  - **Push** -- apply force in the pointing direction
  - **Pull** -- apply force toward the pointer

  Manages damping overrides and visual feedback (debug lines); the drag constraint itself is a `Physics_drag_constraint`. Supports both desktop mouse and XR controller input.

  The drag start (`begin_drag()`, shared by the right-drag's `acquire_target()` and `begin_scripted_drag()`) picks the pull by the grabbed body: a dynamic body held by a live joint (`Scene_root::is_jointed_rigid_body()`) gets the jointed-body spring (`make_jointed_body_drag_settings()`, the same pull as the Transform tool's drag) with its pivot at the center of mass, no damping / friction / gravity overrides, no grab-time velocity reset and no extra per-frame velocity damping; its drag target is the grab point's goal offset by the current grab point -> center of mass vector. Every other body gets the rigid (frequency 0, unbounded) grab at the grabbed point with the tool's overrides and extra damping, its drag point moved as kinematic.

  Scripted drags (`begin_scripted_drag()` / `step_scripted_drag()` / `release_target()`) run a Drag mode drag from code through the same drag start, per-frame goal (`apply_drag_goal()`) and release; the MCP `physics_drag` tool steps one goal per frame through its deferred request (grab_point, default the body's center of mass; target or translation; frames; release false holds the drag until `action: "release"`). A scripted drag refuses pointer drags and survives hover view changes. Scene close and removal of the dragged mesh release the drag.

  `tool_render()` casts a ray down from the dragged mesh with `project_ray()`, which steps over the mesh's own hits without editing the scene.

- **`Physics_drag_constraint`** -- The pull of an interactive physics drag, shared by the Physics tool's right-drag and the Transform tool's drag of a jointed dynamic body (`transform/physics_driven_drag.hpp`): a collisionless kinematic drag point body plus a point-to-point constraint from a pivot on the dragged dynamic body to it (`Physics_drag_constraint_settings`: frequency 0 = rigid, else a spring with damping ratio and max force; optional Jolt solver iteration overrides). `attach()` wakes the dragged body and keeps it awake (`begin_move`), `move_drag_point()` teleports or kinematically moves the drag point, `detach()` removes constraint then drag point body and lets the body sleep again; the dragged body keeps its velocity. The owner detaches on scene close / removal of the dragged node, before the world or body goes away.

  `make_jointed_body_drag_settings(mass)` is the one definition of the jointed-body pull: 10 Hz, critically damped, force bounded to 3x the body's weight, Jolt island iterations 40 velocity / 20 position, `Drag_point_speed::braking` with a limit margin of 0.1 rad.

  Braking drag point: the drag registers with its `Scene_root` at `attach()` (`register_physics_drag`), and `Scene_root::update_physics_simulation_fixed_step()` calls `on_fixed_step(dt)` before each world step, which advances the drag point body along the joint reach (`Joint_reach::step_toward`) toward the projected target by at most `v_max * dt`, `v_max = sqrt(2 * (max_force / mass - g) * d)`, `d` = reach radius * limit margin for a limited hinge, else 0.05 m. The projected target of a limited hinge stays the margin inside the range. So the bounded pull can always brake the body before a joint limit: without the cap a jumping drag target (fast cursor) accelerated a 2 kg ball on a +-80 deg limited hinge to 4-6 m/s into the limit (12-25 mm hinge separation). A limited hinge of radius 0.64 m gets `v_max` 1.585 m/s; the Newton's cradle hinges are unlimited and get 1.40 m/s. An immediate drag (the unjointed Physics tool grab) places the drag point in `move_drag_point()`.

  Joint-space projection: `attach()` takes the scene's `Joint_system` entries and builds an `erhe::physics::Joint_reach` when exactly one live joint holds the dragged body and its other side is the world or a non-dynamic body (anchor frame captured at attach). `move_drag_point()` then projects every requested position onto what the joint lets the pivot reach - circle (one free / ranged rotation axis, range applied), sphere (two or three, angular limits not applied), box (translation only, per-axis ranges), point (nothing moves the pivot) - so the pull never fights the joint; a target without a unique nearest position keeps the last projected one. Several joints on the body, a joint to a dynamic body, and limit combinations `Joint_reach` does not handle (translation and rotation both movable, a rotation fixed at a non-zero angle) leave the drag point unprojected. `get_projection_description()` names the choice and `get_requested_drag_point()` / `get_projected_drag_point()` report the last move (the MCP `physics_drag` tool returns all three). The force bound stays as the safety net.

  Regression check: `scripts/physics_drag_joint_sweep.py` builds the Newton's cradle (creation 21) in a running editor, drags its balls through `drag_selection` and `physics_drag` (slow, fast, out-of-plane, slack and diagonal targets) and fails when a hinge's two anchors separate by more than a threshold (default 1 mm). It steps the simulation itself on the manual clock and reads every fixed step, so a run depends on no timing. A hit between two balls may open a hinge for up to 8 steps by the way its change of speed makes in one step ("Joints in a hit" in `doc/erhe/physics.md`). Its 16 cases measure at most 0.28 mm (Jolt) / 0.10 mm (Box3D) during a hold and 0.48 / 0.11 mm after release in steps without a hit, and after a hit 11.6 mm (Jolt, a hit that wakes a sleeping ball) / 0.26 mm.

- **`Physics_window`** -- ImGui window for the physics settings of the last used viewport's scene (the play controls, the conflicts of "Conflicts in loaded data", debug draw, wind; undoable, `doc/editor/settings_codegen_scene_reference.md` "Scene settings and their defaults") and its trigger events.

- **`Collision_volume_calculator`** / **`Collision_shape_generator`** -- Function types used by `Brush` to compute collision volumes and create `ICollision_shape` instances from geometry. Defined in `collision_generator.hpp`.

## Collision shapes follow the node's scale

A body carries no scale: the physics backend places it by the node's world
rotation and translation. The scale lives in the body's shape. A node's
`Node_physics_system` entry keeps the source shape (in node space, as a brush,
a mesh hull or a single imported collider gives it) and the body's shape is
`make_node_scaled_collision_shape(source, |world scale|)` - the source itself
at scale 1, a uniform scaling wrapper for a uniform scale, else a non-uniform
scaled wrapper - wrapped in the center-of-mass offset the node's value states.

The shape follows every change of the node's world scale: a Transform tool
drag (each frame of the drag, its undo, redo and cancel), `set_node_transform`,
a `scale` property write, an ancestor's scale, a reparent, a paste or
duplicate, a mirror and a load. All of these reach the node's transform
observer, which queues the body for the shape pass
(`Node_physics_system::apply_pending_shape_scales()`, each frame before the
simulation steps, also in a stopped scene); the pass compares the
node's world scale against the scale the body's shape was built for and, when
it differs, builds the shape from the source again and swaps it into the live
body
(`IRigid_body::set_collision_shape()`: the broadphase bounds follow,
constraints stay). A frame without a scale change builds nothing. The source is
never wrapped twice, so scaling back to 1 gives the source object itself.

A folded import compound (colliders of descendant nodes) already carries the
world scales of its colliders; it is handed over with the root scale it was
built at (`set_collision_shape(node, shape, source_scale)`) and scaled by the
ratio.

A scale the backend cannot represent on the source (`is_valid_scale()`: under
Jolt a sphere or capsule takes only a uniform scale, a cylinder only an equal
scale across its axis) replaces the collider: a sphere or capsule collider
under a non-uniform scale becomes the convex hull of the node's own mesh at
that scale, which is exact for the geometry the node shows. A source without a
mesh to fall back on (an implicit imported collider on a node without
geometry, or a compound whose rotated child cannot take a non-uniform scale)
takes the backend's nearest valid scale and the node is named in a warning. A
scale with a zero component gives the body an empty shape: nothing collides
with it, and a dynamic body without an explicit mass then weighs 1 and falls
through everything. The pass takes the scene's item host mutex before the
physics step mutex, since the hull fallback reads mesh primitives a brush
geometry worker may replace.

Mass: without a `Node_physics.mass` value the body's mass is its shape volume
times the material density, so it follows the scaled shape, and a save writes
no mass for it, so it stays derived after a reload. An explicit mass - an
authored value, a value a brush of a density other than the default writes
for its placed volume, or a mass in a file saved before this rule - stays as
written and does not follow the scale; the inertia follows the new shape. A
brush of the default density writes no mass value. The body -> node writeback
of a dynamic body keeps the node's world scale.

The shape arguments of the MCP `create_physics_body` and `edit_physics_body`
tools (`half_extents`, `radius`, `length`, ...) are in node space: the body's
shape is that shape at the node's world scale.

The direction for static level geometry is collision baked in world space,
after which node transforms no longer matter; until then the shapes follow
the scale as above.

## Static bodies wake what they leave

A sleeping dynamic body does not wake when the static body it rests on
changes under it, and would float in the air. `Node_physics_system` wakes
the bodies around the old place of a static body at each change that can
take support away: when the body is destroyed (a node leaving the scene, a
recreate, a removed motion mode), moved by its node's transform (a pose
write that leaves its bounds as they were wakes nothing) and given a new
shape by the scale pass, with `IWorld::activate_bodies_in_box()` over the
old bounds grown by `c_static_wake_margin` (0.05 m), since a resting body
only touches them. A new static body removes no support and wakes
nothing. `set_static_collision_shape(node, shape)` swaps a live static
body's shape in place (`IRigid_body::set_collision_shape()`) and wakes over
the body's bounds before and after the swap (a terrain chunk's collision
build).
The wake reaches only bodies whose bounds overlap: a body resting on a
static body overlaps its bounds. Activation events of the wake reach the
system as the backend dispatches them (Jolt: at the next step or body
removal), so the node flags follow on the frame's usual path.

## Bodies of a stopped scene

Physics is off until a scene plays ("Play"). A stopped scene keeps its bodies,
shapes and joints, and they follow every edit, so a collision query made while
editing reads the poses the scene shows. A scene has a physics world or has none
from its creation (`Scene_root::has_physics_world()`): the editor setting
`Scene_config.enable_physics` decides for a new scene and a foreign file, and an
erhe scene file states its own (`enable_physics` of `ERHE_scene`). A scene
without one has no bodies, and brush placement and mesh operations give its
nodes none.

- Every write of a node's transform, its own or one an ancestor's edit
  propagates to it, queues the node's body (the transform observer). A frame
  without an edit has an empty queue and does nothing.
- The pose pass of a stopped scene (`Node_physics_system::place_pending_bodies()`,
  in the overlap phase after the shape pass, where a playing scene runs
  `apply_pending_node_poses()`) places each queued body at its node, parents
  first. A dynamic or kinematic physical body is teleported and its
  velocity set to zero; the write that gives a kinematic physical body a
  velocity towards its node (`IRigid_body::set_world_transform()`), and its
  repeat in every pass, belong to the pass of a playing scene alone.
- An edit made in the prepare phase reaches the bodies in the overlap phase of
  the next frame. What reads body poses earlier in the frame of the edit calls
  `Scene_root::update_stopped_bodies()` first, which propagates the
  transforms and runs both passes at once: the start of a play, MCP
  `get_physics_state`, and the orientation search of Add Joint and Flip Joint.
  So a later call of one MCP `batch` reads the body at its new place. It runs in
  the prepare phase only, so the Operations window's buttons queue those two
  (`Operations::run_operation()`). MCP `physics_raycast` runs no pass: it meets
  the bodies where the frame's own pass left them.
- Selecting a node leaves its body as it is.
- A joint's constraint holds one frame in the space of each of its bodies, so
  it follows them: a drag moves the node, the joint does not pull, and the two
  anchors stand apart until a play, whose solver brings them together. A side
  without a body is anchored in the world where the constraint was built, and
  a frame node moved under its body leaves the frame as it was, until a play's
  start builds the constraint again ("What a play starts from").
- A body has no velocity and does not move, whatever tool touched it: the
  Physics tool does not start, and MCP `wake_physics_bodies`,
  `apply_physics_force` and `physics_drag` are refused. A body made in it leaves out
  its node's `Node_physics.initial_linear_velocity` and
  `initial_angular_velocity` and enters the world asleep. A motion mode set on
  an existing node and a new shape can leave the body awake; nothing steps it,
  and a play's start wakes every dynamic body. A constraint built in it puts its
  two bodies at rest at their nodes and wakes neither
  (`Node_physics_system::place_body_at_rest()`).
- A terrain stroke moves no dynamic body; one it buries stands below the
  surface, at its node, until a play's start lifts it.

## Play

Each scene starts stopped and simulates only while it plays. Several scenes
can play at once and each stops independently. Starting or ending a play
leaves the scene's animation source, playhead and pose alone
(`doc/editor/editor.md` "Scene playback"). `Scene_play` (`scene/scene_play.hpp`,
one per `Scene_root`) owns the play state, which is session state: no file holds
it and no undo entry records it. `play_scene()` starts a play and
`stop_scene(context, scene_root, Play_end)` ends it; the MCP tools `physics_play`, `physics_stop` and
`get_physics_play_state` are `doc/agents/mcp_server_usage.md`, a play with a
player is `doc/editor/game.md` "Play and stop".

- A play is refused, with a text naming the cause, for a scene without a
  physics world, for one that already plays (the
  refusal ends no drag), while a save or Export runs, and
  while the scenes are not quiescent (`Scene_save_service::get_busy_reason()`,
  the test the start of a save makes: queued or running operations, commits
  and loads, a live edit, a mouse drag, a held row or slider), while a PVS
  or a lightmap bake runs, and for a scene with a node that is animated and
  physics-bound ("Conflicts in loaded data").
- The record (`Play_node_start`) holds, for every node with a body of
  intended motion mode dynamic and every character node, the node, its
  authored local transform and its xformOp stack.
- The start applies the edits of the frame to the bodies
  (`Terrain_system::apply_written_surfaces()`,
  `Scene_root::update_stopped_bodies()`) before it takes the record, and
  prepares the bodies after it ("What a play starts from"). The
  start and both ends call `Scene_root::set_physics_simulation_running()`,
  which decides whether an awake dynamic body owns its node's world transform
  (`Item_flags::no_transform_update`).
- A selected dynamic body stays dynamic and falls like any other.
- A play, with a player or without one, wakes every dynamic body once, after
  they are prepared (`Node_physics_system::wake_dynamic_bodies()`). Bodies
  enter the world asleep (`doc/erhe/physics.md`) and an end of a play keeps
  their activation; no authored value marks a body to start asleep.
- The start and the end of a play release the Physics tool's drag of the
  scene and cancel the Transform tool's drag of its nodes
  (`Transform_tool::cancel_node_drag_in()`).
- `Play_end::revert` writes each changed node back with
  `restore_local_transform()`, the call an undo of a transform uses, so the
  node is bit for bit the one at play; nothing is recorded.
- `Play_end::keep` writes no node. The nodes whose authored transform or
  xformOp stack differs from the record, bit for bit, become one undo entry,
  "Physics play" (a `Compound_operation` of
  `Node_transform_operation`s); its first execute changes nothing, and no
  difference records nothing. It is refused for a play with a player and
  while the undo stack cannot take an entry.
- Both ends finish with `Node_physics_system::place_bodies_at_rest()`: every
  body stands at its node's world pose without velocity, the bodies whose
  nodes no edit queued included, and a force or torque applied since the last
  step is dropped (`IRigid_body::clear_forces()`), or it would act in the first
  step of the next play. It runs after the transform propagation,
  since a body under another body's node is placed right only once every node
  above it is written. After the undo and redo of the entry the pose pass
  places the bodies, as after any edit.
- The fixed steps and the body -> node writeback record no operation and mark
  no asset and no prepared status changed, so a reverted play leaves the scene
  saved or unsaved as it was.
- No edit enters a scene while any scene plays, so a recorded node keeps its
  parent and its place in the scene until the stop: operations, live edits,
  undo, redo and saves are refused, and work that ends in the background waits
  (`doc/editor/operations.md` "While a scene plays"). What follows the
  simulation and is no edit runs: transform propagation, bounds, expressions,
  layouts, the animated layer. Geometry graphs wait for the stop
  (`doc/editor/geometry_nodes.md`).
- A scene that closes while it plays ends the play without writing a node:
  `Editor::on_close_scene()` calls `Scene_play::abandon()` before it takes the
  scene's `item_host_mutex`, so the record, the controllers and the player's
  side end in the close, however long something still holds the scene. The
  destructor of `Scene_root` calls it as well, for editor exit, which destroys
  a playing scene without closing it.

The writeback takes parents before children, and the plain nodes between two
bodies get the upper body's fresh pose before the lower body's local transform
is computed (`Node_physics_system::after_physics_simulation()`), so the local
transforms a keep records compose to the world poses the play showed.

### What a play starts from

A play starts from the nodes and their values alone, so it runs the same for a
scene just edited, for a play after a revert, and for the same scene saved and
opened again. `Scene_play::play()` runs these in order, after the refusals:

1. The pending node poses and shape scales reach the bodies.
2. The record is taken and the state set, under one lock. What follows moves
   bodies only: a lifted body's node is written by the body -> node writeback,
   so a keep records the lift in the "Physics play" entry and a revert gives
   the node back bit for bit.
3. `Joint_system::rebuild_all()` builds every live constraint again from its
   nodes, as a load does: each frame is where its frame node stands on its
   body, and a side without a body is anchored in the world at its frame node,
   or at the first one for a joint without a second node. It comes before the
   velocities, since a new constraint puts its bodies at rest.
4. `Terrain_system::lift_sunken_bodies()` lifts the bodies below a terrain's
   surface onto it (`doc/editor/terrain.md` "Collision").
5. `Node_physics_system::give_initial_velocities()` gives each dynamic body its
   node's initial velocities. They are in world space; glTF and USD files hold
   them in node space, and the import and export convert. A kinematic body
   follows its node and takes none.
6. The dynamic bodies wake, awake bodies own their nodes' transforms, and the
   time of the wind's gusts starts at zero.

A glTF file holds no joint without a second node, so such a joint is not there
after a save and reload; one with a plain second node is.

### Controls

`Scene_play_controls` (`scene/scene_play_controls.hpp`) holds everything a user
touches:

- The viewport toolbar's "Physics" group (`Scene_view::viewport_toolbar()`,
  the headset view included) and the Physics window draw the same function,
  `Scene_play_controls::imgui()`, for the view's own scene: Play when
  stopped; Stop (keeps) and Revert when playing without a player; Stop, which
  reverts, when playing with one. A control is disabled with the refusal as
  its tooltip (`get_play_refusal()`, `get_stop_refusal()`, the same
  functions `play_scene()` and `stop_scene()` start with; an open value edit
  does not disable Play, whose press ends it); without a scene
  the tooltip says so. The controls of a playing scene are drawn in the
  accent color of an armed Autokey (`windows/armed_accent.hpp`). A click is queued
  (`Imgui_windows::queue()`) and runs in the prepare phase.
- Commands > Physics holds `Physics.toggle_play` (Ctrl+F6: plays the scene of
  the hovered viewport, else of the last hovered one; a playing scene stops,
  keeping the result unless a player plays, which reverts) and
  `Physics.revert` (Ctrl+Shift+F6). Both are user-editable. Masked key
  bindings dispatch before mask-less ones (`doc/erhe/commands.md`), so
  Ctrl+F6 does not also run `Game.toggle_play` (F6). While a player plays the
  game holds the input focus, so these two commands take no input then: F6
  stops it.
- `Scene_play_message` (`App_message_bus::scene_play`) is sent where a play
  starts, ends, or a playing scene closes. `Scene_play_controls` rebuilds the
  status bar text from it ("Physics: <scene>", "Game: <scene>", comma
  separated) and `Status_line` draws it.
- A refusal of a command is logged (`log_game`), as `Game.toggle_play`'s is.

`scripts/physics_play_verify.py --only-affordances` drives the gestures and controls that a play
refuses (doc/editor/operations.md "Where the user meets the refusal"). `scripts/physics_play_verify.py --only-default` checks that new and loaded scenes
stand still, a file that states the former simulation setting among them. `scripts/physics_play_verify.py --only-ends` and the `Mcp_test.physics_play_*`
cases check both ends; `--only-bodies` checks the pose pass of a stopped scene,
that plays under wind and after a late force start alike, and the wake around a
static body that a simulated node carries away; the `Mcp_test.physics_stopped_*` cases check what a play
starts from in a first play, after a revert and after a save and reload. `scripts/physics_play_verify.py --only-controls` drives the
controls and `--only-gate` the refused edits, the held work and two scenes that
play at once.

## Animation and physics on one node

A node is animated or physics-bound, not both: the simulation and an animation
would write one transform.

- A node is physics-bound when the effective value of one of three properties
  says so: `Node_physics.motion_mode` other than none (every mode, static and
  kinematic among them), `Character.kind` other than none, or
  `Pickup.enabled`. None of the three inherits, so a body binds its own node
  alone, and a style holds no value of these groups; a reference instance takes
  the value of its template. A joint binds nothing. A skin joint is a node like
  any other.
- A node is animated when an animation of its scene has a channel on it, for
  any property, applied or not. The channel moves what is below the node when
  it drives the translation, the rotation or the scale. A channel on a material
  or the scene animates no node.
- The rule: a physics-bound node has no channel, and no node above it has a
  transform channel. A node below a body may be animated.
- No channel drives a value of the three groups: none of them is declared
  animatable (`doc/erhe/scene.md` "Animation playback").

`scene/animation_physics_exclusivity.hpp` states the rule over nodes and
channels (`find_exclusivity_conflict()`, `get_exclusivity_refusal()`), with the
text that names the node and the other side.
`operations/exclusivity_refusal.hpp` asks it for an edit of a scene. An edit
that would break the rule is refused and leaves nothing behind:

| Edit | Where it is refused |
|---|---|
| a key ("+ Key", autokey, MCP `animation_create_key`) | `get_keying_refusal()`, when the key is asked for and when its entry runs |
| a value, an expression, a cleared or a pasted value that binds the node, a variant's value, the binding of a geometry graph whose bake has a body | `Property_set_operation`, `Property_set_apply_operation`: a plain value before the write; what only the write can tell is taken back |
| placement (brush, kit, prefab, character, pickup), paste, duplicate, the paste of an animation | `Item_insert_remove_operation`, the insert |
| a move in the Hierarchy, grouping | `Item_parent_change_operation` |
| Merge, a mesh operation whose node lost its body meanwhile, Replace of a kit piece | `Merge_operation`, `Mesh_operation`, `Kit_piece_parameters_operation` |
| MCP `create_physics_body` | the tool, and the `Property_set_operation` of its entry |
| a play with a player behind an animated camera | `Game_play::play()` (`doc/editor/game.md` "Follow camera") |

- A move and an insert answer for the nodes above the new place that are not
  above the old one, and a value write for a node that was not bound: an edit
  of a node that a file brought in with both is refused only for what it adds.
- The operations ask during the first execute of a new undo entry alone
  (`Operation_stack::is_recording()`). Undo and redo go back to states that
  were admitted, the open of a file takes what the file holds, and a tool's
  preview is asked when it is recorded (`doc/editor/operations.md` "Animation
  or physics").
- The undo of a key that made a channel takes the applied pose off its target
  (`doc/erhe/scene.md` "Animation evaluator"), so a node without a channel
  holds no animated transform.
- "+ Key" on a node with a body, or above bodies, opens a popup with the
  refusal and "Remove Body and Insert Key": one undo entry that removes every
  body in the way and records the keys, the new animation among them. It is not
  offered when a character, a pickup or a node that cannot be edited is in the
  way, nor when the key is refused for another reason as well (a lock, an
  expression). A row's context menu in the Properties window offers the same
  entry. Autokey records the transform edit and leaves the node without a key.
- Nothing is asked per frame: the rows and buttons stay enabled, and the
  refusal follows the press in the status bar. A row's Insert Key asks when the
  menu opens and is disabled with the refusal.

### Conflicts in loaded data

Data that brings the two together without one of these edits is taken whole: a
glTF or USD file that holds both, a prefab whose source changed, a geometry
graph evaluated later, an expression whose input changed. Nothing is dropped,
and a save writes both sides as they were read. The scene does not play until
no conflict is left; its animations play as in any stopped scene, over the
authored transforms, and the bodies follow the pose shown.

`Scene_exclusivity` (`scene/scene_exclusivity.hpp`, one per `Scene_root`) keeps
the scene's list: one `Node_conflict` per physics-bound node with every animated
node it meets and the animations that hold the channels.

- `collect_exclusivity_conflicts()` is the scan, with the walk up the tree that
  `find_exclusivity_conflict()` uses. It indexes the channel targets once and
  looks each bound node and its ancestors up, so its cost grows with the number
  of channels plus nodes plus bound nodes times their depth. A scene without a
  channel ends before the walk of the nodes.
- The change sites mark the list stale (`mark_stale()`), and the next message bus
  update scans once for all of them (`Scene_exclusivity_message`). They are: a
  bound node that enters or leaves the scene, a change of one of the three key
  properties, an animation that enters or leaves the scene, an edit of an
  animation's channels (`Animation_structure_operation`, the channels a load
  resolves late) and a prim that moves in the tree (`Item_host::on_prim_moved()`).
  A frame without such a change scans nothing.
- A play's start scans afresh after the other refusals pass, so a change that
  marked nothing cannot let a conflict play. The Play control reads the last
  scan's answer.
- A scan that finds a node the last one did not have logs one warning for each
  such node (`editor.physics`) and puts one line with the scene's count in the
  status bar until the next press. A load, its redo and the undo of a
  resolution are reported this way.
- The Physics window lists the conflicts under "Conflicts", and MCP
  `get_physics_play_state` in `conflicts`.

A conflict has two resolutions (`operations/exclusivity_resolution.hpp`), the
buttons of its row and MCP `resolve_physics_conflict`, each one undo entry:

- Remove Body ("Remove Physics" for a character or a pickup) takes every binding
  off the node by its key property. The other values and the collision shape stay,
  so the undo gives the same body. In a reference instance the value is written as
  none, since a cleared one would uncover the template's. A body that a geometry
  graph gives its node comes back, and is reported again, with the graph's next
  evaluation; turn the body off in the graph.
- Remove Channels takes out every channel on the node and the transform channels
  on the nodes above it, in every animation, with the samplers that only they
  used. An animation left without a channel stays. A pose the playback shows
  leaves the node with its channels and comes back with the undo; a stopped
  animation is not applied (`Pose_after_edit::as_shown`).

A side that cannot be edited has its button disabled with the reason as the
tooltip: a locked node, a part of a prefab instance (its file holds the body), of
a terrain or of a locked kit layout; for the channels, a locked animation. When
neither side can be edited both reasons say what to unlock or which file to edit,
and the scene stays stopped until then.

Checks: `editor_game_tests` `Animation_physics_exclusivity.*` (the rule) and
`Exclusivity_scan.*` (the scan), the `Mcp_test.physics_exclusivity_*` and
`Mcp_test.physics_conflict_*` cases and
`scripts/physics_play_verify.py --only-exclusivity`.

## Public API / Integration Points

- `Physics_tool::acquire_target()` / `release_target()` -- begin/end physics interaction
- `Physics_tool::set_mode()` -- switch between drag/push/pull
- Collision generators are passed to `Brush_data` for physics-enabled brush placement

## Dependencies

- erhe::physics (IWorld, IRigid_body, IConstraint, ICollision_shape)
- erhe::raytrace (for picking)
- editor: App_context, Tools, Scene_view, Node_physics

## Future work

- Play controls, exact replay, the edit gate and animation integration in
  `doc/plans/physics_play.md`.
- Physics backends and joint drags in `doc/plans/physics.md`.
