# Shader variants for editor rendering

Stability: stable

The editor's lit material drawing goes through one uber-shader,
`res/shaders/standard.{vert,frag}`, that is compiled into per-call
variants on demand. The variant key, the cache, and the GLSL contract
that ties them together live in `erhe::scene_renderer`.

## Pieces

- **`Shader_key`** (`shader_key.{hpp,cpp}`): the variant key. Bool axes
  are an enum-indexed `uint32_t` bit mask (`Shader_bool`); integer axes
  are a fixed-size `uint32_t[Shader_int::count]` array. The
  `ERHE_SHADER_BOOL` / `ERHE_SHADER_INT` X-macro lists are the single
  source of truth for which axes exist and for their classes ("Axis
  classes").
- **`Shader_key::derive(material, vertex_format, vertex_space, vertex_motion)`**:
  builds a per-primitive key from the material's bound samplers, BxDF
  model, and flags, plus the vertex format's attribute presence and
  the mesh's vertex space and wind state. Asymmetric: callers seed the key with the
  scene-level axes (light counts, multiview view count, shader debug
  mode) and `derive` overlays the material + mesh axes on top.
- **`Shader_variant_cache`** (`shader_variant_cache.{hpp,cpp}`,
  `shader_variant_build.cpp`): `get(key, vertex_format)` returns the
  `Reloadable_shader_stages*` a key draws with now ("Resolution paths").
  On `specialized_only` (the cache's default path) a miss compiles and links the
  key's variant synchronously; on link failure the entry becomes `failed`
  ("Build failures"), `get` returns `nullptr` and the renderer falls back
  to its error shader. The render phase and
  the previews of the prepare phase both call it: a mutex guards the
  maps, a compile runs outside it, and of two compiles of one key the
  first one stored is kept. Each synchronously built variant is
  registered with the `Shader_monitor` so edits to
  `standard.{vert,frag}` reload every active variant.
- **`res/shaders/erhe_standard_variant.glsl`**: the GLSL contract that
  the variant cache emits as `#define`s. Declares
  `ERHE_BXDF_MODEL_*` enum values and documents the macro invariants
  the shader source can rely on.

## Variant key dimensions

`Shader_key` combines three sub-keys.

### Material sub-key (boolean axes)

Set by `Shader_key::derive` from the material's bound texture samplers
and flags:

| Macro | Set when |
|-------|----------|
| `ERHE_USE_BASE_COLOR_TEXTURE` | `material.data.texture_samplers.base_color.texture != nullptr` |
| `ERHE_USE_METALLIC_ROUGHNESS_TEXTURE` | same for `metallic_roughness` |
| `ERHE_USE_NORMAL_TEXTURE` | same for `normal` |
| `ERHE_USE_OCCLUSION_TEXTURE` | same for `occlusion` |
| `ERHE_USE_EMISSION_TEXTURE` | same for `emissive` |
| `ERHE_USE_CIRCULAR_BRUSHED_METAL` | `material.use_circular_brushed_metal` |
| `ERHE_IDENTITY_TEXTURE_TRANSFORM` | every bound sampler has rotation 0, scale 1, offset 0 (the `detail_blend` sampler counts only under `ERHE_USE_DETAIL_BLEND_TEXTURE`); the fetches skip the UV transform and its record fields (`ERHE_SAMPLE_MATERIAL_TEXTURE`) |
| `ERHE_USE_DETAIL_BLEND` | `material.detail_blend` ("Detail blend" below) |
| `ERHE_USE_DETAIL_BLEND_TEXTURE` | `ERHE_USE_DETAIL_BLEND` and a texture in the `detail_blend` slot |
| `ERHE_USE_DETAIL_BLEND_NOISE` | `ERHE_USE_DETAIL_BLEND` and `material.detail_blend_noise_amount > 0` |
| `ERHE_USE_LAYER_MATERIALS` | the material has a layer material (`has_layer_materials()`) AND the vertex format has both layer weight attributes ("Layer materials" below) |
| `ERHE_USE_LAYER_HEIGHT_BLEND` | `ERHE_USE_LAYER_MATERIALS` AND `material.layer_height_blend` AND the material's detail blend slot bound ("Layer materials" below) |
| `ERHE_USE_MACRO_VARIATION` | the material's macro variation mode is `on`, with or without layer materials ("Macro variation" below) |
| `ERHE_USE_LAYER_WETNESS` | `ERHE_USE_LAYER_MATERIALS` AND the material's layer wetness source is `vertex_alpha` AND the vertex format has a color ("Layer materials" below) |

The bool axes are bits of a `Shader_bool_mask` (`uint64_t`): the force
enable / disable masks of the passes (`Forward_renderer`, `Shadow_renderer`,
`bucket_primitives()`, the editor's composition passes) are of that type.

`ERHE_BXDF_MODEL` (integer axis) is the cast of
`erhe::primitive::Bxdf_model` (`unlit`, `isotropic_brdf`,
`anisotropic_brdf`, `anisotropic_slope`, `anisotropic_engine_ready`, `leaf`;
the leaf model is described in [leaf_material.md](leaf_material.md)). The GLSL `BXDF_CALL` macro in `standard.frag` dispatches on
its value: the model's call in a specialized variant, a selection among the
models in a generic shader ("Axis forms").

### Layer materials

`ERHE_USE_LAYER_MATERIALS` (variant code `LyM`) shades a layered material
(`doc/erhe/primitive.md` "Layer materials"). `standard.vert` passes the two
weight attributes (`a_custom_8`, `a_custom_9`) as `v_layer_weights_low` /
`_high` (locations 28 and 29), and `standard.frag`'s
`erhe_layer_material_mix()` sums over the eight layers, each by its
interpolated weight:

- the base color: the layer record's base color factor times its base color
  texture sampled at the layers' texture coordinate, transformed by the
  layer's own base color rotation / scale and offset;
- the roughness and the metallic factor of the layer record.

The layers' texture coordinate is `ERHE_SELECT_TEXCOORD` of the layered
material's own base color texgen mode ("Texgen modes" below): under the axis
`derive()` sets `ERHE_BASE_COLOR_TEXGEN_MODE` from the layered material's base
color slot whether a texture is bound to it or not, and the slot's mode feeds
the texcoord and node position varying rules. With `world_xz` the layers
sample at the world (x, z) in metres; the editor's terrain chooses the mode
(`doc/editor/terrain.md` "Properties"). The layer records are those the
record's `layer_materials_low` / `_high` name. An empty entry contributes the layered material's own base color
factor, roughness and metallic; a layer whose weight is 0 is skipped. The
texture fetch takes explicit gradients (`sample_texture_grad()`,
`erhe_texture.glsl`) of the texture coordinate taken before the loop in uniform
control flow, so the skip is correct with implicit derivatives unavailable
in the branch. The mix replaces the layered material's own base color factor
and texture, roughness and metallic; the vertex color still multiplies the
base color, and the opacity, normal, occlusion and emissive inputs are the
layered material's own (a layer's other slots are not read). The lighting,
the shadows and every debug mode run once on the mix; the Terrain Checker
reads the layered material's own texture transform and tints with the mixed
base color. Position passes (depth, shadow, ID) do not carry the axis, and the
ray tracer reads the layered material's own record. The draw lists' material
identity hash folds `has_layer_materials()` and, with it, the height blend
switch together with a bound detail blend slot and the base color texgen mode in, since `derive(material, nullptr)`
cannot see the weight attributes.

`ERHE_USE_LAYER_HEIGHT_BLEND` (variant code `LyH`) adds the layer height blend
(`doc/plans/terrain_height_blend.md`) to the mix: the layers meet in their
order by one shared height map in place of the linear cross-fade.
`erhe_layer_height_blend_weights()` replaces the interpolated weights by the
blend weights of `erhe_layer_height_blend()` (`erhe_detail_blend.glsl`; its
CPU twin and its form are `doc/erhe/math.md` "Layer height blend") before the
mix sums base color, roughness and metallic:

- The height `h` is one fetch per fragment of the layered material's own
  detail blend slot (`detail_blend_texture`, its rotation / scale and offset,
  channel `detail_blend_channels.y`) at the layers' texture coordinate, with
  the gradients the mix takes; no layer record's detail blend slot is read.
  The layered material's own Detail Blend switch (`ERHE_USE_DETAIL_BLEND`) is
  the single material feature and stays off on a layered material whose slot
  is the layers' height map (the editor's terrain never turns it on).
- The transition width and the height influence are the layered material's
  own `detail_blend_parameters` (y and x).
- The pixel width, the antialiasing lower bound of each layer mask's
  transition width, is the `fwidth()` of that layer's score difference
  (`erhe_layer_height_score_difference()` of its relative coverage and `h`),
  taken for all eight layers in uniform control flow after the fetch.
- `derive()` sets the axis for a layered material with the switch on and its
  detail blend slot bound; without a bound slot the key is that of the layer
  mix alone, so a layered material without a height map blends linearly at
  the cost of the mix.

A fragment with the axis costs one height fetch beyond the layer mix, at
most 9 texture fetches with 8 active layers (8 base color fetches and the
height).

With the switch off the generated source is that of the layer mix alone.

`ERHE_USE_LAYER_WETNESS` (variant code `LyWt`) reads the vertex color alpha
as the wetness `w` of the layer mix (`doc/plans/terrain_materials.md` D4):
after `erhe_layer_material_mix()` the mixed roughness `r` becomes
`mix(r, min(r, wet_roughness), w)` and the mixed base color is multiplied by
`1 - w * wet_darkening`, both record fields of the layered material
(`doc/erhe/scene_renderer.md` "Wetness of a material record"). At `w` = 0
both are kept exactly. The fragment's opacity does not take the vertex
color alpha under the axis, so a wet layered material keeps the opacity of
its own record; the color pass of an opaque material writes alpha 1, and the
position passes read no alpha. `derive()` sets the axis under
`ERHE_USE_LAYER_MATERIALS` for a material whose wetness source is
`vertex_alpha` on a format with a vertex color; the draw lists' material
identity hash folds the source in. It costs a multiply, a min and a mix per
fragment, no fetch. `Layer_height_blend_gpu_test` compiles the layered
variants with and without the axis, also in the depth, ID and shadow
distance passes.

### Macro variation

`ERHE_USE_MACRO_VARIATION` (variant code `MaV`) multiplies the resolved base
color (after the input source, the layer mix, the vertex color, the base
color texture and the wetness) by `erhe_macro_variation()` of the world
position `v_position` and the record's `macro_color_scale_0`,
`macro_color_scale_1` (color, scale in metres) and `macro_strength`
(`doc/erhe/scene_renderer.md` "Macro variation of a material record"); the
formula is `doc/editor/terrain.md` "Macro variation". It reads
`erhe_surface_noise()` of `erhe_detail_blend.glsl`, which the axis includes:
two noise evaluations, no fetch. `derive()` sets it from
`Material::get_macro_variation()` with no vertex attribute gate, so the draw
lists' identity hash sees it through `derive(material, nullptr)`. Position
passes compile none of it. `Layer_height_blend_gpu_test.macro_variation_variants_compile`
compiles it on a layered and a plain material, on the layer weight and the
plain formats, with the base color debug modes, the fp16 paths and the depth
pass.

### Texgen modes

Each texture slot's texgen mode (`erhe::primitive::Texgen_mode`,
`doc/erhe/primitive.md` "Texgen modes") is an integer axis of the key,
`ERHE_BASE_COLOR_TEXGEN_MODE`, `_METALLIC_ROUGHNESS_`, `_NORMAL_`,
`_OCCLUSION_`, `_EMISSIVE_` and `_DETAIL_BLEND_TEXGEN_MODE`, set for a bound
slot (and the layered base color slot above), and
`ERHE_CIRCULAR_BRUSHED_METAL_TEXGEN_MODE` for the brushed metal block. The
values are the `ERHE_TEXGEN_MODE_*` constants of `erhe_standard_variant.glsl`.
`ERHE_SELECT_TEXCOORD(mode)` in `standard.frag` maps a value to its source:
`v_texcoord_0` / `_1` / `_2` for the UV sets, `v_position` for `world_*`,
`v_node_position` for `node_*`, the scale-only tangent projection for
`tangent`, and `v_texcoord_0` times `erhe_terrain_uv_scale` for
`terrain_uv`. Two gates derive from the axes in `erhe_standard_variant.glsl`:
`ERHE_USE_TANGENT_TEXGEN` (an axis selects `tangent`: `standard.vert` emits
the scale-only frame and position) and `ERHE_USE_TERRAIN_UV_TEXGEN` (an axis
selects `terrain_uv`: `main()` reads the record's `terrain_uv_scale` once into
`erhe_terrain_uv_scale`, which is the constant 1 in every other variant).

### Terrain layer debug modes

Three debug modes show what the layer mix of a layered material reads
("Layer materials"); a material without layer materials draws black in each.
The editor's terrain is the layered material (`doc/editor/terrain.md`
"Surface materials").

- `Shader_debug::terrain_height_map` (40, "Terrain Height Map",
  `ERHE_SHADER_DEBUG_TERRAIN_HEIGHT_MAP`): the shared height as the height
  blend reads it, `erhe_layer_height()`: the layered material's own detail
  blend slot at the layer mix's coordinate, through the slot's transform, in
  the slot's height channel, as grayscale. Black in a variant without
  `ERHE_USE_LAYER_HEIGHT_BLEND` (the height blend switch off, or no height
  map bound).
- `Shader_debug::terrain_layer_weights` (41, "Terrain Layer Weights",
  `ERHE_SHADER_DEBUG_TERRAIN_LAYER_WEIGHTS`): the interpolated vertex
  weights, before the height blend, as a mix of one color per layer:
  layers 0 .. 7 are red, green, blue, yellow, magenta, cyan, orange and
  white (`erhe_layer_debug_color_mix()`).
- `Shader_debug::terrain_layer_blend_weights` (42, "Terrain Layer Blend
  Weights", `ERHE_SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS`): the same mix
  of colors by the weights the layer mix sums with: those of
  `erhe_layer_height_blend_weights()` under `ERHE_USE_LAYER_HEIGHT_BLEND`,
  the interpolated ones otherwise.

The colors are written in linear space, unlit.

### Terrain walkability

`Shader_debug::terrain_walkability` (43, "Terrain Walkability",
`ERHE_SHADER_DEBUG_TERRAIN_WALKABILITY`) draws the walkability class a
terrain chunk carries per vertex (`custom_attribute_terrain_walkability`,
unorm8 x 4 in the layer weight stream: walkable, steep, blocked, painted;
`doc/erhe/terrain.md` "Chunk meshes"), unlit, in linear space: the
interpolated class weights mix green (0.05, 0.60, 0.05), orange (0.90, 0.35,
0) and red (0.80, 0.02, 0.02), times 1 where painted and 0.35 where
automatic. `standard.vert` passes the attribute as `v_terrain_walkability`
(location 9) in this mode alone, gated on `ERHE_ATTRIBUTE_a_custom_11`; a
mesh without the attribute draws black. The editor's terrain chunks carry
the class only while a view of their scene shows the mode
(`doc/editor/terrain.md` "Walkability"). The mode adds no key axis: the
attribute is in the layer weight format, which `ERHE_USE_LAYER_WEIGHT_STREAM`
already keys. `Layer_height_blend_gpu_test` compiles it on the layered
variants and, with a plain material, on the layer weight formats and the
plain formats.

### Normal curvature

`Shader_debug::normal_curvature` (44, "Normal Curvature",
`ERHE_SHADER_DEBUG_NORMAL_CURVATURE`) colors a surface by the signed mean
curvature H, in 1 / world length, of its interpolated vertex normals `n`
before normal mapping, so it shows an edited normal (a sphere of radius r
reads 1 / r). `erhe_normal_curvature()` in `standard.frag` takes the screen
derivatives of `n` (normalized) and of the view-relative position `P`, in
uniform control flow ahead of the discards:

- E, F, G = Px.Px, Px.Py, Py.Py; L, M, N = nx.Px, (nx.Py + ny.Px) / 2, ny.Py;
  H = (E N - 2 F M + G L) / (2 (E G - F F)). The code computes the same over
  the unit tangents Px / |Px| and Py / |Py|, so no term under- or overflows
  with the scale of the scene.
- Where the two tangents are closer to parallel than a sine of 1e-3 (a surface
  seen edge-on) and where the interpolated normal is zero, H is 0.
- H is positive where the surface is convex seen from the side the stored
  normal points to. The stored normal is not flipped for a back face, so both
  sides of a double-sided surface show the same sign.
- The color is linear and unlit: with t = clamp(H / range, -1, 1), white at 0,
  toward red (1, 0, 0) for t > 0 and toward blue (0, 0, 1) for t < 0. Red
  minus blue is t, which is how a linear image is read back.
- A variant without the normal varying and a raymarched SDF draw, which has no
  vertex normals, draw white.
- Every triangle takes its own derivatives: a flat-shaded face reads 0, a hard
  edge is a step without a spike, and a coarse mesh shows its triangles.

The range is `light_block.shader_debug_range`, written per pass from
`Base_render_parameters::shader_debug_range`. It sits beside
`shadow_debug_light_index` in the padding before `ambient_light`, so the block
keeps its size and the offsets of its other members.
`is_valid_shader_debug_range()` accepts [1e-6, 1e6]: the MCP tools refuse
another value, a view keeps its range when given one, and the toolbar field
clamps to it. In the editor each viewport has its range (default 1, saved with
its shader debug mode); the field stands beside the shader debug combo while
the mode is on. `push_shader_debug` and `render_scene_image` take it as
`shader_debug_range`.

### Terrain checker

`Shader_debug::terrain_checker` (39, "Terrain Checker" in the viewport's
Shader Debug combo, `ERHE_SHADER_DEBUG_TERRAIN_CHECKER`) is the debug view
of the editor's terrain chunks (`doc/editor/terrain.md`); with Shader Debug
None a terrain draws with its material's lit shading. Like every debug mode
it replaces the lit color of every mesh in the view. It reads no
light, shadow map, image based or ambient light, lightmap or probe: the
color is a checkerboard of texcoord 0 shaded by `mix(0.3, 1, max(V.N, 0))`, tinted by
the hue of the base color.

- The pattern is drawn in texcoord 0 transformed by the material's base
  color texture transform (rotation, scale, offset; read whether or not a
  base color texture is bound), one cell per transformed unit along u and v:
  a material with the identity transform draws one cell per texcoord unit,
  and the scale sets the cells per texcoord unit (the editor's terrain sets
  it to its checker cells per region side). A cell is light (0.75) when the
  sum of its u and v cell indices is even, else dark (0.45).
  Its edges are a box filter of the square wave over the pixel's footprint
  (`fwidth()` of the cell coordinate), faded to the mean tone as the pixel
  footprint grows from half a cell to a whole one: crisp close up, no moire
  far away.
- The tint is 25% of the base color's hue (the base color divided by its
  luminance, at most 2 per channel), mixed toward a warm rock hue as the
  world normal turns from 32 to 57 degrees off up. The base color is the
  material's times the vertex color, so a terrain's height and slope ramp
  tints the checker.
- The key reads the normal and texcoord 0 where the format has them
  (`apply_shader_debug_varyings()`); without texcoord 0 the varying is the
  constant (0.5, 0.5) and the surface is a plain V.N shade.

### Mesh sub-key (boolean axes)

A function of the mesh's `Vertex_format` *and* what the bound material
consumes. The point of the cache: if a material only samples
`base_color` (no normal map, no aniso), the variant does not declare
or pass through tangent / bitangent varyings even when the mesh has
them, and vice versa -- if the material wants a normal map but the
mesh lacks tangents, the normal-mapping path drops out.

| Macro | Set when |
|-------|----------|
| `ERHE_USE_SKINNING` | vertex format has `joint_indices` AND `joint_weights` AND the mesh has a `Skin` attached |
| `ERHE_WORLD_SPACE_VERTICES` | every node from the scene root to the mesh has the identity transform (`Item_flags::world_space`) and the mesh has neither a `Skin` nor a wind response ("World-space vertices" below) |
| `ERHE_USE_WIND` | the mesh has an `erhe::scene::Wind_response` (`get_vertex_motion()`, `Vertex_motion::wind`) and no `Skin` (such a mesh has node-space vertices also under the identity path): `standard.vert` bends the node-space position by the wind (`doc/erhe/scene_renderer.md` "Wind response"). The shadow, depth-only, ID and tint keys keep it |
| `ERHE_USE_WIND_VERTEX_STREAM` | `ERHE_USE_WIND` and the vertex format has the three wind attributes (`custom_attribute_wind_*`, the wind vertex format): `standard.vert` reads the stream and bends each branch before level 0 (`doc/erhe/scene_renderer.md` "Branch level"). An axis of its own because a variant compiles against the first vertex format of its key. The shadow, depth-only, ID and tint keys keep it |
| `ERHE_USE_LAYER_WEIGHT_STREAM` | the vertex format has both layer weight attributes (`custom_attribute_layer_weights_*`, the layer weight vertex format, which also holds the terrain walkability attribute), with or without a layered material; only the layer mix and the Terrain Walkability debug mode read it. An axis of its own because a variant compiles against the first vertex format of its key: without it a position pass variant of a terrain chunk is the plain format's and leaves the weight attributes unconsumed (`WARNING-Shader-OutputNotConsumed`). The shadow keys keep it |
| `ERHE_USE_WIREFRAME_STREAM` | the vertex format has the solid wireframe attribute (`custom_attribute_wireframe`, `a_custom_4`, the expanded fill vertex formats that the `solid_wireframe` primitive mode draws; `bucket_primitives()` derives a bucket's key against the format it draws with, `bucket_vertex_input_key()`). An axis of its own because a variant compiles against the first vertex format of its key: without it a `SOLID_WIREFRAME` key keyed against a format without the attribute (the prewarm's fallback formats) and the same key of an expanded fill draw would share a variant without the wireframe varyings |
| `ERHE_USE_VERTEX_VARYING_NORMAL` | vertex format has `normal` AND the BxDF is not `unlit` |
| `ERHE_USE_VERTEX_VARYING_TANGENT` | vertex format has `tangent` AND `normal` AND (any texgen source is `tangent` OR (BxDF not `unlit` AND (material has a `normal` sampler OR the BxDF is anisotropic OR `material.use_circular_brushed_metal`))) |
| `ERHE_USE_VERTEX_VARYING_BITANGENT` | same condition as tangent |
| `ERHE_USE_VERTEX_VARYING_TEXCOORD0` | vertex format has `tex_coord,0` AND (any bound material sampler's `texgen_mode` is `uv0` or `terrain_uv` OR the circular-brushed-metal block sources one of them OR a layered material's base color slot does under `ERHE_USE_LAYER_MATERIALS`); `TEXCOORD1` / `TEXCOORD2` likewise for `uv1` / `uv2`. The `detail_blend` sampler counts under `ERHE_USE_DETAIL_BLEND_TEXTURE` only. The Terrain Checker brings it in through `apply_shader_debug_varyings()` |
| `ERHE_USE_LIGHTMAP` | scene-level environment axis: a lightmap atlas is bound (`Base_render_parameters::indirect_light` with a `lightmap_texture`). With the vertex format carrying `tex_coord,2` it derives the gate `ERHE_HAS_USE_LIGHTMAP_SAMPLING` / `ERHE_IS_USE_LIGHTMAP_SAMPLING` (`erhe_standard_variant.glsl`), which compiles in `v_texcoord_2`, `v_lightmap_scale_offset` and the atlas sampling; per-primitive `lightmap_scale_offset` then decides which draws sample. Without a bound atlas no specialized variant carries the lightmap path; a generic shader carries it wherever the format has `tex_coord,2` |
| `ERHE_FLAT_DRAW_COLOR` | environment axis of the color passes, a fragment cost measurement mode (`Color_pass_environment::flat_draw_color`, `Forward_renderer::Draw_parameters::flat_draw_color`; the editor's graphics preset `flat_draw_color`): `standard.vert` passes the draw's primitive record index (`ERHE_PRIMITIVE_INDEX`, location 19) and `standard.frag` writes one of 16 palette colors picked by it and returns before any material, texture, light or shadow map read (an alpha-tested material draws solid). On a color variant it derives `ERHE_VARIANT_FLAT_DRAW_COLOR`, a position pass (`erhe_standard_variant.glsl`): no lit or debug varying is declared or written, the draw index is the only one. Unlike `ERHE_SHADER_DEBUG` it keeps the draw-list path (reads no pass-dependent record field), so GPU culling and occlusion stay on |
| `ERHE_USE_SHADOW_TINT` | environment axis of the color passes: the pass's `Light_projections` carry shadow tint maps (`Light_projections::has_shadow_tint()`, `Color_pass_environment::shadow_tint_enabled`). The receivers then multiply each shadow-mapped light by `sample_light_transmission()`, a color (doc/erhe/shadows.md "Transparent shadows") |
| `ERHE_VARIANT_SHADOW_TINT` | the tint caster of the shadow passes, forced by `Shadow_sub_variant::tint_*` (alone, or with `ERHE_VARIANT_SHADOW_DISTANCE` / `ERHE_VARIANT_SHADOW_CUBE` for that technique's depth-like value). Not a position pass: the material inputs run up to the color pass's discard, then the fragment writes its transmittance and depth-like value (`out_tint_color`, `out_tint_depth`) |
| `ERHE_USE_VERTEX_VARYING_NODE_POSITION` | any bound material sampler (or the circular-brushed-metal block, or a layered material's base color slot under `ERHE_USE_LAYER_MATERIALS`) uses a `node_*` texgen mode, or `ERHE_USE_DETAIL_BLEND_NOISE` with `ERHE_DETAIL_BLEND_NOISE_SPACE` node; forwards the untransformed node-space position for `ERHE_SELECT_TEXCOORD` and the node space surface noise (`world_*` modes and the world space noise reuse `v_position`) |
| `ERHE_USE_VERTEX_VARYING_COLOR` | vertex format has `color,0` (always pass through; gating left for later) |
| `ERHE_USE_VERTEX_VARYING_ANISO_CONTROL` | vertex format has `custom,custom_attribute_aniso_control` AND `material.use_aniso_control` |

`derive()` guarantees `ERHE_USE_VERTEX_VARYING_X => ERHE_ATTRIBUTE_a_X`
so the attribute-presence gating in shader source remains correct.

#### Debug override: expose all mesh varyings

The material-driven conditions above are bypassed when a debug
visualization is active (`ERHE_SHADER_DEBUG != 0`). The debug modes
visualize raw mesh attributes, so a material that does not consume the
tangent frame (or texcoords, or aniso control) would otherwise force
those varyings off and the debug mode would only ever show its neutral
fallback color. When `SHADER_DEBUG != none`, `derive()` instead calls
`apply_shader_debug_varyings()` (which the draw-list color resolution also
applies to the key of a list drawn with the view's shader debug mode); it
turns on every `ERHE_USE_VERTEX_VARYING_*` axis whose underlying attribute is
present in the `Vertex_format`:

- `NORMAL` when the format has `normal` (ignoring the `unlit` gate),
- `TANGENT` + `BITANGENT` + `NORMAL` when it has `tangent` AND `normal`,
- `TEXCOORD0` / `TEXCOORD1` when it has the corresponding `tex_coord` set,
- `ANISO_CONTROL` when it has the aniso-control custom attribute,
- `COLOR` is already always on when `color,0` is present.

This keeps both invariants intact (`USE_VERTEX_VARYING_X =>
ATTRIBUTE_a_X`, and `BITANGENT => TANGENT && NORMAL`) and has the side
benefit that, under a given debug mode, the varying set depends only on
the vertex format and not on the material. The lit color these varyings
feed is irrelevant under debug because the `#if ERHE_SHADER_DEBUG == N`
block at the end of `standard.frag` fully replaces `out_color`. Debug
varyings gated purely on attribute presence in shader source
(`v_tangent_scale`, `v_valency_edge_count` -- both `#ifdef
ERHE_ATTRIBUTE_a_*`) are unaffected by this and already reach the
fragment shader whenever the mesh carries the attribute.

### World-space vertices (`WORLD_SPACE_VERTICES`)

A mesh whose node space is world space renders without its
`world_from_node`. `Item_flags::world_space` says so: a derived bit that
`erhe::scene::Xformable::handle_transform_update()` writes on every node,
set when the node's local transform is exactly the identity and its parent
node carries the bit (a node without a parent starts with it). Every
transform write funnels through there, and the propagation pass visits a
parent before its descendants, so the bit is current wherever the world
transforms are. It is not serialized, `set_flag_bits()` refuses it, and the
Properties window shows it as the read-only computed `world_space`
(`Xformable::world_space_property`). The world-space bake
(`doc/editor/world_space_bake.md`) and Reset Transform
(`doc/editor/operations.md`) are the ways to get there. `get_vertex_space(const Mesh&)` (`shader_key.hpp`) maps a
mesh to a `Vertex_space` - `node`, `skinned` (a `Skin`) or `world` (the
flag, on a mesh without a wind response) - which `Shader_key::derive()` takes; the three are mutually
exclusive, and `standard.vert` refuses a key with both `ERHE_USE_SKINNING`
and `ERHE_WORLD_SPACE_VERTICES`. The draw lists keep these meshes in lists
of their own, `Draw_mobility::world_space`, whose color and shadow keys
carry the axis; the bucket path derives it per mesh.

`standard.vert` under the axis reads neither `world_from_node` nor
`world_from_node_normal` (128 bytes of the primitive record), transforms no
position, normal or tangent, and sets the tangent texgen scale to 1. The
view-relative position is the decoded position less the view origin; a
quantized position (`ERHE_VERTEX_POSITION_ENCODING_SNORM16X3_AABB`) is
decoded as `a_position * position_scale + (position_offset - view_origin)`,
the bracket first, so its rounding scales with the distance from the view
origin (`get_world_vertex_position_rounding()`,
`erhe_position_rounding.glsl`; `doc/erhe/shadows.md` "View-relative
positions"). A float position gives the same bits as the node path.

A change of the bit reaches the draw lists as a flag change of the mesh,
which re-registers it into the lists of its new mobility. The path, not the
world transform, decides: a parent rotation undone by its child's is not
the identity path.

Measured with the offline compilers on the prepared Bistro (median over the
program pairs that differ only in the axis; vertex stage, after the SPIR-V
optimizer):

| Programs | Mali-G310 position load/store cycles | Mali-G310 varying work registers | PowerVR BXM-8-256 cycles |
|---|---|---|---|
| lit, quantized positions (33) | 9 -> 5 | 63 -> 32 | 267 -> 223 |
| lit, float positions (16) | 7 -> 3 | 45.5 -> 16.5 | 106 -> 71 |
| depth-only, quantized (2) | 9 -> 5 | - | 72 -> 51.5 |

### Detail blend

The detail blend of a material (`doc/plans/detail_blend_weight.md`;
`doc/erhe/primitive.md`) is three bool axes of the material sub-key (table
above) and two integer axes:

- `ERHE_DETAIL_BLEND_TEXGEN_MODE`: the `detail_blend` slot's texgen mode
  under `ERHE_USE_DETAIL_BLEND_TEXTURE` (0 otherwise), feeding the texcoord,
  node position and tangent texgen varying rules as the other slots' texgen
  axes do.
- `ERHE_DETAIL_BLEND_NOISE_SPACE`: `Detail_blend_noise_space` (0 world, 1
  node; the constants `ERHE_DETAIL_BLEND_NOISE_SPACE_WORLD` / `_NODE`) under
  `ERHE_USE_DETAIL_BLEND_NOISE` (0 otherwise).

A material with the switch off sets none of the five, whatever its other
detail blend values and its slot hold, so its key and shader are those of the
same material without the feature. The axes are material axes: a shader
debug mode keeps them (the bucket path's `derive()` and the draw-list color
resolution both apply `apply_shader_debug_varyings()` on top of the
primitive key). The switch, the noise amount, the noise space, the slot
texture and its texgen mode are `affects_shader_variant` properties, and the
draw lists re-derive a material's identity hash (`derive(material, nullptr)`)
when its change serial moves, so an edit that flips an axis - the noise
amount crossing 0 included - re-registers the material's meshes.

`res/shaders/erhe_detail_blend.glsl` holds `erhe_detail_blend()` (the height
blend; its CPU twin is `erhe::math::detail_blend()`, `doc/erhe/math.md`
"Detail blend") and `erhe_surface_noise()` (3D value noise: an integer hash
at the eight lattice corners, blended with a smoothstep weight, in [0, 1)).
In `standard.frag`:

- Under `ERHE_USE_DETAIL_BLEND` the base color and the fragment alpha do not
  multiply the vertex color: the attribute holds the weight. A material whose
  base color or opacity source is `vertex_color` keeps that source.
- The detail weight is computed only by the debug mode
  `Shader_debug::detail_blend_weight` (38, "Detail Blend Weight"), which
  writes it as linear grayscale and writes black for a material with detail
  blend off. The weight `w` is the vertex color's channel
  `detail_blend_channels.x` (0 without `ERHE_USE_VERTEX_VARYING_COLOR`); the
  height is the slot's texel at `detail_blend_channels.y` under
  `ERHE_USE_DETAIL_BLEND_TEXTURE`, else 0.5; under
  `ERHE_USE_DETAIL_BLEND_NOISE` the height becomes
  `mix(height, erhe_surface_noise(p * noise scale), noise amount)`, `p` the
  world position or the node position by the noise space; the pixel width is
  `fwidth(h - 1 + w)`. The record's `detail_blend_parameters` are (height
  influence, transition width, noise amount, noise scale).
- Every other variant of a detail blend material differs from the same
  material with the switch off by the vertex color factor alone.

The instruction counts of these variants are in
`doc/plans/detail_blend_weight_implementation.md` "Built" (step 3).

### Scene sub-key (integer counts)

| Macro | Source |
|-------|--------|
| `ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED` | shadow-mapped prefix size for directional lights |
| `ERHE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED` | non-shadow tail size for directional lights |
| `ERHE_LIGHT_COUNT_SPOT_SHADOWMAPPED` | shadow-mapped prefix size for spots |
| `ERHE_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED` | non-shadow tail size for spots |
| `ERHE_LIGHT_COUNT_POINT_SHADOWMAPPED` | shadow-mapped prefix size for points |
| `ERHE_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED` | non-shadow tail size for points |
| `ERHE_SHADER_DEBUG` | `Shader_debug` enum value selecting a debug-visualization override (0 = none; 38 `detail_blend_weight`, "Detail blend" above; 43 `terrain_walkability`, "Terrain walkability" above; 44 `normal_curvature`, "Normal curvature" above) |
| `ERHE_SHADER_MULTIVIEW_COUNT` | view count passed to `Shader_stages_create_info`; 0 / 1 = single-view, >= 2 = multiview |

Counts are **exact** (one variant per observed tuple). No tier
rounding.

### Light shading (`LIGHT_SHADING_CLUSTERED`)

The scene-level boolean axis `ERHE_LIGHT_SHADING_CLUSTERED` selects how
`standard.frag` loops the shaded lights; `set_light_partition_axes()` sets
the light axes of an environment key from the partition's `light_shading`
(`erhe::scene_renderer::Light_shading`, the editor's graphics preset field
`light_shading`).

- Loops (`Light_shading::loops`, the axis clear): six loops whose bounds are
  the six `ERHE_LIGHT_COUNT_*` axes above, over consecutive slots. Every
  partition of the scene's lights is its own variant set, so adding,
  removing or retyping a light compiles new variants.
- Clustered (`Light_shading::clustered`, the axis set): the six
  `ERHE_LIGHT_COUNT_*` axes stay 0, so a specialized clustered variant
  compiles none of the loops. The directional loops take the light
  block's runtime counts (`directional_shadow_count`,
  `directional_light_count`); the spot and point loops walk the fragment's
  light cluster list (`erhe_light_cluster.glsl`, doc/erhe/scene_renderer.md
  `Light_cluster_binner`) in four category runs. One variant set serves
  every light layout, so a light edit compiles nothing. The lists are
  ascending, so a fragment sums the same lights in the same order as the
  loop path, minus lights whose range attenuation is zero there.
- Automatic (`Light_shading::automatic`, the editor preset default): a
  limits value only. `compute_light_layer_partition()` resolves it to
  clustered when more than `automatic_clustered_light_count` (16) lights are
  active, else to loops, so the partition carries one of the two. The
  partition is recomputed when the light set is invalidated (a light added,
  removed or edited) or the limits change, so crossing the threshold switches
  the mode then.

The light-count axes below (the partition, the light array layout
invariant and its literal loop bounds) apply to the loop path only.

### Specular anti-aliasing (`SPECULAR_ANTI_ALIASING`)

The integer axis `ERHE_SPECULAR_ANTI_ALIASING` is the
`erhe::scene_renderer::Specular_anti_aliasing` value (0 off, 1
normal_kernel, 2 finite_difference; doc/erhe/scene_renderer.md "Specular
anti-aliasing"), from the editor's graphics preset field
`specular_anti_aliasing`. Each variant holds only its mode's code, so the
off and normal_kernel variants carry none of finite_difference's per
fragment state (two `mat3` neighbour frames, two view vectors, two position
offsets) and no per-light normalizes.

The environment key carries the preset's mode (`Forward_renderer` and
`Draw_list_renderer` parameters `specular_anti_aliasing`, `Color_pass_environment`,
`Prewarm_parameters`); `set_specular_anti_aliasing_axis()` keeps it only on
keys whose shader calls `anisotropic_brdf()` (`BXDF_MODEL`
`anisotropic_brdf` or `anisotropic_engine_ready` with the tangent and
bitangent varyings) and sets 0 on every other key. `Shader_key::derive()`
applies it, and it is applied again after anything that changes a key's
varying bits or lays the environment over it: `bucket_primitives()` and the
prewarm's extra materials after the force masks, `apply_render_environment()`
in `forward_renderer.cpp` and `Draw_list_scene::resolve_color_stages()`.
The axis therefore always follows the key's final bits.

The axis is class `environment` ("Axis classes"): a specialized variant
holds its mode's code only, and a generic shader takes the mode from the
environment words, with the derivatives under a branch on that uniform
mode. A material set unlit therefore keeps its generic key.

Variant cost: one extra variant per anisotropic variant per mode in use;
isotropic, slope, unlit, depth, shadow and ID variants never multiply.
Prewarm (`prewarm.cpp`, `Scene_preview::prewarm_variants()`) warms the
preset's mode only. Switching the mode compiles the
anisotropic variants of the new mode once (the default scene: one variant
per switch, `Shader_variant_cache miss` in the log) and switching back
compiles none.

### fp16 paths (`FP16_PATHS`)

The integer axis `ERHE_FP16_PATHS` is a bit mask of
`erhe::scene_renderer::Fp16_path` (1 material inputs, 2 isotropic BRDF, 4
light accumulation, 8 attenuation, 16 shadow visibility factor; the
`ERHE_FP16_PATH_*` constants of `res/shaders/erhe_fp16_paths.glsl`), from
the editor's graphics preset field `shader_fp16_paths` (the Settings window
checkboxes, `set_graphics_preset shader_fp16_paths`). A set bit computes
that part of `standard.frag`'s shading chain in `float16_t`
(doc/plans/shader_fp16.md states each path's boundary and gates). The
header defines one type macro set per path (`mat_float` / `mat_vec3`,
`brdf_float` / `brdf_vec3`, `acc_float` / `acc_vec3`, `att_float`,
`vis_float`): the half type when the path is live, the float type
otherwise, so each path's code is written once and a value crossing into
another path is converted with the receiving path's constructor (the
identity in fp32). A path is live only when the device reports
`Device_info::shader_float16` (`ERHE_HAS_SHADER_FLOAT16`; Vulkan
`shaderFloat16`, every Metal device, `doc/erhe/graphics.md` "Shader half
and 8-bit types"); without it every variant
compiles the fp32 chain whatever the mask, and the mask 0 variant is the
fp32 chain operation for operation as before the axis existed.

The environment key carries the preset's mask (`Forward_renderer` and
`Draw_list_renderer` parameters `fp16_paths`, `Color_pass_environment`,
`Prewarm_parameters`); `set_fp16_paths_axis()` keeps it only on lit color
keys (`BXDF_MODEL` not unlit, `SHADER_DEBUG` 0, none
of the position-pass variant bits) and sets 0 on every other key, applied at
the same sites as `set_specular_anti_aliasing_axis()`. The unlit,
depth, shadow, ID, points and debug variants therefore never multiply; switching the mask compiles
the lit variants of the new mask once. The variant browser codes the axis
`H`.

### Overdraw (`OVERDRAW`)

The integer axis `ERHE_OVERDRAW` is the `erhe::scene_renderer::Overdraw_count`
value (0 off, 1 shaded, 2 rasterized; the `ERHE_OVERDRAW_*` constants of
`erhe_standard_variant.glsl`). A variant with a non-zero value counts:
`erhe_count_overdraw()` (`res/shaders/erhe_overdraw.glsl`) adds 1 with
`atomicAdd` to the pixel's uint in the storage block `overdraw_count`
(binding 13, `overdraw_count_buffer_binding_point`; only the programs whose
`ERHE_OVERDRAW` is not 0 declare it, `Program_interface::make_prototype()`;
the PVS variants' `pvs_layered` block shares the binding, which Metal leaves
as the only free render pipeline buffer index, and no key carries both),
indexed row by row over `camera.cameras[0].viewport`. `standard.frag` under
the axis runs the material inputs and the alpha-test / screen-door discard as
the real variant, writes a constant color and skips the lighting; the points
variant writes its point color.

- shaded counts the invocations the real shader runs, after the discard. A
  variant that cannot discard declares `layout(early_fragment_tests) in;`
  (storage writes would otherwise turn the implicit early depth test off);
  one that can (`ERHE_FRAGMENT_MAY_DISCARD`, derived in
  `erhe_standard_variant.glsl` from the blending mode axis) keeps the late
  tests: the shader runs for every rasterized fragment, as the GPU runs the
  real discarding shader, and counts the ones that survive the discard.
- rasterized counts at the top of `main()`, before any discard, and never
  declares early fragment tests: the shader runs before the depth test, so
  every rasterized fragment counts, whatever the depth buffer holds.

Helper invocations store nothing and never count.

The axis is per pass, not part of the color environment: the bucket path
sets it in `Forward_renderer::prepare()` (`Prepare_parameters::overdraw`)
and `bucket_primitives()` clears it on depth-only and ID keys; the draw-list
path resolves it per list (`Draw_color_parameters::overdraw`, cached beside
the off resolution in `Draw_list_color_resolution::overdraw`), so views that
count and views that do not share a scene's draw lists without invalidating
each other. The pass binds the count buffer through
`Base_render_parameters::overdraw_count_buffer`. The editor's use is
`doc/plans/overdraw_visualization.md`; with the axis 0 no binding or buffer
differs.

The four light-count axes per type are populated from
`compute_light_layer_partition(lights)`, which returns a
`Light_layer_partition { per_type_shadow[4], per_type_nonshadow[4] }`.
`Light_buffer::update` consumes the same partition for
its UBO slot assignment so the shader-side counts and the packed UBO
layout cannot diverge.

In `standard.frag` the spot and point loops evaluate a light (spot
cone, shadow lookup, BXDF) only where its range attenuation is above
zero; `get_range_attenuation` is exactly zero beyond a light's range.
Apple's shader compiler (the Metal backend and MoltenVK, both through
SPIRV-Cross MSL) executes the unrolled loop bodies in full otherwise:
on Bistro (43 lights with 15 m range, 8 shadow-mapped) the early-out
took the frame's GPU time from 123 to 40 ms on Metal and from 108 to
35 ms on MoltenVK, with byte-identical images.

### Environment key

`Color_pass_environment` holds the values the environment axes of a color
pass come from (light partition, shader debug, overdraw, shadow filter,
bias, technique and depth bits, specular anti-aliasing, fp16 paths,
multiview count, DDGI, lightmap, flat draw color, shadow tint), and
`make_environment_key()` is the one function that turns them into the
environment key. `Forward_renderer::prepare()` (shader debug and overdraw
only), `Forward_renderer::render()`, `prewarm_standard_variants()` and the
draw-list color path (`Draw_color_parameters::environment`, compared by
the resulting key) each fill one from their own inputs. The editor's prewarm
fills DDGI from the selected indirect diffuse source
(`is_indirect_diffuse_field_selected()`: the probe field itself comes with
the first frame), lightmap from the bound atlas and flat draw color from the
graphics preset.

### SDF raymarch

`VARIANT_SDF_RAYMARCH` (`ERHE_VARIANT_SDF_RAYMARCH`) is the lit draw of a
raymarched SDF function (doc/editor/geometry_nodes.md "Viewport preview").
`make_sdf_raymarch_key(environment_key, materials)` builds its key:

- `materials[0]` derived over the environment key with no vertex format,
  for the BxDF model and the material flags; opaque.
- The five texture axes (base color, metallic-roughness, normal,
  occlusion, emission) are the union over the materials; an unbound slot
  samples white. `NORMAL_TEXTURE_ENCODING` comes from the first material
  that binds a normal texture. `IDENTITY_TEXTURE_TRANSFORM` is on only
  when every bound sampler of every material has no transform.
- Every texgen axis is uv0 (`ERHE_SELECT_TEXCOORD` ignores the mode
  under the variant), so materials differing only in texgen mode share a
  program.
- The environment's `FLAT_DRAW_COLOR` and `OVERDRAW` are cleared (an SDF
  draw shades lit in those measurement modes and is not counted by the
  overdraw count); a nonzero `SHADER_MULTIVIEW_COUNT` fails
  `ERHE_VERIFY`, since the SDF pass draws single-view contexts only.
- The varyings: `USE_VERTEX_VARYING_NORMAL` unless unlit; tangent and
  bitangent when not unlit and a material binds a normal texture, or the
  model is anisotropic, or circular brushed metal is on. The texcoord
  varyings stay off.
- Forced off: detail blend, layers, macro variation, lightmap sampling,
  solid wireframe, specular anti-aliasing.

The variant's blocks are read-only storage blocks
(`Sdf_raymarch_interface`, `Program_interface::sdf_raymarch_interface`)
that take the binding points of blocks the variant does not declare;
`make_prototype()` leaves those out when the defines carry the axis:

| Block | Point (displaced block) | Stages |
|---|---|---|
| `sdf_draw` | 3 (primitive) | vertex, fragment |
| `sdf_parameters` (`vec4 slots[256]`) | 8 (glyph) | fragment |
| `sdf_buffer` (`uint words[]`) | 5 (cube instance) | vertex, fragment |

`sdf_buffer` is declared only when the defines also carry
`ERHE_SDF_RAYMARCH_BUFFER` (`Sdf_raymarch_interface::c_buffer_define`).

Under the axis `standard.vert` emits the 36 vertices of the march box from
`gl_VertexID`, and the first statement of `standard.frag`'s `main()` calls
`erhe_sdf_raymarch_surface()` (`res/shaders/erhe_sdf_raymarch.glsl`): it
marches the ray, discards a miss, writes `gl_FragDepth` and fills the
surface globals that take the place of the varyings (position, view
relative position, position rounding, normal, tangent frame, texture
coordinates, material index), the receiver plane that
`get_receiver_geometric_normal()` returns, and the placeholder texture
coordinate. `ERHE_FRONT_FACING` is `true` under the axis and
`gl_FrontFacing` otherwise, since the box is drawn by its back faces.
Textures use the placeholder coordinate `erhe_sdf_raymarch_texcoord()`,
the two local coordinates other than the dominant axis of the local
normal, sampled with `sample_texture_grad()` and the gradients of the
neighbour pixels' rays meeting the tangent plane (a marched hit has no
screen derivatives); a normal map is fetched only through a bound handle.
`erhe_sdf_raymarch.glsl` stops with `#error` when an axis the key forces
off is set. With `VARIANT_DEPTH_ONLY` (a 2D shadow map) or
`VARIANT_SHADOW_CUBE` (a point light cube face) the variant is a shadow
caster (`make_sdf_raymarch_caster_key(map)`): the same march, from the
pass's camera (the light), writes `gl_FragDepth`; the cube form stores the
radial distance of the plane through the hit (the SDF normal's) on the
texel centre ray, or the hit's own distance when that is farther
(`doc/erhe/point_light_shadows.md` "Stored distance"). `sdf_draw.caster_mode.x`
is 1 when the pass depth clamps, and the march then does not clip at the
near plane. With `VARIANT_ID_RENDER` (`make_sdf_raymarch_id_key()`, no
environment or material axis) the variant is the id form: the same march,
from the view's camera, writes `gl_FragDepth`, and the fragment writes
`sdf_draw.id.x`, the draw's one id, packed as `erhe_id_color()` packs a
mesh's (no facet ids). `ERHE_SDF_RAYMARCH_CASTER` marks the caster and id
forms, which declare no surface globals. A caster hit stops up to its march tolerance nearer the light
than the surface, at most `epsilon * (1 + extent)` (the march box
diagonal), which the mesh caster bound (`shadow_params.x`) does not
carry; the surface's position rounding adds it to its own hit tolerance,
so the receiver bias covers the SDF shadowing itself. The bound holds where
the function's gradient length is at least 1; where it is smaller (smooth
boolean blends, scaled operands) the hit offset is the tolerance divided by
the gradient length, which the bound does not cover. The distance and tint forms are `#error`: the SDF casts only
into the depth technique's maps. The `Sdf_lit.*` GPU tests (`erhe_scene_renderer_gpu_tests`)
compare the variant with a mesh: shading, shadow receiving, material by
id, textures, and a compile of every SDF descriptor's function.

## Axis classes

Each entry of `ERHE_SHADER_BOOL` is `X(NAME, CLASS)` and each entry of
`ERHE_SHADER_INT` is `X(NAME, CLASS, VALUE_COUNT)`. `CLASS` is a
`Shader_axis_class`:

- `compile_time`: the value is a define of the shader source. Every axis has
  this class.
- `primitive`: a generic shader reads the value from the draw's key at run
  time.
- `environment`: a generic shader reads the value from the pass's environment
  key at run time.

`VALUE_COUNT` is one past the largest value of an enumerated axis (7 for
`SHADOW_FILTER`, whose values are 0, 2, 4 and 6) and 0 for a count axis (the
six light counts, `SHADER_MULTIVIEW_COUNT`, `OVERDRAW_WEIGHT`).

The run-time axes are, of class `environment`, the six light counts,
`SHADOW_DEPTH_BITS`, `USE_SHADOW_TINT`, `USE_DDGI`, `USE_LIGHTMAP` and
`SPECULAR_ANTI_ALIASING` ("Environment words"), and of class `primitive`, `BXDF_MODEL`,
`MATERIAL_BLENDING_MODE` and the five texture axes `USE_BASE_COLOR_TEXTURE`,
`USE_METALLIC_ROUGHNESS_TEXTURE`, `USE_NORMAL_TEXTURE`,
`USE_OCCLUSION_TEXTURE` and `USE_EMISSION_TEXTURE` ("Primitive words"). A
generic shader carries every texture fetch and skips the unbound ones, so a
texture assigned to an empty slot keeps the generic key and draws on its
stand-in; the texgen modes and `NORMAL_TEXTURE_ENCODING` stay in the key.
The texture axes raised no measured startup cost (cold, NVIDIA: default
1.81 / 1.78 s, Bistro 3.47 / 3.47 s, render pipelines unchanged). Every other axis is
`compile_time`, among them seven axes whose uses have the two forms all the
same, so that each is the edit of its class token (design D2.3):

- `LIGHT_SHADING_CLUSTERED`, `SHADOW_FILTER`, `SHADOW_TECHNIQUE` and
  `SHADOW_BIAS`: a generic shader that branches on them compiles every
  light path and every shadow lookup, and the driver's pipeline build of a
  textured generic key took seconds (Bistro, NVIDIA: 14.0 s for the
  scene's pipelines against 1.0 s for its specialized variants; 2.6 s with
  these four literal). At startup every pass of a scene has one value of
  each, so keeping them in the key removes no generic key; a graphics
  preset edit of one of them, or the automatic light shading crossing its
  light count, keys new generic shaders.
- `SOLID_WIREFRAME`: only the solid wireframe passes draw the expanded fill
  vertex formats, whose keys `USE_WIREFRAME_STREAM` keeps apart, so a
  run-time `SOLID_WIREFRAME` would remove no generic key.
- `USE_CIRCULAR_BRUSHED_METAL` with `CIRCULAR_BRUSHED_METAL_TEXGEN_MODE`
  (class token `primitive`): run-time it removed no startup key in either
  scene, and the brushed metal block with its texgen selection in every
  generic shader raised the generic shaders' pipeline builds.

`c_shader_axis_table` (a `Shader_axis_table`, built at compile time by
`make_shader_axis_table()`) holds per axis its class, its value count and, for
a run-time axis with a value count, its word, shift and width
(`std::bit_width(VALUE_COUNT - 1)`) in the two 32 bit words of its class. No
axis straddles two words, and a table that does not fit them fails to
compile. `pack_primitive_axes()` and `pack_environment_axes()` pack the
run-time axes of a key into those words, and `unpack_primitive_axes()` /
`unpack_environment_axes()` are their inverses. A class with no run-time axis
packs to zero words.

## Axis forms

Beside the `ERHE_<AXIS>` define, `Shader_key::get_defines()` emits two forms
of every axis, so that a shader use of an axis can be written once for a
specialized variant and a generic shader
([plans/shader_variant_fast_start_design.md](../plans/shader_variant_fast_start_design.md) D4):

| Define | Specialized variant | Run-time axis of a generic shader |
|---|---|---|
| `ERHE_HAS_<AXIS>` (bool or count axis) | the key's value | 1 |
| `ERHE_HAS_<AXIS>(value)` (enumerated axis) | `(ERHE_<AXIS> == (value))` | 1 |
| `ERHE_IS_<AXIS>` (bool axis) | `true` or `false` | a test of the axis bit of `ERHE_PRIMITIVE_AXES_<word>` / `ERHE_ENVIRONMENT_AXES_<word>` |
| `ERHE_VALUE_<AXIS>` (int axis) | the integer | the axis bits of those words as an `int`; `ERHE_RUNTIME_<AXIS>` for a count axis |

A compile-time axis of a generic shader has the specialized forms. A run-time
axis of a generic shader has no `ERHE_<AXIS>` define, so a use that is not
written with the forms fails to compile. `erhe_standard_variant.glsl` defines
`ERHE_ENVIRONMENT_AXES_<word>` and the `ERHE_RUNTIME_LIGHT_COUNT_*` names of a
generic shader over the light block ("Environment words") and
`ERHE_PRIMITIVE_AXES_<word>` over the draw's primitive record ("Primitive
words").
`ERHE_OVERDRAW_WEIGHT` and its forms exist on cost counting variants only.

The prefixes `ERHE_HAS_`, `ERHE_IS_` and `ERHE_VALUE_` belong to these forms
in a program's defines: the key columns of the shader variant browser and of
the Shader Variants window leave them out. The full define list of a program
contains them.

A converted use keeps the pass kind and the attribute conditions in its
preprocessor line and branches on the axis value in the code:

```glsl
#if ERHE_HAS_USE_DDGI
    if (ERHE_IS_USE_DDGI && !lightmap_valid) {
        ...
    }
#endif
```

A derived gate whose inputs include a run-time axis has the same two forms,
defined in `erhe_standard_variant.glsl`:
`ERHE_HAS_SHADOW_NORMAL_OFFSET` / `ERHE_IS_SHADOW_NORMAL_OFFSET` (the bias at
`normal_offset`), `ERHE_HAS_USE_LIGHTMAP_SAMPLING` /
`ERHE_IS_USE_LIGHTMAP_SAMPLING`, `ERHE_HAS_SOLID_WIREFRAME_VARYINGS`,
`ERHE_HAS_LIT_BXDF` / `ERHE_IS_LIT_BXDF` (the BxDF model is not unlit) and,
in `standard.frag`, `ERHE_HAS_USES_ANISOTROPIC_BRDF` /
`ERHE_IS_USES_ANISOTROPIC_BRDF`. Two gates stay compile-time on purpose:
`ERHE_MATERIAL_ALPHA_TESTED` (the key's blending mode discards, which the
`*_ALPHA_TEST` pass gates and the overdraw variants' early fragment tests
read; a generic shader has it from `ERHE_MATERIAL_ALPHA_TESTED_CLASS`,
"Generic key") and `ERHE_VARIANT_LIT_COLOR` (the variant writes the lit
color: not a position pass, an alpha-tested id, PVS or depth-only form or the
shadow tint caster), which gates the code only the lit color reads, so a
generic shader of those passes reads none of the light block's environment
words, which their passes bind with other values (zero in the PVS bake;
design D4.6). The BxDF dispatch (`BXDF_CALL`) and the specular anti-aliasing kernel
(`ERHE_SPECULAR_AA_KERNEL`) are the call of the key's model and mode in a
specialized variant and a selection among the models and modes in a generic
shader. The
presence of the plain `ERHE_<AXIS>` define tells a compile-time axis from a
run-time one where only a literal will do: the visibility phase's array of
`standard.frag` exists where the light counts are defined, and the position
rounding varying (`ERHE_USE_VARYING_POSITION_ROUNDING`) everywhere but where
`ERHE_SHADOW_BIAS` is the literal 2.

## Environment words

A generic shader reads its run-time environment axes from the light block,
which every pass that draws the standard shader binds. The block's members
`variant_axes_0` and `variant_axes_1` hold the pass's `Environment_axis_words`:
`pack_environment_axes()` of the environment the pass's draws are keyed
with, its force masks applied. A `uvec2` of padding (`variant_padding`)
after them keeps the block a multiple of 16 bytes.

`make_environment_axis_words(environment_key, force_enable, force_disable)`
builds them, and `Light_buffer::update()` writes them with the rest of the
header; `Scene_pass_resources::begin_pass()` and `update_and_bind_lights()`
take them from the pass:

- `Forward_renderer::render()`: the pass's `make_environment_key()` with the
  force masks its snapshot was prepared with (`Render_bucket_snapshot`);
- `Draw_list_renderer::render()`: the pass's environment key, no force mask
  (a draw-list key takes none);
- the editor's SDF raymarch pass: its environment key (its keys resolve
  specialized on every path, so the words are never read);
- `Forward_renderer::draw_primitives()`, the PVS bake and the shadow, texel,
  DDGI, radiance cascade and ray trace passes: zero words, as their keys
  carry no environment axis.

The environment bits fit word 0: `USE_DDGI` bit 0, `USE_LIGHTMAP` 1,
`USE_SHADOW_TINT` 2, `SHADOW_DEPTH_BITS` bits 3 - 8. A light count has no packed bits: its
`ERHE_RUNTIME_LIGHT_COUNT_*` reads the light block's counts
(`directional_shadow_count`, `directional_light_count` less it, and the spot
and point pairs), which `Light_buffer::update()` writes from the same
resolution as the partition.

On the generic shader of a color key:

- the loop path's bounds are the light block's counts, and the light loops
  look up each shadow-mapped light's visibility in the loop (the visibility
  phase needs literal counts);
- the shadow lookup selects the depth-format terms by `SHADOW_DEPTH_BITS`;
  with a run-time `SHADOW_FILTER`, `SHADOW_TECHNIQUE` or `SHADOW_BIAS` it
  would select those too, the bias taking both the receiver plane and the
  normal in uniform control flow;
- the tint, DDGI and lightmap paths are compiled where their inputs exist
  and branch on their bits. Every fetch of these paths and of the shadow
  lookups takes an explicit level (`textureLod()`, `textureGrad()` with zero
  gradients, `textureGather()`, `texelFetch()`), and the solid wireframe's
  barycentric derivatives are taken ahead of its axis branch (design D6).

## Discard

`standard.frag` has one `discard` for the alpha test and the screen door: each
mode's block sets `cut_out`, and the discard follows both. A generic shader
holds both blocks, and with a `discard` in each Apple's Metal compiler writes
the fragments the second one discards, in a flat dark color (M4 Pro, macOS
27.3, Metal and Metal 4 backends; the MSL is valid). A specialized variant
holds one block at most and never showed it. A new blending mode that discards
sets `cut_out` too.

## Primitive words

A generic shader reads its run-time primitive axes from the draw's primitive
record (design D5.1, D5.2): `variant_axes_0` and `variant_axes_1` hold
`pack_primitive_axes()` of the key the draw resolves, with the pass's force
masks already applied:

- the bucket paths (`Primitive_buffer::write_primitive()`: the forward,
  shadow and id passes) write the bucket's key, which `bucket_primitives()`
  derived with the pass's force masks;
- the draw lists write the list's `primitive_key`
  (`Draw_list_scene::write_entry_record()`; a draw-list key takes no force
  mask). A material edit that changes the key re-registers the object into
  the list of its new key, which writes its records again;
- `Primitive_buffer::update()` of nodes writes zero words (no generic shader
  draws those records).

The two fields take the record's padding after `base_vertex`: the record size
is unchanged. `standard.vert` of a generic shader passes the words to the
fragment stage as `flat uvec2 v_primitive_axes`, at location 7 component 1
beside the flat `v_material_index` (a location of its own would pass the 128
vertex output components of the variants with the most varyings;
doc/erhe/gpu_coding_rules.md "Varying locations"). `standard.frag` declares
it ahead of the includes that read the axes (`erhe_shadow_tint.glsl`).

The primitive bits fit word 0: the five texture axes bits 0 - 4 (in their
`ERHE_SHADER_BOOL` order), `BXDF_MODEL` bits 5 - 7, `MATERIAL_BLENDING_MODE`
bits 8 - 10. On the generic shader of a color key:

- each texture fetch of `standard.frag` runs where its `ERHE_IS_USE_*_TEXTURE`
  is true and leaves its input at the material's factor otherwise;
  `make_generic_key()` turns the texture coordinate and node position
  varyings on where the format has them;

- every model the varyings allow is compiled and `BXDF_CALL` selects the
  draw's (the anisotropic models fall back to the isotropic BRDF without
  the tangent frame, as in a specialized variant); `make_generic_key()`
  turns the normal and tangent frame varyings on where the format has them.
  `FP16_PATHS`, set on lit keys alone, still keeps unlit keys apart where
  fp16 paths are on;
- the alpha-test and screen-door discards are compiled in the generic
  shaders of the alpha-tested class alone ("Generic key") and branch on the
  mode, after every derivative of the material inputs; the generic shaders
  of opaque and translucent keys have no discard and keep the early depth
  test. With the discard in every generic color shader Bistro's viewport on
  `generic_only` took 1.36 ms of GPU time against 0.68 ms on
  `specialized_only`; with the class it takes 0.82 ms (requirements
  "Measured", step 15a);
- the premultiplied output branches on `alpha_blend`, and the shadow tint
  caster's transmittance on the mode (`erhe_shadow_tint.glsl`).

## Generic key

`make_generic_key(key, vertex_format)` returns the key of the generic shader
that draws `key`:

- the bool axis `GENERIC` (define `ERHE_GENERIC`, set by this function alone)
  is on;
- every compile-time axis is as in `key`, every run-time axis is 0;
- `blending_mode` is kept while `MATERIAL_BLENDING_MODE` is compile-time.
  Under a run-time blending mode it is `alpha_test` or `opaque`, the
  alpha-tested class of `key`, on every key. `get_defines()` of such a
  generic key emits `ERHE_MATERIAL_ALPHA_TESTED_CLASS` 1 or 0 in place of
  `ERHE_MATERIAL_BLENDING_MODE`, and `ERHE_HAS_MATERIAL_BLENDING_MODE(value)`
  admits the modes of the class alone (`alpha_test` and `screen_door`, or
  the other five). The two classes compile their pass gates and their
  discards apart: the generic shaders of opaque and translucent keys have no
  discard and keep the early depth test, and the mode within the class is
  read from the record;
- a varying axis whose `derive()` condition reads a run-time axis is on where
  the vertex format can supply it.

With every axis compile-time the generic key differs from `key` in `GENERIC`
alone. `Shader_variant_cache` builds the generic shaders on its generic paths
("Resolution paths").

## Light array layout invariant

The shaded lights are one array, `light_array.lights` (a storage block at
binding 9 holding each light's shading record; the shadow-mapped lights'
hot and cold records are `light_shadowed_array` (binding 11) and
`light_shadow_world_array` (binding 12), indexed by shadow record, and the
counts and the rest of the light state are the `light_block` uniform block;
doc/erhe/scene_renderer.md "Light records"), ordered type-major: directional, spot, point. Within each
type's range, shadow-mapped lights occupy the prefix (indices
`0 .. SHADOWMAPPED_COUNT - 1` of the range); non-shadow-mapped lights follow
(indices `SHADOWMAPPED_COUNT .. SHADOWMAPPED_COUNT + NOT_SHADOWMAPPED_COUNT - 1`).

`Light_set::resolve()` assigns the slots in this order and
`Light_buffer::update()` writes them. The shader walks each type as two consecutive loops:

```glsl
for (uint i = light_offset;
     i < light_offset + ERHE_VALUE_LIGHT_COUNT_<TYPE>_SHADOWMAPPED;
     ++i) {
    // shadow-sampling branch
}
light_offset += ERHE_VALUE_LIGHT_COUNT_<TYPE>_SHADOWMAPPED;
for (uint i = light_offset;
     i < light_offset + ERHE_VALUE_LIGHT_COUNT_<TYPE>_NOT_SHADOWMAPPED;
     ++i) {
    // direct branch
}
light_offset += ERHE_VALUE_LIGHT_COUNT_<TYPE>_NOT_SHADOWMAPPED;
```

The bounds are `ERHE_VALUE_LIGHT_COUNT_*` (design D4.7): literal integers in
a specialized variant, so each loop unrolls or disappears at compile time,
and the light block's counts in a generic shader, over the same slots in the
same order.

## Macro coexistence

`ERHE_ATTRIBUTE_a_*` and `ERHE_USE_VERTEX_VARYING_*` coexist:

- `ERHE_ATTRIBUTE_a_*` is auto-injected from the active `Vertex_format`
  and gates raw attribute reads (`a_normal`, `a_texcoord_0`, ...).
- `ERHE_USE_VERTEX_VARYING_*` is set by the variant key and gates
  varying declarations (`out vec3 v_N;` etc.) plus the assignments
  that pass values to those varyings.

`Shader_key::derive` guarantees
`ERHE_USE_VERTEX_VARYING_X => ERHE_ATTRIBUTE_a_X`.

## How renderers use the cache

`bucket_primitives()` in `mesh_memory.{hpp,cpp}` walks a mesh span,
groups primitives by buffer set and by `Shader_key`. Each
resulting `Render_bucket` carries a `Shader_key` plus its hash; the
renderer looks the key up in `Shader_variant_cache::get(...)` once per
bucket and binds the resolved `Shader_stages` for the draw.

- In `Forward_renderer` buckets split per material / vertex-format /
  skin-state, and each one gets the right-sized variant.
- `Shadow_renderer` buckets with an empty environment key, so only the
  material and vertex-format axes split a bucket. Each pass then ORs its
  variant bits (depth-only, distance, cube) into every prepared key, which
  does not change the partition.

The bucket path, the shadow renderer's bucket path and the ID renderer
resolve with `get()` at every draw and keep no stages across frames, so on
a generic path each draw stamps its entry and binds what is published at
that call. `Draw_list_scene` resolves once per list and configuration and
caches the result: it holds each resolution with `acquire()`, gives it back
with `release()` where it drops it, and follows switches as a listener
(doc/erhe/draw_list_renderer.md "Shader resolutions").

## Adoption status

The variant cache covers every lit / debug path the editor ships.
The legacy stand-alone shaders are folded in as variant axes:

- `depth_only.{vert,frag}` was removed; depth-only is the
  `VARIANT_DEPTH_ONLY` boolean axis.
- `anisotropic_slope` and `anisotropic_engine_ready` joined
  `erhe::primitive::Bxdf_model`; `standard.frag`'s `BXDF_CALL` macro
  picks `slope_brdf` for SLOPE and uses the existing
  `anisotropic_brdf` (with a 1e-7 roughness floor) for ENGINE_READY.
- `circular_brushed_metal` is the `USE_CIRCULAR_BRUSHED_METAL`
  boolean axis driven by `material.use_circular_brushed_metal`.
- The `standard_debug` ERHE_DEBUG_* modes became the
  `Shader_debug` enum stored per `Viewport_scene_view`. The
  `SHADER_DEBUG` count axis selects one variant per `Shader_debug`
  value; `standard.frag` emits an `#if ERHE_SHADER_DEBUG == N`
  override block per value at the end of `main()` that fully
  replaces the lit colour.
- ID rendering and brush preview are the `VARIANT_ID_RENDER` and
  `VARIANT_BRUSH_PREVIEW` boolean axes; rendertarget meshes draw with an
  unlit material. An ID-render key whose
  `MATERIAL_BLENDING_MODE` is `alpha_test` or `screen_door` derives
  `ERHE_VARIANT_ID_RENDER_ALPHA_TEST` (`erhe_standard_variant.glsl`):
  that variant is not a position pass, so it carries the lit varyings
  and runs the material inputs up to the color pass's discard, then
  writes the packed id instead of the lit color. Every other ID-render
  key is a position pass that writes the id for the whole surface. The
  id outputs use locations 19 and 20, which no lit varying uses.
- The potentially visible set bake's layered buffer (`doc/editor/pvs.md`
  "Bake" 4) is drawn with the `VARIANT_PVS_DEPTH` and `VARIANT_PVS_ID`
  boolean axes (either derives `ERHE_VARIANT_PVS`), resolved from a color
  list's primitive key by `Draw_list_scene::draw_pvs_face()`. The vertex
  shader outputs the fragment's entry (the record's `color.x`, the chunk's
  first frame-local entry index, plus `ERHE_PRIMITIVE_INDEX`) and its
  linear view depth (`precise`), at locations 19 and 20 (the variants never
  combine with ID render). The fragment shader writes no color: it computes
  the depth layer (`erhe_pvs_layer.glsl`, whose C++ twin is
  `erhe::scene_renderer::pvs_layer_of_depth()`) and writes the
  `pvs_layered` storage block (`Pvs_layered_interface`; binding 13, declared
  by the PVS variants only and shared with the overdraw count block) with
  atomics -
  `atomicMin` of the depth bits for `VARIANT_PVS_DEPTH`, and for
  `VARIANT_PVS_ID` `atomicMin` / `atomicMax` of the entry where its depth
  bits equal the stored ones; a fragment outside `[z_near, z_far]` writes
  nothing. A PVS key whose `MATERIAL_BLENDING_MODE` is `alpha_test` or
  `screen_door` derives `ERHE_VARIANT_PVS_ALPHA_TEST`, built like the
  alpha-tested ID-render variant: it runs the material inputs up to the
  color pass's discard and writes where a fragment survives. Every other
  PVS key is a position pass.
- Solid wireframe (real polygon edges blended over the lit fill,
  see `doc/editor/rendering.md`) is the `SOLID_WIREFRAME` boolean
  axis, gated on `Device_info::use_solid_wireframe`.

## Build queue

`Shader_variant_queue` (`shader_variant_queue.{hpp,cpp}`) holds the
pending builds of specialized variants and their order. It uses no device
and has no lock: its owner calls it under its own mutex. A cache entry
carries its need data as a `Shader_variant_queue_entry`. Its two frame
stamps are separate fields, each with one writer: `stamp_drawn()` by the
one render thread in the render phase, without a lock, and
`stamp_resolved()` under the owner's mutex.

The need of an entry is the first of these that applies:

| Need | Applies when |
|---|---|
| `visible` | the newer of `stamp_drawn()` and `stamp_resolved()` within the last 8 frames |
| `scene` | the holder count is above 0 |
| `scene` or `library` | the need walk's tag (`tag_walk_need()`), current until `reset_walk_needs()` |
| `none` | otherwise |

`push()` queues an entry. `choose_start_list()` runs at each frame
boundary: it evaluates the need of every queued entry, removes those of
need `none` (`get_dropped()`), and chooses the start list, the first
`2 * concurrency - building` entries in the order of need (`visible`,
`scene`, `library`), then of queueing. `take()` removes and returns the
head of the start list; an entry queued after the choice waits for the
next boundary. The containers keep their capacity, so a frame boundary
allocates nothing.

## Resolution paths

`Shader_variant_path` selects how `Shader_variant_cache` resolves a key:

| Path | A key draws with |
|---|---|
| `specialized_only` (the cache's default; the editor's on OpenGL and Metal) | its specialized variant, built synchronously at the first resolution |
| `generic_then_specialized` (the editor's default on Vulkan and Metal 4) | its generic shader (the stand-in) until its specialized variant, built in the background, is published |
| `generic_only` | its generic shader |

`set_path()` stores the path; the next `frame_boundary()` applies it. On
every path, keys with `OVERDRAW` not off, with `FLAT_DRAW_COLOR` or with
`VARIANT_SDF_RAYMARCH` resolve as under `specialized_only`: the first two
measure the specialized variants, and the SDF raymarch renderer builds its
own programs.

The cache holds one entry per full key (`Shader_variant`) and one generic
entry per generic key (`Shader_variant_generic`); neither is freed while the
cache lives. An entry's state (`Shader_variant_state`) is `unbuilt`,
`queued`, `building`, `built` (ready, waiting for a frame boundary),
`published` (its draws use the specialized variant) or `failed`. The first
resolution of a key on a generic path creates its entry, builds its generic
shader synchronously when the generic entry is new, and on
`generic_then_specialized` queues the entry ("Build queue"). A generic
shader that fails to build stays a failed generic entry: its resolutions
return null stages (the error shader) and one error line names the generic
key ("Build failures"). A change of its sources builds it again ("Hot
reload + invalidation").

### Collect modes

The need walk's collect pass (`doc/editor/prewarm.md` "Two passes")
records the keys it would build; what it records on
`generic_then_specialized` is its `Shader_variant_collect_mode`:

- `generic_keys` (the init walk): each generic key once, as a `generic`
  request, whatever the count of specialized keys under it. Every key the
  walk asks for then draws its generic shader at the first frame and is
  queued for its specialized variant.
- `specialized_keys` (the scene walk, a frame's collect pass): every key
  as a `specialized`
  request. Its build (`build_request()`) resolves the key as
  `specialized_only` does, whatever the path: the entry has no generic
  entry, is published at the build and is never queued. Its later
  resolutions find that entry, so no generic shader is made for it. Path
  switches treat it as an entry made under `specialized_only`: it keeps its
  specialized variant on `generic_only` too. Such a key has no stand-in, so
  a failed build draws the error shader as under `specialized_only` ("Build
  failures"); this is the trade of the scene walk (requirements R11).

In both modes a key under a generic shader that is already built is never
collected: it resolves on that shader during the collect pass. A key first
needed after the walk resolves on the path as usual. On `generic_only`
every collected key is a `generic` request, since that path exists to
measure the generic shaders.

### Edit frames

A frame's render pipeline batch (`Render_pipeline_batch`, given the cache
with `set_shader_variant_cache()`) builds the keys its draws miss together
before it creates their pipelines. `create_frame_pipelines()` first runs
the requesters as a collect pass (`try_begin_collect()`): the draw-list
walks record their misses, store no resolution for them and leave the
walk gate's state to the walk after them. The recorded requests build in
parallel on the batch's executor (`build_request()`), then the requesters
run again and resolve every key on a built entry. An edit that needs
several new keys (a light added, a preset change) builds them in about
the time of one. Without an executor, or while another thread collects
(a scene's prewarm walk), the walk builds its misses in turn.

The frame's collect pass uses `specialized_keys` ("Collect modes"). An edit
whose new key falls under a built generic shader (a light count change)
draws that stand-in at once, on its existing pipeline, and queues the
specialized variant. An edit that needs a new generic key (a shadow preset
edit; see "Drain follow-up" for unlit and cluster edits) builds the specialized
variants, not the generic shader: a generic pipeline costs several times a
specialized one (requirements R10, R11).

Those generic shaders follow in the background. The batch hands the
frame's specialized requests to `queue_background_generics()` before it
creates their pipelines; a specialized entry without a generic shader owns
its stages, so the pipeline observer records each pipeline state its draws
create under the pending generic key. After the batch,
`start_background_generics()` starts one task on the build executor, beside
the specialized builds, that builds each generic shader and creates its
pipelines with `create_pipeline_like()` from the recorded states, and only
then stores the generic shader: no frame stands in on it before its
pipelines exist. The next run-time axis edit of those keys (a light count
change) draws on the stand-in at once. The tasks count as queued and
running work in `get_counts()` (`background_generic_queued`,
`background_generic_building`); `wait_for_builds()` and `stop_builds()`
wait for them.

### Drain follow-up

A scene whose specialized variants publish before any draw stands in has
built generic shaders but none of their pipelines, so an edit landing on
such a generic key would create a generic pipeline in its frame (about
350 ms on NVIDIA). When a drain ends (`check_drain_locked()`), on
`generic_then_specialized`, `queue_drawn_generics_locked()` takes each
built generic with an entry held by a draw list or resolved since the
drain began: its recorded pipeline states that have no pipeline yet
(`created_use_count`) go to the background task, which creates them with
`create_pipeline_like()` after the edit keys' background generics, and a
generic that shades lights queues its twin with `LIGHT_SHADING_CLUSTERED`
flipped as a background generic carrying the same pipeline states. An edit
that changes only the material's run-time axes (unlit) or crosses the
automatic clustered threshold then draws on a stand-in with its pipeline.
A destroyed base resets `created_use_count` and queues the generic again.
A hot reload of a generic shader (`Shader_monitor` replaces its stages in
place) first waits, through `IShader_reload_observer::begin_reload()`, for
a pipeline a worker is creating on those stages, and the worker creates no
other on them until `end_reload()`, which resets `created_use_count` and
queues the generic, so its pipelines are created again on the new modules.
Leaving `generic_then_specialized` drops the queued pipeline work; applying
it again queues every built generic that misses pipelines.

A scene's prewarm walk builds its keys without the queue and ends no
drain, and its keys have no generic shader. After its builds the walk
hands its requests to `queue_scene_walk_generics()`: the generic keys not
built become held background generics, which record the pipeline states of
the scene's first frame; the background task, when an edit frame or a
stored generic's new pipeline state starts it meanwhile, takes none of
them, and `get_counts()` does not count them as queued. The first
`frame_boundary()` past the walk's frame + 1 (that frame's render has
joined) releases them: it drops those no draw recorded, adds the `LIGHT_SHADING_CLUSTERED` twins of the lit ones and
starts the background task; an edit of the scene then draws on a stand-in
with its pipeline.

A pipeline state first drawn after these hand-offs is recorded where it
belongs (`on_render_pipeline_created()`): a specialized entry's state goes
to its generic key's background generic, or on `generic_then_specialized`
to its stored generic, and a state new to a lit generic also goes to its
`LIGHT_SHADING_CLUSTERED` twin, background or stored. A stored generic
that gains a state queues it on the background task
(`queue_generic_pipelines_locked()`). A background build stores its
generic with the states recorded after its last pipeline still to create.

### Build failures

The cache builds every entry, generic and specialized, synchronous and in
the background, under an `erhe::graphics::Shader_error_capture` on the
compiling thread, so the device's shader error callback (which ends the
editor) does not run for them. The captured compile log, and on a
background build the log of its pipeline creation, goes into the entry's
one log line, after `Shader_key::describe()`:

- a failed generic shader: one error line naming the generic key; its
  specialized entries are queued as usual and replace it at their publish;
- a failed specialized variant: the entry becomes `failed` and logs one
  warning. A background build that fails, or whose pipeline creation
  reports an error, keeps the stand-in; a failed synchronous build (on
  `specialized_only`, and for the keys that skip the generic shaders)
  resolves to the entry with null stages and is not built again at later
  resolutions. Only a stale mark ("Hot reload + invalidation") builds it
  again; the frame boundary that applies the mark sends a `dropped` change
  for an entry without a stand-in, so a holder such as a draw list resolves
  it again.

Programs outside the cache keep the device's callback.

The entry points, each callable from any thread:

- `get(key, vertex_format)`: for callers that resolve every frame. One map
  lookup under the cache mutex; on a generic path it stamps the entry as
  resolved in the current frame (`stamp_resolved()`) and queues an
  `unbuilt` entry again.
- `acquire(key, vertex_format)` returns a `Shader_variant_resolution`
  (`stages`, `variant`, `stand_in`) for a caller that caches it and counts a
  holder; `release(variant)` gives the holder back.
- `request(key, vertex_format, need)`: the need walk; resolves as `get()`
  without the draw stamp and tags the entry `scene` or `library`.
- `begin_collect()` / `end_collect()` / `build_request(request)`: the
  collect and build passes of the prewarm (`doc/editor/prewarm.md` "Two
  passes"). While collecting, a resolution on the collecting thread that
  would build records a `Shader_variant_request` and returns null: of kind
  `generic` (one per generic key, the full key kept) where the key would
  resolve on a generic path, of kind `specialized` otherwise. Several
  threads may collect at once, each into its own requests (the main
  thread's library collect beside a scene walk or the render thread's
  frame batch); `try_begin_collect()` declines while another thread collects.
  `build_request()` builds a request's generic shader, without an entry for
  its key, or resolves a specialized request as `get()` does.
- `reset_walk_needs()`: ends the currency of the need walk's tags.
- `note_drawn(variant, frame_index)`: a draw of a cached stand-in in the
  render phase, on the one render thread; a store into the entry
  (`stamp_drawn()`), without the lock. Its `frame_index`
  and the one `frame_boundary()` is given count the same frames (the device
  frame index the draws use).

`Shader_variant_resolution`, `Shader_variant_change` and
`IShader_variant_listener` are in `shader_variant_resolution.hpp`, which
names no device type, so `draw_list.hpp` holds resolutions by value.

`frame_boundary(frame_index)` runs on the main thread where no thread
resolves or draws. With no pending path, nothing built, nothing queued and
no drain to report it takes the mutex once and returns. Otherwise, in
order: it builds again the failed generic shaders whose sources changed;
applies a pending path; applies the stale list ("Hot reload +
invalidation"); publishes `built` entries, at most
`set_switch_limit()` per frame on `generic_then_specialized`, lowest need
first and then in queueing order; chooses the start list and starts builds
("Background builds"); and logs `Shader variants: queue drained, <n> built,
<f> failed, <t> ms since the queue was last empty` when the queued,
building and (on `generic_then_specialized`) built counts reach 0 after
work was queued. After the mutex is released it calls each
`IShader_variant_listener` (`add_listener()` / `remove_listener()`) with
one `Shader_variant_change` per entry whose draw shader changed. Its `kind`
is `switched` (`stages` and `stand_in` name the draw shader now) or
`dropped` (the entry has no draw shader until its next resolution: a holder
releases it and resolves the key again).

Applying a path:

- `generic_only`: the queued entries return to `unbuilt` and every
  published entry returns to its stand-in (state `built`, the specialized
  object kept); running builds end into `built`.
- `generic_then_specialized`: kept `built` entries publish by the switch
  limit, and `unbuilt` entries that have need are queued.
- `specialized_only`: the queue empties, the running builds are awaited and
  every `built` entry publishes. Every other entry of a generic key that is
  not published gets a `dropped` change; it builds its specialized variant
  synchronously at its next resolution.

## Background builds

The owner gives the cache an executor and a concurrency, at least 1, with
`set_build_executor()`; without one, or on a device without worker
contexts, nothing is queued and every entry of a generic path keeps its
stand-in. Setting the executor on `generic_then_specialized` queues the
`unbuilt` entries that have need, as applying that path does, so entries
resolved before it build too. At most `concurrency` build tasks run, spawned on the executor by
`frame_boundary()` while the start list is not empty. A task takes the head
of the start list under the mutex, builds outside it, and takes the next
until the start list is empty, so a free slot does not wait for a frame
boundary. No per-frame rule holds a build back: the workers' lowered
priority, the concurrency and the switch limit (default 64) keep the main
loop tick within the R18 budget at every concurrency measured
([plans/shader_variant_fast_start.md](../plans/shader_variant_fast_start.md) "Concurrency and default path").

A build of an entry, on a worker holding a `Scoped_worker_context`:

1. reads the entry's source generation;
2. builds the specialized shader stages (SPIR-V through `Spirv_cache`, then
   the shader object) and logs `Shader_variant_cache miss: compiling new
   specialized variant (key <hash>)`;
3. creates, with `Base_render_pipeline::create_pipeline_like()`, the
   pipeline of every pipeline use of its generic entry that applies to its
   key (`Shader_variant_pipeline_use::applies_to()`), so the first draw
   after the switch finds that object. Just
   before each creation it checks under the mutex that the use is still
   recorded and marks its `Base_render_pipeline` in build; a use removed by
   a destroyed base is skipped;
4. under the mutex: with the generation unchanged it stores the stages and
   sets `built`; with a changed generation it discards them (kept on the
   retired list, since pipelines were made from their address) and queues
   the entry again; a failed build sets `failed` and logs one warning with
   `Shader_key::describe()`.

The cache is an `IRender_pipeline_observer` of the device from the first
frame boundary that applies a generic path. A pipeline created with the
stages of a generic shader, or of a built specialized variant, records a
pipeline use (`Shader_variant_pipeline_use`: the `Base_render_pipeline`,
the create info without its stages, its `Shader_variant_use_blend`) on the
generic entry, unique by the hash of those. The blend class comes from the
state the pipeline was created on, since one generic shader draws every
blending class while the blending mode is run-time: `any` where the base
pipeline fixes the color blend state (the use applies to every key),
otherwise `blended` when the state blends (translucent keys) and
`unblended` when it does not (opaque and alpha-tested keys). A renderer that
draws a key with a state its class does not predict (a translucent key
through a base without a blend state of its own, unblended) gets that
pipeline at the first draw after the switch. A state first used after
an entry was built creates its pipeline at the first draw, as under
`specialized_only`; a draw-list draw creates the pipelines it misses
together (`doc/erhe/draw_list_renderer.md` "First-draw pipelines"). A destroyed `Base_render_pipeline` removes its uses,
after a pipeline creation on it in progress has finished; it does not wait
for a shader compile, and from the start of its wait no build begins
another pipeline on that base (a generic's pipeline work stops there and is
queued again), so it waits for one pipeline creation at most. The create
info's state pointers (color blend, vertex input, vertex format) refer to
objects that outlive the pipeline, as for the pipeline's own variants.

`stop_builds()` empties the queue, waits for the running tasks and starts
no build after; the destructor calls it. `wait_for_builds()` waits for the
running tasks and keeps the queue.

A specialized variant built in the background is not registered with the
`Shader_monitor` for reload in place; its sources are watched instead
("Hot reload + invalidation"). Generic shaders are registered, like
synchronously built variants.

## Observation

Every read takes the cache mutex and is callable from any thread; the two
walks are cold paths.

- `get_counts()` returns `queued`, `building`, `built`, `published`,
  `failed`, the generic shader count and the count of entries drawing a
  stand-in (0 on `specialized_only`).
- `get_state(variant)` returns the state of one entry, `get_status(variant)`
  its state and the shader its draws use (`Shader_variant_draw`):
  `specialized`, `generic` (the stand-in), `error` (the generic shader failed
  to build) or `none` (no draw shader until its next resolution).
- `for_each_variant(need_report, visitor)` reports one `Shader_variant_info`
  per entry: the entry, its key and vertex format, the key hash, the generic
  key hash (absent for an entry without a generic shader), the status, the
  need ("Build queue") and the build time of its specialized variant. The
  need reads the draw stamps the render phase writes, so
  `Shader_variant_need_report::evaluate` is for a caller that runs while no
  render phase does; `omit` leaves the need out.
- `for_each_generic(visitor)` reports one `Shader_variant_generic_info` per
  generic entry: its key, vertex format and key hash, whether it built, the
  number of its entries and its pipeline uses ("Background builds").
- `get_variant_defines(key, vertex_format)` returns the defines that identify
  a key's program to the device's shader program observer.

A visitor runs under the cache mutex and calls nothing of the cache.

In the editor, MCP `get_shader_variants`
(`doc/agents/mcp_server_usage.md`) returns the counts, both walks and the
axis table, and the Shader Variants window (`doc/editor/editor.md` "Shader
variant browser") shows the counts and, per program of the cache, the Path
and State columns. `get_async_status` carries the queue as the owner
`shader_variants` ("Editor wiring").

## Editor wiring

`Shader_variant_service` (`src/editor/renderers/shader_variant_service.{hpp,cpp}`,
owned by `Editor`, published as `App_context::shader_variant_service`) drives
the editor's cache. `Editor` constructs it right after the cache, before
`Programs` and anything else that resolves a key, and destroys it before the
cache. The constructor, on the main thread:

1. gives the cache the background executor with `set_build_executor()`, at
   the concurrency of `threading.shader_variant_build_count` (0 or less, or
   more than the executor's workers, is one per worker; the default 0), and
   the switch limit of `threading.shader_variant_switch_limit` with
   `set_switch_limit()` (0 or less is no limit; the default 64). Both are
   read at startup and logged in its `Shader variants: path ...` line;
2. sets the path of `Editor_settings_config::shader_variant_path`, after the
   executor, so the entries the prewarm resolves are queued as they are made.
   The setting's default `backend_default` resolves in
   `resolve_shader_variant_path()` (`shader_variant_service.cpp`) to
   `generic_then_specialized` on Vulkan and Metal 4 and to `specialized_only`
   on OpenGL and Metal; `config/editor/openxr_editor_settings.json` (Quest)
   stores `specialized_only`;
3. calls `frame_boundary()` once, which applies the path before
   `prewarm_all()` walks, so the walk builds for that path.

A scene whose content becomes ready after init gets its own walk,
`prewarm_scene()`, on the path in effect then (`doc/editor/prewarm.md`
"Scene walk").

It calls `reset_walk_needs()` at a `close_scene` message and at a
`graphics_settings` message of a preset edit (`Graphics_preset_change::edit`)
that changed a field entering `Color_pass_environment`
(`Graphics_preset_environment_change::changed`), since both change what the
prewarm's need walk would find. `Graphics_settings::apply_preset()` sets that
flag at the edit, with `differ_in_color_pass_environment()` of the old and the
new preset; the startup selection is the preset the walk ran with.

`Editor::kick_frame()` calls `Shader_variant_service::frame_boundary()` on
the main thread after the join of the previous frame and after
`Shader_monitor::update_once_per_frame()`, before the kick, so no render
phase runs, the watch callbacks of a reload are already applied, and the
switched variants are in place for the frame kicked next. It passes the
device frame index (`Device::get_frame_index()`, the index the draw stamps
use). A frame with nothing to
do costs the cache's early-out.

`set_path()` stores the path; the next frame boundary applies it. The
Settings window's Graphics group row "Shader Variant Path" shows the stored
setting while it resolves to the path of the latest `set_path()`, else that
path, and, at an edit, writes `Editor_settings_config::shader_variant_path`
and calls `set_path()` with the resolved path. MCP `set_graphics_settings`
`shader_variant_path` (`backend_default` included) calls `set_path()` for
the session and leaves the stored value.

The service owns the `Background_work_owner` `shader_variants`: `queued` and
`running` are the cache's `queued` and `building` counts, and `ready` its
`built` count except on `generic_only`, where built entries wait for no
publish. `get_async_status` `background_idle` therefore covers the queue.

At shutdown `~Editor` calls `Shader_variant_service::stop_builds()` with the
other owners of pending background work, before it waits for the executors
and before `Mesh_memory` and `Program_interface` are destroyed, since a
build reads both.

## Hot reload + invalidation

Cached entries are owned by `Shader_variant_cache` for the editor's
lifetime. Generic shaders and the specialized variants built synchronously
(every variant under `specialized_only`) register with `Shader_monitor`, so
a saved edit to `standard.{vert,frag}` or an include reloads them in place
in `update_once_per_frame()`; the cached `Reloadable_shader_stages*` stays
stable across reloads. They register with `Shader_reload_errors::log`: a
reload that fails captures its shader errors into the monitor's
`Shader reload FAIL` warning instead of the device's callback, and leaves
the stages invalid (drawing nothing) until an edit fixes them.
A reload raises `Shader_stages::get_reload_serial()`, which is part of the
key of the `Render_pipeline` variants in each `Base_render_pipeline`, so the
next draw makes a pipeline of the new modules.
`Shader_monitor::update_once_per_frame` also calls
`Device::clear_render_pipeline_cache()` after any reload, for the caches of
the backends that key by the state itself.

A specialized variant built in the background is rebuilt, not reloaded:

- The cache holds one `Shader_monitor::add_watch()` watch per distinct
  dependency path set (`Shader_variant_watch`). A generic shader adds its
  path set when it is built, and the watch covers every entry standing in on
  it, including a first build in flight. A background build adds the entry
  to the watch of the paths it read, unless that watch already covers the
  entry's generic shader. A failed build keeps its paths, so an edit that
  fixes the source queues the entry again. Each watch is registered once,
  by the thread that created it, outside the cache mutex; the destructor
  removes the watches.
- The watch callback runs on the main thread inside
  `update_once_per_frame()`, after the generic shaders of the changed files
  have reloaded. Under the cache mutex it raises the source generation of
  each covered entry that is not reloaded in place, and lists it as stale.
  A covered generic shader whose build failed (not registered with the
  monitor) is listed for a rebuild: the next `frame_boundary()` builds it
  synchronously, registers it as a first build does, and on a generic path
  gives each entry of it that is not published a `switched` change naming
  the new generic shader. A failed rebuild logs the error line again and
  waits for the next change.
- The next `frame_boundary()` (`kick_frame()` runs it after the monitor's
  update) applies the stale list after a pending path and before
  publishing: a `published` entry returns to its stand-in (a `switched`
  change naming the generic shader; on `specialized_only` a `dropped`
  change, and the next resolution builds it synchronously), a `built`
  entry leaves the publish list (on `specialized_only` with a `dropped`
  change, since its holders are on the stand-in), a `failed` entry returns
  to `unbuilt` (with a `dropped` change when it has no generic shader or on
  `specialized_only`, since its holders draw nothing); each is then queued
  again. A `queued` entry stays queued and its build reads
  the new sources. A `building` entry ends by "Background builds" step 4:
  its raised generation discards the result and queues it again.
- The replaced specialized object is invalidated (its shader modules are
  freed) and moved to a retired list freed by the cache's destructor: its
  address is part of the key of the `Render_pipeline` variants made from
  it, so the address stays unused. The rebuild makes a new object.

A change is measured from the write time each build read a file at
(`doc/erhe/graphics.md` "Shader monitor baselines"), so a save during or after
a build is detected however late the build is registered. A build that uses a
watch another build registered gives the monitor its reads with `note_reads()`;
while that watch is still being registered it holds them
(`Shader_variant_watch`), and the registering thread notes them.

Runtime material edits do not need a per-edit invalidation hook.
`bucket_primitives()` re-derives the `Shader_key` from the live
`Material_data` every frame, so flipping an axis (adding a texture
sampler, switching BxDF model, toggling circular brushed metal) just
routes the affected bucket to a different cache entry on the next
frame -- compiled on first use, hit thereafter. Old entries remain
correct for their (old) keys and may be reused by other materials.

For this to be visible, `Base_render_pipeline::get_pipeline_for` must
key its `Render_pipeline` variants by the full
`(shader_stages, vertex_input, vertex_format, render-pass format)`
tuple, not by render-pass format alone. `hash_format_key()` in
`render_pipeline.cpp` folds the three pointers in. Before that fix,
the first shader variant to draw under a given Base_render_pipeline +
format would lock its pipeline into the cache and every later variant
that hashed to the same format would render with the wrong shader --
which made material edits appear to do nothing.

## Future work

- [plans/shader_variant_fast_start.md](../plans/shader_variant_fast_start.md):
  generic shaders for a fast start, specialized variants built in the background.
- [plans/shader_fp16.md](../plans/shader_fp16.md): switchable fp16 paths
  through the standard shader, each with a boundary statement and a gate.
- [plans/quest_fragment_shader.md](../plans/quest_fragment_shader.md): the
  mobile shading variant for the headset (mobile shadow bias axis value,
  identity texture transform axis, the mobile fp16 bit).
- [plans/detail_blend_weight.md](../plans/detail_blend_weight.md): consumers
  of the detail weight beyond its debug mode.
