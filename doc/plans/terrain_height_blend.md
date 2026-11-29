# Terrain: height blending at material boundaries

Status: in progress

The plan for Q11 of `doc/plans/terrain.md`: where two or more palette
materials of a terrain meet, the boundary follows the materials' height
detail (stones stand out of sand, grass fills the gaps between rocks) in
place of the linear cross-fade of T5.4. It builds on the layer materials of
`doc/plans/terrain_design_2_3.md` (E8) and on the detail blend of
`doc/plans/detail_blend_weight.md` (B-numbers), whose height texture slot
it reuses.

This document states the rulings, the requirements (H-numbers) and the
build order.

## Rulings

User, 2026-11-29:

- R1 The height of a layer comes from the layer material's detail blend
  height slot alone; the surface noise takes no part (H2).
- R2 One transition width and one height influence per terrain (H3).
- R3 A new terrain has height blending on (H3.3).
- R4 A layer material's height counts whether or not its own detail blend
  switch is on (H2.1).
- R5 The steps are built without their editor-driven checks; the user
  tests first, and the verify checks, the measurement and the whole
  suites run in one final pass together with increments 2 and 3 (H6,
  "Build order").

User, 2026-11-29, after the test of the per material heights: "We want
to drop the per material height map and share a single height map per
terrain, and we blend using the height map with texture texcoord source,
with optional texcoord transforms (rotate, scale, bias) - the height map
texture and detail blending properties shall be added to Terrain, and
terrain shader should use those from terrain, not from materials."

- R6 One height map per terrain replaces the layer materials' height
  textures: R1 and R4 no longer hold, and a layer material's Detail Blend
  slot is not read by a terrain.
- R7 The height map is sampled at the terrain's texture coordinate source
  (`doc/plans/terrain_area_preserving_uv.md`), through a texture
  coordinate transform of its own: rotation, scale and offset.
- R8 The height map texture, its channel, its transform and the blend
  settings (Height Blend, Blend Width, Height Influence) are settings of
  the terrain; the terrain's shading reads them from the terrain.

What one shared height implies, the orchestrator's choice for the user to
overrule: a height that every layer shares cannot favour one of two layers
unless the layers are ordered, so the palette order is the order. A
palette entry lies over the entries before it and shows first where the
height map is low, filling the gaps as its weight grows; swapping two
entries in the palette inverts which of the two fills the gaps. At
Height Influence 0 the mix is the linear one, whatever the order.

The requirements H1 - H6 below are those of the per material heights;
they are rewritten to R6 - R8 by the step that builds them ("Build
order").

## Where the code stands

- A layered material lists up to 8 layer materials; the chunk vertices
  carry one weight per layer, and `erhe_layer_material_mix()` in
  `standard.frag` sums base color, roughness and metallic by the
  interpolated weights (`doc/erhe/shader_variants.md` "Layer materials").
  The weights come from the surface map and the rule and sum to 1.
- Every material has the detail blend values in its record, written
  whether its detail blend switch is on or off: a height texture slot with
  its channel, sampler, texgen mode and UV transform, a height influence,
  a transition width, a surface noise amount, scale and space
  (`doc/erhe/shader_variants.md` "Detail blend"). The Properties window
  edits them in the material's "Detail Blend" group.
- `erhe_detail_blend()` (GLSL) and `erhe::math::detail_blend()` (its CPU
  twin, unit tested) blend one weight against one height;
  `erhe_surface_noise()` is one value noise evaluation without a texture.
- A fragment of a layered material without height blending costs one base
  color sample per layer of non-zero weight.
- The libraries hold H1, H2, H3.1, H4.1 and H4.2: `layer_height_blend()`
  and its GLSL twin (`doc/erhe/math.md` "Layer height blend"), the
  material's `layer_height_blend` switch and the
  `ERHE_USE_LAYER_HEIGHT_BLEND` variant (`doc/erhe/shader_variants.md`
  "Layer materials").
- The editor holds H3.2, H3.3, H5 and H6.1: the terrain's Height Blend,
  Blend Width and Height Influence surface settings, their Properties rows,
  `terrain_set_surface` / `terrain_get` and the terrain record
  (`doc/editor/terrain.md` "Surface materials").

## Requirements

### H1 The blend

- H1.1 The inputs per fragment are, for each layer i of non-zero weight,
  the interpolated weight `w_i` and a height `h_i` in [0, 1] (H2), and for
  the layered material a transition width `s` and a height influence `k`.
- H1.2 The output is one blend weight `b_i` per layer, summing to 1, that
  replaces `w_i` in the layer mix of E8 for base color, roughness and
  metallic alike.
- H1.3 The form: with `w_max = max_j w_j`, the score `x_i = h_i + w_i /
  w_max`, `m = max_j x_j` over the layers of non-zero weight,
  `d_i = w_i * max(x_i - m + s', 0)`, `b_i = mix(w_i, d_i / sum_j d_j,
  k * t)`, with `s'` the transition width after the filter of H4.2 and `t`
  the height share of H1.6. The score
  `h_i + w_i` breaks the continuity of H1.4 where `w_i` reaches 0: a
  vanishing layer of height 1 among layers of weight 1/3 outscores them all
  and takes the fragment. Dividing by `w_max` keeps a vanishing layer's
  score at most 1, the least score of the layer of the greatest weight
  (`doc/erhe/math.md` "Layer height blend").
- H1.4 The properties that hold for every parameter value:
  - a layer of weight 0 gets 0, and a layer of weight 1 gets 1, whatever
    the heights;
  - `b_i` is continuous in every weight and height; it never falls when
    `h_i` rises with the others fixed, and, when every layer has a height,
    never falls when `w_i` rises with the other weights keeping their
    ratios (with some layers lacking a height the share of H1.6 moves too,
    and `b_i` may dip, by about 0.05 at the default width);
  - where two layers meet at equal weight, the one with the greater
    height shows: the boundary follows the height pattern;
  - a height influence of 0 gives `b_i = w_i`, the look of T5.4;
  - a transition width near 0 gives a hard boundary, a width of 1 a soft
    one.
- H1.5 The function exists once in GLSL and once as a CPU reference in
  `erhe::math` beside `detail_blend()`, and a unit test holds the CPU
  reference to H1.4 and H1.6.
- H1.6 The heights act only as far as they carry information: the height
  share `t` of a fragment is the summed weight of its layers of non-zero
  weight whose material has a height texture, and the influence is `k * t`.
  A palette without height textures draws exactly the linear mix, and the
  result stays continuous since `t` is continuous in the weights. At equal
  heights and the default width two layers meet nearly hard (the first
  draws 0 up to the weight 4/9 and 1 from 5/9).

### H2 The height of a layer

- H2.1 The height of a layer is read from the layer material's own
  detail blend height texture slot and channel, whether or not that
  material's detail blend switch is on (R1, R4), sampled at the world
  (x, z) position the layer's base color uses, in the slot's own UV
  transform; no texture reads as 0.5 (B2.2). The material's surface noise
  values are not read.
- H2.2 An empty layer entry has height 0.5.
- H2.3 A height stored in the alpha channel of the base color texture
  (the packing Terrain3D uses) works by putting the same texture into the
  height slot with channel alpha. Sampling it once for both is an
  optimization for later.

### H3 The switch and its values

- H3.1 Height blending is a value of the layered material: on or off, the
  transition width (default 0.2) and the height influence (default 1):
  the layered material's own detail blend transition width and height
  influence, and a new layer height blend switch (R2).
- H3.2 A terrain holds the three values as surface settings (Properties,
  Terrain group; `terrain_set_surface`; the terrain record, absent reads
  as off), each edit one undoable operation that rebuilds no chunk and no
  body.
- H3.3 A new terrain has height blending on (R3). A terrain stored without
  the values opens with height blending off, so a saved scene looks as it
  was saved.

### H4 Cost and quality

- H4.1 Height blending is a shader variant axis derived from the layered
  material (H3.1); a layered material with it off, and every other
  material, compile to the shader they compile to today.
- H4.2 The boundary is antialiased: the effective transition width is at
  least the change of the blend's inputs across one pixel (B6.3), and the
  height textures are sampled with their mipmaps through the gradients
  the layer mix already takes in uniform control flow.
- H4.3 A fragment with height blending on costs, beyond today's layer
  mix, one height sample per layer of non-zero weight that has a height
  texture. A fragment covered by one layer alone skips it.
- H4.4 The cost is measured before the feature is called done: frame time
  of the working size terrain of T1.4 with height blending off and on,
  written into `doc/editor/terrain.md`.

### H5 Authoring data and tools

- H5.1 Height blending changes drawing only. The surface map, the rule,
  the palette, the brush operations, `terrain_get_height`'s weights, the
  collision and the navigation input are as they are.
- H5.2 Painting shows the height blended look while the stroke is
  painted.
- H5.3 The Terrain Checker and the other shader debug modes draw as they
  do today.

### H6 Scripting and verification

- H6.1 `terrain_set_surface` and `terrain_get` carry the values of H3.2.
- H6.2 `scripts/terrain_verify.py --only-surface` gains checks: with
  height blending off a boundary row is the linear mix; with it on and
  a layer with a height texture the boundary pixels are
  sharper than the linear mix and their total coverage keeps each
  layer's share; a layer of weight 1 renders its own color exactly;
  height influence 0 renders as off; undo and redo; save and open.
- H6.3 The unit test of H1.5.

## Build order

The remaining step is one commit and one coder brief, its diff reviewed
before the commit (`doc/agents/orchestration_harness.md`).

4. After the user's test: the verify checks of H6.2, the measurement of
   H4.4, and the final pass of `doc/plans/terrain_design_2_3.md` (whole
   suites, validation run, measurements, the Box3D build), run once for
   increments 2 and 3 and this plan together (R5).

## User test

Windowed, before step 4:

- Make a terrain (Create window, Terrain) and two materials with a base
  color texture each. On each material, in its Properties "Detail Blend"
  group, drop or pick a height texture into Height Texture and set its
  Height Channel (alpha for a texture that holds the height in alpha); the
  material's own Detail Blend switch stays off.
- Set the two materials as palette entries 0 and 1 (Terrain group,
  Palette) and paint entry 1 into an area of entry 0 with the Terrain tool.
  Height Blend is on: the boundary between the painted areas follows the
  height pattern, not a straight cross-fade.
- Drag Blend Width from 0 (hard boundary) to 1 (soft); drag Height
  Influence to 0: the look equals Height Blend off. Turn Height Blend off:
  the linear cross-fade of before.
- Clear the height texture of one material: where it meets the other the
  boundary blends linearly.
- Undo and redo each of these edits: one entry per committed edit, the look
  follows.
- Save Scene and open it again: the three settings are kept. A scene with a
  terrain saved before this feature opens with Height Blend off and looks
  as it was saved.

## Later

- Normal maps of layer materials, blended by the same weights.
- One sample for a texture that holds base color and height.
- The layer material's surface noise in its height (B4), a slope term
  (B4.4) and triplanar sampling on steep slopes.
- Height blending for layered materials outside terrain (a mesh with
  layer weight attributes).
