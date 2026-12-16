# Animation Timeline / Curve Graph Editor (issue #243)

Status: in progress

This plan holds the outstanding work on the editor's Animation window
(`src/editor/animation/`), described in `doc/editor/editor.md` "Animation
window and playback"; the data model and playback semantics are in
`doc/erhe/scene.md` "Animation playback". The LightWave-style keyframing
workflow (timeline strip, DopeTrack, scene markers, autokey refinements) is
planned separately in `doc/plans/animation_keyframing.md`; this plan covers the
Blender-Graph-Editor-style curve and dope sheet work.

Reference: Blender's Graph Editor / Dope Sheet
(https://docs.blender.org/manual/en/latest/editors/graph_editor/introduction.html).
Borrow interaction conventions (channel tree with hide/lock, box select,
handle rendering, normalized display), not the data model: erhe keeps glTF's
sampler/channel form (STEP / LINEAR / CUBICSPLINE) so import and export stay
lossless.

## Outstanding work

The curve canvas uses the edit helpers described in `doc/erhe/scene.md`
"Animation playback". Test the storage in `erhe_scene_tests`
(`test_animation_edit.cpp`) and the window with `scripts/animation_verify.py`
(`doc/testing.md` "Verify scripts").

### 2. Shared-sampler policy

glTF allows several channels to reference one sampler; a value edit through
one channel then edits its siblings. Copy-on-first-edit: an edit that targets
a sampler referenced by more than one channel clones the sampler, points the
edited channel at the clone, then edits. The undo snapshot captures the
channel re-pointing (the whole-animation `Animation_state` already does).

### 3. Interpolation mode editing

Add a conversion round trip for `set_sampler_interpolation_mode()` to
`test_animation_edit.cpp`. Check that conversion to cubic and back preserves
every key value and timestamp.

### 4. CUBICSPLINE tangent handles

Built: handles on selected cubic keys, Alt for one side, Smooth Tangents and
`animation_set_tangents`. Open: tessellating cubic segments by screen-space
length instead of the fixed step count.

### 5. Dope Sheet tab

Split the canvas area into two tabs, Curves (the existing canvas) and Dope
Sheet: one row per visible channel plus per-node and per-animation summary
rows, keyframe diamonds, the shared time ruler and playhead, click / box
select, horizontal drag retimes selected keys (one undo entry), Delete
removes them. The selected-key set is shared between the two tabs. Coordinate
with item 5 of `doc/plans/animation_keyframing.md` (DopeTrack key
manipulation on the timeline strip) so both reuse one key-selection and
retime implementation.

### 6. Curve canvas conveniences

- Normalized display (each curve scaled to [-1, 1], display only) for comparing
  channels of different magnitude.
- Use the sequence frame rate for ruler subticks. The display rate and frame
  snapping are described in `doc/editor/editor.md` "Frames".
- Per-channel lock (edit protection) in the channel list.

### 7. Channel removal and full keyframe dumps

- Remove channel (channel list context menu), undoable through the
  `Animation_state` snapshot.
- MCP query returning every key of a channel (time, values, tangents) as
  hexfloat strings per the diagnostic float serialization rule, so scripted
  verification can compare keys bit-exactly.

## Out of scope

- Morph-target weights and blending belong to `doc/plans/animation.md`.
  Several animations can play together in a sequence
  (`doc/erhe/scene.md` "Animation sequence").
- Driver expressions, constraints, curve modifiers; IK is the rigging topic.
- Frame-integer time storage: glTF time is float seconds and stays canonical.
