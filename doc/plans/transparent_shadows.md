# Transparent shadows: colored light through leaves and translucent casters

Status: proposed

Extends [../erhe/shadows.md](../erhe/shadows.md) (the shadow passes, the
shadow map cache, the receivers), [../erhe/leaf_material.md](../erhe/leaf_material.md)
(the leaf material, whose transmitted light this plan carries on to the
surfaces behind a leaf) and [../erhe/scene_renderer.md](../erhe/scene_renderer.md)
"Draw order of the blending classes". The technique is the one of the Wicked
Engine article "Easy Transparent Shadow Maps" (wickedengine.net, 2018-01-18),
in its variant with a secondary depth: a color map beside each shadow map
holds the product of the transmittances of the light-transmitting casters in
front of the nearest opaque caster, a second map holds the depth of the
transmitting caster nearest the light, and a receiver behind that depth
multiplies the light by the color.

The first use is foliage: a leaf material (`Bxdf_model::leaf`) with
`diffuse_transmission` above 0 lets tinted light through to the leaves and
the ground below it. Translucent materials (glass panes) use the same
maps.

## Starting point

- A leaf material is of `Blending_class::opaque` (or `alpha_tested` for a
  cutout leaf). An opaque leaf casts a full shadow; an alpha-tested leaf
  and every translucent primitive cast none: `classify_primitive()`
  (`draw_list_scene.cpp`) and the bucket path
  (`Blending_mode_policy::opaque_primitives_only` in `shadow_renderer.cpp`)
  give the shadow passes opaque primitives only.
- The leaf receiver looks up the shadow of a light behind the surface
  `thickness` behind the fragment (`ERHE_SHADOW_POSITION`), because the
  leaf's own far face is in the depth map.
- The caster variants: position-only depth, and `standard.frag` under
  `VARIANT_SHADOW_DISTANCE` / `VARIANT_SHADOW_CUBE` (a caster fragment
  shader that reads the light block). None reads a material.
- A 2D shadow pass takes an optional color attachment (the R32F distance
  map, `shadow_render_node.cpp`); a cube face pass has one (R32F) plus the
  shared depth scratch.
- A render pipeline has one `Color_blend_state` for all its color
  attachments (`Render_pipeline_data::color_blend`; the Vulkan backend
  builds one `VkPipelineColorBlendAttachmentState` from it).
  `Blend_equation_mode` has `min_` and `max_`.
- The shadow map cache keeps a pass across material edits, because no
  shadow shader reads a material ("Shadow map cache").

## Requirements

- R1. A transmitting caster (D2) with `shadow_cast` set attenuates and
  colors the light of every shadow-mapped light type (directional, spot,
  point) for the receivers behind it.
- R2. A leaf under other leaves is shaded by the leaves above it, and the
  leaf nearest the light is fully lit (D5).
- R3. The maps of the casters outside the tint list are what they are
  today: with the feature on, the depth, distance and cube maps differ only
  by the casters that moved to the tint list.
- R4. The result is independent of the draw order of the transmitting
  casters.
- R5. Coverage carried in a texture or in vertex color shapes the shadow:
  a cutout leaf casts the shadow of its outline, and a textured pane in
  front of a light acts as a projector slide.
- R6. The feature is a graphics preset field. A preset with it off
  allocates no tint map, compiles no tint code and casts as today; a scene
  without a transmitting caster runs the receivers without the tint
  lookups (D6).
- R7. A kept pass of the shadow map cache shows the same result as a
  redrawn one after any edit (D7).
- R8. Vulkan, OpenGL and Metal; both depth conventions; the `depth` and
  `distance` techniques; the draw-list path and the bucket path.

## Design

### D1. Tint maps

Two color textures per depth-like map, same size and layer layout (2D
arrays beside the 2D depth array, cube arrays beside the point cube array):

- **Tint color**, R11G11B10 float, cleared to white: the product of the
  transmittances.
- **Tint depth**, R32F, cleared to the pass's far value: the nearest
  transmitting caster. It holds the quantity the pass's own map holds
  (`gl_FragCoord.z` for the `depth` technique, the D-technique distance for
  `distance` and the cubes), so the receiver compares it with the
  reference and the bias it already derives.

Step 2 verifies both formats are renderable and blendable on each backend
(R32F blending is optional in Vulkan); the fallback is one RGBA16F map with
the depth in alpha, as the article has it, at half-float depth precision.

A pass clears its layers, draws the opaque casters as today, then draws
the tint list (D3) with depth test on (the pass's comparison), depth write
off, and per attachment:

- tint color: `rgb: src ZERO, dst SRC_COLOR, func_add` (dst = dst * src);
- tint depth: `min_` or `max_`, whichever keeps the value nearest the
  light under the depth convention (`min_` for the distances).

A transmitting caster behind the nearest opaque caster fails the depth
test. Multiplication and min / max commute, which gives R4 without
sorting. Two attachments with different blend states need D4.

Memory at the default preset sizes, both maps: 4 layers of 1024 x 1024 =
32 MB; 2 cubes of 512 = 25 MB.

### D2. Transmitting casters and their transmittance

With `c` the base color and `a` the fragment coverage as the color pass
computes them (`sampled_alpha` of `standard.frag`), `t` =
`diffuse_transmission`, `tc` = `diffuse_transmission_color`:

| Caster | Transmittance `T` |
| :--- | :--- |
| leaf material, `t > 0`, opaque | `t * tc` |
| leaf material, `t > 0`, `alpha_test` / `screen_door` | `t * tc` where the color pass keeps the fragment, 1 where it discards |
| `alpha_blend` | `(1 - a) * mix(vec3(1), c, a)` |
| `multiply` | `c` |

Every other primitive keeps today's rule (opaque: the depth map;
alpha-tested non-leaf, `add`, `subtract`: no shadow).

- The leaf value is the fraction of the incident light the leaf BSDF
  transmits (`doc/erhe/leaf_material.md` "Shading"). The tint map carries
  it on along the light direction, where a real leaf scatters it
  diffusely: the shadow of a leaf keeps its outline instead of fading
  with distance. This is the approximation of the technique.
- A leaf that is a closed thin solid (`thickness > 0`, the level kit's
  leaves) writes `T` on its faces toward the light and 1 on the others
  (`gl_FrontFacing` in the tint pass, which draws double-sided casters
  unculled with the winding variants of the depth pass), so one leaf is
  one layer. A single-layer leaf (`thickness == 0`) writes `T` on its one
  face. Translucent casters use the face culling of the depth pipeline.
- `alpha_blend` has the right end points (`a = 0` casts nothing, `a = 1`
  a full shadow) and is colored in between; `multiply` is a pure filter.
- The function lives in `res/shaders/erhe_shadow_tint.glsl`.

### D3. Tint list and caster variant

- `Draw_purpose::shadow_tint`: `classify_primitive()` admits the D2
  casters that pass the shadow caster rules (caster filter,
  `exclude_unlit_from_shadows`) when the preset has the feature on, and
  the same primitives stay out of the `shadow` purpose. The draw-list
  scene keeps tint lists parallel to the shadow lists, with the same
  culling views, LOD columns and command generation; the bucket path
  selects the same primitives. Switching the feature rebuilds the lists
  (the precedent is `set_exclude_unlit_from_shadows()`).
- `VARIANT_SHADOW_TINT` of `standard.vert` / `standard.frag`: position,
  texture coordinates and vertex color in; the fragment shader evaluates
  base color, coverage and the discard condition exactly as the color
  pass does, and writes `T` (D2) and the tint depth value (the code of
  the distance and cube casters for those passes). The pass binds the
  material buffer and the texture heap as a color pass does.

### D4. Blend state per color attachment

`erhe::graphics` gains an optional `Color_blend_state` per color
attachment on the pipeline (Vulkan and Metal attachment states, OpenGL
`glBlendFunci` / `glBlendEquationi` / `glColorMaski`), with a graphics
test and its `CHANGELOG.md` line. Attachment order of a shadow pass: the
technique's own color map (when it has one), tint color, tint depth. The
opaque casters' pipelines mask the tint attachments off; the tint
pipelines mask the technique's map off.

### D5. Receiver

- Bindings for tint color (linear filtering) and tint depth (the
  `s_shadow_no_compare` sampler) of the 2D arrays and the cubes, with 1x1
  fallbacks (white; far).
- Per light, `standard.frag` computes today's visibility `v`, then, where
  `v > 0`, the fraction `f` of the receiver that lies behind the nearest
  transmitting caster: the comparison `sample_light_visibility()` /
  `sample_point_light_visibility()` make, with the same reference, bias
  and texel selection, against the tint depth map (the gather paths take
  the map as a parameter). The light factor is
  `v * mix(vec3(1), tint, f)`.
- Every receiver applies it. A leaf nearest the light has `f = 0` and
  keeps its full light, its own transmission being the BSDF's
  transmissive lobe; a receiver behind it has `f = 1` (R2).
- With the feature on, leaf casters are not in the depth map, so the leaf
  receiver's lookup for a light behind the surface is made at the
  fragment (`ERHE_SHADOW_POSITION` without the `thickness` offset), and
  the far face of a closed leaf, which lies one thickness behind the tint
  depth, uses the `thickness` offset toward the light in the `f` lookup
  only.
- Limit, stated in `doc/erhe/shadows.md` when built: the tint is the
  product over every transmitting caster in front of the nearest opaque
  one, so a leaf in the middle of a stack is shaded by the leaves behind
  it and by itself as well as by those in front (too dark); the first
  layer and the opaque receivers are exact. "For the user to decide" 1
  is a correction.

### D6. Preset and variant axis

- Graphics preset field `shadow_tint` (`graphics_preset_entry.py`,
  version 11, default off; on in the desktop presets after the user's
  review). `Shadow_render_node::reconfigure()` allocates the tint maps
  with the other maps.
- Receiver axis `ERHE_SHADOW_TINT`: on when the preset has the field on
  and the draw-list scene's tint lists hold an entry (a CPU fact of the
  prepare phase, published with the frame). The prewarm compiles both
  values.

### D7. Shadow map cache

- `Shadow_map_cache::Configuration` gains the tint textures and the tint
  switch.
- Tint entries record their bounds in `changed_bounds` at the same funnel
  functions as shadow entries; a change of blending mode, of
  `bxdf_model`, or of `diffuse_transmission` to or from 0 is a membership
  move between the shadow list and the tint list.
- A material edit that changes a D2 input (transmission and its color,
  thickness to or from 0, base color, opacity, alpha cutoff, their
  textures and sources) of a material used by a tint entry forgets every
  pass: the site that marks the material's buffer record dirty reports it
  to the draw-list scene, which sets `unbounded` on the next publish.
  `doc/erhe/shadows.md` "Shadow map cache" replaces "a material edit
  keeps the maps" with this rule.

## Build order

Each step is checked with its own cases (`AGENTS.md` "When to run the slow
test suites"); the full suites run in step 8.

1. Per-attachment blend state in `erhe::graphics` with its graphics test
   (D4).
2. Tint maps, format checks and fallback, preset field, pass attachments
   and clears for the 2D `depth` technique (D1, D6 first bullet).
3. `erhe_shadow_tint.glsl`, `VARIANT_SHADOW_TINT`, `Draw_purpose::
   shadow_tint`, the tint lists and pipelines, leaf casters first (D2,
   D3). Check: a unit test of the classification per material; the tint
   layers in the texture viewer over MCP.
4. Receiver, bindings, fallbacks, the leaf lookup positions, the
   `ERHE_SHADOW_TINT` axis and the prewarm (D5, D6). Check: the leaf
   cases of Verification, headless.
5. Cache rules (D7). Check: the new group of
   `scripts/shadow_map_cache_check.py`.
6. Translucent casters (`alpha_blend`, `multiply`); the `distance`
   technique and the point cubes.
7. Editor: the Settings window field, `get_scene_lights` reporting the
   tint draw count per pass, the tint layers in the shadow map debug
   view. Documents: `doc/erhe/shadows.md` (a "Transparent shadows"
   section, key files, cache rule), `doc/erhe/leaf_material.md`
   "Shadows", `doc/erhe/scene_renderer.md`, `doc/erhe/graphics.md`,
   `CHANGELOG.md`.
8. Final pass: `shadow_verify.py`, `shadow_map_cache_check.py`,
   `leaf_material_verify.py`, the scene_renderer GPU tests and `ctest` on
   Vulkan and OpenGL; the Metal run on the macOS machine; `src/example`,
   `src/hello_swap` and `src/hextiles` build; the frame time of a foliage
   scene with the feature off and on.

## Verification

- GPU tests in `test_shadow_gpu.cpp` (the fixture renders a station, its
  shadow map and a forward pass), one case per light type and technique:
  a leaf quad (`t = 0.5`, green `tc`) over a white floor gives `T` times
  the unshadowed radiance inside its shadow and the unshadowed radiance
  outside; the leaf's lit face equals its radiance with the feature off
  and no other caster (`f = 0`); two stacked leaves give `T * T` on the
  floor in both draw orders (R4) and a lower leaf darker than the upper
  (R2); a closed slab leaf with thickness gives `T`, as the quad; a leaf
  behind an opaque caster leaves the tint white; a cutout texture appears
  in the shadow (R5); an `alpha_blend` pane gives its D2 value; the depth
  map of a scene without tint casters is bit-identical with the feature
  on and off (R3).
- `scripts/leaf_material_verify.py`: a group for the transmitted light on
  the floor behind the leaf quad and behind the slab.
- `scripts/shadow_map_cache_check.py`, group `tint`: captures with the
  cache on equal captures with every pass drawn after moving a leaf,
  editing its transmission and color, and switching `diffuse_transmission`
  to 0 and back (R7).
- A test scene from the level kit's palms, leaf plants and bamboo under a
  directional light, plus a stained glass pane and a point light in a
  colored glass shade, captured headless for the user's review.

## For the user to decide

1. Leaves inside a stack (the D5 limit). Recommended: build D5 as written
   and judge it on the palm scene. The correction to try if the canopy
   interior reads too dark: a receiver that is itself a tint caster
   divides the tint by its own `T` where `f > 0`, which is exact for two
   layers. Exact shading of deeper stacks needs transmittance as a
   function of depth (deep or moment opacity maps), a different technique.
2. Alpha-tested casters that are not leaves (fences, grates) cast no
   shadow today. They fit the tint list with `T = 0` where the fragment
   is kept. Recommended: add them in step 6, so every cutout casts.
3. `transmission` materials. glTF glass is usually `alphaMode` OPAQUE with
   KHR_materials_transmission, which erhe classifies opaque and does not
   shade as transmissive. Recommended: leave them full casters here, and
   make them tint casters (`T = c * transmission`) in the plan that adds
   transmission shading, so the shadow and the surface change together.
4. Ray traced paths (`erhe_ray_hit.glsl` shadow rays: lightmap bake,
   DDGI). Recommended: apply the D2 function there with the ray query
   leaf work of `doc/plans/leaf_material.md` "Other renderers", so baked
   and real-time shadows agree.
