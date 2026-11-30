# Terrain: surface materials beyond the palette

Status: in progress

Requirements questions for the surface material features of Terrain3D
that the palette and the height blend leave out. The document extends
`doc/plans/terrain.md` (G5, T5, "Ready to work on"),
`doc/plans/terrain_design_2_3.md` (E5 - E9) and
`doc/plans/terrain_height_blend.md` ("Later"). The user promoted the item
on 2026-11-29: "Surface materials beyond the palette and the height
blend: color map (tint) and wetness painting, macro variation, detiling,
dual scaling, projection on steep slopes, displacement and tessellation
(G5)." The user's answers to "Questions for the user" become rulings; the
design and the build order follow them.

Statements about Terrain3D are from the planner's memory of its
documentation; the ones marked "unsure" are checked against a clone
before a design cites them.

## What exists

- A palette of 8 entries, each a material of the scene's library (E5).
- A surface map per sample (base, overlay, blend, painted) and a slope
  and height rule for unpainted samples (E6, E7); paint, spray, unpaint,
  smooth and smudge operations of the Terrain tool and `terrain_stroke`.
- Chunk vertices carry position, normal, color, texcoord 0 and 8 layer
  weights (unorm8); under a palette the color is white (E8).
- The layer mix sums base color (factor times texture), roughness and
  metallic factor of each layer; a layer of weight 0 is skipped, so a
  fragment reads 1 to 3 layers. Normal, metallic-roughness, occlusion and
  emissive textures of a layer are not read.
- One shared height map per terrain orders the layers at boundaries
  (`doc/plans/terrain_height_blend.md` R6 - R8).
- Texture source per terrain: World XZ, or Terrain UV with the generated
  area preserving coordinates (`doc/plans/terrain_area_preserving_uv.md`).

## Features

Cost is S, M or L for the work, with the GPU and memory cost per fragment
or per sample. "Layer fetch" is one texture fetch per active layer.

### F1 Color map (tint) painting

The user paints a color onto the ground that multiplies the materials'
base color: dry patches, paths, burnt ground. Terrain3D stores it as an
RGB map at sample resolution and paints it with a Paint Color tool.

- Needs: a color layer per region (4 bytes per sample, RGB tint and the
  wetness of F2, white and neutral when unpainted) stored one item per
  region like the surface map (own magic and version, own dirty set); the
  chunk build writes it as the vertex color, which the shader already
  multiplies into the base color; a `tint` operation with a color in Tool
  Properties and `terrain_stroke`; `terrain_get` hash,
  `terrain_get_height` color; the stroke record as one more layer.
- Cost: S. No shader change, no vertex bytes, 4 bytes per sample. Painted
  detail finer than a chunk level's stride fades with distance, as the
  layer weights do.
- Depends on: nothing.

### F2 Wetness painting

The user paints wet ground: puddle edges, river banks, rain streaks.
Terrain3D keeps it in the color map's alpha as a roughness change (unsure
whether it also darkens).

- Needs: the alpha of F1's layer; the layered material reads the vertex
  color alpha as wetness in place of opacity (one bool axis); terrain
  settings for the roughness and darkening strength; a `wetness`
  operation (raise, lower).
- Cost: S. No fetch.
- Depends on: F1's layer.

### F3 Macro variation

Large soft color patches break the repetition of a tiled texture seen
from far away. Terrain3D multiplies the base color by two colors driven
by noise at two scales (unsure of the exact parameters).

- Needs: terrain settings (on, two colors, two scales) written to the
  terrain material's record; the noise is `erhe_surface_noise()` of the
  world position; one bool axis; Properties rows and `terrain_set_surface`.
- Cost: S. Two noise evaluations, no fetch, no stored data.
- Depends on: nothing.

### F4 Normal maps of layer materials

Each palette material's normal map shapes the lighting, and its
metallic-roughness texture the highlights. Without it F5 - F8 show flat
lit ground: build it before them.

- Needs: the layer loop fetches the layer's normal slot (and
  metallic-roughness slot) and sums the tangent space normals by weight;
  a tangent frame from the vertex normal and the derivatives of position
  and the layer coordinate (chunks carry no tangent); one bool axis. The
  normal map encoding is a compile-time axis of one material today: the
  layers share one encoding, or the layer record gains an encoding field.
- Cost: M. One or two more layer fetches (2 to 9 fetches become 3 to 25
  at the extremes; typical 4 to 9). No vertex bytes.
- Depends on: nothing; F5 - F8 extend its fetches.

### F5 Dual scaling

A texture is also sampled at a larger scale and the two are mixed by
camera distance, so far ground shows no tiling grid. Terrain3D does it
for one chosen texture, with a reduction factor and near and far
distances.

- Needs: a far scale per layer (M4) and near / far distances per terrain;
  one bool axis; a second set of layer fetches inside the distance band.
- Cost: S to M. Doubles the layer fetches of the layers that use it,
  within the band only.
- Depends on: F4 (to scale the normal map with the color).

### F6 Detiling

The repetition of a tiled texture is hidden by varying rotation and
offset over the ground. Terrain3D has a rotation and a shift amount per
texture, varied per grid cell (unsure of the mechanism).

- Needs: rotation and shift amounts per layer (M4); a per cell hash of
  the layer coordinate and a blend over cell borders; one bool axis.
- Cost: M. Two to four times the layer fetches of the layers that use
  it; rotated normals need the frame of F4 rotated with them.
- Depends on: F4.

### F7 Projection on steep slopes

Textures on cliffs keep their texel size in place of the vertical smear
of a top-down projection. Terrain3D has a vertical projection switch per
texture with a slope threshold (unsure of the planes it uses). The
Terrain UV source with generated coordinates already removes the smear
for every layer at no fetch cost.

- Needs: a projection switch per layer (M4), a slope threshold per
  terrain, world X-Y and Z-Y coordinates blended by the vertex normal,
  one bool axis; with F4 a tangent frame per plane.
- Cost: M to L. Two or three times the layer fetches of the layers that
  use it on slopes.
- Depends on: F4.

### F8 Displacement and tessellation

The ground gains relief finer than the sample grid: stones stand out of
the silhouette. Terrain3D displaces a subdivided mesh near the camera by
the textures' heights (unsure of the details); collision stays the
height map.

- Needs, by variant (M11): a parallax offset of the layer coordinate
  from the shared height map (fragment shader only); or a finer chunk
  level near the camera displaced on the CPU; or tessellation stages,
  which `erhe::graphics` has as shader stage names only (the Vulkan
  device leaves the feature off and pipelines carry no tessellation
  state), on three backends and under multiview.
- Cost: parallax S to M, one height fetch; finer chunks M to L, memory
  times 4 per subdivision; tessellation L and against T3.3.
- Depends on: the shared height map; F4 for a convincing look.

## Proposed order

Each increment ends with the user's windowed test; the next starts when
the user asks (G5).

1. F1 tint painting. The most visible change for the least code: the
   vertex color path exists, and the region layer it adds serves F2.
2. F2 wetness painting. One operation and one shader axis on F1's data.
3. F3 macro variation. Settings and a few shader lines; no stored data.
4. F4 layer normal and metallic-roughness maps. The largest gain in
   look, and the base the remaining features extend.
5. F5 dual scaling, then F6 detiling: both answer visible tiling, the
   cheaper first.

Recommended for the first round: increments 1 to 3 (M1). F4 is the
recommended second round. F7 and F8 stay in "Later": Terrain UV covers
the steep slope smear, and displacement costs the most for the least
gain on small terrains (G1).

## Questions for the user

- M1 Scope of the first round.
  - a: F1 tint only.
  - b: F1, F2 and F3.
  - c: F1 - F3 and F4.
  - Recommended: b. Three small features on one new data layer, tested
    together; F4 is a larger shader change and gets its own test.
- M2 Where tint and wetness are stored and drawn.
  - a: a per sample region layer, drawn as the vertex color.
  - b: a texture per region, sampled in the fragment shader.
  - Recommended: a. It reuses the surface map's storage, stroke and undo
    forms and needs no shader work; b keeps painted detail at distance
    and is the step to take if the fading shows.
- M3 What wetness changes.
  - a: roughness only.
  - b: roughness and a darker base color, each with a strength setting
    on the terrain.
  - c: b plus puddles that fill the low parts of the height map.
  - Recommended: b. Darkening is what reads as wet on rough ground; c is
    a later step on the same data.
- M4 Where per layer settings live (far scale, detiling amounts,
  projection switch, normal strength).
  - a: on the material, as properties any mesh can also use.
  - b: on the palette entry, stored with the terrain.
  - Recommended: a. It follows the ruling that an entry's texture scale
    is the material's own, and the layer loop already reads the layer's
    record. Terrain-wide values (F2 strengths, F3, F5 distances, F7
    threshold) are terrain settings like the height blend's.
- M5 Which layer textures F4 reads.
  - a: normal only.
  - b: normal and metallic-roughness.
  - c: b and occlusion.
  - Recommended: b. Roughness variation is half of the gain; occlusion
    adds a third fetch for little.
- M6 Layers with different normal map encodings (F4).
  - a: all layers of a terrain share one encoding; a mismatch is
    reported in Properties.
  - b: the layer record carries its encoding, decoded per layer at run
    time.
  - Recommended: b. A palette mixes textures from different sources, and
    the cost is a few instructions per layer.
- M7 The noise of macro variation.
  - a: procedural noise in the shader.
  - b: a noise texture the user picks.
  - Recommended: a. No asset to manage and no fetch; b follows if the
    user wants authored patterns.
- M8 Dual scaling coverage.
  - a: one palette entry the terrain names (Terrain3D).
  - b: every layer whose material sets a far scale.
  - Recommended: b with M4 a: the cost falls only on the layers that set
    it, and no entry is special.
- M9 Detiling method.
  - a: per cell rotation and shift, blended over cell borders.
  - b: hexagonal tiling (three fetches, no visible cells).
  - Recommended: a. It is the reference's model and its amounts are easy
    to explain; b is the upgrade if cell borders show.
- M10 Projection on steep slopes, when it is built.
  - a: per flagged layer, two vertical planes blended by the normal.
  - b: triplanar for every layer.
  - c: a "World Triplanar" texture source for the whole terrain.
  - Recommended: a. The cost stays on cliff materials such as the rule's
    steep entry.
- M11 Displacement, when it is built.
  - a: parallax offset in the fragment shader from the shared height map.
  - b: a finer chunk level near the camera, displaced on the CPU.
  - c: tessellation stages in `erhe::graphics`.
  - Recommended: a. It runs on every backend (T3.3) and leaves the chunk
    levels, the skirts and the collision as they are; c needs backend
    work on Vulkan, Metal and OpenGL and a multiview answer on the Quest.
- M12 Backends and cost control.
  - a: each feature is a shader axis of its own, verified on desktop
    Vulkan; Metal, OpenGL and the Quest are verified later (G2).
  - b: as a, and each round also measures the fragment cost on the Quest
    before it is accepted.
  - Recommended: a. An axis per feature lets a Quest preset turn a
    feature off without a redesign, and the measurement joins the G2
    verification.

## Rulings

User, 2026-11-30: "Work independently, i'll review later". The questions
are therefore answered with the recommendations, each open to the user's
review: M1 b, M2 a, M3 b, M4 a, M5 b, M6 b, M7 a, M8 b, M9 a, M10 a,
M11 a, M12 a. The first round is F1, F2 and F3.

## Design of the first round

- D1 The color layer. One `Color_sample` of 4 bytes per sample beside the
  surface map: `tint` (RGB, unorm8, white unpainted) and `wetness`
  (unorm8, 0 unpainted). It follows the surface map everywhere: region add
  and remove, Upsample (the nearest source sample) and Downsample, a byte
  form of its own (absent while every sample is neutral), the store, the
  stroke record and undo.
- D2 Dabs. `tint` blends the tint toward the dab's color by strength and
  falloff over time, as spray does for a palette entry; `wet` raises and
  `dry` lowers the wetness the same way. Painting white is the way to
  take a tint off.
- D3 Drawing. The chunk build writes the tint into the vertex color, so
  it multiplies the base color with and without a palette (without one it
  multiplies the height and slope ramp). Under a palette the vertex color
  alpha carries the wetness and the layered material reads it as wetness
  (a shader key axis); without a palette the alpha stays 1 and wetness is
  not drawn.
- D4 Wetness in the shader: roughness is mixed toward a wet roughness and
  the base color toward a darker one, by the wetness times two terrain
  settings (Wet Roughness, default 0.15; Wet Darkening, default 0.4).
- D5 Macro variation: terrain settings (on, two colors, two scales in
  metres, a strength) in the terrain material's record; the base color is
  multiplied by a mix of the two colors by `erhe_surface_noise()` of the
  world position at the two scales; a shader key axis; off by default.
- D6 Tool and MCP: the Terrain tool operations Tint, Wet and Dry on
  either button, a Tint Color in Tool Properties shown while a button
  holds Tint; `terrain_stroke` takes them with `color`; `terrain_get`
  reports the layer's hash; a debug read of a sample's tint and wetness.

## Build order of the first round

One step is one commit and one coder brief; a step runs its own test
cases and verify group only.

Steps 1 to 4 are built:

- The color layer in `erhe::terrain` (`doc/erhe/terrain.md` "Color layer",
  "Color byte form") and the tint in the editor (`doc/editor/terrain.md`
  "Color layer": the store item kind `terrain_color`, undo, the chunk
  vertex color, the tool's Tint with its Tint Color, MCP;
  `scripts/terrain_verify.py --only-tint`). The Tint Color is a linear
  0 .. 1 factor stored as unorm8, with no sRGB conversion, as the editor's
  other color edits and the terrain's ramp colors are.
- Wetness under a palette (`--only-wetness`): the tool's Wet and Dry, the
  axis `USE_LAYER_WETNESS`, Wet Roughness and Wet Darkening. Wet roughness
  never raises a layer's roughness. The settings are runtime state of
  `erhe::primitive::Material` (`Layer_wetness`) and fill padding of the
  material record.
- Macro variation with and without a palette (`doc/editor/terrain.md`
  "Macro variation", `--only-macro`): the pattern stays in the world when
  the terrain moves; defaults are the colors (0.80, 0.75, 0.65) and
  (0.75, 0.85, 0.75), the scales 20 m and 120 m and strength 1, off. The
  material record grows by 32 bytes for every material (464 to 496).

For the user to review besides the rulings: the default macro colors and
scales; the macro color rows have no picker popup; the half precision
record layout and Metal, OpenGL and the Quest are not exercised.

Whole suites at e3be6088e (2026-11-30, the headless Vulkan Release
tree): the build of every target clean; `ctest` without the gpu and
editor labels 3267 of 3267, `-L editor` 109 of 109, `-L gpu` 4 of 5 (the
known RADV failure); `scripts/terrain_verify.py` whole 710 of 710; the
other verify scripts pass but the known failures of
`doc/plans/open_items.md` "Verify scripts"; Box3D physics tests 117 of
117 and the collision and follow groups 95 of 95; a Vulkan validation run
over a textured palette, tint, wetness, macro variation, height blending
on and off and the terrain debug modes: no error.

5. The user's windowed test and review of the rulings; a fix it leads to runs its
   own group.

## Later

- F7 projection on steep slopes and F8 displacement (M10, M11 fix their
  form for when they are promoted).
- More than 8 palette entries: the surface map as a texture read in the
  fragment shader in place of vertex weights.
- Tint and wetness as textures (M2 b); puddles (M3 c).
- Hexagonal detiling (M9 b); a painted texture rotation per sample.
- Emissive and occlusion textures of layers.
- The layer features for layered materials outside terrain, and in the
  ray traced paths (G4).
