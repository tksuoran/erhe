# Terrain: height blending at material boundaries

Status: proposed

The plan for Q11 of `doc/plans/terrain.md`: where two or more palette
materials of a terrain meet, the boundary follows the materials' height
detail (stones stand out of sand, grass fills the gaps between rocks) in
place of the linear cross-fade of T5.4. It builds on the layer materials of
`doc/plans/terrain_design_2_3.md` (E8) and on the detail blend of
`doc/plans/detail_blend_weight.md` (B-numbers), whose height texture slot,
surface noise and blend function it reuses.

This revision states the requirements (H-numbers) with the planner's
proposals, the points for the user to rule on, and the build order. The
build follows the proposed choices until they are ruled.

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
- A fragment of a layered material today costs one base color sample per
  layer of non-zero weight.

## Requirements

### H1 The blend

- H1.1 The inputs per fragment are, for each layer i of non-zero weight,
  the interpolated weight `w_i` and a height `h_i` in [0, 1] (H2), and for
  the layered material a transition width `s` and a height influence `k`.
- H1.2 The output is one blend weight `b_i` per layer, summing to 1, that
  replaces `w_i` in the layer mix of E8 for base color, roughness and
  metallic alike.
- H1.3 Proposed form (the design may choose another with the properties
  of H1.4): `m = max_j(h_j + w_j)` over the layers of non-zero weight,
  `d_i = w_i * max(h_i + w_i - m + s', 0)`, `b_i = mix(w_i, d_i / sum_j
  d_j, k)`, with `s'` the transition width after the filter of H4.2.
- H1.4 The properties that hold for every parameter value:
  - a layer of weight 0 gets 0, and a layer of weight 1 gets 1, whatever
    the heights;
  - `b_i` is continuous in every weight and height, and never falls when
    `w_i` or `h_i` rises with the others fixed;
  - where two layers meet at equal weight, the one with the greater
    height shows: the boundary follows the height pattern;
  - a height influence of 0 gives `b_i = w_i`, the look of T5.4;
  - a transition width near 0 gives a hard boundary, a width of 1 a soft
    one.
- H1.5 The function exists once in GLSL and once as a CPU reference in
  `erhe::math` beside `detail_blend()`, and a unit test holds the CPU
  reference to H1.4.

### H2 The height of a layer

- H2.1 Proposed: the height of a layer is read from the layer material's
  own detail blend values, whether or not that material's detail blend
  switch is on: its height texture slot and channel, sampled at the world
  (x, z) position the layer's base color uses, in the slot's own UV
  transform; no texture reads as 0.5 (B2.2).
- H2.2 The layer material's surface noise amount mixes its surface noise
  into the height (B4.3), evaluated in world space at the noise scale, so
  a material without a height texture still gives a broken, natural
  boundary.
- H2.3 An empty layer entry has height 0.5.
- H2.4 A height stored in the alpha channel of the base color texture
  (the packing Terrain3D uses) works by putting the same texture into the
  height slot with channel alpha. Sampling it once for both is an
  optimization for later.

### H3 The switch and its values

- H3.1 Height blending is a value of the layered material: on or off, the
  transition width (default 0.2) and the height influence (default 1).
  Proposed: these are the layered material's own detail blend transition
  width and height influence, and a new layer height blend switch.
- H3.2 A terrain holds the three values as surface settings (Properties,
  Terrain group; `terrain_set_surface`; the terrain record, absent reads
  as off), each edit one undoable operation that rebuilds no chunk and no
  body.
- H3.3 Proposed default for a new terrain: on. A terrain stored without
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
  texture and one noise evaluation per such layer with a noise amount
  above 0. A fragment covered by one layer alone skips both.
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
  two layers of different constant height (noise amount 0, no texture is
  not enough: a texture or a noise is needed) the boundary pixels are
  sharper than the linear mix and their total coverage keeps each
  layer's share; a layer of weight 1 renders its own color exactly;
  height influence 0 renders as off; undo and redo; save and open.
- H6.3 The unit test of H1.5.

## Build order

One step is one commit and one coder brief, each diff reviewed before the
commit (`doc/agents/orchestration_harness.md`); a step runs its own checks
only.

1. H1 in `erhe::math`: the N-layer blend as a CPU reference with its unit
   test, and its GLSL twin in `res/shaders/erhe_detail_blend.glsl`.
2. H2, H3.1, H4.1, H4.2 in the libraries: the layer height blend switch
   on `erhe::primitive::Material`, the shader variant axis, the height
   and noise of each layer in `erhe_layer_material_mix()`; renderer unit
   tests; `doc/erhe/shader_variants.md`; `CHANGELOG.md`.
3. H3.2, H3.3, H5, H6 in the editor: the terrain's surface settings,
   Properties rows, MCP, the terrain record, the verify checks, the
   measurement of H4.4; `doc/editor/terrain.md`.

The whole suites and the validation run are those of the final pass of
`doc/plans/terrain_design_2_3.md`, run once after these steps when the
final pass has not run before them.

## For the user to rule on

1. The height source (H2.1): the layer material's Detail Blend height
   slot and surface noise, as proposed, or the alpha channel of the base
   color texture as the fixed convention.
2. The blend values (H3): one transition width and one height influence
   per terrain, as proposed, or per palette entry.
3. The default for a new terrain (H3.3): on, as proposed, or off.
4. Whether a layer material's own detail blend switch has to be on for
   its height to count (H2.1 proposes no).

## Later

- Normal maps of layer materials, blended by the same weights.
- One sample for a texture that holds base color and height.
- A slope term in the height (B4.4) and triplanar sampling on steep
  slopes.
- Height blending for layered materials outside terrain (a mesh with
  layer weight attributes).
