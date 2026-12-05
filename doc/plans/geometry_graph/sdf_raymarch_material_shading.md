# Material shading of the raymarched SDF (lights, shadows, graph materials)

Status: in progress

Written 2026-12-05; the user ruled on O1 - O7 the same day ("Rulings").
Every unit is built and committed on branch `game` (not pushed): M1
615dc8ec4, M2 abe539e5b, G1 eb3a5a0bc, M3 436b359db, G2 43402901b, C1
61200eef6, K1 fixes 9fa1b2e44, C2 dcb34b0e6,
E1 5af2e812e, C3 09af08273, E2 91573ba89, K2 fixes c24c4d813. All five
blocks the variant displaces are storage blocks, so the SDF blocks are
read-only storage blocks too (`doc/erhe/shader_variants.md` "SDF
raymarch"). What remains is in "State".

This plan extends the "Viewport preview" paragraph of
`doc/editor/geometry_nodes.md`, `doc/erhe/shader_variants.md`,
`doc/erhe/shadows.md` and the "GLSL emitter" section of `doc/erhe/sdf.md`.
It makes the function an `sdf_raymarch` node shows in the viewports shade
as a scene mesh does: with `erhe::primitive::Material`s that come from
geometry graph nodes, lit by the scene's lights, receiving and casting
shadows. It builds the `sdf3d_color` node of phase 9 of
`doc/plans/geometry_graph/sdf3d.md`; the mesh half of that phase (D9
there, material ids on the mesh) stays in that plan.

## Open decisions

Each has a recommendation. "Rulings" holds the user's answers, and the
plan below is written for them: O4 was ruled differently from its
recommendation (R4, D18).

- **O1 Which node.** The request names "SDF Rasterize". `sdf_rasterize`
  (S1) samples a function into a grid on the CPU and draws nothing; the
  node that draws a function is `sdf_raymarch`. Recommendation: this plan
  shades the `sdf_raymarch` viewport draw. The other reading - materials by
  id on the mesh that `sdf_rasterize` -> `sdf_mesh` -> output produces - is
  D9 of `doc/plans/geometry_graph/sdf3d.md` and is a different plan; that
  mesh already shades with the output node's one material.
- **O2 How several materials reach the sink.** (a) `sdf_raymarch` gets
  eight single-link material pins, `material 0` .. `material 7`; the id a
  function returns (S3) selects the pin. (b) One multi-link material pin,
  the link order giving the ids. (c) A node that binds a material to a
  subtree (function and material in, function out), so the user never sees
  an id. Recommendation: (a). A pin slot is saved with its link and does
  not depend on the order links were made in, which (b) does; (c) needs
  the function payload to carry a material table through every function
  node and is listed under "Later".
- **O3 Shadow casting.** Recommendation: the SDF receives shadows from
  every light type and casts into the directional, spot and point maps of
  the depth technique (phases 3 and 4). It casts nothing into the maps of
  the distance technique and the tint maps of transparent shadows (no
  committed preset enables the first; "Later"). The alternative, receiving
  only, drops units C1 - C3 and leaves the shape without a shadow on the
  ground and on itself.
- **O4 Textures.** An SDF surface has no texture coordinates.
  Recommendation: the first version shades with the material's constants
  (base color, metallic, roughness, reflectance, emissive, the BxDF model
  and its parameters) and forces the texture, detail blend, layer and macro
  variation axes off (D4). Triplanar or texgen sampling is under "Later".
- **O5 Light loops.** Under `Light_shading::loops` every light partition
  is its own variant set, so adding, removing or retyping a light compiles
  each drawn SDF function's lit program again (seconds for a grid tree),
  and the shape is absent until it is built (D6). Recommendation: accept it
  for the first version; E1 measures the compile time and reports it. The
  alternative shades SDF draws clustered in every mode, which needs the
  cluster lists built whenever an SDF draw exists.
- **O6 The unlit viewport form.** Recommendation: remove it
  (`sdf_raymarch_viewport.{vert,frag}`, its blocks and layouts) when the
  lit form lands, so the viewport has one path. The node thumbnails keep
  their own shader and its headlight shading.
- **O7 Materials of different shading models on one sink.** One draw is
  one program. Recommendation: the program's material axes come from
  `material 0` (D4); a linked material whose BxDF model differs shades
  with that model and the node shows a warning that names both.

## Rulings

The user ruled on 2026-12-05: "O1: SDF Raymarch. O2 ok. O3 ok. O4 prepare
for textures landing soon after, can derive texcoord from position as
placeholder. O5 ok. O6 ok for now O7 ok for now."

- R1 (O1) "SDF Raymarch": the plan shades the `sdf_raymarch` viewport draw.
- R2 (O2) "ok": eight single-link material pins, selected by the id.
- R3 (O3) "ok": receive from every light type; cast into the directional,
  spot and point maps of the depth technique.
- R4 (O4) "prepare for textures landing soon after, can derive texcoord
  from position as placeholder": the recommendation (constants only, the
  texture axes forced off) is replaced. The variant computes a texture
  coordinate and its gradients from the hit and the material texture
  fetches run with them, in this plan's units (D18, D4).
- R5 (O5) "ok": a light partition change compiles the lit programs again;
  E1 measures it.
- R6 (O6) "ok for now": the unlit viewport form is removed. The alternative
  stays reachable: `git show` of E1's parent holds the two shader files,
  and a shading mode on the node would be one more form of D6.
- R7 (O7) "ok for now": the BxDF model of `material 0` shades every
  material of the sink, with a warning. The alternative (one draw per
  shading model, the function marched once per model) is under "Later".

The user added on 2026-12-05: "Editor controller ray needs SDF raymarched
rendering to be picked via ID renderer".

- R8: the id pass draws the SDF, so the pointer and controller rays hover
  and pick it (D19, unit P1). The selection outline stays under "Later".

## Source facts

Read from the erhe tree at `2a78c2076`.

- S1 `sdf_rasterize` (`nodes/sdf_rasterize_node.cpp`) outputs an
  `erhe::voxel::Grid` and a `clipped` bool. `sdf_raymarch`
  (`nodes/sdf_raymarch_node.cpp`) is the sink that publishes a function to
  its `Graph_mesh`; `Sdf_raymarch_renderer::render_viewport()` draws it.
  Its fragment shader (`res/editor/shaders/sdf_raymarch_viewport.frag`)
  colors a hit with an 8-entry palette indexed by the id, times
  `0.25 + 0.75 * max(dot(n, -rd), 0)`: no material, no scene light.
- S2 `Geometry_payload` has the alternative
  `std::shared_ptr<erhe::primitive::Material>` on pin key
  `Geometry_pin_key::material` (8), with a pin color, and no node has a
  pin of that key. `Geometry_output_node` picks its material with an
  `Asset_reference` (`material_imgui()`, `resolve_reference()`, saved by
  name in `write_parameters()`), resolved on the main thread.
- S3 Every emitted node function returns `vec2(distance, id)` and
  `evaluate()` fills `ids`. Only the exemplar shapes of
  `sdf_descriptor.cpp` set an id other than 0; `sdf3d_color` is in no
  descriptor table. Booleans pass the id of the operand that gives the
  distance (`doc/erhe/sdf.md`).
- S4 `standard.frag` `main()` reads its surface from varyings that are
  globals (`v_position`, `v_view_relative_position`,
  `v_position_rounding`, `v_N`, `v_T`, `v_B`, `v_texcoord_0` ..,
  `v_material_index`); an absent varying is a `const` global of the same
  name. The light loops (both `Light_shading` forms), the shadow lookups
  of the three light types, DDGI, the debug modes and the output transform
  all follow in `main()` and `erhe_light.glsl`.
- S5 What the lit path takes from the rasterizer besides varyings:
  `gl_FrontFacing` (normal flip, leaf and thickness paths), screen
  derivatives in `get_receiver_geometric_normal()` (`erhe_light.glsl`, not
  under `ERHE_SHADOW_NORMAL_OFFSET`), in the specular anti-aliasing kernel
  (`dFdx(N)`) and in every texture, layer, detail and macro path. The
  shadow caster variants `VARIANT_SHADOW_DISTANCE` and
  `VARIANT_SHADOW_CUBE` take derivatives of the caster position.
- S6 `Forward_renderer::draw_primitives()` draws without vertex input
  (sky, grid) after binding the camera, light, shadow, lightmap, DDGI and
  material resources; `Scene_pass_resources::begin_pass()` /
  `end_pass()` is that prologue as a public pair.
- S7 `Program_interface::make_prototype()` adds every block and the
  bind group layout and loads `<name>.vert` / `.frag` by name.
  `Shader_variant_cache` is keyed by `Shader_key` alone. The environment
  axes of a key (light partition, shadow filter, bias, technique, depth
  bits, specular anti-aliasing, fp16, multiview, shadow tint, DDGI,
  lightmap) are set inline by each renderer
  (`forward_renderer.cpp`, the draw-list color path, the prewarm).
- S8 Buffer bindings 0 - 13 of the standard layout are taken
  (`buffer_binding_points.hpp`); 13 is shared by two blocks that no
  program declares together, and on Metal no further buffer index is free
  (13 - 15 belong to ray queries, 16 up to vertex buffers). The cube
  instance (5), cube control (6) and joint (7) entries are vertex stage
  only, the glyph entry (8) fragment only.
- S9 `Sdf_raymarch_renderer` declares its own blocks at bindings 0 - 2
  under its own layouts, keys programs by source hash, and builds the
  viewport pipeline variants per render pass format and front face flip on
  workers or on a draw's request (`doc/editor/geometry_nodes.md` "Viewport
  preview").
- S10 `Material_set` takes the materials of an object that is not a mesh
  (`sync_object_materials(object_key, materials)`,
  `release_object_materials()`), and `get_slot(material)` gives the slot.
- S11 `Shadow_renderer` (`erhe::scene_renderer`) draws its passes from
  draw lists or buckets, takes the casters' bounds for the directional fit
  from meshes, and keeps a pass in `Shadow_map_cache` while its
  configuration and the draw-list content it reaches are unchanged
  (`doc/erhe/shadows.md` "Shadow map cache"). The editor reaches it from
  `Shadow_render_node`.
- S12 The reserved-name rule of the emitter makes a host shader prefix
  its globals with `sdf_host_`; the globals of `standard.frag` and its
  includes carry no such prefix, and the emitted library functions keep
  their Material Maker names.
- S13 The "SDF raymarch" composition pass runs after the opaque and
  alpha-tested fills and draws single-view contexts only.
- S14 On this Mac: `build_xcode_metal_headless` (editor, CPU suites),
  `build_xcode_metal` (GPU suites; the headless trees build none),
  `build_xcode_metal4`, `build_xcode_metal4_headless`,
  `build_xcode_vulkan` (MoltenVK, or KosmicKrisp by `VK_DRIVER_FILES`),
  `build_xcode_none`. OpenGL does not exist on Apple platforms.

## Decisions

### Shading

**D1 The lit draw is a variant of the standard shader.** `Shader_bool`
gains `VARIANT_SDF_RAYMARCH` (`ERHE_VARIANT_SDF_RAYMARCH`). Under it:

- `standard.vert` takes no vertex input and emits the 36 box vertices of
  today's `sdf_raymarch_viewport.vert` from `gl_VertexID`;
- `standard.frag` includes the new `res/shaders/erhe_sdf_raymarch.glsl`,
  which declares the surface inputs of S4 as plain (non-const) globals in
  place of the `in` declarations and defines
  `void erhe_sdf_raymarch_surface()`: the march of today's
  `sdf_raymarch_viewport.frag` (box and near plane entry, the shrunk box,
  the step budget, discard on a miss, `gl_FragDepth`, the six-tap normal in
  one loop), which then fills those globals (D2). `main()` calls it first;
  everything after it is the existing lit code.

The fragment stage is a string source: the emitted source (which defines
`sdf_map`), then `#include "standard.frag"`. Reason: one implementation of
lights, shadows, DDGI, debug modes and the output transform; every
environment axis applies to the SDF with no second copy to keep in step.
Every line this adds to `standard.{vert,frag}` and `erhe_light.glsl` sits
under `ERHE_VARIANT_SDF_RAYMARCH`, except the macro substitutions of D3, so
a key without the axis preprocesses to the source it has today.

**D2 What the march gives the lit code.** With `t` the hit distance along
the world ray from the camera position (or from the near plane for an
orthographic camera):

| Global | Value |
|---|---|
| `v_view_relative_position` | the hit relative to the camera position, computed from the ray, not by subtracting world positions |
| `v_position` | the world hit, `vec4(.., 1)` |
| `v_position_rounding` | the hit tolerance of the march plus the caster forms' at the box diagonal, in world units (`epsilon * ((1 + t) + (1 + extent))` times the node's largest scale), which the shadow bias reads as the receiver's position error |
| `v_N` | the unit world normal: the local gradient through the node's normal matrix; `-rd` on a near plane cap, as today |
| `v_T`, `v_B` | the world directions of the texture coordinate's u and v axes, made orthonormal to `v_N` (D18), so a normal map turns with its texture |
| `v_texcoord_0`, `v_texcoord_1` | the placeholder coordinate of D18 |
| `v_color`, the rest | the constants an absent varying has |
| `v_material_index` | `material_slots[clamp(int(round(id)), 0, 7)]` of the draw block (D5) |

**D3 No rasterizer input of the box reaches the lit code.** The box is
drawn by its back faces, so `gl_FrontFacing` is false for every fragment.
The lit code reads the macro `ERHE_FRONT_FACING`, which is `true` under the
variant and `gl_FrontFacing` otherwise. A value computed after the march
has no defined screen derivative (the march loop and its discard are
non-uniform control flow), so under the variant
`get_receiver_geometric_normal()` returns the SDF normal with the normal
error of the six-tap gradient, the caster variants of phase 4 take
their caster plane from the SDF normal too, and a material texture fetch
takes the explicit gradients of D18.

**D4 The key of a lit SDF draw.** `erhe::scene_renderer` gains

```
[[nodiscard]] auto make_sdf_raymarch_key(const Shader_key& environment_key, std::span<const erhe::primitive::Material* const> materials) -> Shader_key;
```

It derives `materials[0]` over the environment key for the BxDF model and
the material flags (R7), sets `VARIANT_SDF_RAYMARCH`, and then sets the
five texture axes itself (`USE_BASE_COLOR_TEXTURE`,
`USE_METALLIC_ROUGHNESS_TEXTURE`, `USE_NORMAL_TEXTURE`,
`USE_OCCLUSION_TEXTURE`, `USE_EMISSION_TEXTURE`): an axis is on when any
of the materials has that slot bound, whatever the vertex format gates of
`derive()` say, since the variant supplies the coordinate and the frame
(D18). A material without a slot samples white through its unbound handle
(`sample_texture`), which is neutral for four of the slots; D18 states the
normal slot. `IDENTITY_TEXTURE_TRANSFORM` is on only when it holds for
every bound sampler of every material. Forced off: `USE_DETAIL_BLEND*`,
`USE_LAYER_*`, `USE_MACRO_VARIATION`, `USE_LIGHTMAP_SAMPLING`,
`SOLID_WIREFRAME`, the tangent and terrain texgen axes, and
`SPECULAR_ANTI_ALIASING` 0 (D3). The draw is opaque: a material's blending
mode and alpha are not read. The environment key comes from one function
(D7), the same one the fill passes call, so an SDF draw and a mesh draw of
one pass differ in the material and mesh axes only. A texture bound to or
removed from a linked material changes the key, which is a miss of D6.

### Interface

**D5 Blocks and bindings.** The variant declares three blocks of its own:

- `sdf_parameters` (storage, read-only, `vec4 slots[256]`);
- `sdf_draw` (storage, read-only): `mat4 clip_from_local`, `mat4 local_from_clip`
  (D18), `mat4 world_from_local`,
  `mat4 normal_from_local` (inverse transpose, padded), `vec4
  camera_local`, `vec4 box_min_step`, `vec4 box_max_shrink`, `vec4
  depth_mode` (x: depth range, y: reverse depth, z: step budget, w: the
  node's largest scale), `uvec4 material_slots[2]`; laid out by
  `doc/erhe/gpu_coding_rules.md`;
- `sdf_buffer` (storage, read-only, `uint words[]`), only for a program
  with buffer data.

They take binding points of blocks the variant does not declare
(primitive 3, cube instance 5, cube control 6, joint 7, glyph 8), by the
precedent of binding 13 (S8): `make_prototype()` leaves the displaced
blocks out when the key has the axis, and the layout entries used gain the
fragment stage. G1 picks the three points so that each entry's binding
type (uniform or storage) is the block's on every backend; when no
assignment does, G1 stops and reports the table. The constants live in
`buffer_binding_points.hpp`.

**D6 Program cache and compile.** The lit viewport program of a function
is keyed by (source hash, `Shader_key`). `Sdf_raymarch_renderer` keeps the
entries (whole, immutable, never evicted, under `m_cache_mutex`, as the
viewport entries are today) and builds one with
`Program_interface::make_prototype()`, which takes the stages a caller
already put into `create_info.shaders` and loads by name only when that
list is empty. The key is known at the draw, so a miss follows the
existing pending-variant path: the draw is skipped, the key (source hash,
shader key, format, flip) joins the pending list, and one task on the
executor builds the program and its pipeline. The evaluation run prebuilds
a new source for every shader key the viewport pass drew SDFs with (a list
under the mutex, as the formats are), so a parameter or topology edit
draws when its run finishes. `get_async_status` and `render_scene_image`
count these as they count pipeline variants today.

**D7 One environment key function.** `erhe::scene_renderer` gains

```
class Color_pass_environment; // the inputs S7 lists, values only
[[nodiscard]] auto make_environment_key(const Color_pass_environment& environment) -> Shader_key;
```

and the renderers that set those axes inline (S7) call it. The scout of G1
settles the member list from the three call sites.

### Graph

**D8 Nodes.**

- `sdf3d_color` (erhe::sdf descriptor, group "Material id"): one function
  input, one int parameter `id` in [0, 7]; the distance, bounds, exactness
  and Lipschitz bound are the child's, the id is the parameter (a slot, so
  an edit keeps the source hash).
- `material` (editor node, palette category "Values"): one material
  output. Its parameter is a material reference picked and saved as the
  output node's is; the picker, the resolve and the JSON of
  `Geometry_output_node` (S2) move into one class,
  `Material_reference_parameter`, that both nodes hold. The material is
  resolved on the main thread before the run starts, as the external-item
  sources capture theirs.
- `sdf_raymarch` gains eight single-link input pins of key `material`,
  `material 0` .. `material 7`, after its function pin (O2).

**D9 From the pins to the draw.** `Sdf_raymarch_node::evaluate()` reads
the eight payloads; an unlinked pin takes the material of pin 0, and with
pin 0 unlinked the scene's default material at apply time (as the output
node's material falls back). `Sdf_raymarch_source` gains
`std::array<std::shared_ptr<erhe::primitive::Material>, 8> materials`.
`Geometry_graph_mesh_system::apply_sdf_raymarch()` (on a revision change,
main thread) registers each entry's materials in the scene's
`Material_set` under the entry's object key (S10), stores the eight slots
in the entry, and releases them when the entry drops its sources.
`Sdf_raymarch_draw` carries the slots and the eight material pointers (for
D4).
A material edit reaches the image through the material buffer with no
graph run; a change of its BxDF model changes the draw's key, which is a
miss of D6. The node's `get_warnings()` reports O7's case and
`get_geometry_graph` reports the eight material names.

### Draw

**D10 The viewport pass.** `Sdf_raymarch_composition_pass::render()` keeps
its place (S13). `render_viewport()` begins the scene pass resources with
the parameters the content fill passes give (light projections, material
source, exposure, the view's conventions; the scout of E1 lists them),
then per draw resolves the program of D6, writes `sdf_parameters` and
`sdf_draw` to its ring buffers, binds them and the buffer data, and draws
36 vertices; then ends the pass. Per draw it allocates nothing. The
multiview pass stays without the SDF.

**D11 Passes that do not draw the SDF.** The occlusion
test's occluder set, the PVS bake, the overdraw count, the ray traced
paths (DDGI, radiance cascades, the ray trace renderer, the lightmap
baker) and the node thumbnails stay as they are. "Later" lists them.

### Shadows

**D12 Receiving.** D1 - D3 give it: the SDF hit samples the directional,
spot and point maps through the unchanged receiver code, with either
filter and bias mode, and reads the tint maps as a mesh receiver does.

**D13 Casting: the interface.** `erhe::scene_renderer` gains

```
class IShadow_extra_casters
{
public:
    virtual ~IShadow_extra_casters() noexcept;
    [[nodiscard]] virtual auto get_serial() const -> uint64_t = 0;               // changes when any caster's shape, material set or transform does
    virtual void get_world_bounds(std::vector<erhe::math::Aabb>& out) const = 0; // appended; the caller owns and clears the vector
    [[nodiscard]] virtual auto draw(const Shadow_extra_caster_pass& pass) -> Shadow_extra_caster_result = 0; // complete, or pending when a program was not ready
};
```

`Shadow_extra_caster_pass` holds what one pass has: the encoder, the
render pass, the viewport and scissor, the light's kind, its
`clip_from_world` (2D) or position, face and range (cube), and the depth
convention. `Shadow_renderer::Render_parameters` gains a pointer to one.
`fit()` adds the bounds to the casters it gathers. `draw()` calls
`draw()` inside each depth technique pass after the pass's own casters.
`Shadow_map_cache::Configuration` gains the serial, so a changed serial
forgets every pass, and a pass whose extra casters answered `pending` is
not stored as kept, so it is drawn again next frame. Reason: the cache
and the fit live in the library, the SDF programs in the editor.

**D14 Casting: the programs.** Two more forms of a function, keyed by
source hash and built by D6's path: `VARIANT_SDF_RAYMARCH` with
`VARIANT_DEPTH_ONLY` for a 2D pass (the ray of the light's projection:
parallel for a directional light, through the light position for a spot;
writes `gl_FragDepth`), and with `VARIANT_SHADOW_CUBE` for a cube face
(writes the radial distance the cube path stores, its caster plane from
the SDF normal, D3). The march finds the surface nearest the light, which
is what `cull_back` stores, in every `Shadow_cull_mode`. The editor's
implementation of D13 walks the scene's raymarch entries (those of nodes
that are visible and cast shadows); its serial is bumped where the
entries change: `apply_sdf_raymarch()`, a bound node's transform or
visibility change, and removal.

**D15 Self shadowing.** The SDF receives its own map by D12; the bias
terms take the receiver error from `v_position_rounding` (D2). C3's
acne check is the gate; a bias that the check needs is a term with a
stated bound, added in `erhe_sdf_raymarch.glsl`.

### Picking

**D19 The SDF in the id pass (R8).** A third caster-like form,
`make_sdf_raymarch_id_key()`: `VARIANT_SDF_RAYMARCH` with
`VARIANT_ID_RENDER`, no environment or material axes. The same march
writes `gl_FragDepth`; the fragment writes the draw's one id (no facet
ids). `Id_renderer` draws the frame's `Sdf_raymarch_draw` list after its
meshes, whatever its mesh filter (the raytrace BVH has no SDF shape),
with consecutive ids after the mesh ranges; an `Id_range` names either a
mesh primitive or the SDF's node. `Id_renderer::get()` returns the node
for an SDF range, and `update_hover_with_id_render()` makes a content
entry with `item_weak` set to the node, no mesh, and the position from
the read depth, which `Selection` already takes as the hovered node. The
headset's pick camera draws through the same path. While the id program
is pending the SDF is not in the id pass and a pick passes through it.
`pick_at` reports the node of an entry without a mesh.

### Textures

**D18 A placeholder texture coordinate with analytic gradients (R4).**
`erhe_sdf_raymarch.glsl` holds one function,

```
vec2 erhe_sdf_raymarch_texcoord(vec3 local_position, int axis); // the two coordinates other than axis, in the node's local units
```

and the march calls it with the hit and the dominant axis of the local
normal (the largest absolute component; ties to x, then y). It is the
only place that knows the mapping: the textures that land later replace
this function (triplanar blending calls it three times) and nothing else.
The projection has a seam where the dominant axis changes; that is the
placeholder's known limit.

The gradients are ray differentials, not screen derivatives: the rays
through the fragment's right and upper neighbor pixels (from
`gl_FragCoord` and the draw block's inverse clip transform, which
`sdf_draw` gains as `mat4 local_from_clip`) are intersected with the
tangent plane at the hit, and the differences of
`erhe_sdf_raymarch_texcoord()` at those two points, with the hit's axis,
are `erhe_sdf_texcoord_dx` and `erhe_sdf_texcoord_dy`. Under the variant
`ERHE_SAMPLE_MATERIAL_TEXTURE` expands to the existing
`sample_texture_grad()` with them, and `ERHE_SELECT_TEXCOORD` gives the
placeholder coordinate for every texgen mode. Reason: `textureLod` at
level 0 aliases at a distance, and a screen derivative is undefined here
(D3) and wrong across a silhouette or an axis seam; the tangent plane
differential is defined at every hit and selects the level a mesh with
the same mapping would. A normal texture fetch whose handle is unbound
gives the unperturbed normal under the variant (D4).

### Names

**D16 Reserved names.** The rule of `doc/erhe/sdf.md` "GLSL emitter"
gains: under the lit host the globals of `standard.frag` and its includes
are host names too. The gate is a compile: `Sdf_lit.compiles` builds the
lit variant of every descriptor's test function. A collision is fixed on
erhe's side (the erhe global gets an `erhe_` prefix); the Material Maker
text stays as it is. `erhe_scene_renderer_gpu_tests` links `erhe::sdf` for
it; the library itself does not.

### Backends

**D17 What is checked where.** The change is GLSL in `res/shaders`, the
shared interface and the editor renderer; no backend source changes
unless G1 reports one. On this Mac: Metal 3 (every check), then KosmicKrisp
with validation on and Metal 4 by unit X1 (S14); MoltenVK is no longer
supported (user, 2026-12-05). Native
Vulkan (Linux, Windows) and OpenGL are "Verification open" at the end of
this plan and run on those machines with the final pass list.

## Phases

1. **Graph.** D8, D9 up to the published source (M1 - M3).
2. **Shader.** D7, D5, D1 - D4, D16, and `Sdf_lit.*` (G1, G2).
3. **Lit viewport.** D6, D10, O6, and the `lit` script group (E1, E2).
4. **Shadows cast.** D13, D14, D15 and the `shadows` script group
   (C1 - C3).
5. **Picking.** D19 and the `pick` script group (P1).
6. **Other backends and the final pass** (X1).

A commit that changes the public API of `erhe::sdf` or
`erhe::scene_renderer` adds its `CHANGELOG.md` line.

## Checks

| Check | Where | What |
|---|---|---|
| `Sdf_descriptor.*sdf3d_color*`, `Sdf_glsl_emit.*` | `erhe_sdf_tests` | the id is the parameter, distance and bounds are the child's; an id edit keeps the source hash |
| `*Sdf_glsl.*/sdf3d_color` | `erhe_graphics_gpu_tests` | the GLSL form equals `evaluate()`, ids included |
| `Shader_key.*sdf*` | `erhe_scene_renderer_tests` | the axis and its define; `make_sdf_raymarch_key()`: the texture axes as the union over the materials, the identity transform rule, the forced axes of D4; `make_environment_key()` equals the keys the three former inline sites gave for a table of inputs |
| `Sdf_lit.textured` | `erhe_scene_renderer_gpu_tests` | D18 with a base color texture whose mip levels are distinct flat colors, on an `sdf3d_box`: a face shows the texture at the placeholder scale; the level a pixel shows is the one a mesh box with the same coordinates shows (same camera, near and far); a second material without the texture shades with its constant color; a material with no normal map beside one with a normal map keeps its geometric normal |
| `Sdf_lit.compiles` | `erhe_scene_renderer_gpu_tests` | D16 |
| `Sdf_lit.matches_mesh` | same | an `sdf3d_sphere` and a mesh sphere of the same radius and material under one directional and one point light: mean absolute color difference at most 8 / 255 over the pixels both cover, two pixels inside the silhouette; depth equal within the march tolerance |
| `Sdf_lit.receives_shadow` | same | a mesh caster between a shadow-mapped light and the SDF darkens the pixels its shadow covers and no others (against the same scene with a mesh receiver) |
| `Sdf_lit.material_by_id` | same | two ids, two materials: each region shades with its own slot |
| `Shadow_extra_caster.*` | same | D13 with a stub caster: bounds reach the fit; a pass is kept while the serial stands, redrawn when it changes, and redrawn after `pending` |
| `Sdf_shadow.matches_mesh` | same | the shadow an SDF sphere casts on a plane against a mesh sphere's, for a directional, a spot and a point light: differing shadow pixels at most 2 % of the shadow |
| `--only-materials` | `scripts/sdf_function_verify.py` | below |
| `--only-lit` | same | below |
| `--only-shadows` | same | below |
| `Shader_key.*sdf*id*` | `erhe_scene_renderer_tests` | `make_sdf_raymarch_id_key()`: the two variant axes and nothing of the environment or materials |
| `--only-pick` | `scripts/sdf_function_verify.py` | below |

`materials`: a `material` node round-trips through save and load by name;
`get_geometry_graph` reports the sink's eight names; an unlinked sink
reports the default material; two materials of different BxDF models give
the O7 warning; removing the sink and undoing the removal reports the same
eight names again.

`lit` (each image by `render_scene_image`): 1. an `sdf3d_sphere` on the
sink against a mesh sphere through the output node, same material and
lights: the difference rule of `Sdf_lit.matches_mesh`. 2. Two
`sdf3d_color` subtrees with a red and a blue material: both colors cover
pixels. 3. A base color edit of a linked material changes the image and
adds no evaluation run (counted from the run log lines). 4. Adding a
light changes the image once nothing is pending. 5. A mesh box between
the light and the SDF shadows it. 6. An undone parameter edit gives the
first image again. 7. A grid tree (`sdf_function_from_grid`) draws lit
(OpenVDB builds). 8. A linked material with a base color texture shows
the texture on the SDF (the image differs from the same material without
it, and its mean color lies within 8 / 255 of the texture's mean); binding
the texture adds no evaluation run.

`shadows`: 1. the SDF sphere above a ground plane darkens ground pixels
for a directional, a spot and a point light, each against the same scene
with a mesh sphere (the 2 % rule). 2. Self shadowing: seen close up,
under 0.1 % of the sphere's pixels facing the light (n . l > 0.1) have a
shadow visibility (shader_debug 30) below 0.5.
3. Moving the bound node moves the shadow. 4. With nothing changing,
`scripts/shadow_map_cache_check.py`'s kept-pass condition holds with an
SDF caster in the scene.

`pick` (each by `pick_at` on a viewport showing the scene): 1. the pixel
at the SDF sphere's centre hovers the content slot with the bound node,
its position within 0.01 of the sphere's surface. 2. A pixel beside the
sphere hovers the ground. 3. A mesh box between the camera and the SDF
hovers the box. 4. A pick at the sphere then selects the bound node
(the selection tool's click over MCP). 5. With the bound node hidden the
pixel hovers what is behind it.

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this
section states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| M1 | `sdf3d_color` descriptor (D8), its tests, `doc/erhe/sdf.md` row | S | `sonnet` | - |
| M2 | `Material_reference_parameter` out of `Geometry_output_node`; the `material` node, factory, palette, JSON (D8) | M | `sonnet` | - |
| M3 | Material pins of `sdf_raymarch`, `Sdf_raymarch_source::materials`, `Material_set` membership and slots in the mesh system, warnings, reporting (D9); script group `materials` | M | `opus` | M2 |
| G1 | `VARIANT_SDF_RAYMARCH`, `make_environment_key()` and its three call sites (D7), `make_sdf_raymarch_key()` (D4), `make_prototype()` with caller stages (D6), the three blocks and their bindings (D5); `Shader_key.*sdf*` | M | `opus` | - |
| G2 | `erhe_sdf_raymarch.glsl`, the variant in `standard.{vert,frag}` and `erhe_light.glsl` (D1 - D3), the placeholder coordinate, its gradients and the texture fetches (D18), D16; `Sdf_lit.*` | L | `opus` | G1 |
| E1 | Lit viewport form in `Sdf_raymarch_renderer` and the composition pass (D6, D10), the unlit form removed (O6); cases 1 and 2 of `lit` by hand over MCP | L | `opus` | M3, G2 |
| E2 | Script group `lit` | M | `sonnet` | E1 |
| C1 | `IShadow_extra_casters` in `Shadow_renderer` and `Shadow_map_cache` (D13); `Shadow_extra_caster.*` | L | `opus` | - |
| C2 | Caster variants in the shaders (D14, D3); `Sdf_shadow.matches_mesh` | M | `opus` | G2, C1 |
| C3 | The editor's extra casters over the raymarch entries, serial, pending programs (D14, D15); script group `shadows` | M | `opus` | E1, C2 |
| P1 | The id form of D19 in the shaders, `Sdf_raymarch_renderer`, `Id_renderer`, the hover entry and `pick_at`; `Shader_key.*sdf*id*`; script group `pick` | M | `opus` | C3 |
| X1 | The backend runs of D17; no source change, a report | S | `sonnet` | all |

`sonnet` units are specified down to the interface; when one stops on
something this plan did not foresee, the orchestrator hands the same
brief with the coder's finding to an `opus` coder. G2 states in its report
every existing line of `standard.{vert,frag}` and `erhe_light.glsl` it
changed outside an `ERHE_VARIANT_SDF_RAYMARCH` block.

Lanes (the main clone and `../erhe-worker-a`; at most two coders at
once):

| Step | Lane A (main clone) | Lane B (worker) |
|---|---|---|
| 1 | G1 | M1 |
| 2 | G2 | M2 |
| 3 | C1 | M3 |
| 4 | C2 | E1 |
| 5 | - | E2 |
| 6 | C3 | - |
| 7 | P1 | - |
| 8 | X1 | - |

The files of two units in one step do not overlap: G1, G2, C1 and C2
have `src/erhe/scene_renderer/` and `res/shaders/`; M1 has
`src/erhe/sdf/`; M2, M3, E1 and E2 have `src/editor/`,
`res/editor/shaders/` and the script. C3 runs alone because it meets both
sides. `CHANGELOG.md` and the documents below are written by the
orchestrator at integration from the lines each coder reports.

### Scouts

Before the brief of a unit the orchestrator asks one scout per row and
puts the answer into the brief:

| Unit | Model | Question |
|---|---|---|
| M1 | `haiku` | The descriptor, its registration and its test of one single-child descriptor with one parameter (the exemplar to copy) |
| M3 | `haiku` | Which `Material_set` a scene's mesh system reaches; whether the slot of a material stays the same while a reference holds it; every place a mesh system entry drops its raymarch sources |
| G1 | `sonnet` | The three places the environment axes of S7 are set: the inputs each reads and where they differ |
| G1 | `haiku` | Per backend, the binding type of the primitive, cube instance, cube control, joint and glyph entries, and where Metal maps a GLSL binding to a buffer index |
| G2 | `haiku` | Every use of `gl_FrontFacing`, `dFdx`, `dFdy`, `fwidth`, `ERHE_DFDX` and `ERHE_DFDY` in `standard.frag`, `erhe_light.glsl` and `erhe_bxdf.glsl`, with the preprocessor condition around it; every call of `sample_texture` and `ERHE_SAMPLE_MATERIAL_TEXTURE` in `standard.frag` and the definition of `ERHE_SELECT_TEXCOORD` |
| E1 | `sonnet` | How a content fill pass fills `Base_render_parameters` and its environment in `Composition_pass::render()`: each input and where the pass gets it |
| C1 | `sonnet` | The shape of `Shadow_renderer::fit()` and `draw()`: where caster bounds are gathered, the per-pass loop of the 2D and cube paths, and what `Shadow_map_cache` compares, keeps and stores |
| C3 | `haiku` | Which MCP tool reports the shadow passes drawn and kept in a frame, and what `scripts/shadow_map_cache_check.py` reads |

### Build trees

- Lane B builds `build_xcode_metal_headless` of the worker worktree
  (Debug: `editor`, `erhe_sdf_tests`), configured with
  `CPM_SOURCE_CACHE=<main clone>/.cpm_cache`; the orchestrator starts its
  first full build while it briefs step 1. The worktree's `config/` is
  the committed one, so its editor-driven scripts need no reset.
- Lane A builds `build_xcode_metal` (the GPU test targets) and
  `build_xcode_metal_headless` of the main clone. An editor-driven script
  of the main clone runs from a detached worktree at head with its own
  `ERHE_MCP_PORT`, since `config/editor/` of the main clone holds the
  user's edits (`doc/agents/editor_runs.md`).
- Every run is under `caffeinate -dims` (`doc/agents/macos.md`). A coder
  starts no editor while a user's editor may be running on the same port
  and stops only what it launched.
- A unit that adds a source file runs `cmake <tree>` on the trees it
  builds. At each review checkpoint the orchestrator builds the `editor`
  target of `build_xcode_vulkan`, `build_xcode_metal4` and
  `build_xcode_none` (after `cmake <tree>`), so a break outside Metal 3
  shows before the final pass.
- A validation run uses `build_xcode_vulkan` with the Vulkan environment
  of `memory-bank/local/context.md` and `vulkan_validation_layers` true in
  the run's copy of `config/editor/erhe_graphics.json`.

### Verification

| When | What runs |
|---|---|
| M1 | `erhe_sdf_tests --gtest_filter='*sdf3d_color*:Sdf_glsl_emit.*'`; at integration on the main clone `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/sdf3d_color'` |
| M2 | Over MCP by hand: add a `material` node, set its material, read it back from `get_geometry_graph`, save, load, read again; the output node's material still round-trips (one `geometry_graph_save` / `load` of a graph with an output node) |
| M3 | `scripts/sdf_function_verify.py --only-materials` |
| G1 | `erhe_scene_renderer_tests --gtest_filter='Shader_key.*'`; `erhe_scene_renderer_gpu_tests --gtest_filter='Shadow_gpu*'` once (the fill keys still resolve); the editor builds |
| G2 | `erhe_scene_renderer_gpu_tests --gtest_filter='Sdf_lit.*'`; the orchestrator reads the two images of `Sdf_lit.matches_mesh` once |
| E1 | `scripts/sdf_function_verify.py --only-preview`; cases 1 and 2 of `lit` by hand, the images read by the coder and the orchestrator; the measured compile time of O5 in the report |
| E2 | `scripts/sdf_function_verify.py --only-lit` |
| C1 | `erhe_scene_renderer_gpu_tests --gtest_filter='Shadow_extra_caster.*'`; `scripts/shadow_map_cache_check.py` |
| C2 | `erhe_scene_renderer_gpu_tests --gtest_filter='Sdf_shadow.*'` |
| C3 | `scripts/sdf_function_verify.py --only-shadows`; the orchestrator reads the three images of case 1 once |
| P1 | `erhe_scene_renderer_tests --gtest_filter='Shader_key.*'`; `scripts/sdf_function_verify.py --only-pick`; one hover by hand over MCP in the windowed editor (the orchestrator) |
| X1 | On `build_xcode_vulkan` (KosmicKrisp, validation on; a windowed tree, so the display is on) and on Metal 4 (`build_xcode_metal4` for the GPU tests, `build_xcode_metal4_headless` for the script): `erhe_scene_renderer_gpu_tests --gtest_filter='Sdf_*:Shadow_extra_caster.*'`, `erhe_graphics_gpu_tests --gtest_filter='*Sdf*'`, and `scripts/sdf_function_verify.py` with `--only-lit`, `--only-shadows` and `--only-pick` |
| Final pass (once, after X1) | On Metal 3: `erhe_sdf_tests`, `erhe_scene_renderer_tests`, `erhe_scene_renderer_gpu_tests`, `erhe_graphics_gpu_tests`, `erhe_voxel_tests`, `erhe_voxel_gpu_tests`, every group of `scripts/sdf_function_verify.py`, `scripts/geometry_nodes_smoke_test.py`, `scripts/shadow_verify.py`, `scripts/shadow_tint_verify.py`, `mcp_server_tests`, `ctest -C Debug -L "gpu|editor"`; a build of every target of `build_xcode_metal` (`example`, `hello_swap`, `hextiles` included) and of the `editor` of `build_xcode_none`; `scripts/check_doc_links.py` |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites"), and that an image
tolerance of "Checks" is not retuned to pass: a miss is reported with the
measured value.

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document and re-runs the unit's riskiest check. A Fable reviewer
(a fresh `general-purpose` agent, `model: fable`, medium effort) runs at
three checkpoints only:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| K1 interface and shader | M1 - M3, G1, G2 integrated | `git diff <first parent>..<head> -- src/erhe res/shaders src/editor/geometry_graph`; S4 - S8, S12, D1 - D9, D16 | Does a key without the axis preprocess to its former source? Is any rasterizer input of the box (front facing, a derivative, an interpolated varying) still read under the variant? Does every material texture fetch of the variant take D18's gradients, and is the mapping in one function? `make_sdf_raymarch_key()` against a material without a slot another one binds. The `sdf_draw` layout against std140; the binding reuse on Vulkan, Metal and OpenGL as far as the source shows; `make_environment_key()` against each former site; material membership lifetime against undo, node removal and scene close; the reserved names |
| K2 lit viewport | E1, E2 integrated | `git diff <K1 head>..<head> -- src/editor res scripts`; S6, S9, S13, D6, D10, D11 | Anything built or looked up per frame that a change could drive; allocations on the draw path; the program cache and the pending list against two keys of one source, shutdown and a failed build; the pass prologue against what a fill pass binds; what `render_scene_image` returns while a program is pending; whether `lit` can pass with the unlit shading |
| K3 shadows, before X1 | C1 - C3 integrated | `git diff <K2 head>..<head>`, and `git diff <first parent>..<head> --stat` with the files it picks; S11, D12 - D15 | Can a kept pass hold a stale or missing SDF caster (serial sites, `pending`, a format first met)? The fit with SDF bounds only; the cube face path against `doc/erhe/point_light_shadows.md` "The per-face coordinate flip"; depth conventions and reverse depth in the caster march; cost when no SDF exists (the mesh-only frame is unchanged); `AGENTS.md` rules across the series; anything this plan states that the code does not do |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The
orchestrator turns blocking findings into fix units for the coder that
owns the code and does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. It copies the
unit's row, the D sections the row names with the S facts they cite, the
unit's rows of "Checks" and "Verification", and the scout's answer. For a
`sonnet` unit it also names the exemplar to follow: the descriptor the M1
scout found (M1), `Geometry_output_node` and `Mesh_torus_node` (M2),
`run_preview` and `run_grids` of the script (E2).

### Documents at integration

`doc/editor/geometry_nodes.md` ("Node types": `material`, the sink's
pins; "Viewport preview": the lit form, D6, D9 - D11, the casters;
"Verification": the three groups), `doc/erhe/sdf.md` (`sdf3d_color`, D16),
`doc/erhe/shader_variants.md` (the axis, D4, D5), `doc/erhe/scene_renderer.md`
(D7, the prototype with caller stages), `doc/erhe/shadows.md` (D13, D14),
`doc/plans/geometry_graph/sdf3d.md` (phase 9 keeps D9 only). This plan
keeps what is left.

### State

K3 fixes 21311de20 and P1 19935954a are built; the user hovered and
picked the SDF in the windowed editor on 2026-12-05 ("Hover and picking
works fine"). X1 passed on 2026-12-05: KosmicKrisp with validation on
(GPU tests 10/10 and 38/38, the `lit`, `shadows` and `pick` groups 72/72,
validation warnings only: best-practice barrier and present-mode notes and
unconsumed shader outputs, no errors) and Metal 4 (the same counts). The
standard layout's fragment stage declares nine storage buffers (eight
before binding 5 gained the stage); the Quest's
`maxPerStageDescriptorStorageBuffers` is not recorded, so the device check
is in `doc/plans/open_items.md` "Quest session follow-ups". Remaining, in
this order:

1. The final pass of "Verification".
2. Close: the documents of "Documents at integration" are written as
   each unit landed; remove the comments and script docstrings that cite
   this plan's decision ids (the `shadows` group's docstring cites
   "D13 - D15"), move what stays open to the subsystem documents' future
   work, remove this plan and its Work order item, and remove the
   worktree `../erhe-worker-a` with its branch `local/worker-a` (clean,
   at 91573ba89, with Debug `build_xcode_metal_headless` and
   `build_xcode_metal` trees).

## Verification open

- Native Vulkan with validation on (Linux, Windows) and OpenGL (Linux):
  the X1 list on those machines.

## Later

- The texture mapping that replaces the placeholder of D18 (triplanar
  blending, or a mapping the graph gives), the texgen modes of a material
  on an SDF, and the detail blend, layer and macro variation paths.
- One draw per shading model for a sink whose materials differ in BxDF
  model (R7).
- A material bound to a subtree (O2 (c)).
- The selection outline of a selected SDF node (stencil bit 7), the occlusion
  test, the PVS bake, the overdraw count and the multiview (headset) pass.
- The SDF in the ray traced paths: DDGI, radiance cascades, the ray trace
  renderer, the lightmap baker.
- Casting into the maps of the distance technique and the tint maps of
  transparent shadows; blended and alpha-tested SDF materials.
- Extra-caster changes that forget only the passes their bounds reach
  (D13 forgets every pass).
- SDF draws shaded clustered in every light mode (O5).
- Lit program cache eviction (entries are never evicted; each topology
  edit times each drawn key adds one).
- A receiver bound for SDF casters whose gradient is below 1 (smooth
  blends).
