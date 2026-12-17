# Animation channel and sequence proposals

Status: proposed

Current channel authoring, playback and sequence editing are described in
`doc/editor/editor.md` "Animation window and playback", "Sequences" and
"Timeline window". The curve editor and keying backlogs are in
`doc/plans/timeline_editor.md` and `doc/plans/animation_keyframing.md`.
Proposals for physics and animation on one node and for a shared transport
are in `doc/plans/physics_play.md`.

## Timeline editing

- Add per-track locking to protect a track's clips during edits elsewhere in
  the sequence.
- Scroll the Timeline canvas when a clip drag reaches its edge.

## Channels and playback

- Check additional properties for animation on request. Candidates are
  `Light.cast_shadow` with held keys, material detail-blend floats, continuous
  sky and exposure settings, draw-mode color, LOD bias and forced level,
  layout gaps and margins, and IK pole angle and stiffness. Check that the
  animated value reaches every reader at the cost of a uniform or transform
  update.
- Blend overlapping clips with weights, crossfades or additive layers. Define
  how those modes combine boolean and enum values.
- Retarget a clip to items other than the targets authored in its animation.
- Key references, strings and arrays for material switches, camera cuts and
  variant selections.
- Key morph target weights once meshes and the renderer support morph targets.
- Expose sequence time to expressions or animate geometry and texture graph
  parameters. Graph evaluation needs a policy for playback and paused poses.
- Read and write `KHR_animation_pointer` for standard glTF properties such as
  material factors, light values and camera values.
- Let a game control a sequence and put events such as sounds or script
  calls on the timeline.

## USD additions

USD additions are deferred. The current format is described in
`doc/erhe/usd.md` "Animation and sequence prims".

- Q7 Store keys without their own USD time samples on the `Animation` prim as
  erhe data. This covers a second animation targeting the same property and
  transform keys of a prim without a sampled `xformOp`. USD readers continue
  to play the stage's time samples, while erhe can also restore the extra
  channels.
- Explore USD value clips as a carrier for clip placement.
