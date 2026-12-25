# erhe_primitive

Stability: stable

## Purpose
Converts geometric data (from `erhe::geometry` Geometry or Triangle_soup) into
GPU-ready vertex/index buffers. Handles vertex attribute layout, buffer allocation,
index generation for multiple primitive modes (fill, wireframe, points), bounding
volume computation, and PBR material definitions.

## Key Types
- `Primitive` -- top-level type: owns render shape and collision shape, provides bounding box
- `Primitive_render_shape` -- holds the renderable `Buffer_mesh` built from geometry
- `Primitive_shape` -- holds source geometry, raytrace data, and element mappings
- `Buffer_mesh` -- the built result: buffer ranges, index ranges, bounding box/sphere, plus `vertex_input_key`. Move-only; holds `Buffer_allocation` RAII handles that free GPU/CPU buffer space on destruction. Also carries `joint_bounding_boxes` -- per-joint rest-pose AABBs (indexed like the JOINTS_n attribute), built by `Build_context_root::calculate_joint_bounding_volumes()` from the geometry's joint attributes, empty for unskinned geometry. `erhe::scene::Mesh::get_aabb_world()` needs them: the whole-mesh `bounding_box` is the rest pose and glTF forbids applying the mesh node transform to a skinned mesh, so only the joints can bound it.
- `Vertex_buffer_sink` / `Index_buffer_sink` -- abstract interfaces for allocating buffer space (GPU or CPU). Each returns `Buffer_sink_allocation` containing both `Buffer_range` (plain data) and `Buffer_allocation` (RAII handle). Range-based API: `allocate_vertex_buffer_range(Vertex_stream, count)` / `allocate_index_buffer_range(Format, count)`.
- `Buffer_sink_allocation` -- pairs a `Buffer_range` with a `Buffer_allocation` for reclaimable allocation.
- `Cpu_vertex_buffer_sink` / `Cpu_index_buffer_sink` -- CPU-memory implementations of the sink interfaces; used by `Primitive_raytrace` and the glTF importer.
- `Build_info` / `Buffer_info` -- configuration for mesh building (primitive types, vertex format, index type). `Buffer_info` carries both `vertex_buffer_sink` and `index_buffer_sink` references plus a `vertex_input_key`.
- `Primitive_builder` / `Build_context` -- orchestrates the conversion from GEO::Mesh to Buffer_mesh
- `Material` -- PBR material: base color, roughness, metallic, emissive, texture samplers. It is a typed prim (`erhe::Typed`, `doc/erhe/item.md` "Prim classes") whose fixed `typeName` token is `Material`, USD's `UsdShadeMaterial`.
- `Triangle_soup` -- raw vertex/index data container (e.g., from glTF import); `mesh_from_triangle_soup()` converts it to a `GEO::Mesh` ("Triangle soup to mesh" below)
- `Triangle_soup_source` -- where a released soup is read back from ("Releasing the triangle soup" below); `Triangle_soup_counts` -- the vertex and index count a shape records for its soup
- `Vertex_colocation` -- per-soup-vertex point ids plus point count: the colocation of a soup's vertices into mesh points
- `Vertex_buffer_writer` / `Index_buffer_writer` -- write vertex attributes and indices to byte buffers; on destruction they call `vertex_writer_ready` / `index_writer_ready` on the owning sink.
- `mesh_optimizer.hpp` -- `optimize_triangle_soup()` / `optimize_indexed_mesh()`:
  meshoptimizer passes (vertex weld/remap, vertex-cache order, overdraw order,
  vertex-fetch order) over a copy of a `Triangle_soup` or over staged vertex
  streams. `meshoptimizer.h` stays private to this target.
- `Index_range` -- offset and count for a specific primitive type within the index buffer
- `Buffer_range` -- byte offset, element count, and element size within a buffer; identifies the owning pool via `{pool_id, buffer_id}`.
- `Indexed_edge_lines` -- a shared edge list over a mesh's vertex order ("Indexed edge lines" below).
- Enums: `Normal_style`, `Primitive_mode`, `Primitive_type`, `Blending_class` ("Blending classes" below)

## Public API
- Create a `Primitive` from a `Geometry` + `Build_info` to get a renderable mesh.
- `build_buffer_mesh()` -- builds vertex/index data from a GEO::Mesh.
- `Vertex_buffer_sink` / `Index_buffer_sink` subclasses control where data goes. The GPU-backed implementation lives in `erhe::scene_renderer::Mesh_memory` (which implements both sink interfaces directly); CPU-backed allocators use `Cpu_vertex_buffer_sink` / `Cpu_index_buffer_sink`.
- `Material` is an `Item` with PBR properties and optional texture samplers. The six slot textures (base color, metallic-roughness, normal, occlusion, emissive, detail blend) are object properties (`base_color_texture_property` ..., `register_member` over the `Material_data` slot's `texture_reference`, `doc/erhe/property_system.md` section 4.1): write a live material's slot through `set_base_color_texture()` and the other setters, `set_slot_texture()` for a slot held by reference, `set_slot_sampler()` for a slot's `Material_sampler_state`, `set_slot_uv_transform()` for a slot's rotation / offset / scale, `set_slot_texgen_mode()` for a slot's texgen source, or `set_data()` for a whole `Material_data` snapshot; every slot field (texture, transform, texgen source, sampler state) mirrors a property. `Material_sampler_state` is plain data (wrap, filters, mipmap mode, anisotropy, LOD bias); the renderer resolves the GPU `Sampler` from it. `erhe::primitive` links `erhe::graphics` publicly for the sampler enums.
- `Material_data` is closed: `get_data()` returns it const and the functions above are the only write path, so every change to what a material's GPU record and shader variant are built from passes through `on_property_changed`. A slot identifies itself by address, so a caller that holds one passes `get_data().texture_samplers.<slot>` to the setter.
- `Material::get_change_serial()` is a counter that advances on every such change: any property of the material (a local, style, reference, inherited or default change), and a texture graph bake that lands a new texture behind the `Texture_reference` a slot holds. The bake path is `erhe::graphics::Texture_reference_user`: a material registers with a slot's reference while it holds it, and a reference whose resolved texture changes over its lifetime (`editor::Graph_texture`) calls `on_referenced_texture_changed()` on each registered user. A reader that recorded a serial and reads the same one has nothing to re-derive.
- Which channel of a slot's texture each scalar input reads is a material property of its own: `metallic_channel`, `roughness_channel`, `occlusion_channel` and `opacity_channel`, each an `erhe::primitive::Texture_channel` (`r`, `g`, `b`, `a`, whose values are the component index). The defaults are glTF's fixed packing - metallic B and roughness G of the metallic-roughness slot, occlusion R of the occlusion slot, opacity A of the base color slot, erhe having no opacity slot of its own - so a glTF material authors none of them; a `UsdPreviewSurface` names the channel in its connection, which is where a non-default value comes from. The four travel to the shader as one `uvec4 texture_channels` of the material record, in that order, and the shader indexes the sampled texel with them.
- The occlusion texture darkens the ambient term by `1 + occlusion_texture_strength * (texel - 1)`, glTF's `occlusionTexture.strength`. `occlusion_direct_strength` (default 0) is the share of that occlusion that also darkens the analytic lights: they are scaled by `mix(1, occlusion, occlusion_direct_strength)`, Godot's AO light affect, which Material Maker materials set with their `ao` parameter. glTF has no field for it.
- Where the base color and the fragment alpha come from is a material property of its own: `base_color_source` and `opacity_source`, each an `erhe::primitive::Material_input_source`. `value` is the material's own - the factor, times the slot's texture where one is bound, times the mesh's vertex color where the mesh carries one - and is what every glTF material and every plain `UsdPreviewSurface` wants; it is the default and the multiply is unchanged by this property. `vertex_color` is the mesh's color attribute alone: the factor and the texture of that input are not read at all. A `UsdPreviewSurface` input fed by a `UsdPrimvarReader` of `displayColor` / `displayOpacity` is what names it (`doc/erhe/usd.md`); glTF has no form for it, so a glTF material never authors one and the exporter writes nothing new. The pair travels to the shader as the `uvec2 input_sources` of the material record.
- Detail blend (`doc/plans/detail_blend_weight.md`) is a group of material properties, the "Detail Blend" group of the Properties window: the switch `detail_blend` (off by default), `detail_blend_weight_channel` (the channel of the mesh's vertex color 0 that holds the painted weight, default `r`), `detail_blend_height_channel` (the channel of the detail blend slot's texture read as the height, default `r`), `detail_blend_height_influence` (0 - 1, default 1), `detail_blend_transition_width` (0 - 1, default 0.2), `detail_blend_noise_amount` (0 - 1, default 0), `detail_blend_noise_scale` (cycles per meter, above 0, default 1) and `detail_blend_noise_space` (`Detail_blend_noise_space`: `world` or `node`, default `node`). The two channels accept `r`, `g`, `b` and `a` only. `Material_values` carries them under the same names. The height texture is the sixth slot, `Material_texture_samplers::detail_blend`, with the texture reference `detail_blend_texture_property` and the texgen, UV transform and sampler properties every slot has. The switch, the noise amount and the noise space are shader variant inputs (`affects_shader_variant`); the record carries the channels, the four scalars and the slot (`doc/erhe/scene_renderer.md` "Material records"). glTF has no carrier for any of them: the `ERHE_material` extension writes the values that differ from their defaults and, for a slot texture with an exportable source, `detail_blend_texture` (`index` of the glTF texture, `texgen_mode`, `rotation`, `offset`, `scale`; the glTF texture's sampler carries the wrap and filters), read back before the parse so the slot binds as a core slot does. USD writes the values as `erhe:Material:<name>` attributes.
- A bound normal texture is decoded as `texel * normal_texture_decode_scale + normal_texture_decode_bias`, two `vec4` properties whose defaults `(2, 2, 2, 2)` and `(-1, -1, -1, -1)` are the mapping glTF fixes and UsdPreviewSurface's fallbacks, so a material that authors neither decodes a 0..1 map into -1..1. USD carries them as the normal slot's `UsdUVTexture` `inputs:scale` and `inputs:bias`; glTF has no field for either, so a glTF import and export leave both at the defaults. The scalar `normal_texture_scale` is a different thing and stays what glTF's `normalTexture.scale` is: the bumpiness multiplier the shader applies to the decoded X and Y.

- `Primitive_shape::add_memory_statistics(out, counted)` sums a shape's CPU bytes into a `Shape_memory_statistics` (triangle soup, element mappings, prepared topology and BVH, stored BVH, and the current, pending and retired raytraces with their backend figures). Objects already in the caller's `counted` set are skipped, so one set over many shapes counts a shared soup or prepared data once; the GPU `Buffer_mesh` ranges are not counted (they belong to the mesh pools). MCP `get_memory_usage` `cpu_mesh` is built from it.

## Skinning weights

The builder writes `WEIGHTS_0` - the set the skinning shader blends with
(`erhe_skinning.glsl`, a plain weighted sum of four joint matrices) -
normalized (`normalize_joint_weights()`): negative and non-finite weights
become 0, the rest are divided by their sum, and a vertex whose sum is
then 0 gets weight 1 on its first influence (slot 0, the joint `JOINTS_0`
names there; a vertex without joint values is built as joint 0 at weight
1). Every built skinned vertex is therefore a convex combination of its
joints' posed images, which `Buffer_mesh::joint_bounding_boxes` relies on:
`include_vertex_in_joint_bounding_boxes()` adds a vertex to the box of
every joint the normalized weights give a positive weight (and, for the
boxes' other consumers, every positive `WEIGHTS_1` joint), at the build and
from in-place vertex edits. The triangle-soup build and the build from
stored GPU vertex streams apply the same rule to the soup's or the base
variant's joint attributes (all three call
`include_joint_influences_in_bounding_boxes()`, which leaves out a joint
index of `c_max_joint_count` or more), so a mesh has the same boxes whichever path
built it (the default bone tails, `src/editor/rig/bone_tail.hpp`, size leaf
bones from them). Storage keeps the sum exact: unorm8 weights
are rounded to sum to exactly 255 (`quantize_joint_weights_unorm8()`, largest
remainder; a zero weight stays zero), and the unorm16 implicit-sum encoding
(`encode_implicit_sum_joint_weights()`) of a vertex with fewer than four
influences gives the rounding shortfall to the largest stored weight, so
the reconstructed fourth weight is zero. `WEIGHTS_1` is written as
authored (the shader does not read it).

## Blending classes

`Blending_class` (`enums.hpp`) is the draw order class of a
`Material_blending_mode` in the color passes, and
`get_blending_class(Material_blending_mode)` is the one mapping from mode to
class; `get_blending_class(const Material*)` classifies a primitive without
a material as the default material record (`Material_values`, opaque). The
draw lists and the render buckets of `erhe::scene_renderer` both classify
through it, and `blending_class_draw_order` is the order every color pass
that takes several classes draws them in:

| Class | Modes | Depth write | Discard | Blending |
| :--- | :--- | :--- | :--- | :--- |
| `opaque` | `opaque` | yes | no | off |
| `alpha_tested` | `alpha_test`, `screen_door` | yes | yes | off |
| `translucent` | `alpha_blend`, `multiply`, `add`, `subtract` | per pass pipeline | no | premultiplied |

The order exists for the GPU's early depth test (on Apple GPUs, hidden
surface removal): a draw that writes depth and may discard turns it off for
the draws that follow it, so every opaque draw goes first, the alpha-tested
draws after them, and the translucent draws blend over both. The standard
fragment shader evaluates the alpha test and the screen-door dither before
the ambient term and the light loops (`doc/erhe/scene_renderer.md`), and
writes alpha 1 for both discard modes.

## Releasing the triangle soup

A soup shape can give up its CPU `Triangle_soup` once nothing needs it to
build any more, and read it back on demand:

- `Primitive_shape::set_triangle_soup_source()` gives the shape a
  `Triangle_soup_source`, the loader's description of where the soup comes
  from. `load()` reads the soup again, bit-identical to the one the loader
  made, or returns null with an error logged when it cannot (erhe::gltf
  refuses a source file whose size or modification time changed since the
  load; doc/erhe/gltf.md "Triangle soup reload").
- `Primitive_shape::release_triangle_soup()` frees the in-memory soup of a
  shape that has a source and returns true; a shape without a source keeps its
  soup and returns false. `Primitive::release_triangle_soup()` releases the
  render shape's soup and, when the optimized variant is built over the same
  soup (a prepared primitive), the variant's with it, under the same source.
- `get_triangle_soup()` is the one read path of the soup, and returns it by
  value. For a released soup it reads the soup back through the source
  (synchronously; a main-thread caller that is not a one-off user action
  reads it in a task), holds it as a weak reference so every caller that asks
  while one holds it gets the same object, and lets it go with the last
  holder. A reload whose vertex or index count differs from the released soup
  is refused. Every soup reader goes through it: `get_geometry()` /
  `make_geometry()`, the soup path of `make_buffer_mesh()`,
  `make_prepared_raytrace()`, `Primitive::make_prepared_meshes()` (each step
  reads the soup only when it builds, so a repeat call on a built primitive
  reads nothing back), the mesh optimizer, `prepare_primitive_for_export()`
  (the retained core holds the reloaded soup for the export), and the
  exporters.
- `has_triangle_soup()` (resident or released with a source) and
  `get_triangle_soup_counts()` (recorded at construction) never reload; the
  `erhe::scene::Mesh_primitive` count properties read the counts.
- `get_triangle_soup_reload_statistics()` counts the process's reloads, their
  bytes and the refused ones; `Shape_memory_statistics::triangle_soup_released_count`
  counts released soups (once per source).

Tests: `src/erhe/primitive/test/test_triangle_soup_release.cpp`.

## Triangle soup to mesh

A soup shape's raytrace does not need the mesh: `Primitive_shape::make_soup_raytrace()`
(`Primitive::make_soup_raytrace()` for the shape `get_shape_for_raytrace()`
names) builds the real raytrace from the soup with `Primitive_raytrace(const
Triangle_soup&, prebuilt)`, triangle t of the BVH being soup triangle t, under
the build lock, and installs it under the state lock, whatever the full build
policy. It is called before the shape is in a mesh: a shape that already has
a raytrace (proxy or real) or a pending one gets nothing installed, and the
call returns `has_real_raytrace()`. No Geometry is made, so a hit has no facet
detail until a request builds one. The hit's facet is then read through the
identity map (facet = soup triangle), which holds only for a soup without
degenerate triangles, since `mesh_from_triangle_soup()` drops those; this is
the same property the `Full_build_policy::on_demand` soup raytrace relies on.
The editor's terrain chunks use it (`doc/editor/terrain.md` "Chunks").

`mesh_from_triangle_soup()` (`triangle_soup.hpp`) converts a
`Triangle_soup` into a `GEO::Mesh` plus the soup-index `Element_mappings`
(`triangle_to_mesh_facet`, `mesh_corner_to_vertex_buffer_index`). Only the
vertices the indices reference become mesh points. The conversion has two
halves:

- **Colocation**: which soup vertices share a point (geogram vertex), and
  the point numbering. A `Vertex_colocation` holds it as `vertex_points[v]`,
  the point of soup vertex `v` (`Vertex_colocation::no_point` for a vertex
  no index references), plus `point_count`.
- **Build**: points, facets, corners and attributes from the colocation.
  A triangle whose corners land on fewer than three points is dropped
  (`triangle_to_mesh_facet` holds `GEO::NO_INDEX` for it). Per-point
  attributes (position, joints) take the value of the point's last
  referenced vertex; per-corner attributes (normal, tangent, texcoord,
  color, the anisotropy control into `corner_aniso_control`) are copied per
  corner. The values go through `erhe::dataformat::convert()`, so the soup may
  store them in any component type; joint indices become unsigned integers,
  everything else floats. An attribute that a mesh has no place for (a second
  normal or tangent, texcoord 3 and up, color or joint set 2 and up,
  bitangents) is left out with a warning, and the mesh is kept.

The colocation comes from one of two sources, and the build is the same
code for both:

- `mesh_from_triangle_soup(soup, mesh, mappings)` runs
  `GEO::Geom::colocate()` (tolerance 1e-5) under
  `erhe::geometry::geogram_lock()`. Each vertex's representative is the
  smallest vertex index of its cluster, and the points are numbered by
  ascending representative, which is the order of first reference by
  ascending vertex index. The overload with a `Vertex_colocation&` out
  parameter also returns the colocation it used.
- `mesh_from_triangle_soup(soup, vertex_points, point_count, mesh, mappings)`
  takes the colocation from the caller (the `ERHE_mesh_topology` glTF
  payload, `doc/erhe/gltf.md` "Mesh items"). It takes no
  geogram lock and runs no geogram algorithm, so conversions of different
  soups run fully in parallel. It validates before it builds:
  `vertex_points` has one entry per soup vertex; every index is below the
  vertex count; every referenced vertex names a point below `point_count`;
  every point is named by a referenced vertex; an unreferenced vertex
  carries `no_point` or an id below `point_count`; the soup has one vertex
  stream with a position attribute. On any failure it returns false and
  leaves the mesh and the mappings untouched. The point order is the
  caller's; the extension's first-reference order check belongs to the
  loader.

Given the colocation the colocate path returned, the supplied path builds
a bit-identical mesh and mappings, and `Geometry::process()` then gives
identical edges and smooth vertex normals
(`src/erhe/primitive/test/test_stored_colocation.cpp`).

## Export preparation

`prepare_primitive_for_export(shape)` (`prepared_primitive.hpp`) turns a
soup primitive into the prepared core of a mesh item or a Scene item
(doc/erhe/gltf.md "Mesh items"; `doc/plans/gltf_fast_load.md` "Saved core
primitive") plus the payloads of `ERHE_mesh_optimized`,
`ERHE_mesh_topology` and `ERHE_raytrace_bvh`, as a
`Prepared_primitive_export`:

1. Gets the shape's `Geometry` (`get_geometry()`, which builds it if
   missing) and refuses a facet that is not a triangle.
2. Runs the content build (`build_buffer_mesh()`,
   `Normal_style::corner_normals`, fill triangles) into CPU buffers with a
   float vertex format: POSITION, NORMAL, TANGENT always, TEXCOORD_0..2,
   COLOR_0..1, JOINTS_0..1 (the soup's uint8 / uint16 width), WEIGHTS_0..1
   and the anisotropy control (`custom_attribute_aniso_control`, vec2) as
   the soup carries them; the soup's other custom attributes (facet id,
   valency, wireframe) are editor data, not core. Every corner therefore carries
   exactly what the build writes: the colocated point position, the
   tangent computed when the soup had none, normalized WEIGHTS_0. A soup
   with a set the build does not write (TEXCOORD_3, COLOR_2, JOINTS_2, a
   gap such as TEXCOORD_1 without TEXCOORD_0) or another JOINTS format is
   refused and exports as its raw soup.
3. Drops triangles with two bitwise-identical corner positions, then runs
   `optimize_indexed_mesh()` (bitwise weld, vertex cache, overdraw 1.05,
   vertex fetch).
4. `vertex_points[v]` is the geogram point of the first built vertex the
   weld mapped to output vertex `v`, renumbered in first-reference order.
   `mesh_from_triangle_soup()` over the core with these `vertex_points` and
   with `colocate()` builds the same mesh bit for bit, and facet `t` is core
   triangle `t`.
5. `compute_mesh_content_hash()` and `erhe::math::calculate_bounding_volume()`
   over the core give `content_hash` and the bounding sphere.
6. The BVH is the shape's committed real raytrace BVH when its triangles map
   1:1 onto the core triangles (through `Primitive_raytrace` facet ids and the
   optimizer's triangle permutation) and hash to the committed
   `triangle_hash` in raytrace order: its primitive ids are remapped and the
   hash recomputed with `erhe::raytrace::compute_triangle_hash()`
   (`Prepared_bvh_source::reused`). Otherwise a BVH is built over the core
   (`rebuilt`). Backends without BVH export give `none`.

Shapes are prepared in parallel, also shapes of one Geometry. Tests:
`src/erhe/primitive/test/test_prepared_primitive.cpp`.

## Pieces

A prepared primitive's triangles can be split into spatial pieces
(`mesh_pieces.hpp`), so that the draw lists cull and select a level per
piece instead of per primitive (`doc/erhe/draw_list_renderer.md` 5.4): a
street or facade mesh is otherwise one entry whose box always reaches the
view. The world-space bake cuts them
(`doc/editor/world_space_bake.md` "Export settings", `world_piece_extent`);
a live or imported primitive has none.

- `partition_triangles(positions, indices, max_extent, max_triangles)`
  splits the triangle centroids' box at the median centroid along its
  longest axis, recursively, until a piece's centroid box is at most
  `max_extent` on every axis and holds at most `max_triangles` triangles
  (`max_piece_triangles`, 32768). Pieces are numbered depth first, so
  neighbours in number are neighbours in space. A triangle belongs whole
  to the piece of its centroid: the pieces' triangle boxes overlap along
  their borders. `Piece_partition::find_piece()` assigns any other
  triangle over the same vertices (a LOD level's) by the same tree.
- `split_prepared_primitive_pieces(prepared, max_extent)` runs it on a
  baked export core, reorders the core piece by piece
  (`order_level_by_pieces()`, stable within a piece), sets
  `Prepared_primitive_export::pieces` with level 0's spans and boxes,
  recomputes the content hash and rebuilds the BVH (both follow the
  triangle order). A core that makes one piece gets none.
- `make_export_lod_chain()` with the partition generates the chain over
  the pieces (`generate_lod_chain()`): every simplification vertex that
  triangles of two pieces share is locked, so a piece's levels meet its
  neighbours' at the shared vertices whatever level each draws (no cracks
  at a level change between pieces, at the price of less simplification
  along the borders), and each level's triangles are ordered by piece,
  the spans appended to the pieces and the boxes grown by the level's
  triangles.
- `Mesh_pieces`: per piece its box over every level and, level-major,
  each level's spans (`Piece_span`, relative to the level). It is the
  `pieces` member of `ERHE_mesh_optimized` (`doc/erhe/gltf.md` "Mesh
  items"); `validate_mesh_pieces()` checks on load that the spans tile
  level 0 and the stored chain's levels exactly.
- `Buffer_mesh::pieces` (`Buffer_mesh_piece`: the box and an `Index_range`
  per level of the mesh's chain) is set by `apply_mesh_pieces()` on the
  optimized variant a prepared primitive builds from its stored streams,
  its stored chain or without a chain (`Prepared_primitive_data::pieces`);
  a variant whose chain is generated at load gets none, since the spans
  describe the stored levels.

Tests: `src/erhe/primitive/test/test_mesh_pieces.cpp`.

## Derived triangles

A geometry-normative shape (built from a `Geometry`, no soup) has no soup to
prepare; its triangles are the ones its content build derives:

- `derive_triangle_soup(render_shape)` runs the content build of step 2
  over the shape's `Geometry` with the shape's normal style
  (`Primitive_render_shape::get_normal_style()`, the style of its last
  Geometry build), one vertex per facet corner and polygons
  fan-triangulated, and returns the vertices and fill indices as a
  `Triangle_soup` (`Derived_triangle_soup::soup`, or `refusal`: no
  Geometry, no facets, no fill triangles, attribute sets the core cannot
  carry). The format is the core's: POSITION, NORMAL, TANGENT, and every
  TEXCOORD / COLOR set the Geometry holds a value of (corner, facet or
  vertex attribute), with the sets below a present one included (the build
  writes their fallback value), COLOR_0 always (the build writes the
  constant color and marks the mesh vertex colored), JOINTS_n as uint16,
  WEIGHTS_n, and the anisotropy control always (corner, facet or vertex
  `aniso_control`, else 1, 1). These are every stream of the build a
  material reads (`res/shaders/standard.vert` inputs); the facet id, valency
  and solid-wireframe streams feed editor passes only. The same
  Geometry derives the same bytes every time.
- `prepare_derived_primitive_for_export(render_shape)` is
  `prepare_primitive_for_export()` from step 3 on over those triangles:
  degenerate triangles dropped, the meshoptimizer passes, `vertex_points`
  naming the Geometry's points, the content hash, bounds and the BVH (the
  committed one remapped when every facet is a triangle and it maps 1:1,
  else built over the core). `mesh_from_triangle_soup()` over the core and
  its `vertex_points` builds the triangulated mesh, facet `t` being core
  triangle `t`.

Both run a content build, which only reads the Geometry, so callers may
derive from one Geometry in parallel. Tests: `src/erhe/primitive/test/test_derived_triangles.cpp`.

## Content hash

A shape carries the content hash of its source content as loaded state
(`Primitive_shape::get_content_hash()` / `set_content_hash()`, an
`erhe::hash::Content_hash`, XXH3-128; R3.5 of `doc/plans/prepared_assets.md`).
The content is the source soup: `compute_triangle_soup_content_hash(soup)`
hashes the soup's primitive type, its indices and, per attribute in layout
order, the attribute's usage, usage index and format followed by every
vertex's bytes of it (padding between attributes is not read). A
geometry-normative shape (no soup) hashes the triangles its Geometry derives
(`compute_derived_content_hash()` = that hash of `derive_triangle_soup()`).

- A shape whose soup is a prepared core loaded in place of its source
  content (the editor's own loading) is given its source's hash
  (`set_content_hash()`, "Authoring soup"), so a shape hashes the same
  whether it was loaded from the soup or from a core derived from it; no
  document stores a hash.
- A deferred payload asks its source
  (`Triangle_soup_source::load_content_hash()`, which erhe::gltf answers when
  its parse computes hashes) while the soup is in memory.
- `prepare_primitive_for_export()` sets a missing hash of a soup shape from
  the soup it read.
- `mark_prepared_data_stale()` (an in-place edit) drops a hash of a shape
  without a soup; a soup's hash stays, since the soup is unchanged. An edit
  that replaces content makes a new shape, so the hash is never recomputed on
  a shape: an undo that restores the earlier shape restores its hash.

## Authoring soup

A shape whose soup is a prepared core loaded in place of its source content
(the editor's own loading puts a Local-space mesh item's core where the
imported soup was, doc/editor/prepared_assets.md "The editor's own loading")
keeps that source content as its authoring soup:
`set_authoring_soup(resident, source)` (before the shape is shared; `source`
when the soup reads back from a file, else the soup itself as `resident`),
`has_authoring_soup()`, `get_authoring_triangle_soup()` (the resident one or
a read of the source, null when the read fails), `get_authoring_soup_source()`
and `rebind_authoring_soup_source()` (a save rewrote the file it reads). The
shape's content hash is the authoring soup's. A raw export
(`erhe::gltf::Prepared_mesh_data::none`, the editor's Save Scene) writes the
authoring soup in place of the core (doc/erhe/gltf.md "Authoring data"), so a
saved file holds the source soup and keys as it; everything else - the
buffers, the raytrace, the Geometry, a prepared export - reads the core.

## Source file replaced

A save onto the file a shape's soup source reads from replaces the file
(doc/editor/scene_serialization.md "Saving onto the source file"):

- `Triangle_soup_source::references_file(path)` tells whether the source
  reads that file (false by default);
- `Primitive::rebind_triangle_soup_source(source)` gives the render shape a
  source over the written file, and the optimized variant too when it
  shares the old source (a released prepared primitive);
- `Primitive::detach_triangle_soup_source()` /
  `Primitive_shape::detach_triangle_soup_source()` make the soup resident
  (read back when released) and drop the source, for a shape the new file
  does not reproduce; false, changing nothing, when the soup cannot be read;
- a reload whose captured source fails retries once when the shape's source
  has been replaced meanwhile.

## Deferred payload

`Primitive(source, counts)` / `Primitive_shape(source, counts)` make a soup
shape whose payload is not read yet (a deferred glTF load,
doc/editor/async_asset_loading.md "Mesh build jobs"): only the
`Triangle_soup_source` and the vertex / index counts are known, and the
shape reads as released (`is_payload_pending()`). `load_payload()` reads the
soup (`Triangle_soup_source::load()`) and its validated prepared mesh data
(`Triangle_soup_source::load_prepared_data()`, null by default and for a
rejected marker); afterwards the shape is what the soup + prepared data
constructor makes. It refuses, with an error logged, a soup that cannot be
read or whose counts differ, and leaves the payload pending. It runs on a
loader worker before the shape is built or shared (the prepared data slot is
not locked); a second call does nothing. Tests:
`Gltf_roundtrip.deferred_mesh_payload_loads_like_the_parse`
(`src/erhe/gltf/test/test_gltf_roundtrip.cpp`).

## Prepared mesh data on load

A soup primitive loaded with accepted prepared mesh data carries it as an
immutable `Prepared_primitive_data` on its render shape
(`Primitive(soup, prepared_data)`, `Primitive_shape::get_prepared_data()`,
null for every other shape):

- `options`, `content_hash`, `bounding_box` (the POSITION accessor min /
  max) and `bounding_sphere` from `ERHE_mesh_optimized`;
- `colocation` (`Vertex_colocation`, first-reference order) when
  `ERHE_mesh_topology` was accepted;
- `bvh` (`erhe::raytrace::Prebuilt_bvh` for the running backend and library
  tag) when `ERHE_raytrace_bvh` was accepted.

The data describes the shape's soup exactly: the soup is the core the file
stores. The content checks of the specs' "Validation / fallback" sections
are `validate_prepared_core()` (index count and range, every vertex
referenced, no degenerate triangle, content hash) and
`validate_vertex_points()` (size, first-reference order, point count,
bitwise-identical positions per point); both return a fixed reason phrase,
or an empty string when the input passes.

`Primitive::make_prepared_meshes(build_info)` is the load build of such a
primitive, with no Geometry:

- the base render shape gets the fill-only soup buffer mesh
  (`build_buffer_mesh_from_triangle_soup()` with `build_info.buffer_info`);
- when `buffer_info.optimize_meshes` and `optimized_vertex_format` are set,
  the optimized variant is a `Primitive_render_shape` over the same core soup
  with empty `Element_mappings`, built into the optimized vertex format and
  published with `publish_optimized_render_shape()`: the core already is in
  meshoptimizer order, so this is one linear pack and no meshoptimizer call;
- `Primitive_shape::make_prepared_raytrace()` builds
  `Primitive_raytrace(soup, &bvh)`, which offers the stored BVH to the
  backend before the commit (`IGeometry::set_prebuilt_bvh()`) and maps
  triangle `t` to facet `t`. It is installed only when the backend used the
  stored BVH (`Primitive_raytrace::get_bvh_source()` is `prebuilt`);
  otherwise nothing is installed and the caller takes the proxy path.

It is idempotent and has the threading of `make_renderable_mesh()`; a step
that is already built reads nothing, so a repeat call on a primitive whose
soup was released does not read it back. The
`Prepared_primitive_data::bvh` moves into the shape at construction
(`has_stored_bvh()`) and from there into the raytrace backend, so no second
copy of the BVH stays in memory.

`get_geometry()` on a prepared shape builds the `Geometry` from the soup with
the stored colocation (`mesh_from_triangle_soup()` with `vertex_points`, no
`colocate()`, no geogram lock), then runs `Geometry::process()` as for any
soup; a refused colocation falls back to `colocate()` with a warning.

`prepare_primitive_for_export()` retains a shape whose prepared data is
current (`is_prepared_data_current()`): it returns the shape's soup as
`retained_core`, the stored colocation, marker values and the BVH read back
from the raytrace (`IGeometry::export_bvh()`, `Prepared_bvh_source::stored`),
with no `Geometry`, no content build and no meshoptimizer.
`get_export_core()` gives the core to write. An in-place content edit marks
the data stale (`mark_prepared_data_stale()`, called by
`erhe::scene::Mesh::begin_optimized_variant_edit()`, which every GPU vertex
edit - paint, weight paint, mesh component drags - takes), and the export then
prepares the shape afresh; an edit that replaces the primitive makes a new
shape without prepared data.
Tests: `Prepared_primitive.prepared_meshes_build_without_geometry`.

## Empty primitives

A `Geometry` with no facets is a legal source: mesh operations produce one when
every face is deleted or a merge by distance collapses the whole mesh, and the
mesh keeps it as its primitive (the way Blender keeps an empty mesh object).
A `Primitive` built from it is a valid empty primitive that renders and
raytraces nothing:

- `build_buffer_mesh()` (and so `Primitive::make_renderable_mesh()`) succeeds
  with an empty `Buffer_mesh`: no vertex or index buffer ranges, no
  allocations, every `Index_range` empty. Its bounding box and sphere cover the
  mesh vertices (a lone vertex left by a merge gives a point box; no vertices
  give the point box at the origin). Draw lists, the ID renderer, the lightmap
  baker and the ray trace TLAS read the empty ranges as "nothing to draw".
- `Primitive_raytrace` of a mesh with no fill triangles holds no buffers and no
  `IGeometry`; `Primitive::make_raytrace()` succeeds and installs it, and
  `erhe::scene::Mesh::update_rt_primitives()` creates no raytrace instance for
  it. `has_renderable_triangles()` and `has_raytrace_triangles()` are false.
- `Cpu_buffer` has no zero-size state (its constructor verifies a non-zero
  capacity), so the empty builds create none; no pool allocation of zero
  elements is made either.
- The glTF exporter writes no primitive for such a geometry, and a mesh left
  with no exportable primitive is written as a node without a mesh
  (`doc/erhe/gltf.md`).

## Wind vertex stream

`wind_vertex_encoding.hpp` encodes the unencoded wind attributes of
`erhe::geometry` (`doc/erhe/geometry.md` "Notes") into the 12 byte stream of
`doc/plans/foliage_wind.md` D5 (`Wind_vertex_bytes`, `encode_wind_vertex()`)
and decodes it as the shader does (`decode_wind_branch_origin()`,
`decode_wind_branch_axis()`, `decode_wind_leaf()`).
`compute_wind_extent()` gives the edge of the encoding box from spans of
origins and axes or from the vertices of a mesh, and
`has_wind_attributes()` tells whether any vertex of a mesh has them;
`compute_wind_branch_offsets()` gives, from the values as the shader
decodes them, the longest branch axis of a mesh, the largest distance of a
branch vertex from its axis point and the largest distance of a leaf vertex
from its branch axis line (the inputs of the render bounds,
`doc/erhe/scene_renderer.md` "Wind response").
The leaf vec4's x byte is the leaf coordinate, 0 where a leaf is attached
and on wood and 1 at a leaf's tip (`doc/erhe/scene_renderer.md` "Leaf
flutter"); its y byte is reserved and encoded 0; its z byte is the level 1
flexibility factor. The w byte is the level 1 resonance: `encode_wind_vertex()`
stores `get_wind_branch_resonance(L) / c_wind_max_branch_resonance`, with
`get_wind_branch_resonance(L) = min(2.55 L^-0.59, 4)` Hz of the node-space
branch length `L` (0 for a branch of length 0), and `decode_wind_leaf()`
returns it in Hz. The primitive builder writes the stream when the vertex format has the three
custom attributes (`custom_attribute_wind_*`): it encodes each corner's
vertex values against `compute_wind_extent()` of the mesh being built,
when the mesh has the wind attributes, a vertex without values as level 0
(zero axis), and stores the extent in `Buffer_mesh::wind_extent` (0
without the stream); the optimized variant copies it. The extent belongs to
the primitive, so a scaled or split mesh encodes against its own and the
primitive record decodes with the same value. With
`Buffer_info::edge_line_wind_stream` set and the mesh carrying wind
attributes, the builder also writes `Buffer_mesh::edge_line_wind_buffer_range`
beside the edge lines: per endpoint the endpoint's vertex bytes of the wind
stream (`edge_line_wind_byte_size`, 12 bytes, padded to the stream's
stride), so an edge line sways as the fill vertex at its endpoint
(`doc/erhe/scene_renderer.md` "Wind edge lines"). LOD levels' edge lines
carry no wind data. Tests:
`src/erhe/primitive/test/test_wind_vertex_encoding.cpp`.

## Indexed edge lines

`indexed_edge_lines.hpp` holds edge lines as indices into a mesh's vertex
order, for meshes that share one vertex order and draw edge lines from their
own positions (the terrain chunks, `doc/plans/terrain_edge_lines.md`).

- `Indexed_edge` is one edge, four 32-bit vertex indices (16 bytes, one
  `uvec4` in a std430 block): endpoints `a` and `b`, `third_a` and
  `third_b`. Triangle A winds a -> b -> `third_a`, so its front normal is
  cross(b - a, `third_a` - a); triangle B winds b -> a -> `third_b`, its
  front normal cross(a - b, `third_b` - b). An edge with one triangle has
  `third_b` = `indexed_edge_no_vertex` (0xffffffff). The layout and the
  convention are those of `erhe::terrain::Chunk_edge`. A list holds no
  zero-area triangle: the face normals are computed from the positions with
  no guard.
- `Indexed_edge_lines` is the list in a GPU buffer: a `Buffer_range` of one
  element per edge and up to `max_lod_levels` levels, each an
  `Indexed_edge_range` (`first`, `count`) inside it; `get_level(level)`
  clamps a level past the last to the last. It holds its buffer allocation
  and frees it, under `buffer_mesh_allocation_mutex()`, when its last owner
  lets it go. `get_vertex_count()` is one past the largest vertex index of
  its edges.
- `make_indexed_edge_lines(buffer_info, edges, levels)` allocates the list
  from `Buffer_info::indexed_edge_line_stream` through the info's
  `vertex_buffer_sink` and queues the upload of `edges`; it returns null
  when the allocation fails. `Mesh_memory` provides the stream
  (`doc/erhe/mesh_memory.md` "Mesh_memory").
- `Buffer_mesh::indexed_edge_lines` (a `shared_ptr` to the const list) is
  set on an original variant in place of `edge_line_vertex_buffer_range`:
  a mesh carries one of the two forms. `Primitive_render_shape::
  set_indexed_edge_lines()` sets it after the shape's build (caller holds
  the item host lock) and verifies that the mesh has no edge-line vertex
  range and at least `get_vertex_count()` vertices in stream 0; a later
  build replaces the `Buffer_mesh` and drops it. Every mesh that holds the list keeps it alive.
- `Primitive_render_shape::has_edge_lines()` reports a committed full
  Geometry build (edge line indices), the question its callers ask (the
  deferred glTF finalize and the LOD rebuild choice); indexed edge lines do
  not change it. `Content_wide_line_renderer` reads the indexed form
  (`doc/erhe/scene_renderer.md` "Indexed edge lines").

## Texgen modes

A texture slot's texgen mode (`Texgen_mode`, `enums.hpp`) is the texture
coordinate it samples at: `uv0`, `uv1`, `uv2` (the vertex texture coordinate
sets), `world_xy`, `world_xz`, `world_yz` (the world position on an axis
plane), `node_xy`, `node_xz`, `node_yz` (the untransformed node-space
position), `tangent` (the scale-only node position on the normal's tangent
plane) and `terrain_uv` (texture coordinate 0 times the material's terrain UV
scale). `Material::set_terrain_uv_scale()` / `get_terrain_uv_scale()` hold
that scale, metres per texture coordinate 0 unit: runtime state like the layer
materials (not serialized, styled or shown, carried by a copy, finite and
above 0, default 1, a change advances the change serial), so `terrain_uv`
reads as `uv0` on a material nothing sets it on. The editor's terrain sets its
material's scale to its region size in metres, which makes its chunks'
texture coordinate 0 the terrain-local (x, z) in metres
(`doc/erhe/terrain.md` "Chunk meshes").

The modes are listed in these tables, kept in sync: the `ERHE_TEXGEN_MODE_*`
defines of `enums.hpp` and of `res/shaders/erhe_standard_variant.glsl`, the
enumerators, `c_texgen_mode_names`, the Properties combo entries
`c_texgen_mode_enum_info`, `c_str()`, `to_uint32()`, the identifiers of
`get_identifier()` / `parse_texgen_mode()` ("uv0" .. "terrain_uv", which glTF
`ERHE_material` and the terrain's MCP tools spell), the define constants of
`Shader_key` (`shader_key.cpp`) and `ERHE_SELECT_TEXCOORD` in
`standard.frag`. The shader side is `doc/erhe/shader_variants.md` "Texgen
modes".

## Layer materials

A material can mix up to `max_layer_material_count` (8) other materials, its
layer materials, by per-vertex weights: `Material::set_layer_materials()`
takes a `Layer_materials` (`std::array` of eight `shared_ptr<Material>`, an
empty entry allowed, none of them the material itself), `get_layer_materials()`
reads it and `has_layer_materials()` is true when an entry is set. The list is
runtime state, not a registered property: it is not serialized, styled or
shown in the Properties window, and a copy of the material carries it. The
list owns its materials: materials that list each other stay alive until one
of the lists is cleared. A
change advances the change serial, so the material set rewrites the records
and the draw lists re-derive the material's variant identity.

A layered material's wetness (`Layer_wetness`, `set_layer_wetness()`,
`get_layer_wetness()`) is runtime state of the same kind: a source
(`Layer_wetness_source::none`, the default, or `vertex_alpha`: the vertex
color alpha is the wetness, not opacity), a wet roughness (default 0.15) and
a wet darkening (default 0.4), each finite in 0 .. 1. The source selects the
shader variant (`doc/erhe/shader_variants.md` "Layer materials"), the two
values are record fields (`doc/erhe/scene_renderer.md` "Wetness of a
material record"). The editor's terrain sets the source on its material
(`doc/editor/terrain.md` "Color layer").

A material's macro variation (`Macro_variation`, `set_macro_variation()`,
`get_macro_variation()`) is runtime state of the same kind, for any
material: a mode (`Macro_variation_mode::off`, the default, or `on`), two
linear colors in 0 .. 1, two noise scales in metres (finite, above 0) and a
strength in 0 .. 1. The mode selects the shader variant
(`doc/erhe/shader_variants.md` "Macro variation"), the values are record
fields; the editor's terrain writes its Macro Variation settings to it
(`doc/editor/terrain.md` "Macro variation").

A mesh drawn with a layered material carries the weights in two custom
attributes, `custom_attribute_layer_weights_low` (layers 0 .. 3) and
`custom_attribute_layer_weights_high` (layers 4 .. 7), unorm8 x 4 each, that
sum to one (`erhe::scene_renderer::Mesh_memory::vertex_format_layer_weights`,
`doc/erhe/mesh_memory.md` "Layer weight vertex format"). The shading is
`doc/erhe/shader_variants.md` "Layer materials".

The layer height blend (`doc/plans/terrain_height_blend.md`) is the layered
material's registered property `layer_height_blend` (`get_layer_height_blend()`,
`set_layer_height_blend()`, `Material_values::layer_height_blend`, default off,
in the Properties window's "Detail Blend" group while the material has a layer
material): with it on and the layered material's own detail blend slot bound,
the layers meet in their order by that slot's texture, the shared height map
(its height channel and UV transform), and the layered material's own detail
blend transition width and height influence (shown while either switch is on)
are the blend's. The layer materials' own detail blend slots take no part.
It is an `affects_shader_variant` property. The layers sample their
textures at the layered material's own base color slot texgen mode, bound
texture or not (`doc/erhe/shader_variants.md` "Layer materials"). The editor's
terrain lists its palette as its material's layer materials and chooses that
mode (`doc/editor/terrain.md` "Surface materials").

## Expanded fill

The expanded solid-wireframe fill (`Primitive_types::fill_triangles_expanded`) has three vertices per fill triangle.
`Buffer_info::expanded_vertex_format` is the streams of `vertex_format` in the same layout plus one last stream with
`custom_attribute_wireframe`, so `build_expanded_polygon_fill()` copies the bytes of each corner's fill vertex and writes
only the wireframe stream. It needs `fill_triangles` in the same build.

## Build timing

The steps of a geometry build are `Scoped_phase_timer` phases (`doc/erhe/catmull_clark.md` "Timing harness"):
`mesh_bounding_volume`, `mesh_polygon_fill`, `mesh_expanded_fill`, `mesh_edge_lines`, `mesh_centroid_points`,
`mesh_optimize_snapshot` and `mesh_optimize`. Two disabled cases of `erhe_primitive_tests` use the editor's vertex formats
(run with `--gtest_also_run_disabled_tests --gtest_filter=BuildTiming.*`):

- `DISABLED_GraphSphere` prints the smallest time of each phase for the 135168 quads of the geometry graph tests: copy, full
  `process()`, the graph output's mesh and a preview's mesh.
- `DISABLED_Fingerprints` prints one hash per mesh over every attribute, connectivity table, vertex and index buffer byte,
  for closed, open and non-manifold meshes with and without skinning, wind, creases and selections. A change that must keep
  results bit-identical prints the same lines before and after, with the same compiler.

## Dependencies
- `erhe::geometry` -- source `Geometry` type
- `erhe::dataformat` -- `Vertex_format`, `Format` enums
- `erhe::math` -- `Aabb`, `Sphere`
- `erhe::item` -- `Item` base for `Material`
- `erhe::graphics` -- `Texture_reference`, the sampler enums (in Material)
- `erhe::raytrace` -- `IGeometry` (for raytrace mesh)
- `erhe::buffer` -- `Cpu_buffer`
- `erhe::profile` -- profiling mutex
- `erhe::hash` -- `Content_hash`, `Xxh3_128_hasher` (public: the shape's content hash)
- External: Geogram (GEO::Mesh), glm

## Notes
- The build pipeline supports multiple vertex buffer streams (multi-stream vertex layouts).
- Element mappings track the relationship between triangles and source mesh facets, enabling picking.
- Raytrace geometry is built separately from render geometry, using CPU buffers. `Primitive_raytrace` builds its own vertex / index copies, commits them to the backend and then frees them when the backend does not read them after the commit (`erhe::raytrace::IGeometry::release_buffers()`: true for the `bvh` and `tinybvh` backends, false for `embree`, which shares them). Its `Buffer_mesh` keeps the ranges, index ranges and bounds (the developer Properties "Raytrace Buffer Mesh" view and `Primitive::get_bounding_box()` read them) and drops its allocations first (`Buffer_mesh::release_buffer_allocations()`). A raytrace built from a soup maps triangle t to facet t through a flag, with no table; a raytrace built from a `GEO::Mesh` keeps its triangle-to-facet table.
- The builder generates indices for four primitive modes: triangle fill, edge lines, corner points, and polygon centroids.
- `Buffer_mesh` is move-only (due to `Buffer_allocation`). `Primitive_render_shape`, `Primitive_shape`, and `Primitive_raytrace` are also move-only.
- **Member declaration order matters**: In `Primitive_raytrace`, `m_rt_mesh` must be declared after the `Cpu_buffer` shared_ptrs so it is destroyed first, freeing allocations while the allocator is still alive.
- Mesh optimization (`optimize_meshes`, on by default in the editor config) builds an
  additional fill-only, welded `Primitive_render_shape` variant per unique `Primitive`
  (`Primitive::optimized_render_shape`), in a separate vertex format without the
  per-corner facet-id attribute and with the ONLY quantized position (the base variant
  always stores float3, so in-place GPU edits never clamp). The original variant is
  always built and remains the one used by ID rendering, ray tracing, export, and
  vertex editing. A live edit drops the optimized variant at edit start and takes an
  optimization hold on the `Primitive`; all attaches go through
  `Primitive::publish_optimized_render_shape()`, which refuses under a hold, and the
  edit's commit re-optimizes in the background. See `doc/erhe/meshoptimizer_integration.md`.
