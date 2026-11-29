# Terrain: height blending at material boundaries

Status: in progress

The plan for Q11 of `doc/plans/terrain.md`: where two or more palette
materials of a terrain meet, the boundary follows the materials' height
detail (stones stand out of sand, grass fills the gaps between rocks) in
place of the linear cross-fade of T5.4. It builds on the layer materials of
`doc/plans/terrain_design_2_3.md` (E8) and on the detail blend of
`doc/plans/detail_blend_weight.md` (B-numbers), whose texture slot on the
terrain's own material carries the terrain's height map.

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
Height Influence 0 the mix is the linear one, whatever the order. The
polarity is one function (`layer_upper_height()` and its GLSL twin), so an
Invert switch is a one-line change.

## Where the code stands

- A layered material lists up to 8 layer materials; the chunk vertices
  carry one weight per layer, and `erhe_layer_material_mix()` in
  `standard.frag` sums base color, roughness and metallic by the
  interpolated weights (`doc/erhe/shader_variants.md` "Layer materials").
  The weights come from the surface map and the rule and sum to 1.
- The libraries hold H1, H2, H4.1 and H4.2: `layer_height_blend()` and its
  helpers with their GLSL twins (`doc/erhe/math.md` "Layer height blend"),
  the material's `layer_height_blend` switch, and the
  `ERHE_USE_LAYER_HEIGHT_BLEND` variant, which reads the layered material's
  own detail blend slot (`doc/erhe/shader_variants.md` "Layer materials").
- The editor holds H3, H5 and H6: the terrain's Height Blend, Blend Width,
  Height Influence and Height Map settings, their Properties rows,
  `terrain_set_surface` / `terrain_get`, the terrain record and the verify
  checks (`doc/editor/terrain.md` "Surface materials").

## Requirements

### H1 The blend

- H1.1 The inputs per fragment are the interpolated weights `w_0 .. w_7` in
  palette order, one height `h` in [0, 1] (H2), and for the layered
  material a transition width `s` and a height influence `k`.
- H1.2 The output is one blend weight `W_i` per layer, summing to 1, that
  replaces `w_i` in the layer mix of E8 for base color, roughness and
  metallic alike.
- H1.3 The form: the relative coverage of layer i over the layers below it
  is `r_i = w_i / (w_0 + .. + w_i)`; its mask `m_i = f(r_i, h)` is the two
  layer blend of a lower side of weight `1 - r_i` and height `h` and an
  upper side of weight `r_i` and height `1 - h`; the blend is the bottom-up
  composite `W_i = m_i * prod_{j > i} (1 - m_j)` (`doc/erhe/math.md` "Layer
  height blend").
- H1.4 The properties that hold for every parameter value:
  - a layer of weight 0 gets 0, a layer of weight 1 gets 1;
  - `W_i` is continuous in every weight and in the height;
  - where two layers meet, the upper one (the later palette entry) shows
    where the height map is low: the boundary follows the height pattern;
    at equal weights and a hard width the split is `h = 1/2`;
  - a height influence of 0 gives `W_i = w_i`, the look of T5.4;
  - a transition width near 0 gives a hard boundary, a width of 1 a soft
    one.
- H1.5 The function exists once in GLSL and once as a CPU reference in
  `erhe::math` beside `detail_blend()`, and a unit test holds the CPU
  reference to H1.4.

### H2 The height

- H2.1 The height is the terrain's height map (R6): one texture, read in
  its height channel, sampled at the terrain's texture source (R7) through
  the height map's own rotation, scale and offset. The layer materials'
  detail blend slots and surface noise are not read.
- H2.2 A terrain without a height map blends linearly, whatever Height
  Blend says.
- H2.3 A height stored in the alpha channel of a texture (the packing
  Terrain3D uses) is read by choosing channel alpha.

### H3 The switch and its values

- H3.1 Height blending is a value of the layered material: the layer
  height blend switch, its own detail blend transition width (default 0.2)
  and height influence (default 1) (R2), and its own detail blend slot as
  the height map (R8).
- H3.2 A terrain holds the values as surface settings: Height Blend, Blend
  Width, Height Influence and the Height Map (texture, channel, rotation,
  scale, offset) (Properties, Terrain group; `terrain_set_surface`; the
  terrain record, absent reads as off and no height map), each edit one
  undoable operation that rebuilds no chunk and no body.
- H3.3 A new terrain has height blending on (R3) and no height map. A
  terrain stored without the values opens with height blending off and no
  height map, so a saved scene looks as it was saved.

### H4 Cost and quality

- H4.1 Height blending is a shader variant axis derived from the layered
  material with its detail blend slot bound (H3.1); a layered material
  without it, and every other material, compile to the shader they compile
  to without the feature.
- H4.2 The boundary is antialiased: each mask's transition width is at
  least the change of its score difference across one pixel (B6.3), and the
  height map is sampled with its mipmaps through the gradients the layer
  mix already takes in uniform control flow.
- H4.3 A fragment with height blending on costs, beyond the layer mix, one
  height fetch: at most 9 texture fetches with 8 active layers.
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
  do without the feature.
- H5.4 A palette material's own Detail Blend settings keep working when
  that material is used on an ordinary mesh.

### H6 Scripting and verification

- H6.1 `terrain_set_surface` and `terrain_get` carry the values of H3.2.
- H6.2 `scripts/terrain_verify.py --only-surface` checks the height map
  (`doc/editor/terrain.md` "Verification"): the boundary follows the height
  pattern, Height Influence 0, Height Blend off and no height map draw the
  linear mix, the order inverts with swapped entries, the transform and the
  texture source move the pattern, the materials' own height textures take
  no part, undo and redo, save and open, and a container without the field.
- H6.3 The unit test of H1.5.

## Build order

The remaining step is one commit and one coder brief, its diff reviewed
before the commit (`doc/agents/orchestration_harness.md`).

The shared height map (R6 - R8) is built and its verify checks ran in a
worktree; the user's windowed test of it is open, and the user has not
ruled on the order's polarity.

4. After the user's test of the shared height map: the measurement of
   H4.4, and the final pass of `doc/plans/terrain_design_2_3.md` (whole
   suites, validation run, measurements, the Box3D build), run once for
   increments 2 and 3 and this plan together (R5).

## User test

Windowed, before step 4:

- Make a terrain (Create window, Terrain) and two materials with a base
  color texture each, and have a height texture in the scene's library (a
  grayscale pattern; a texture that holds the height in alpha works with
  Height Channel alpha).
- Set the two materials as palette entries 0 and 1 (Terrain group,
  Palette) and paint or spray entry 1 into an area of entry 0 with the
  Terrain tool.
- In the Terrain group, below the region grid, drop or pick the height
  texture into Height Map and set its Height Channel. Height Blend is on:
  the boundary between the painted areas follows the height pattern, not a
  straight cross-fade. Entry 1, the later entry, lies over entry 0 and
  shows first where the height map is dark (low).
- Swap the two materials in the palette: the other material now fills the
  dark parts.
- Drag Height Map Rotation, Scale and Offset: the pattern turns, repeats
  more or less often and moves while dragging; the release records one
  undo entry each. Change Texture Source to Terrain UV: the height pattern
  moves with the layer textures.
- Drag Blend Width from 0 (hard boundary) to 1 (soft); drag Height
  Influence to 0: the look equals Height Blend off. Turn Height Blend off:
  the linear cross-fade. Clear the Height Map: the linear cross-fade with
  Height Blend on.
- A palette material's own Detail Blend Height Texture changes nothing on
  the terrain.
- Undo and redo each of these edits: one entry per committed edit, the look
  follows.
- Save Scene and open it again: the settings and the height map are kept,
  also when no material uses the height texture. A scene with a terrain
  saved before the height map opens without one and looks as it was saved.

## Later

- Normal maps of layer materials, blended by the same weights.
- An Invert switch for the order (the polarity is one function).
- Per-layer texture sources and triplanar sampling on steep slopes.
- Height blending for layered materials outside terrain (a mesh with
  layer weight attributes).
