# Animation: animatable properties and the scene sequence

Status: in progress

Two pieces of work. Part A: more registered properties can be keyed and
played, from the Properties window as well as from the Animation window, and
they survive a save. Part B: a scene has a sequence, a timeline on which
animations are placed as clips so that several play one after another, with
a Timeline window to arrange them. Part A is built and useful without part B.

This plan extends `doc/editor/editor.md` "Animation window and playback",
`doc/erhe/scene.md` "Animation playback" and `doc/erhe/property_system.md` D5.
It is a document of its own beside `doc/plans/timeline_editor.md` and
`doc/plans/animation_keyframing.md`: those two are the backlog of the
single-animation editor (curve canvas, dope sheet, keying ergonomics), lists
of independent items, and this one is one design with ordered steps and a
harness. It takes five items over from them ("Edits to other documents"), so
no item is planned twice.

Its sibling is `doc/plans/physics_play.md`, and the two are worked as one
series. That plan owns the rule that keeps animation and physics apart (its
E), what a physics play admits of animation (its B) and the order of both
plans' steps (its "Combined order with the animation plan"); this plan owns
channels, keying, playback and the sequence. A label of the other plan is
written "the physics plan's E3".

Labels: R rulings, F facts of the present code, A assumptions, N animatable
properties, K keying, C clip and sequence model, P playback, T timeline
window, Z serialization, E physics exclusivity, Q decisions, S steps,
H harness, X risks.

## Rulings

User, 2026-12-15:

- R1 More properties of the editor become animatable.
- R2 A scene has an animation sequence timeline on which animations are
  placed, so that several animations play in sequence.
- R3 For now an object has animation and no physics, or physics and no
  animation; combining them is future work (`doc/plans/physics_play.md` R4).
- R4 The recommended answers of Q1 - Q6 ("Decisions").

## How it works today

"Code" marks what was read in the source at `e17d2a6ad`, "doc" what was taken
from a document without reading the code behind it. Nothing was built or run.

- F1 (code) `erhe::scene::Animation` (`src/erhe/scene/erhe_scene/
  animation.hpp`) holds `samplers` (interpolation mode, `timestamps`, `data`
  in the glTF layout) and `channels`. A channel names a target
  `std::shared_ptr<erhe::Item_base>` and a `Dependency_property` of it, so the
  target may be any item: a node, a material, a scene. It also carries the
  sampler cursor (`start_position`) and `refusal_logged`, so a channel is
  evaluation state as well as data.
- F2 (code) Which property a channel may drive is decided by the value type
  alone: `get_component_count(property)` is 1 for bool, int, float, double
  and enumeration, 2 to 4 for the float and integer vectors and 4 for a
  quaternion; `is_animatable()` is "count above zero". String, object and
  weak object references, asset paths, matrices and arrays have no packing.
  Bool, int, enumeration and the integer vectors hold the previous key
  whatever the sampler's mode says (`is_step_valued`). A quaternion is
  slerped in LINEAR and normalized after a component-wise CUBICSPLINE.
- F3 (code) `Animation::apply(time)` writes every channel with
  `set_animated_value` and runs the world transform update once per
  `Xformable` target; `clear_applied()` drops the layer, the three transform
  components of a node together. Both keep a member vector for the touched
  nodes, so a steady frame allocates nothing.
- F4 (code, doc) Value precedence is coerced, animated, local (an
  expression is the local layer, D22), style, reference, inherited, default
  (`Value_source` in `erhe_property/property_metadata.hpp`,
  `doc/erhe/property.md`). An animated write is validated and coerced, is
  accepted on a sealed object, is refused on a computed or read-only
  property, and is seen by inheritance descendants (D5, D6).
- F5 (code) `Animation_player` (`src/editor/animation/animation_player.*`) is
  one object for the whole editor and holds one animation, a `float` play
  position, a user-editable range, speed, loop and the autokey mode.
  `Editor::tick()` advances it by `Time::get_frame_advance_ns()` and skips it
  while a scene save is active. `stop()` rewinds and calls `clear_applied()`.
  It applies only on a frame where it advanced or something asked for an
  apply: `seek()`, `set_animation()`, an edit of the animation. Play, stop
  and revert of a scene's physics do not reach it.
- F6 (code) Keying knows the three transform paths only: `Keying_request` is
  a node and three booleans, `ensure_channel()` and `find_channel()` take an
  `Animation_path`, autokey is called from
  `Transform_tool::record_transform_operation()`, and
  `adopt_playback_pose()` handles a paused pose for a node's transform: it
  writes the pose as the authored transform, outside any operation, when a
  Transform tool gesture starts and when the fly camera moves an animated
  camera (`scene/frame_controller.cpp`).
  The edit helpers (`animation/animation_edit.*`) live in the editor and have
  no unit tests.
- F7 (code, doc) Undo of animation edits is by snapshot:
  `Animation_edit_operation` (one sampler) and `Animation_structure_operation`
  (all samplers and channels), `operations/animation_edit_operation.*`.
- F8 (doc, code headers) `Animation_window` is one window: animation combo,
  transport, keying toolbar, timeline strip with key markers, channel list
  and a curve canvas drawn on an `ImDrawList` with its own `time_to_x` /
  `x_to_time` mapping. No sequencer or plot library is among the
  dependencies.
- F9 (code) The Properties rows already show an animated value: the source
  color for `Value_source::animated` (`windows/dependency_property_rows.cpp`)
  and the origin text (`windows/property_origin.cpp`). The row context menu
  has Reset, Remove Property, the expression entries and the copy, paste and
  style entries; it has no key entry.
- F10 (code) `App_context::on_item_property_changed()` - asset dirty mark,
  draw list rebuild for `affects_draw_list_partition` and
  `affects_shader_variant`, the lighting history reset - is called by
  `Property_set_operation` and `Style_set_operation` only. An animated write
  reaches the object's own change hook and its observers and nothing of that
  function.
- F11 (code) A glTF save and load keep every channel whose property has a
  sampler packing: transform channels as core channels, the rest in
  `ERHE_animation` (`doc/gltf_extensions/ERHE_animation.md`). A `weights`
  channel is skipped with a warning; `KHR_animation_pointer` is not read or
  written. A scene saves as one glTF file
  (`doc/editor/scene_serialization.md`). Prefab instances carry no
  animations. The editor's keying makes transform channels only (F6).
- F12 (doc) USD carries time samples on `xformOp`s, `SkelAnimation` joint
  channels and a closed table of seven attributes (`Light.intensity`,
  `Light.color`, `Material.base_color`, `roughness`, `metallic`, `opacity`,
  `Item_base.visible`), `Ts` splines on the four scalars of that table, and
  one animation per file; a channel outside the table is named in one
  warning per animation at save (`doc/erhe/usd.md` "Time samples").
- F13 (code) MCP: `get_scene_animations`, `set_animation_target`,
  `animation_playback`, `animation_edit_keyframe`,
  `animation_set_interpolation`, `animation_set_tangents`,
  `animation_create_key`, `animation_delete_key` (`mcp/
  mcp_server_animation.cpp`), `advance_time` with the modes `wall_clock`,
  `paused` and `manual`, and the input tools `mouse_drag`, `mouse_click`,
  `key_press`, `imgui_click`.
- F14 (code) Tests: `erhe_scene_tests` `test_animation_sampler.cpp` and
  `test_animation_apply.cpp` (the latter with float and bool property
  channels and a mixed clip), `erhe_property_tests` `test_animated_layer.cpp`,
  two `mcp_server_tests` cases about the animation target after an undo.
  No verify script drives animation.
- F15 What of the two existing plans is built. `timeline_editor.md`: items 3
  and 4 are built except their stated leftovers (plan text); item 1 is open
  (the helpers are still in the editor, code), item 5 is open (no dope sheet
  in the window header, code), item 8 is open (no script, code); items 2, 6,
  7 and 9 are open by the plan's text and were not checked one by one. Its
  sentence "the editor has no test target" is out of date: the editor has
  the test targets of `src/editor/assets/test`, `brushes/test`, `game/test`
  and `level/test`. `animation_keyframing.md`: all six items are open by its
  text; the window header has no frame rate member and no named marker
  (code).
- F16 (code) `Light`, `Camera` and `Mesh` are `Xformable` prims, so a channel
  on a light's intensity names a node. `Material`, `Scene` and a graph node
  (`erhe::graph::Node`) are items that are not nodes. A property sub-object
  (D29, a `Mesh_primitive`) is addressed as (item, index) and gets rows,
  `Property_set_operation` and MCP `sub_object` access.
- F17 (code) Two markers of an expensive property exist: the flags of F10 and
  `Property_ui::Commit::on_release` (two terrain surface properties).
- F18 (doc) Under `ERHE_DETERMINISTIC_CLOCK=1` every frame advances all
  editor time by 1/60 s (`AGENTS.md`), which is the value F5 hands the
  player.

## Assumptions

Each is checked by the step that depends on it, before that step's code.

- A1 Holds (read): an animated write and its removal reach the light and
  camera snapshots and the material record through the change hooks, with
  nothing of F10 needed. A shadowed point or spot light whose `range` or
  `outer_spot_angle` moves, and a camera whose projection or `shadow_range`
  moves, redraw their shadow maps as a moving light or camera does. The
  lightmap baker takes an animated light as an edited one, as it does for
  `color` and `intensity`; indirect diffuse follows with its usual lag.
- A2 Holds (read): no first tier material value carries a partition or variant
  flag or changes the draw list class by its value.
- A3 Read: the registered scene properties are `ambient_light` and the six of
  `scene/scene_setting_properties.cpp`, none of which draws. Sky, wind, grid
  and the fit settings are fields of `Scene_settings` that the render snapshot
  copies each frame; a sky field becomes animatable once it is a property, for
  which `make_metadata` there is the pattern ("later" in N3).
- A6 How a USD save writes a scene that holds more than one animation. S15.
- A7 A D29 sub-object index stays usable across the undo of a structural
  edit of the owning item. S14.
- A8 `mouse_drag` drives a canvas drag of an ImGui window in a headless run.
  S18.
- A9 Read: the wind response is no registered property and its setter
  registers the mesh again; `Kit_piece.foliage_radius` is of the kit piece row.
  Neither is animatable.
- A10 The inventory of N3 was taken by a script over the registration calls;
  helper-wrapped registrations (camera projection, scene settings) are in it
  by reading, and each owner step re-reads its owner.
- A11 A save made while a property other than a node's transform holds an
  animated value writes the authored value. S6.

## Design

### Animatable properties

- N1 A property is animatable when its registration says so and its type has
  a sampler packing (F2). The declaration is a flag,
  `Property_flags::animatable`, set per owner in the property's metadata. One
  function answers for a target, `erhe::scene::get_animation_refusal(item,
  property)`: empty when the channel may exist, else the reason (the type has
  no packing, the property is computed or read-only, the registration does
  not declare it). `is_animatable(item, property)` is "refusal empty". Channel
  creation, the row's key entries, MCP and `Animation_sampler::apply` all ask
  this function.
- N2 The flag is given by the owner's step, which also proves that an
  animated write reaches every reader (A1): the meaning of the flag is "a
  write of the animated layer, on any frame, is complete without an
  operation". A property whose consequence lives in F10 or is a rebuild
  (N4) does not get it. Declaring by owner makes each owner a small commit
  with its own test, and makes the closed list of N3 the whole answer to
  "what can be animated".
- N3 Inventory by owner. "now" plays today (F2, F12); "tier 1" gets the flag
  in S3 - S5; "later" is cheap to play and waits for a request; "excluded"
  names the reason.

  | owner | now | tier 1 | later | excluded |
  |---|---|---|---|---|
  | node (`Xformable`) | `translation`, `rotation`, `scale` | | | the computed world values |
  | `Item_base` | `visible` | | | `name`, `tags`, `style`, `purpose`, `active`, `defined`, the flag properties: structure and identity |
  | `Light` | `color`, `intensity` | `temperature`, `range`, `inner_spot_angle`, `outer_spot_angle` | `cast_shadow` (held) | `light_type` (shader variant); `flux` and `blackbody` (computed: key `intensity`, `temperature`) |
  | `Camera` | | `exposure`, the `fov_*`, `ortho_*` and `frustum_*` extents, clip planes, `shadow_range` | | `projection_type`, `infinite_z_far` |
  | `Material` | `base_color`, `opacity`, `roughness`, `metallic` | `emissive`, `reflectance`, `ior`, `transmission`, `thickness`, `diffuse_transmission`, `diffuse_transmission_color`, the `back_*` values, `normal_texture_scale`, the two occlusion strengths, `alpha_cutoff` | the `detail_blend_*` floats | every enumeration and bool carrying a flag of F10 (`blending_mode`, `double_sided`, `bxdf_model`, the channel and source selectors, the `use_*` switches); texture references |
  | `Mesh`, `Gprim` | | | | `display_color` (each write rebuilds the mesh: vertex data); `shadow_cast`, `lightmapped`, `double_sided` (draw list, bake); `material` (reference); morph weights (erhe has no morph targets) |
  | `Scene` | | `ambient_light` | the continuous sky and exposure settings of A3 | cache limits, bake and evaluation settings |
  | `Draw_mode` (on a node) | | | `draw_mode_color` | the mode, the card textures, the extents |
  | `Lod`, `Layout`, `Ik` (on a node) | | | `Lod.forced_level`, `Lod.bias`, `Layout.gap`, the margins, `Ik.pole_angle`, `Ik.stiffness` | the mode and type enumerations, the grid tracks |
  | `Curve` | | | | `closed` (rebuild); control points are not properties |
  | physics values | | | | `Node_physics.*`, `Character.*`, `Pickup.*`, joint, physics material, collision filter and joint settings values (the physics plan's E4) |
  | rig | | | | `rest_*`, `tail`, `connected`: bind data |
  | terrain surface, kit piece, kit layout, brush placement, grid | | | | each write rebuilds instances, chunks or bodies (F17), or is an editing aid |
  | texture | | | | each write recreates a GPU resource |
  | geometry and texture graph node parameters | | | | each write re-evaluates a graph (Q3) |

- N4 Cost rule. A property gets the flag only when a write costs what a
  uniform or a transform costs. A property whose write rebuilds a mesh, a
  draw list, a body, a chunk set or a texture is excluded, because playback
  writes on every frame of a clip. `cast_shadow` and the "later" column are
  checked against this rule by the step that adds them.
- N5 Interpolation by value type. Float, double and the float vectors: STEP,
  LINEAR or CUBICSPLINE, component-wise. Quaternion: slerp in LINEAR,
  normalized cubic in CUBICSPLINE (F2). A color is a `vec3` or `vec4` in the
  stored linear space and interpolates component-wise there. An angle is
  stored in radians and interpolates without wrapping. Bool, int,
  enumeration and the integer vectors hold the previous key; their channels
  are created with STEP samplers and the interpolation menu offers them STEP
  alone. A sample is validated and coerced like any write (F4), so a curve
  that overshoots a range is clamped at the property. References, strings,
  asset paths and arrays take no channel ("Out of scope").
- N6 A channel on an item that is not a node needs nothing new in the model
  (F1): a material channel names the material, a scene setting channel names
  the scene item. An animation belongs to the scene whose content library
  holds it, and every target of its channels is an item of that scene; the
  keying funnel refuses a target of another scene, as `animation_create_key`
  does today. A property sub-object (F16) takes no channel.
- N7 An inheritable property animated on an item animates the descendants
  that inherit it (F4); the row of such a descendant shows the inherited
  source and the animated item's name as it does for any inherited value.
### Keying

- K1 One keying funnel for every property: `Keying_request` is an item and a
  list of properties, `key_items()` replaces `key_nodes()`, and the edit
  helpers take (item, property): `find_channel`, `ensure_channel`,
  `set_key_from_item`. The transform paths stay a classification
  (`get_animation_path`) for the writers that have a carrier for those three
  alone. The helpers move to `erhe::scene` with unit tests (S1). The funnel
  is the editor's one place that makes a channel, so it is where the physics
  plan's `get_exclusivity_refusal()` is asked (E2).
- K2 The key's value is the item's effective value at the moment of keying:
  what the row and the viewport show.
- K3 The Properties row of an animatable property shows a key mark beside
  its label: filled when the edit target animation (P7) has a key of this
  property at the playhead, hollow when it has a channel and no key there,
  absent otherwise. The row context menu gets Insert Key, Remove Key, Remove
  Channel and Show in Animation Window, and on a node with a body the action
  of the physics plan's Q5; a row that is not animatable shows
  Insert Key disabled with the refusal of N1 as its tooltip. Each entry is
  one undo entry. The mark is rebuilt when the playhead, the edit target or
  the animation's keys change (`Animation_update_message` and the edit
  operations), and read from that cache while drawing.
- K4 An edit of a row whose property holds an animated value, by state:
  - autokey off, paused or scrubbed: the edit begins by adopting the pose as
    the authored value and dropping the layer of that property
    (`adopt_playback_value()`, the generalization of `adopt_playback_pose()`),
    so the edit shows; the next seek or play samples the clip again.
  - autokey off, playing: the edit writes the base under the pose, as a
    transform edit does today (`doc/erhe/scene.md` "Animation playback");
    the row's tooltip shows the base value.
  - autokey on: the edit is applied as above and, when the row's edit
    session ends (`IsItemDeactivatedAfterEdit`, the change site), the
    property is keyed at the playhead into the edit target in the same
    compound as the property operation. `Autokey_mode::modified_paths` keys
    the edited property; `all_paths` also keys the node's three transform
    paths when the item is a node.
- K5 An expression and a channel on one property are exclusive at authoring:
  channel creation refuses a property that holds an expression ("remove the
  expression to key it"), and setting an expression refuses a property that a
  channel of any animation of the scene drives. A file that has both loads
  whole and plays the channel over the expression (F4), with one warning per
  property. A style needs no rule: it is part of the base the clip plays
  over, and a key takes the effective value (K2).

### Clip and sequence model

- C1 Three terms. An animation is the keyed data (`erhe::scene::Animation`,
  unchanged: samplers and channels bound to their targets), the item the
  Animation window edits. A clip is one placement of an animation on a
  sequence: it has no keys of its own. A sequence is the arrangement: tracks
  of clips on one time axis. "Animation clip" in the request is the clip;
  the UI says Animation, Clip and Sequence.
- C2 `erhe::scene::Animation_sequence` is a typed item beside `Animation`
  (class token `Animation_sequence`), held in the scene's content library
  under `Sequences`. It holds `tracks`, each a name, a mute state and its
  clips sorted by start. Registered
  properties: `frame_rate` (default 30, for display and snapping; time is
  stored in seconds), `end_time` (the authored end; the clips extend it and
  never shrink it, the rule F5 has for keys), and `loop` (an
  enumeration, `once` or `repeat`). `Scene.sequence` is an
  object reference property naming the sequence the scene plays (Q1).
- C3 `Animation_clip` is a property sub-object of its sequence (F16, A7)
  with these registered properties: `animation` (reference), `name`, `start`
  (sequence seconds), `source_in` and `source_out` (animation seconds, the
  trim; defaults are the animation's keyed range), `speed` (above zero),
  `direction` (`forward` or `reverse`), `repeat_count` (at least one,
  fractional allowed), `before` and `after` (`Clip_hold::hold` or
  `Clip_hold::release`) and `muted`. The clip's length on the timeline is
  `(source_out - source_in) * repeat_count / speed`. One function maps
  sequence time to animation time, `get_clip_local_time(clip, time)`, and
  its inverse inside the clip is what keying uses (P7).
- C4 One animation may be placed any number of times, on any track. All its
  clips play the same keys on the same targets, so an edit of a key shows in
  each. A clip that plays an animation on other targets is "Out of scope".
- C5 One writer per property. For every (target, property) the clips whose
  animation drives it, muted ones left out, form a lane sorted by start.
  Clips of one lane do not overlap in time: placing, moving, trimming or
  retiming a clip into an overlap is refused with the names of the two clips
  and the property. So no time has two clips writing one property, and no
  blending is defined (Q2). Clips on different tracks may overlap in time
  when their lanes are disjoint. Clips of one track never overlap, whatever
  they drive: a track is a row.
- C6 The value of a lane at time t: inside a clip, the clip's sample. In a
  gap, the last sample of the clip before it when that clip's `after` is
  `hold`; else the first sample of the clip after it when that clip's
  `before` is `hold`; else the authored value (the layer is cleared).
  Before the first clip and after the last the same two rules apply with the
  one neighbor there is. Both defaults are `hold` (Q5).
- C7 Lanes are derived state, rebuilt by the code that changes their inputs:
  the sequence edit functions, the channel creation and removal of an
  animation that a clip places, and load. They are members of the sequence's
  evaluator and keep their capacity.
- C8 A gap in the sequence, an empty track and an empty sequence are valid.
  A clip whose animation was removed stays as a clip with an empty
  reference, drawn as missing, and drives nothing.

### Playback

- P1 Playback state is per scene: `Scene_animation`
  (`src/editor/animation/scene_animation.*`), owned by `Scene_root` next to
  the physics plan's `Scene_play`; the two are independent (the physics
  plan's B1, B2), and a scene's "play", "stop" and "revert" name the physics
  play (its P1). It holds the playhead, the state
  (`Playback_state::stopped`, `paused` or `playing`), speed, the source
  (P3) and the evaluator. The editor-wide `Animation_player` goes; its
  callers (the Transform tool's autokey, the fly camera, the bone commands,
  the Animation window, MCP) ask the scene of the item they act on. The
  autokey mode stays an editor setting.
- P2 Time. `Editor::tick()` hands every scene's `Scene_animation` the frame
  advance of F5 in nanoseconds, and the playhead is a 64-bit nanosecond
  count that grows by the advance times the speed, rounded to a nanosecond,
  and is converted to seconds where a sampler is evaluated. A play of N
  frames under `ERHE_DETERMINISTIC_CLOCK` therefore ends on the same
  playhead and the same sampled bits on every run. A scene that is stopped
  or paused does nothing in the tick; a save holds every scene's playback
  as today (F5).
- P3 A scene plays one source at a time: its sequence
  (`Playback_source::sequence`) or one animation alone
  (`Playback_source::animation`, the preview the Animation window has
  today). The preview is the same evaluator given one clip at time zero with
  `release` on both sides, so there is one code path. Changing the source
  stops the scene first.
- P4 Transport, the same for both sources: play; pause (keeps the pose);
  seek and scrub (apply once at the new time); stop (rewind to the start and
  clear the animated layer of every lane, so each target reads the value it
  authored, through `clear_animated_value` and
  `Xformable::clear_animated_local_transform`). Reaching the end with
  `loop` `once` pauses on the last frame. A scene that closes takes its
  layer with it.
- P5 The evaluator applies per lane: on a frame where the playhead moved it
  samples the lane's writer by C6, writes the animated layer, and clears the
  layer of a lane that went from a clip to the authored value. Nodes touched
  by a transform lane get one world update each (the tail of
  `Animation::apply`, factored out and shared). Cost per frame is
  proportional to the lanes that have a writer; nothing is allocated.
- P6 Several open scenes each have their state and play or stop on their
  own. The Timeline and Animation windows show the scene of the hovered
  viewport, else of the last hovered one, as the physics plan's T3 commands
  do, and name it.
- P7 The edit target is the animation that keys go into, with the time
  mapping they use. With the sequence as source it is the animation of the
  clip selected in the Timeline window, and a key lands at
  `get_clip_local_time()` of the playhead; keying while the playhead is
  outside that clip is refused with a status text. With an animation as
  source it is that animation at the playhead. Keying with no edit target
  creates an animation as "+ Key" does today and, when the scene's sequence
  is the source, places it as a clip starting at the playhead on a new track,
  in the same undo entry.
- P8 Editing while playing or scrubbing follows K4 for every property and
  every tool; the Transform tool keeps its present behavior through the same
  functions.

### Timeline window

- T1 A new window, `Timeline_window` (`src/editor/animation/
  timeline_window.*`), beside the Animation window. The Animation window
  stays the editor of one animation's keys and curves; the Timeline window
  arranges clips. Collapsed to its ruler row it is the slim dock that
  `animation_keyframing.md` item 6 asked for.
- T2 Layout: a toolbar (transport, time and frame fields, frame rate, snap
  toggle, loop, the autokey combo); a track header column (name, mute,
  lock); a canvas with the ruler, the playhead, one row per
  track and one box per clip (name, trim handles, repeat ticks, the hold
  spans drawn hatched, a missing animation drawn as such); an inspector strip
  with the selected clip's property rows, drawn by the generic sub-object
  rows (F16).
- T3 Reused: the `ImDrawList` canvas technique of the curve canvas, with the
  time axis (the two mappings, ruler ticks, pan and zoom) factored out of
  `Animation_window` into one `Time_axis` helper that both windows use;
  `ImGuiListClipper` for the track rows; the existing drag and drop payload
  of an animation item from the content library and the Hierarchy; the
  generic property rows; the live edit protocol of
  `doc/editor/operations.md` "Live edits". No new dependency.
- T4 Direct manipulation. Drop an animation on a track: place a clip. Drag a
  clip's body: move in time and between tracks. Drag an edge: trim. Alt-drag
  an edge: change `speed`, keeping the source range. Ctrl-drag: duplicate.
  Double-click: open the clip's animation in the Animation window with this
  clip as its time context (T8). Context menu: split at playhead, delete,
  mute, the two hold settings. Drag in the ruler: scrub.
- T5 Snapping: to frames of `frame_rate`, to clip edges and to the
  playhead, on by default, Ctrl inverts while dragging. A position C5
  refuses is shown at the nearest legal position, with the refusal in the
  status bar.
- T6 Zoom, pan and selection follow the curve canvas: wheel zooms around the
  cursor, middle or right drag pans, Home frames all, click selects, Ctrl
  toggles, a box selects. The clip selection belongs to the window.
- T7 Every step of a drag edits the sequence in place, rebuilds the lanes
  (C7) and applies the pose at the playhead, so the viewport and the
  inspector show the committed result while dragging. A finished gesture is
  one undo entry, `Sequence_edit_operation`, a before and after snapshot of
  the sequence's tracks (the precedent of F7). Escape restores
  the drag's start snapshot and records nothing.
- T8 Relation to the Animation window: its transport drives the scene's
  `Scene_animation`. With the sequence as source and a clip selected, its
  ruler shows clip-local time and scrubbing it scrubs the sequence; with an
  animation as source it behaves as today.
- T9 Headless equivalents, with explicit scene names
  (`doc/agents/mcp_api_guidelines.md`): `get_scene_sequence` (tracks, clips,
  lanes, playback state; times also as hexfloat strings) and `sequence_edit`
  with the actions `add_track`, `remove_track`, `place_clip`, `edit_clip`,
  `remove_clip`, `split_clip` (each one undo entry, a refusal is an error
  reply with the refusal text). The transport is one tool for both sources:
  `animation_playback` takes `scene_name` and `source` (`"sequence"` or an
  animation's name) beside its present `action`, `time`, `speed` and
  `looping`. `animation_create_key` and `animation_delete_key` take
  `properties` beside the three paths. The gestures themselves are driven
  through `mouse_drag` and `imgui_click` (A8). `get_scene_sequence` and
  `animation_playback` run during a physics play, the edit and key tools do
  not (the physics plan's G3).

### Serialization

- Z1 glTF, part A: the asset root extension `ERHE_animation` carries every
  channel the core cannot (`doc/gltf_extensions/ERHE_animation.md`). It sits
  on the asset root because fastgltf passes no extension of an animation
  through; `ERHE_sequences` (Z3) sits there for the same reason.
- Z2 The carrier is in place before the keying funnel (S6) lets the user make
  a property channel.
- Z3 glTF, part B: a root `ERHE_sequences` extension lists the sequences
  (properties, tracks, clips by animation index) and `ERHE_scene`
  names the scene's one. A reader without the extension sees the animations
  alone.
- Z4 USD, part A: the table of F12 grows by the tier 1 properties that have
  a UsdLux, `UsdPreviewSurface` or `UsdGeomCamera` attribute (color
  temperature, cone angle, emissive color, ior, focal length and clipping
  range); every other channel stays reported at save as F12 states.
- Z5 USD, part B (Q4): a sequence is written as a prim of the custom type
  `Animation_sequence` with its data in `erhe:` attributes, as `Animation`
  is a custom-typed prim. The stage's time samples stay what F12 writes, the
  animations' own keys, so another USD reader sees each animation at its own
  times and no arrangement. A save says so in one info line per sequence.
- Z6 A property or structure a format cannot carry is named in the save's
  report (one warning per animation or sequence, listing the properties) and
  stays in the scene; a save never removes a channel or a clip from memory.
  A save writes authored values and never the animated layer (a node's
  transform by `authored_parent_from_node_transform()`; other properties by
  A11), whatever the playback state.
  For erhe's own glTF files Z1 and Z3 make the list empty.
- Z7 The glTF scene file has no version of its own; each ERHE extension
  carries a `version`, which a change of its form raises. A file of an older
  version is remade from its source.

### Physics exclusivity

- E1 The rule, its one predicate, the conflict list of a loaded file and
  the resolutions are the physics plan's E1 - E7; which of this plan's
  channels make a node animated is its E2. What a physics play admits of
  playback and of keying, and what a revert, a keep and a save do beside
  animated nodes, are its B1 - B5.
- E2 Authoring. The keying funnel (K1) asks the predicate before it makes a
  channel whose target is a node, for every path into it: the Animation
  window, the Properties rows, autokey, MCP. The refusal reaches the user as
  the funnel's other refusals do: a disabled Insert Key with the text as its
  tooltip (K3), an MCP error reply.
- E3 Clips and the sequence add no case. Exclusivity is a property of the
  authored channels, so placing, moving or playing a clip changes no node's
  standing, and a scene that holds a conflict plays its sequence as any
  stopped scene does (the physics plan's E6).

## Decisions

Answered (user, 2026-12-15: "Proceed as recommended"): the recommendation of
each is the ruling, and the design labels above state it. The alternatives
stay listed as what a later request could pick up.

- Q1 How many sequences a scene has. Recommended: C2 - sequences are library
  items, any number, and the scene names the one it plays in
  `Scene.sequence`; the Timeline window creates the first one on the first
  drop. The item machinery (rows, undo, uid, both serializers) then carries
  it. Alternative: exactly one sequence, a member of the scene with no item;
  smaller, and a second arrangement of the same animations needs a second
  scene.
- Q2 Two clips driving one property at one time. Recommended: C5, refused at
  the edit, no blending. It gives one writer at every time and leaves room
  for a crossfade later as a new kind of overlap without changing what an
  existing file means. Alternatives: the upper track wins (every drag is
  legal, and a hidden clip plays nothing without saying so); blending with
  weights (needs an additive or weighted evaluation for every value type,
  and a meaning for blended booleans and enumerations).
- Q3 Geometry and texture graph parameters. Recommended: excluded (N4).
  Alternatives: (b) the sequence registers its time as a computed property
  that an expression can read, so the user who accepts an evaluation per
  frame writes `{Sequence/time}` into a parameter; (c) allow them as channel
  targets with a per-scene choice of evaluating during playback or at pause,
  following the faster / exact precedent of the texture graph. Each is a
  plan of its own, and no step here waits for the answer.
- Q4 What a USD file carries of a sequence. Recommended: Z5, the arrangement
  as erhe data and the samples as today. Alternatives: (b) a USD save
  carries no sequence and says so (Z6), which costs no code and loses the
  arrangement in a USD round trip; (c) bake the evaluated
  sequence into the stage's time samples, so another reader plays the
  arrangement; a reload then has to tell baked samples from authored ones,
  the reconciliation F12 already needs for edited keys, for every sampled
  attribute.
- Q5 Default of a clip's `before` and `after`. Recommended: `hold` for both,
  so an object stays where a clip left it until the next clip takes it, and
  waits in a clip's first pose before it. Alternative: `release`, which
  returns the object to its authored value in every gap.
- Q6 One Play for the scene. Recommended: independent controls - the
  viewport toolbar's Play, Stop and Revert are the physics play (the physics
  plan's T1), the Timeline's transport is the sequence, and a revert leaves
  the playhead where it is. The physics plan's E3 leaves the two nothing to
  do to each other (its B2), so a coupling would be a convenience alone.
  Alternative: the toolbar's Play also starts the scene's sequence and its
  Revert rewinds the playhead: one button for "run the scene", at the cost
  of an option on `play_scene()` and of a transport that moves when physics
  is reverted. It can follow without changing a file.

## Steps

One commit each; the physics plan's "Combined order with the animation
plan" gives the order of both plans' steps. A step's checks are its own
cases and script groups (`AGENTS.md` "When to run the slow test suites").
New deviceless cases go into `erhe_scene_tests`, `erhe_gltf_tests` and the USD tests, MCP cases into
`mcp_server_tests.cpp`, and a new `scripts/animation_verify.py` (headless,
`ERHE_DETERMINISTIC_CLOCK=1`, `ERHE_DEFAULT_LAYOUT=1`, waits on MCP replies)
gets one group per step that names it. Poses and times are compared as
hexfloat strings. A step that changes a library's public API adds its
`CHANGELOG.md` line. The script's scenes hold no dynamic body, so no check
depends on whether physics runs by default.

Part A, animatable properties (S1 - S10); none depends on part B.

- S1 Done: the keyframe edit helpers are in `erhe_scene/animation_edit.*`,
  keyed on (item, property) (K1). Checks that stay: `animation_edit.*` in
  `erhe_scene_tests`. `ensure_channel()` seeds a value property from its
  effective value, the applied layer included: S6 decides with K2.
- S2 Done: `Property_flags::animatable` and `get_animation_refusal()` (N1, N2,
  N5), described in `doc/erhe/scene.md` "Animation playback" and
  `doc/erhe/property_system.md` D4. A loaded channel on a property without the
  flag (a physics value, a tier 1 one before its step) is kept, saved back,
  not played and named once. Not compiled: the changed lines of
  `usd_import.cpp` (no USD tree here), which S10 meets first.
- S3 Lights and cameras (N3 tier 1, A1): the flags, and what A1 finds
  missing in the change hooks. Checks: a unit case per property that the
  light snapshot or the camera projection reads the animated value and the
  authored one after `clear_applied()`; `--only-light-camera` renders a
  scene image at two playhead times and after stop, and the first two
  differ and the third equals the image before play.
  A range that breaks the projection or the cone is a coercion of the property
  (N5): a curve that overshoots is clamped, silently.
- S4 Materials (N3 tier 1, A1, A2). Checks: the unit case per property on
  the material's uniform data; `--only-material` as S3's group.
  Also in the step, in a commit of its own: any material write makes the shadow
  cache forget every pass, since `shadow_render_node.cpp` puts the draw list
  set's write count in the cache configuration (`tint_material_serial`); the
  key becomes the materials of the tint casters.
- S5 Scene and the rest of tier 1 (A3, A9): `Scene.ambient_light`. Checks: as S3.
  `scene_roundtrip_verify.py --only-animation` expects the channel on
  `ambient_light` to be refused: the step gives that check another undeclared
  property.
- S6 Keying funnel (K1, K2, K5, N6): `Keying_request`, `key_items()`,
  `adopt_playback_value()`, the expression refusals both ways, MCP
  `animation_create_key` / `animation_delete_key` with `properties`. Files:
  `animation/animation_keying.*`, `transform/transform_tool.cpp`,
  `mcp/mcp_server_animation.cpp`, the expression write funnel. Checks: MCP
  cases - key a light intensity and a material color, play, read the value
  at two times, stop, read the authored value; undo and redo of each; both
  expression refusals with their text; a target of another scene refused; a
  save made at a paused pose and its reload give the keys and the authored
  values (A11, Z2). Depends on S1, S2, S9.
  The funnel asks the physics plan's E3 per property: a transform component
  with `Exclusivity_change::add_transform_channel`, every other value with
  `add_channel`, which a body below the node does not refuse.
  `ensure_channel()` asserts an animatable property, so the funnel asks
  `get_animation_refusal()` first.
- S7 Properties rows (K3, K4): the key mark and its cache, the four context
  menu entries, autokey at the end of a row edit, adoption at its start.
  Files: `windows/dependency_property_rows.cpp`, `animation/
  animation_keying.*`. Checks: `--only-rows` drives Insert Key through the
  context menu and an autokeyed slider drag through the input tools, reads
  the keys through MCP and one undo entry per gesture, and a screenshot of
  the three mark states. Depends on S6.
- S8 Animation window for property channels: owner-qualified channel labels,
  component names by presentation (r g b a for a color), held display and
  STEP-only menu for the types of N5. Files: `animation/
  animation_window.cpp`. Checks: `--only-window` reads the channel list
  through the window's MCP state and a screenshot. Depends on S2.
- S9 Done: `ERHE_animation` (Z1, F11). Checks that stay: `Gltf_animation.*`
  in `erhe_gltf_tests`, `scene_roundtrip_verify.py --only-animation`.
- S10 USD table (Z4). Files: `erhe_usd/usd_import.cpp`, `usd_export.cpp`,
  `doc/erhe/usd.md`, `doc/erhe/usd_compatibility.md`. Checks: USD test cases
  per new attribute, both directions, in a USD-enabled tree; reported as not
  run where no such tree exists. Depends on S3, S4.
Part B, the sequence (S11 - S20).

- S11 Per-scene playback (P1, P2, P6): `Scene_animation` owned by
  `Scene_root`, the nanosecond playhead, `Animation_player` removed and its
  callers moved, `animation_playback` with `scene_name`; the source is one
  animation, as today. Where the physics plan's `get_play_tools()` exists,
  the transport and read tools are in it. Checks: MCP cases - two scenes
  play different animations at once and stop independently; N frames of play twice from
  stop give identical poses; the two existing target-clearing cases.
  `Animation_structure_operation::apply()` takes the pose of a dropped channel
  off only when the one `Animation_player` holds the animation; the test
  becomes "applied in its scene".
- S12 Sequence model (C1 - C5, C8): `Animation_sequence`, tracks, clips as
  sub-objects, `get_clip_local_time()`, the lane build and the placement
  refusal. Files: new `erhe_scene/animation_sequence.*`, `erhe_item/
  item_type.hpp`. Checks: new `test_animation_sequence.cpp` - the time
  mapping for trim, speed, reverse and a fractional repeat; lanes of two
  animations sharing one property and of disjoint ones; each refusal of C5
  with its text; a clip with an empty reference.
- S13 Evaluator (C6, C7, P4, P5): apply, hold, release and stop over lanes,
  the shared transform tail. Checks: unit cases - the value before, inside,
  between and after clips for each combination of the two hold settings; a
  released lane reads the authored value; stop clears every layer; one
  animation placed twice; no allocation in a steady frame (capacity
  unchanged across 100 evaluations). Depends on S12.
- S14 The scene plays its sequence (P3, P7, C2's `Scene.sequence`, T7's
  operation, T9): the two sources, the content library folder, the edit
  target, `Sequence_edit_operation`, the two MCP tools and
  the `source` of `animation_playback`; A7 first. Checks:
  MCP cases - place two clips of two animations in sequence and read poses
  inside each and in the gap; switch source and back; a refused overlap
  leaves the sequence unchanged; undo and redo of each edit action; a key
  made at the playhead lands at the clip-local time. Depends on S11, S13.
- S15 Sequence serialization (Z3, Z5, Z6, Z7; A6 first). Checks:
  `erhe_gltf_tests` and USD round trips of a sequence with two tracks and a
  trimmed, a retimed and a repeated clip;
  `scene_roundtrip_verify.py` group. Depends on S12.
- S16 `Time_axis` factored out of `Animation_window` (T3); no behavior
  change. Checks: `--only-window`, a screenshot of the curve canvas equal to
  the one before the step.
- S17 Timeline window, display and transport (T1, T2, T6, T8): toolbar,
  headers, canvas, playhead, scrub, selection, the inspector strip. Checks:
  `--only-timeline` clicks play and scrubs the ruler through the input
  tools, reads the playhead through MCP and screenshots a sequence with two
  tracks. Depends on S14, S16.
- S18 Timeline window, direct manipulation (T4, T5, T7; A8 first). Checks:
  `--only-timeline-edit` drives a drop, a move, a trim, a retime, a
  duplicate and a split, reads each result and its one undo entry, reads a
  node's pose in the middle of a move, and reads a restored sequence after
  Escape. Depends on S17.
- S19 Frames (C2's `frame_rate`): the frame fields and snap to frame in
  both windows. Checks: `--only-timeline-frames`. Depends on S18.
- S20 The sequence under the physics gate (E2, E3; the physics plan's B3,
  G3, G4): the gesture-start refusals of the Timeline window and of the
  rows' key entries during a physics play, `get_scene_sequence` and
  `animation_playback` in `get_play_tools()`. Depends on S18 and on the
  physics plan's S4. Checks: MCP cases - a sequence plays and seeks while
  the scene plays physics, and its playhead and pose are unchanged by a
  revert; `sequence_edit` and `animation_create_key` are refused meanwhile
  with the play's text; a scene with a loaded conflict plays its sequence
  while stopped. `--only-physics-gate`.
- S21 Documents: `doc/editor/editor.md` (the animation part and its Future
  work link), `doc/erhe/scene.md` "Animation playback",
  `doc/erhe/property_system.md` (the flag), `doc/editor/properties_window.md`,
  `doc/editor/windows.md`, `doc/editor/scene_serialization.md`,
  `doc/agents/mcp_server_usage.md`, `doc/testing.md` (the script), the
  edits listed under "Edits to other documents"; this plan reduced to what
  is left. Then the final pass (H5).

## Harness

`doc/agents/orchestration_harness.md` applies; this section holds what is
specific to the plan.

- H1 The physics plan's H1 and H7 apply to both plans.
- H2 Models: `opus` for S2, S6, S7, S9, S11, S12, S13, S14, S15 and S18
  (the meaning of the flag, edit sessions against playback, file formats,
  ownership of playback state, the evaluation rules, live edits); `sonnet`
  for S1, S3, S4, S5, S8, S10, S16, S17, S19, S20 and S21, which this plan
  states down to the functions and rows. A sonnet coder of S3 - S5 that
  finds a reader an animated write does not reach (A1) stops and reports;
  the orchestrator decides whether the property keeps its place in N3.
- H3 Scouts before the briefs: `sonnet` for A1 (per owner: how the renderer
  reads the value), A3, A6, A7 and A11; `haiku` for A8, A9 and for the
  callers of `Animation_player` and of `key_nodes()`.
- H4 Review checkpoints: the physics plan's O4.
- H5 Final pass after S21: `ctest`, `scripts/animation_verify.py`,
  `scripts/scene_roundtrip_verify.py`, `scripts/check_doc_links.py`, and the
  USD tests in a USD-enabled tree, reported as not run where none exists.
  When the physics plan's S12 lands in the same series, one pass runs both
  plans' lists.
- H6 Every decision that shapes a step is answered ("Decisions").

## Out of scope

- Animation and physics on one node (R3).
- Blending, crossfades, additive layers and clip weights (Q2).
- A clip that plays an animation on other targets than its channels name
  (retargeting, an instance of a prefab's animation).
- Channels on references, strings and arrays: a material switch, a camera
  cut track, a variant selection. They need keyed values that are not
  numbers.
- Morph target weights, which need morph targets in the mesh and the
  renderer first.
- Graph parameters as channel targets, and the sequence time as an input
  of expressions (Q3).
- `KHR_animation_pointer`: reading and writing the channels that core glTF
  or a ratified extension can address (material factors,
  `KHR_lights_punctual` values, camera values), so that another tool plays
  them. `ERHE_animation` carries them for erhe (Z1).
- Markers on the sequence, which stay item 4 of
  `doc/plans/animation_keyframing.md`.
- One Play for physics and the sequence (Q6).
- A game that starts or steers a sequence, and events on the timeline
  (sound, script calls). A play with a player leaves the transport to the
  user (the physics plan's B5).
- USD value clips as the carrier of clip placement (Q4).
- The items that stay in `doc/plans/timeline_editor.md` and
  `doc/plans/animation_keyframing.md`.

## Risks

- X1 A1 fails for an owner: a renderer reads a cached copy that only an
  operation refreshes. The fix is in that owner's change hook, which also
  serves expressions and styles; where it is a rebuild the property leaves
  N3.
- X2 Opt-in flags (N2) mean an unlisted property cannot be keyed until its
  owner's step lands. The refusal text names the reason, and adding a
  property is one registration line and one test.
- X3 A clip is addressed by a sub-object index (A7) that moves when a clip
  is inserted before it. When A7 fails, clips get rows drawn by the
  Timeline's inspector from the same registered properties, and
  `Sequence_edit_operation` is the only undo path.
- X4 The channel carries the sampler cursor (F1), so two clips of one
  animation evaluated at different local times in one frame reseek the
  cursor. C5 makes that case impossible for one property; the preview source
  and the sequence source never run together (P3).
- X5 S11 moves every caller of the editor-wide player; a caller that picks
  the wrong scene keys or plays in another scene. The MCP case with two
  scenes is the check.
- X6 Refusing overlaps (C5) at the end of an animation edit: adding a
  channel to an animation placed twice can create an overlap that no clip
  edit made. The channel creation is the edit that is refused, with the two
  clips named.

## Edits to other documents

For the session that starts this plan, in the commit of the step named.

- `doc/plans/timeline_editor.md`: remove item 1 (this plan's S1), item 8
  (`scripts/animation_verify.py`) and the first bullet of item 9 (K4, S7);
  item 6's display rate and snap-to-frame refer to S19; replace "the editor
  has no test target" in item 3 (F15); the "Out of scope" lines on morph
  targets and on several animations at once point here.
- `doc/plans/animation_keyframing.md`: remove item 1 (frames display, S19)
  and item 6 (the timeline dock, T1); item 4 (markers) stays as it is; the glTF
  constraint paragraph gains "a property channel keys the whole property";
  item 2's keying commands and item 3's autokey modes stay, written against
  `key_items()`.
- `doc/editor/editor.md` "Future work": a link to this plan (S21, or the
  commit that accepts the plan).
- `doc/plans/open_items.md`: a pointer in the `editor_ui.md` topic file when
  the plan is accepted.
