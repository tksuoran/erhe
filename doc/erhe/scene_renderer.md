# erhe_scene_renderer

Stability: stable

## Purpose
Renders `erhe::scene` content (meshes, lights, shadows, skinning) to the GPU. Provides forward rendering, shadow map generation, and GPU buffer management for uploading camera, light, material, primitive, joint, and cube instance data via ring buffers. Defines the standard shader interface (uniform/SSBO block layouts) shared between C++ and GLSL.

## Key Types
- `Forward_renderer` -- Renders meshes with full lighting, materials, and shadows, in two halves. `prepare(Prepare_parameters, Render_bucket_snapshot&)` (const, any thread that owns the meshes; the editor's prepare phase) buckets the mesh spans with the pass's filter, primitive mode, blending policy, forced shader bits and shader debug mode and writes each bucket's complete primitive records (`Primitive_buffer::append_records`) and draw commands (`Draw_indirect_buffer::append_commands`). `render(Draw_parameters, const Render_bucket_snapshot&)` (render phase) draws a snapshot without reading any mesh: it copies the records and commands into the ring buffers and applies only the environment shader-key axes the draw owns (light counts, shadow filter / bias / technique / depth bits, multiview count, `USE_DDGI`, `USE_LIGHTMAP`), which `Shader_key::derive` copies from the environment and never sets itself, so the keys equal a single derive with the full environment. `render(Render_parameters)` does both in one call through a snapshot the renderer keeps.
- `Render_bucket_snapshot` / `Prepared_bucket` -- One pass's prepared draws: buckets (buffer set, shader key without the render-phase axes, winding and culling partition, primitive mode, entry range), the primitive records and the draw commands, plus the pass's forced-off shader bits. `clear()` keeps every capacity, so a caller that keeps one per pass, view and frame in flight allocates nothing in the steady state.
- `Shadow_renderer` -- Generates shadow maps by rendering meshes from each light's perspective into a texture array. With a `Draw_list_scene` it draws the shadow draw lists published for the frame (`Draw_list_scene::publish`) and fits the shadow frusta to the caster and receiver bounds the prepare phase gathered into the frame's slot (`Draw_list_scene::prepare_shadow_bounds` / `get_shadow_bounds`, `doc/erhe/draw_list_renderer.md` Q6); without one it draws the casters `prepare(Prepare_parameters, Render_bucket_snapshot&)` bucketed (const; shadow_caster_filter, opaque, optimized variant, unlit left out when asked, no pass variant bits) - the snapshot in `Render_parameters::casters`, or one it prepares from `mesh_spans` itself when handed none - ORing the depth-only / distance / cube bits into the prepared keys per pass. The fit bounds come from `Render_parameters::shadow_bounds` when set, else from the `Draw_list_scene`, else from `mesh_spans`. `shadow_caster_filter` is the shadow pass filter both paths use. On the draw-list path with `Render_parameters::lod_sampling_view_key` set (the `lod_key` of the color view sampling the maps), every pass's culling view carries a `Lod_view` from its light and the passes draw the casters' selected levels of detail, and the shadow map cache redraws a pass whose casters' levels changed (`doc/erhe/draw_list_renderer.md` R1c "Shadows").
- `Draw_indirect_buffer` -- Builds GPU draw-indirect command buffers from a span of meshes filtered by `Item_filter` (`update(meshes, mode, filter)`), from a `Render_bucket` or a draw list, or by copying prepared commands (`update(std::span<const Draw_indexed_primitives_indirect_command>)`, which also applies the debug index count clamp; `append_commands(bucket, mode, out)` prepares them).
- `Program_interface` -- Defines the shader resource layout (vertex format, camera/light/material/primitive/joint/cube blocks). Creates shader prototypes with all blocks pre-configured. `make_prototype()` takes the stages a caller put into `create_info.shaders` (a string source) and loads `<name>.*` by file only when that list is empty. `sdf_raymarch_interface` (`Sdf_raymarch_interface`) holds the blocks of the SDF raymarch variant (doc/erhe/shader_variants.md "SDF raymarch").
- `Color_pass_environment` / `make_environment_key()` -- The one builder of the environment key of every color pass (doc/erhe/shader_variants.md "Environment key").
- `Camera_buffer` -- Ring buffer client uploading camera matrices, viewport, exposure, grid and sky settings and the wind (`Wind_parameters`, see "Wind"), plus the pass's view origin and `clip_from_view_relative` (`get_view_origin()`, `get_clip_from_view_relative()`; doc/erhe/shadows.md "View-relative positions").
- `Light_buffer` -- Ring buffer clients uploading the lights: the `light_block` header (light counts, ambient, shadow map sentinels, DDGI volume, the light cluster grid; uniform block, binding 1), the shading records (storage block `light_array.lights[]`, binding 9, the shaded lights only, in slot order), the hot and cold records of the shadow-mapped lights (`light_shadowed_array.lights[]`, binding 11, and `light_shadow_world_array.transforms[]`, binding 12; see "Light records") and the `light_cluster` lists (storage block `light_cluster.data[]`, binding 10, layout in `light_cluster.hpp`). `write_view(light_projections, cluster_view, binning)` runs once per view and frame on the render phase after `Light_projections::apply()`, outside any render pass: it writes the view's light records and cluster lists into `Light_projections::view_buffers` (`Light_view_buffers`), binned into the grid of `cluster_view` (`Light_cluster_view`: the camera, viewport and projection conventions of the view's color passes) when the partition's light shading is `Light_shading::clustered`, else the single-cluster grid. `binning` (`Light_view_binning`) selects the binner: with `Light_cluster_binning::gpu`, a supported `Light_cluster_gpu_binner`, the frame's command buffer and the view's `Light_cluster_view_state`, the lists are written by the GPU binner's dispatch into a `GPU_access` range at fixed per-cluster offsets (`Light_cluster_binner::prepare()` builds only the grid and the inputs); otherwise `Light_cluster_binner::bin()` writes compact lists into a `CPU_write` range. The view state receives the binning stats in both modes. `update()` writes the header per pass and binds the view's arrays and lists when `write_view()` wrote them; otherwise it writes its own light records and the single-cluster grid. It returns `Light_buffer_ranges`, which `bind_light_buffer()` binds and `release()` releases together.
- `Light_cluster_binner` -- The light binner (`light_cluster.hpp`) and the reference of the GPU binner. `prepare(light_projections, view, config)` builds the view's `Light_cluster_grid` - `ceil(width / tile_size)` by `ceil(height / tile_size)` tiles over normalized device xy and `slice_count` view depth slices, exponential from the camera's near plane to the farthest depth a binned light reaches (`Light_cluster_config`, from `Program_interface_config::light_cluster`) - and the fp32 inputs of the tests (per slice its near and far depth and the bounds widening, per tile corner the view-space ray, per binned slot the light's range sphere in the cluster camera's node space and, for a spot light, its cone, each composed in double and rounded once); `bin_prepared()` runs the tests on the CPU, and `bin()` does both. The tests check every spot and point light's range sphere against every cluster's view-space bounds, both widened by 2^-10 relative (the sphere by its radius, the bounds by the slice's far depth) so an fp32 cluster lookup that rounds across a boundary still finds every light reaching it. A spot light that passes the sphere test of a closed cluster (no open side, see below) is also tested by its cone: the cone's half angle is `acos(outer_cos - 2^-16)`, `outer_cos` being the fp32 outer cosine the light array holds, so a fragment whose fp32 `get_spot_attenuation()` rounds across the cone's edge still finds the light, and the smooth falloff region (between the inner and the outer angle) is inside it. The cluster is replaced by the sphere around its widened bounds (radius the smaller of the half extents' L1 norm and sqrt(3) times the largest half extent, widened by 2^-10 relative); with `V` the sphere centre relative to the apex, `along` and `perp` its components along and across the emission axis, the sphere misses the cone when `cos(a) perp - sin(a) along > r` (the signed distance from the cone's lateral line, a lower bound of the distance to the cone for every half angle below 180 degrees) or, for a half angle up to 90 degrees, when `along < -r` (behind the apex plane). The cone test shares the sphere test's far-from-origin residual: its margins are relative, so a fragment of a camera far from the world origin that the cluster lookup rounds across a boundary can fall in a cluster whose cone test culled the light, contributing at most its attenuation over that LSB. Both are evaluated on squares, without a square root, from the per-slot inputs `axis * sin(a)` and `cot(a)` (`cone_reaches_bounds()`), so they stay bit-identical between the binners; a point light, an unbounded spot light and a cone widened to the whole sphere are not cone-tested. The margin is relative while the lookup's rounding grows with the distance of the camera from the world origin (the cluster-relative position is formed from fp32 view origins), so a camera far from the origin can put a fragment within about an fp32 LSB of a cluster boundary into a cluster that misses a light reaching it there; such a light contributes at most its attenuation over that LSB. The boundary clusters are open toward the outside (the outer tiles past the frustum's sides, the last slice past its far end), and slice 0 is open toward and behind the camera and sideways in every tile, because a fragment behind the cluster camera has no meaningful tile; the fragment lookup (`erhe_light_cluster_index()`, `res/shaders/erhe_light_cluster.glsl`) clamps an outside position into the boundary clusters and puts a position behind the camera in slice 0, so the lists are conservative for every fragment. The grid assumes the camera node carries no scale (positions and depths in node space are compared with ranges in world units). Each list is ascending in slot order, so its spot shadow-mapped, spot unshadowed, point shadow-mapped and point unshadowed lights are consecutive runs whose counts the cluster header carries (16 bits each). Directional lights are not binned (the shader loops them with the header's runtime counts); a spot light with `range <= 0` reaches everywhere and is in every list. A cluster asking for more than `capacity` lights keeps its lowest slots; `get_overflow_cluster_count()` and `get_max_list_length()` report the cut. The header stride is `c_light_cluster_header_uint_count`, which `Program_interface` passes to the shaders as `ERHE_LIGHT_CLUSTER_HEADER_UINT_COUNT`; `get_cluster_slot_end(partition)` is one past the last slot a list can name, and both writers of `Light_buffer` verify that the light array they bind holds it. The tests are fp32 and are the operations `res/shaders/light_cluster_bin.comp` evaluates with every intermediate `precise` (`light_cluster.cpp` is compiled with `-ffp-contract=off` on Clang, clang-cl and GCC; MSVC's cl does not contract under `/fp:precise`), so the CPU and GPU lists of the same inputs are equal bit for bit. The one residual is denormals: a GPU that flushes them to zero (Metal's fast math) can decide differently from the CPU only for a squared distance or radius below the smallest normal float, that is a light radius around 1e-19 world units, which no scene has; the cone test's squares (lateral, `t^2`, the behind-apex term) flush likewise only for lengths below about 1e-19 world units. `write_inputs()` writes the inputs in the GPU binner's input block layout; `get_fixed_byte_count()` / `get_fixed_list_stride()` size the fixed-offset layout the GPU binner writes (the same cluster headers; each list at `3 * cluster_count + cluster * ceil(capacity / 2)` uints), which the fragment lookup reads unchanged. It costs `cluster_count * (3 + ceil(capacity / 2)) * 4` bytes per binned view per frame in flight: 1.3 MB for Bistro's 1334 x 1120 viewport (9072 clusters) and about 7 MB at 3840 x 2160 (60 x 34 x 24 clusters) at the default capacity 64. The binner keeps its buffers across calls. `write_single_cluster()` writes the single-cluster grid (one cluster listing every shaded spot and point slot), which a default `Light_cluster_grid` selects for every fragment; passes whose `Light_projections` were not written by `write_view()` (previews, the BRDF slice, null-light passes) use it.
- `Light_cluster_gpu_binner` -- The GPU light binner (`light_cluster_gpu_binner.hpp`; doc/plans/clustered_lights.md C4), one per device: the compute pipeline of `res/shaders/light_cluster_bin.comp` and the ring buffer clients of its inputs, overflow counters and readbacks. `dispatch(command_buffer, binner, clusters, byte_offset, byte_count, view_state, frame_index, label)` (render phase, outside any render pass) writes the inputs of `binner`'s last `prepare()` into a `CPU_write` range, dispatches one invocation per cluster (each computes its cluster's widened bounds, walks the spot and point slots in ascending order with the CPU binner's tests and writes its list and category counts at the fixed offset; a cluster over the capacity keeps its lowest slots), records the barrier before the frame's fragment reads, and copies the dispatch's counters (overflowing clusters, longest list) into `view_state`'s readback slot of the frame. `is_supported()` is false when the pipeline did not build; views are then binned on the CPU. `request_check()` / `poll_check()` (main thread) compare every GPU-binned view of one frame with the CPU binner's lists of the same inputs (`Light_cluster_check`, MCP `get_light_cluster_check`); the checked frame starts its render phase after the request, so all its views are recorded.
- `Light_cluster_view_state` / `Light_cluster_stats` / `Light_view_binning` / `Light_cluster_binning` -- A binned view's state, owned by the view's renderer (the editor's `Shadow_render_node`): a persistent host-readable buffer with one slot per frame in flight for the GPU binner's counters (outside the ring buffers, so a slot keeps its counters however many frames the view skips), decoded by `retire(frame_index)` when the view's next frame in that slot starts binning (the dispatch frame retired), the dispatch's `Gpu_timer` (`Light cluster binning <view>`) and the latest `Light_cluster_stats` (grid counts, binned lights, capacity, overflowing clusters, longest list; for GPU binning those of the newest retired frame, `frame_index`). Steady state allocates nothing. `Light_view_binning` is `write_view()`'s binning selection; `Light_cluster_binning` is `cpu` or `gpu`.
- `Material_buffer` -- Ring buffer client uploading PBR material properties and texture handles.
- `Primitive_buffer` -- Ring buffer client uploading per-primitive world transforms, normal transforms, color, material index, and skinning data. `append_records(bucket, material_source, mode, settings, out)` writes a bucket's records into a CPU byte vector (the bytes `update(bucket, ...)` writes, id offset 0, no id ranges); the id pass overload `append_records(..., io_id_offset, id_ranges, out)` carries the id offset across buckets (start at `first_id_offset`, 1: id 0 is the background) and appends each record's `Id_range` (offset, length, the mesh held weakly, primitive index), the table an id readback resolves against. An id is 32 bits, written as RGBA8 with r the top byte (`erhe::math::vec4_from_uint()`): the record's color is its id offset, the fragment adds the facet id channel by channel, and every offset is aligned to the power of two at or above the range length so no channel sum carries; a range that would wrap 32 bits fails a VERIFY. `update(std::span<const std::byte>)` copies prepared records into a ring buffer range; `get_record_size()` is one record's size.
- `Joint_poses` -- The posed joints of a scene's skins copied for a render phase: `capture(skins)` on the thread that owns the skins (after the frame's node transforms) assigns each skin's `Skin_data::joint_buffer_index` and computes one `Joint_pose` (`world_from_bind`, normal transform, joint node as an identity key) per joint slot, in skin order.
- `Joint_buffer` -- Ring buffer client uploading the `Joint_poses` entries for skinned meshes; reads no joint node.
- `Light_set` -- The resolved set of lights a scene is shaded with (which lights get a light array slot, in slot order, which are shadow-mapped), as `erhe::scene::Light_snapshot` copies: `resolve(lights, limits)` recomputes the slot layout when invalidated or the limits changed and refreshes every slot's copy, once per frame on the thread that owns the lights (an owner whose render phase overlaps the next frame's prepare keeps one `Light_set` per frame in flight, as the editor's `Scene_root` does); `Light_projections`, `Light_buffer` and `Shadow_renderer` read the copies and index by slot. `resolve()` and `compute_light_layer_partition()` take the light array capacity (`Light_interface::max_light_count`), and the shaded total stops at the smaller of it and the limits' `max_light_count`, so every slot fits the light array. The limits (`Light_count_limits`) hold per type shadow-mapped and unshadowed counts, `max_light_count` (a light that finds the shaded total full is not shaded) and `light_shading`, which the partition (`Light_layer_partition`) carries to the shader key: `set_light_partition_axes()` sets the six `LIGHT_COUNT_*` axes for `Light_shading::loops` and `LIGHT_SHADING_CLUSTERED` for `Light_shading::clustered` (doc/erhe/shader_variants.md). `Light_shading::automatic` (limits only) resolves in the partition to clustered when more than `automatic_clustered_light_count` (16) lights are active, else to loops. A clustered partition ignores the unshadowed counts, so every active light is shaded (up to the shaded total) and the shadow counts pick the shadow-mapped ones.
- `Cube_renderer` / `Cube_instance_buffer` / `Cube_control_buffer` -- Instanced voxel cube rendering system with packed 11-11-10 bit positions.
- `Glyph_interface` / `Glyph_buffer` -- Static SSBO holding quadratic bezier glyph curve data (from `erhe::ui::extract_glyph_outlines()`) for GPU curve-based text rendering, e.g. grid axis labels in the editor's grid shader. Fixed slot convention: 0..9 = digits '0'..'9', 10 = '-', 11 = '.'. `ERHE_GRID_LABELS` is always defined for shaders (SSBOs are a hard device requirement). Bound unconditionally by `Forward_renderer` (binding point 8) so the shared bind group stays complete.
- `Texel_renderer` -- Simplified renderer for texel-space operations.
- `Pvs_residency` / `Pvs_page_streamer` / `Pvs_gpu_database` -- The potentially visible set page streaming of a `Draw_list_scene` (`doc/editor/pvs.md`): the residency policy (which stored pages hold one of `resident_pages` slots, requested around the views' query boxes, evicted farthest first beyond a one-page hysteresis, an evicted slot reused only after the frames in flight; `pvs_residency.hpp`, deviceless tests), the read task (on the executor a function given by the caller returns at each spawn) that copies pages out of the database's bits (`pvs_page_streamer.hpp`, with the upload queue to the render phase), and the resident slots the classification reads (the device-local buffer and the CPU lanes' copy). `doc/erhe/draw_list_renderer.md` Q6 "PVS resident set and page table".
- `Pvs_layered_interface` / `pvs_layer_of_depth()` / `pvs_layer_front_depth()` -- The potentially visible set bake's layered buffer (`pvs_layers.hpp`; `doc/editor/pvs.md` "Bake" 3 and 4): the `pvs_layered` storage block the standard shader's `VARIANT_PVS_DEPTH` / `VARIANT_PVS_ID` variants write (`doc/erhe/shader_variants.md`), and the geometric depth layers with their GLSL twin `erhe_pvs_layer.glsl` (deviceless tests).
- `Pvs_disocclusion_pipelines` / `Pvs_disocclusion_buffers` / `run_pvs_disocclusion_reference()` -- The bake's disocclusion passes (`pvs_disocclusion_pipelines.hpp`, `pvs_disocclusion.hpp`; `doc/editor/pvs.md` "Bake" 5): the compute pipelines over one bind group layout, their device-local work buffers, the per-dispatch parameter blocks (`make_pvs_disocclusion_parameters()` from a `Pvs_face_geometry`), the gap test `pvs_side_has_gap()`, and the CPU reference of the whole chain the GPU tests compare with bit for bit. `doc/erhe/draw_list_renderer.md` 9.2 "PVS disocclusion passes".
- `cull_lanes::pvs_lanes()` / `cull_lanes::make_pvs_query_cells()` / `cull_lanes::Pvs_resident_pages` -- The CPU lanes of the potentially visible set rule, the reference the GPU classification (`cull_classify.comp`) is checked against. `doc/erhe/draw_list_renderer.md` Q6 "PVS".
- `Light_projections` -- Computes and stores shadow projection transforms for all lights in a frame; the view-relative light matrices and the bias limits (`Light_view_relative_transforms`, `Light_shadow_limits`, parallel to the slots) are computed for the shadow-mapped slots only, the other slots keep default values; `view_buffers` (`Light_view_buffers`) holds the frame's light array and cluster lists of the view once `Light_buffer::write_view()` wrote them (`apply()` and `clear()` empty it).
- `Content_wide_line_renderer` -- Draws mesh edge lines as wide lines: the ribbon vertex shader (`content_line_ribbon.vert`, with `content_line_after_compute.frag`) expands each edge into a screen-space quad straight from the mesh's edge-line vertex buffer, vertex `6 * edge + corner` (corners a d b / b d c, two triangles), so a frame writes no per-edge data. The feed has two halves: the static `prepare_mesh(mesh_memory, mesh, lod_level, settings, line_width, depth_pull, group, draw_lists, Content_wide_line_feed&)` (on the thread that owns the mesh; the editor's prepare phase) appends one `Content_wide_line_record` per primitive with edge lines - the edge-line and joint buffer ranges of the LOD level the caller prepares it with (`lod_level` above 0: that level of the variant the draw lists draw, `Primitive::get_resolved_renderable_mesh()` for the optimized variant, clamped like the draw list entries by `Lod_chain::get_clamped_level()`, when it has edge lines; otherwise the original variant's), `world_from_node`, the color, width, depth pull ("Depth pull"), group, whether the mesh is skinned and its joint slot - and counts the mesh. A primitive whose drawn variant has a LOD chain also gets the edge lines of every level of the chain in `Content_wide_line_feed::level_edges` (`Content_wide_line_level_edges`; level 0 and a level without its own edge lines the original variant's; the record's `first_level_edges` / `level_edge_count`), and with `draw_lists` (`Content_wide_line_draw_lists`: the scene's `Draw_list_scene` and the frame it published) the primitive's color entry in the published lists (`color_entry`, `Draw_list_scene::find_published_color_entry()`). The color is resolved from the pass's `Primitive_interface_settings` and the mesh's item flag bits by the rule of the primitive record writers, `Primitive_interface_settings::get_pass_color()` (the color source; the selected, hovered and active item colors, see Notes); the `id_offset` source writes the zero color the bucket path's records outside the id pass carry (id offset 0); `add_feed(feed, lod_view)` (render phase) queues the records' draws without reading any mesh, a skinned record with joint data taking the skinned shader variant (`ERHE_USE_SKINNING`; the edge-line joint buffer and the `joint` block from `set_joint_buffer()`); with `lod_view` (`Content_wide_line_lod_view`: the records' `Draw_list_scene`, the frame and the view's color culling view, after the frame's classification) a record with level edge lines and a color entry draws the level its entry draws in that view when the view's LOD column selected it (`Draw_list_scene::get_published_entry_lod_level()`, `doc/erhe/draw_list_renderer.md` R1c), clamped to the record's levels, and otherwise the level it was prepared with; a record whose edge lines are empty queues nothing. `add_mesh()` is both on one thread. `set_view_params()` takes the frame's views, depth conventions and line bias margin ("Edge line depth"); `render(encoder, render_pass, pipeline, blend, group, multiview)` takes its pipelines for the format of the pass from a cache of its own and writes each drawn record's view block (cameras, `world_from_node`, color and width, depth pull, base joint) on its first draw and draws `6 * edge_count` vertices. `make_content_wide_line_renderer(device, interface, Content_wide_line_shader_set)` takes the single-view, skinned and multiview variants (only `single_view` is required). A primitive whose original variant carries indexed edge lines draws them instead ("Indexed edge lines").

## Public API
- Create `Program_interface` with a vertex format and config.
- Create `Forward_renderer` / `Shadow_renderer` with the program interface.
- Each frame, call `forward_renderer.render(params)` or `shadow_renderer.render(params)`; a renderer that prepares on one thread and draws on another calls `forward_renderer.prepare(...)` into a `Render_bucket_snapshot` it keeps per frame in flight and `forward_renderer.render(draw_parameters, snapshot)` later.
- Buffer classes (`Camera_buffer`, etc.) have `update()` methods that return `Ring_buffer_range` for binding.

## Dependencies
- erhe::graphics (Device, Ring_buffer_client, Shader_resource, Shader_stages, Texture, Sampler, Render_pass, Buffer, Gpu_timer)
- erhe::renderer (renderer_config: generated renderer configuration)
- erhe::scene (Camera, Light, Mesh, Skin, Node, Mesh_layer)
- erhe::primitive (Material, Primitive_mode)
- erhe::dataformat (Format, Vertex_format)
- erhe::math (Viewport)
- erhe::ui (Glyph_outline_set for GPU glyph curve data)
- erhe::task (Parallel_batch of the startup builds)
- glm

## Notes
- Buffer binding points are defined as macros in `buffer_binding_points.hpp` (0-10). The GPU light binner's compute layout has its own bindings 0-2 (inputs, lists, counters).
- All GPU buffers use the ring buffer pattern for lock-free multi-frame usage, except `Cube_instance_buffer` and `Glyph_buffer` which are static (uploaded once at init).
- `Primitive_buffer` supports ID-based GPU picking by assigning unique ID offsets to each primitive.
- `Primitive_interface_settings::get_pass_color(item_flag_bits)` is the record color of every writer for a color source other than `id_offset` (the bucket and draw-list primitive records, the wide-line edge records): white for `mesh_wireframe_color`; for `constant_color` it picks one of three constant colors per primitive: `constant_color_active` for a selected entry that also carries every bit of `active_item_flag_bits` (the selection outline pass sets both, see `doc/editor/active_item.md` D5), `constant_color1` for an entry that carries a bit of `hovered_flag_bits` without being selected, and `constant_color0` otherwise. The two bit masks are the application's (the editor passes `Editor_item_flags::active_item` / `Editor_item_flags::hovered`); the library names no hover or active-item bit. `constant_color_active` is optional; when it is unset the writers substitute `constant_color0`, so a pass that does not distinguish the active item needs no change.

### Startup builds
`Gpu_cull_classifier`, `Overdraw_counter` and `Light_cluster_gpu_binner`
take an `erhe::task::Parallel_batch` and add their programs and compute
pipelines to it instead of building them in the constructor; the object is
usable after the caller's `run()` of the batch, which applies the build
results (the error lines, the fallbacks to the CPU paths) in the finish of
its entries. `add_shader_stages_build()` and `add_compute_pipeline_build()`
(`startup_builds.hpp`) are the entries an owner adds for one program: the
build makes the `Reloadable_shader_stages` from the create info and, for the
compute variant, the `Compute_pipeline` on them when they are valid (named
after the stages, laid out by their bind group layout); the finish registers
the stages with the `Shader_monitor` and then calls the owner's own finish.
A create info refers to interface blocks the owner keeps, so the owner
completes each block before it adds the entry. The editor's use is in
`doc/editor/prewarm.md` "Renderer programs".

### Content edge line widths

The line width passed to `Content_wide_line_renderer::prepare_mesh()` / `add_mesh()` is a full
line width:
- **Negative** `w`: a constant screen-space line `-w` logical pixels wide,
  multiplied by `Camera_view_input::pixel_scale` (physical pixels per logical
  pixel of the render target: the window display scale for a desktop
  viewport, 1.0 for a headset eye) to get framebuffer pixels. It does not
  depend on the viewport size, the projection or the field of view, and
  matches `erhe::renderer::Primitive_renderer::set_thickness()` for the same
  value (`doc/erhe/renderer.md` "Line widths").
- **Positive** `w`: a distance-scaled width.

The `Content_line_width_gpu_test` cases of `erhe_scene_renderer_gpu_tests`
feed one edge through the renderer and check the exact pixel width across
viewport sizes, fields of view, orthographic projection and pixel scales.

### Edge line depth

`content_line_ribbon.vert` gives an edge line's ribbon a depth that passes the
depth test against the faces it lies on, at every view angle and distance.

- Bias: each endpoint of the clipped edge moves toward the camera by
  `erhe_line_surface_bias_ndc()` of `erhe_line_surface_bias.glsl`, the bias
  of the debug renderer's surface lines (`line_simple.vert`): the margin in
  depth buffer ULPs at the endpoint's depth, times the slope factor of the
  face (`tan(theta)` clamped to 1 .. 8). The endpoint takes the larger of its
  two faces' biases, since the ribbon covers both faces at both endpoints and
  the steeper face changes depth faster across the line's footprint. The
  margin is `set_view_params()`'s `line_bias_margin`; the depth range sets
  `window_to_ndc_scale` (2 for `negative_one_to_one`, 1 otherwise). With
  reverse depth the bias is a fixed fraction of the distance along the view
  ray, whatever the near plane; with forward depth it grows with the square of
  the distance over the near plane. The editor passes
  `Render_settings::edge_line_bias_margin`, the snapshot of
  `Mesh_component_style::edge_depth_bias` ("Edge Depth Bias", default 1024),
  the margin the debug renderer's surface lines use.
- Ribbon depth: each of the quad's four corners takes the depth, at its own
  screen position, of the plane through the edge perpendicular to the
  averaged face normal (the bisector plane), or of the plane of a face where
  that is nearer the camera (`clip_depth_direction`). A face takes part on a
  corner when it faces the camera and its interior lies on the corner's screen
  side of the edge: the sign of the homogeneous 2D determinant of the clipped
  endpoints and the face's interior tangent. On a convex edge the bisector is
  nearer on both sides and the ribbon is the bisector plane; on a concave edge
  each half of the ribbon lies on the face beside it, and the depth
  interpolated across the quad's two triangles is nowhere behind either face.
  Every plane is built from the clip space direction of a vector at the
  clipped endpoint (its NDC tangent), so no point off the edge is projected.
- Interior tangent: `sign * cross(normal, position1 - position0)` of each
  face, in node (bind) space and mapped to world space like a position
  difference. The endpoint form reads the sign from `normal.w`
  (`erhe::primitive::write_edge_line_endpoints()`); the indexed form uses +1
  for face A and -1 for face B, which point toward the third vertices. A
  boundary edge's face B is face A's plane on the other side, so its ribbon
  is that plane; an edge without a face (`w` 0) takes the bisector alone.
- Test: `Content_line_depth_gpu_test` of `erhe_scene_renderer_gpu_tests`
  fills two faces meeting at one edge (depth writes on), draws the edge with
  the editor's `less_or_equal` test and counts the line's pixels that pass, in
  reverse and forward depth: a concave and a convex edge of 3 degree faces
  seen 8 degrees above them at distance 20, a flat edge seen 3 degrees above
  it (the bias alone), a surface four bias distances in front of a flat edge
  (hidden) and a quarter of one (visible), and the concave edge at near
  planes 0.03 and 0.3 (reverse depth).

### Depth pull

A pass can draw its fills and its edge lines nearer to the camera than they
are, by a distance in meters, so that geometry lying a little under another
surface passes the depth test and geometry further behind it does not. The
pull changes depth only: every vertex keeps its pixel.

- Inputs: `Base_render_parameters::depth_pull` for the fills (the camera
  block's `depth_pull`, written by `Camera_buffer::update()` and
  `update_views()`), and `Content_wide_line_record::depth_pull`, given to
  `Content_wide_line_renderer::prepare_mesh()` or `add_mesh()`, for the edge
  lines (the view block's per-dispatch `depth_pull`). 0 is no pull; every
  pass that sets none draws as before.
- `erhe_depth_pull()` of `erhe_depth_pull.glsl` moves a clip position `pull`
  meters nearer along the view axis and rewrites its `z` alone. Perspective
  (the view origin's clip position has `w` 0): `w` is the view depth `d`,
  and `z` is set to `(a + B / (d - pull)) * w` with `B` the view origin's
  clip `z` and `a = (z - B) / d`. Orthographic (`w` 1): `z` moves by `pull`
  times `z_per_meter`, the length of the projection's depth row signed by
  `clip_depth_direction`. The pulled depth stops at the near plane
  (`view_depth_near`; the camera block's, and the content wide-line camera
  entry's), and a vertex already in front of it is not moved.
- `standard.vert` pulls `gl_Position` after the position is computed in
  every variant; `content_line_ribbon.vert` pulls the clipped endpoints of an
  edge before its surface bias ("Edge line depth"), so an edge line keeps
  its place on a fill pulled by the same amount.
- A meter of pull is a meter at every distance, in reverse and forward
  depth, which a rasterizer depth bias in depth buffer units is not. The
  depth between a triangle's vertices is interpolated linearly in screen
  space, so inside a large triangle seen at a grazing angle the pull is a
  little larger than at its vertices, never smaller.
- Multiview passes take the first view's origin for every view
  (`Camera_buffer::update_views()`), so the second eye's pull is off by the
  eye separation's component along the view axis.

### When `Material_set::update()` writes

`update()` writes a fresh copy of the whole record payload, and resets and
repopulates the texture heap from it, when membership changed, when
`invalidate()` was called (device-level events the materials know nothing
about), or when any live slot's material reports a change serial other than
the one recorded at that slot's last record write. Otherwise it returns and
the copy bound this frame is the one already there.

Every call, written or clean, publishes the buffer copy and the texture heap
the caller's device frame (the role-keyed `Device::get_frame_index()`) binds,
so `update()` runs once per frame on the thread that prepares the frame,
before the frame's first `bind()`; `bind()` / `unbind()` read only what was
published for their frame and verify it was. A write goes to a copy and a
heap no unretired frame was published with, so the render thread may record
frame F while the main thread updates for frame F + 1
(`doc/erhe/draw_list_material_set.md` D9).

Every input a record is built from is a property of
`erhe::primitive::Material`, and `Material::get_change_serial()` advances on
every one of them, plus on a texture graph bake that lands a different texture
behind a slot's `Texture_reference` (`Material` registers as a
`Texture_reference_user` of the slots it holds). So the per-frame cost of a
frame in which nothing was edited is one integer compare per live slot, and a
material that was edited is detected without re-reading its 26 layered
properties and five texture slots.

`Material_slot::recorded_serial` is empty while the slot has never been
written. A material's serial starts at zero, so "not yet written" cannot be
spelled as a serial value; `allocate_slot()` clears it, which is what makes a
slot handed to a new material gather on the next update.

`Draw_list_scene::check_material_changes()` gates the same way on the same
serial: it re-derives a watched material's shader-variant identity hash only
when the serial moved, and re-registers the objects using a material whose
hash then changed. The two are separate because they answer different
questions - a record input change dirties the material buffer, while a
shader-variant axis change moves an object between draw lists.

### The default material slot

Slot `Material_set::default_material_slot_index` (0) is reserved: it is alive
from construction, holds no `Material`, is never handed out by
`allocate_slot()`, and every `Material_set::update()` writes
`get_default_material_record_inputs()` into it, and slot 1 beside it (see
below). Slots for materials therefore start at 2.

That is the slot a primitive with no material of its own names: the primitive
record writer stores index 0 for a null `Mesh_primitive::material`, so an
unbound mesh renders erhe's default look - `Material_values` at its defaults
(roughness 0.5, metallic 0, opaque, no textures) with base color 0.18 grey,
which is UsdPreviewSurface's unbound `diffuseColor` and the same constant the
USD importer uses for an unauthored one. Slot 1
(`vertex_colored_default_material_slot_index`) is the same record with a
white base color, and the writer names it for an unbound primitive whose
mesh authored vertex colors (`Buffer_mesh::has_vertex_colors`): the shader
multiplies base color by vertex color, so white makes the vertex colors the
albedo, the way Storm shades a mesh with no material binding by its
`primvars:displayColor` (a bound material's base color multiplies the vertex
color, glTF `COLOR_0` semantics). Material slots start at
`first_material_slot_index` (2).

The reserved record is written once per buffer update, not per primitive; the
set holds no `Material` object for it, so it costs one record and no
membership.

### Material records

`Material_interface` builds the `Material` struct of `material_block`
(`material.materials[]`, binding 0, std430) at startup in one of two
layouts with the same member names and order: every float field as a
32-bit float (496 bytes per record), or as a 16-bit float (`float16_t`,
`f16vec2`, `f16vec4`; 304 bytes) when `use_half_material_records()` holds
(`Material_interface::half_records`): the device reports
`storage_buffer_16bit_access` and `shader_float16`, and
`Graphics_config::material_record_half` is `on`, or `auto` on Android. The
texture handles, the channel selectors, the input sources and the BxDF
model stay 32-bit in both. `Material_buffer::write_record()` packs the
float fields with `glm::packHalf1x16` for the half layout; every shader
reads a float field through a conversion (`float(material.metallic)`,
`vec4(material.base_color)`), the identity on the 32-bit layout, so both
layouts compile from the same sources. The half layout rounds each field
to 2^-11 of its magnitude: texture offsets and scales to that fraction of
a texture (within the fp16 texcoord bound of 2048 texels), colors below
8-bit quantization, emissive to 65504 at most. The startup log line
"Material records: ..." names the layout in effect.

### Detail blend fields of a material record

The record's tail after `input_sources` carries the detail blend values of
`erhe::primitive::Material` (`doc/plans/detail_blend_weight_design.md` BD2):
`uvec2 detail_blend_channels` (the weight channel of vertex color 0 and the
height channel of the slot's texture, as component indices), which completes
the 16 bytes of `input_sources`; the detail blend slot's `rotation_scale`
(`vec4`); `vec4 detail_blend_parameters` (height influence, transition
width, noise amount, noise scale); the slot's texture handle
(`uvec2 detail_blend_texture`) and its `offset` (`vec2`). The leaf fields
and the layer material fields ("Layer material fields of a material record")
follow, and the struct ends with the second layer `uvec4`, a multiple of 16
bytes. `Material_record_inputs`
holds the same fields (`detail_blend_channels`, `detail_blend_parameters`,
`detail_blend_texture`) and the default records the property defaults. The
switch and the noise space are no record fields: they are shader variant
axes.

### Terrain UV scale of a material record

`terrain_uv_scale` (float or half, after `thickness`, in the padding before
the layer material fields) is `Material::get_terrain_uv_scale()`, the metres
per texcoord 0 unit that the `terrain_uv` texgen mode multiplies texcoord 0
by (`doc/erhe/shader_variants.md` "Texgen modes"); the default records hold 1.

### Wetness of a material record

`wet_roughness` and `wet_darkening` (float or half each, after
`terrain_uv_scale`, in the padding before the layer material fields, so the
record size is that of the fields before them) are the material's `Layer_wetness` values
(`doc/erhe/primitive.md` "Layer materials"), read under
`ERHE_USE_LAYER_WETNESS`; the default records hold 0.15 and 0.4.

### Macro variation of a material record

`macro_strength` (float or half, after `back_reflectance`, in the padding
before `back_base_color_roughness`) and `macro_color_scale_0`,
`macro_color_scale_1` (vec4 or f16vec4 each, after the layer material fields:
the color in rgb, the noise scale in metres in w) are the material's
`Macro_variation` (`doc/erhe/primitive.md` "Layer materials"), read under
`ERHE_USE_MACRO_VARIATION`. The two vec4s are the 32 bytes the feature adds
to a 32-bit record (16 to a half record).

### Layer material fields of a material record

The record ends with `uvec4 layer_materials_low` and `uvec4
layer_materials_high`, 32-bit in both layouts: the record indices, in the
same buffer, of the material's layer materials 0 .. 3 and 4 .. 7
(`doc/erhe/primitive.md` "Layer materials"), 0xffffffff for an empty entry
and for every entry of a material without layers. The first starts at the
16-byte boundary after `wet_darkening`. `Material_record_inputs` holds the same
two fields, which `Material_buffer::write_records()` fills from the set's
layer slots (`slot_layers`, beside `slot_materials`): they are a property of
the set, not of the material.

### Layer materials in a material set

`Material_set::sync_layer_materials()`, the first step of every `update()`,
makes the layer materials of a layered member members too: a live slot that
has a library or an object reference takes a layer reference
(`Material_slot::layer_use_count` of the layer's slot) to each layer
material of its material, allocating the layer's slot when it has none, and
records the slots (`Material_slot::layer_slots`) and the material's change
serial they were taken at (`layer_serial`); the list is reread only when
that serial moved. A slot that loses its last library and object reference
lets its layers go, and is freed once no layer reference holds it either; a
slot held only as a layer holds no layers of its own, so a cycle of layer
lists frees with its last outside reference. A layer material is therefore
a member, its record written and its textures in the heap, while a layered
material is drawn, also when no mesh uses it. Slots are free-listed and
stable while referenced, and every write covers every slot, so the layer
indices of a written copy name the slots of that copy. `get_layer_slots()`
reads a slot's layer slots; `erhe_scene_renderer_tests` covers membership,
a list change, a layer that is also in the library, and a cycle.

### Where a material record's base color and alpha come from

A material record carries `uvec2 input_sources` -
`erhe::primitive::Material_input_source` for the base color and for the
fragment alpha - beside `uvec4 texture_channels`, followed by the detail
blend fields above. `value` (0) is the multiply the shader has always done:
the material's factor, the slot's texture where one is bound, and the mesh's
vertex color where the mesh carries one. `vertex_color` (1) makes the mesh's
color attribute that input on its own, the factor and the texture unread;
`standard.frag` and `erhe_ray_hit.glsl` both branch on it. That is what lets
an ordinary material take its base color from `primvars:displayColor`, which
slot 1 above can only do because its own base color is white.

### Draw order of the blending classes

The color draws classify each primitive by `erhe::primitive::Blending_class`
(doc/erhe/primitive.md "Blending classes"): `bucket_primitives()` through
`Shader_key::get_blending_class()`, the draw lists through
`get_blending_class(const Material*)`, so both paths agree, a primitive
without a material included. `Blending_mode_policy` selects one class
(`opaque_primitives_only`, `alpha_tested_primitives_only`,
`translucent_primitives_only`) or all of them (`allow_all`), and
`Draw_blending_selection` does the same for the draw lists. A pass that
takes several classes draws them in `blending_class_draw_order` - opaque,
alpha tested, translucent - in `Forward_renderer::render()` and in
`Draw_list_scene::draw_color()` alike, so a single `allow_all` pass (the
previews, `src/example`) keeps every discarding draw after every opaque one.
Opaque and alpha-tested draws are drawn with blending off, translucent ones
with `color_blend_premultiplied`, unless the pass overrides the blend state.

`standard.frag` computes the fragment alpha right after the base color and
runs the alpha-test / screen-door discard after the material inputs and the
derivatives the lit path takes (the implicit-LOD material texture samples,
the shadow receiver plane, the specular anti-aliasing derivatives below),
before the ambient term and the light loops: a discarded fragment is not
lit, and every derivative stays in uniform control flow.

Shadow occluders are opaque only (both the draw lists and the bucket
path): the position-only caster variants have no alpha test, and the
occluder lists hold no discarding draw. With the shadow tint maps, leaf,
alpha-tested and light-filtering translucent primitives are tint casters,
drawn after the occluders of each pass (doc/erhe/shadows.md "Transparent
shadows"); without them they cast as before (a leaf as an occluder, the
others nothing).

### Light records

The lights are uploaded as three std430 storage arrays (`Light_struct`,
`Light_shadowed_struct` and `Light_shadow_world_struct` in
`light_buffer.hpp`; GLSL structs `Light`, `Light_shadowed`,
`Light_shadow_world`), split by what the fragment light loops read (hot) and
what only the debug views read (cold):

| record | block, binding | index | members | bytes |
|---|---|---|---|---|
| shading, every shaded light | `light_array.lights[]`, 9 | slot | `position_and_inner_spot_cos`, `direction_and_outer_spot_cos`, `radiance_and_range` (vec4 each) | 48 |
| hot shadowed, every shadow-mapped light | `light_shadowed_array.lights[]`, 11 | shadow record | the three shading vec4s, `view_origin` (xyz, raster vertex depth bound), `shadow_params` (caster vertex rounding, 2D layer, cube index, distance rays valid 1 / 0), `texture_from_view_relative`, `view_relative_from_texture` (mat4 each), `mobile_bias` (texel size at unit depth, perspective flag; the normal offset lookup, `doc/erhe/shadows.md` "Normal offset bias") | 224 |
| cold, every shadow-mapped light | `light_shadow_world_array.transforms[]`, 12 | shadow record | `texture_from_world`, `world_from_texture` (mat4 each) | 128 |

A shadow-mapped light's loop iteration reads its hot record only: the
shading fields and everything `sample_light_visibility()` and
`sample_point_light_visibility()` (`erhe_light.glsl`) read, in one
contiguous record with no dependent load. The 2D lookup reads both
view-relative matrices in full (the projection, the receiver plane through
`transpose(view_relative_from_texture)`, the bias rows), so they stay mat4;
a point light reads only the first 80 bytes. The unshadowed loops and the
ray-hit loops (`erhe_ray_hit.glsl`) read the 48-byte shading records. The
cold records serve shader debug `shadowmap_texels` and `shadow_debug.vert`,
which read record 0, 2D layer 0, only when a 2D shadow map exists
(`directional_shadow_count + spot_shadow_count > 0`; otherwise they draw no
pattern).

The shadow record index is the slot less the unshadowed slots before it:
slots are type major with the shadow-mapped lights first within a type
(doc/erhe/shader_variants.md "Light array layout invariant"), so it equals
the 2D shadow map layer for directional and spot lights and the 2D layer
count plus the cube index for point lights. The shaders compute it with no
memory access: the loop path adds the shadow-mapped counts of the preceding
categories (compile-time `ERHE_LIGHT_COUNT_*`), the clustered path
subtracts a per-category base formed once per fragment from the
`light_block` counts, and the distance caster and the debug views use
`erhe_light_shadow_record(slot)` (`erhe_light_record.glsl`).
`Light_buffer::write_light_records()` writes all three arrays and verifies
that the index agrees with the shadow layer and cube hand-out. Each array
holds at least one (zero) record, so no storage range is empty. They are
written once per view and frame by `write_view()`, or per pass by
`update()` for passes without view buffers.

### Muted and solo lights

`Light_count_limits::filter` (`Light_filter`, `shader_key.hpp`) holds two
`Item_flags` masks the application chooses: while any light carries a bit of
`solo_flag_bits`, only those lights are shaded; otherwise a light carrying a
bit of `muted_flag_bits` is not. `is_light_shaded()` is `Light::is_active()`
plus that rule, and `has_solo_light()` decides which half applies.
`compute_light_layer_partition()` and `Light_set::resolve()` both apply it, so
a filtered light gets neither a light slot nor a shadow map and the shader
variant's light counts agree with the light set. A filter change is a light
change: the application invalidates the light set
(`Scene_host::on_light_changed()`) when it sets or clears one of the bits. The
default filter (both masks 0) shades every active light. The editor's use is
`doc/editor/light_mixer.md`.

### Microfacet BRDFs

`isotropic_brdf()`, `anisotropic_brdf()` and `slope_brdf()`
(`res/shaders/erhe_bxdf.glsl`, `erhe_ggx.glsl`) return the BRDF times
`cos_i`. Sources:

- Walter, Marschner, Li, Torrance 2007, "Microfacet Models for Refraction
  through Rough Surfaces": the BRDF `F D G / (4 cos_i cos_o)` (eq. 20) and
  the GGX distribution `D` (eq. 33).
- Heitz 2014, "Understanding the Masking-Shadowing Function in
  Microfacet-Based BRDFs": the anisotropic `D` (eq. 85), `Lambda` (eq. 72, 80
  and 86) and the height-correlated `G = 1 / (1 + Lambda_o + Lambda_i)`
  (eq. 99).
- Schlick 1994 for `F`. `F0` of a dielectric is `0.16 reflectance^2`, as in
  Filament; of a metal it is the base color.

`alpha` is `roughness^2`, per axis for the anisotropic models. The diffuse
part is Lambert's, `(1 - F) (1 - metalness) base_color / pi`. With directions
in the shading frame (`x` tangent, `y` bitangent, `z` normal) the shader
evaluates these forms, which divide by no cosine:

- isotropic `D = alpha^2 / (pi (sin^2 + alpha^2 cos^2)^2)`: eq. 33 with
  `cos^4` multiplied into the bracket;
- anisotropic `D = a (a / q)^2 / pi`, `a = alpha_x alpha_y`,
  `q = (alpha_y x)^2 + (alpha_x y)^2 + (a z)^2`: eq. 85 likewise, the
  bracket scaled by `a^2`;
- `G / (4 cos_i cos_o) = 1 / (2 (cos_i r_o + cos_o r_i))`, where
  `r = cos (1 + 2 Lambda) = sqrt((alpha_x x)^2 + (alpha_y y)^2 + z^2)`, for
  the isotropic model `sqrt(alpha^2 + (1 - alpha^2) cos^2)`.

`slope_brdf()` is the same model with `G` and the division by
`4 cos_i cos_o` left apart. The functions differ in their limits:

- `anisotropic_brdf()` keeps `q` above 1e-7, which lowers the peak of a lobe
  with `alpha_x alpha_y` below 3e-4 (roughness 0.13 on both axes), and
  `G / (4 cos_i cos_o)` below 1, which lowers grazing highlights;
- `slope_brdf()` keeps `4 cos_i cos_o` above 0.01.

`scripts/rc_texel_verify.py` holds a Python copy of `isotropic_brdf()`.

### Specular anti-aliasing

`anisotropic_brdf()` (`res/shaders/erhe_bxdf.glsl`) widens its GGX lobe by a
kernel roughness added to each alpha^2 (Kaplanyan, Hill, Patney, Lefohn 2016,
"Filtering Distributions of Normals for Shading Antialiasing"; Tokuyoshi 2017,
"Error Reduction and Simplification for Shading Anti-Aliasing"; Tokuyoshi and
Kaplanyan 2019, "Improved Geometric Specular Antialiasing", whose section 3.2
gives the half vector form and whose section 4.1 takes the normal in place of
the half vector), so a highlight that changes faster than a pixel does not
alias. Both
kernel forms below use the pixel filter's standard deviation `sigma` 0.5 and
the clamp `Kappa` 0.18; they are not equal estimates (the half vector form
squares an L1 footprint, the normal form sums squared derivatives, so they
can differ by up to a factor of 2). The function takes the kernel as an
argument and takes no derivative itself: the light loops of `standard.frag`
are non-uniform control flow (the per-light `N_dot_L` and range branches,
and in clustered mode neighbouring pixels walking different cluster lists),
where a derivative is undefined. `standard.frag` takes every derivative the
kernel needs once per fragment, in uniform control flow next to the shadow
receiver plane and ahead of the lightmap branch, and evaluates the per-light
part without derivatives, so the loop and clustered paths shade the same
pixels identically.

The mode is `Specular_anti_aliasing` (`shader_key.hpp`), the
`SPECULAR_ANTI_ALIASING` variant axis (doc/erhe/shader_variants.md
"Specular anti-aliasing"): the renderers' `specular_anti_aliasing`
parameters (default `normal_kernel`) set it on the variants that call
`anisotropic_brdf()`, and each variant holds only its mode's code.

- `off` - no kernel.
- `normal_kernel` - from the screen space derivatives of the shading normal
  (after normal mapping), once per fragment: `var_x = sigma^2 (dot(dN/dx,
  T)^2 + dot(dN/dy, T)^2)`, `var_y` likewise with `B`, kernel `min(2 var,
  Kappa)`. Filament evaluates this kernel on the geometric normal; the
  shading normal is used here so that normal map detail finer than a pixel
  is filtered as well, since that is the normal the BRDF sees. A
  flat-shaded face without a normal map gets no kernel.
- `finite_difference` - the kernel the function took before the modes
  existed: the footprint `|dH/dx| + |dH/dy|` of the shading frame half
  vector's xy, per light. Once per fragment (`specular_aa_begin_fragment()`)
  it forms the view direction in the shading frame and the position, `T`,
  `B` and `N` of the fragment's x and y quad neighbours: value plus or minus
  the fine derivative (`dFdxFine` where the GLSL version has it), the sign
  from the derivative of the pixel's own column / row parity, so both pixels
  of a pair difference the same two pixels as `fwidth()` does whatever the
  quad alignment. Per light (`specular_aa_light_kernel()`) the half vector
  is evaluated at the fragment and at both neighbours, the light vector
  moving with the position for spot and point lights. That is six
  normalizes per light where the former code had three (its `wo`, `wi`,
  `wh`, which `anisotropic_brdf()` no longer computes), plus three per
  fragment; `off` and `normal_kernel` have none per light.

  Comparison with the former in-loop `fwidth()` (the parent of this change,
  Debug, Metal, 960x540): with one directional light on the default scene's
  brushed-metal polyhedra (two cameras) the 8-bit images are identical. With
  one spot or one point light over a brushed-metal (Titanium) sphere and a
  Gold torus, 455 to 2718 pixels differ, by 2 on average and at most 74,
  along silhouettes and the `N_dot_L` terminator: the pixels whose quads
  were split by the former per-light branch, where its derivative was
  undefined, plus small rounding differences of the neighbour light vector.
  The former derivative's own coarseness was implementation-defined
  (`fwidth()` may be coarse), so it is not a reference beyond the
  hardware it was measured on.

Compute shaders (`erhe_ray_hit.glsl`) do not define the axis and pass a
zero kernel. The BRDF slice (`brdf_slice.frag`, a constant normal) defines
`finite_difference` and takes `fwidth()` of the half vector (uniform control
flow there). Every editor color pass, the material, brush and scene
previews and the thumbnails included, draws through `Composition_pass`,
which passes the frame's graphics preset mode
(`Graphics_preset_entry::specular_anti_aliasing`);
`Scene_preview::prewarm_variants()` warms the preset's mode and shadow
axes, and `Thumbnails` marks its slots stale on a graphics preset change so
each re-renders on its next draw.

### Wind

`Wind_parameters` (`camera_buffer.hpp`) is the wind of the foliage
animation: `wind` holds the world-space wind velocity in xyz (heading times
speed, m/s) and the turbulence factor in w; `wind_time` holds in x the wind
time as a fraction [0, 1) of the period `c_wind_time_period` (1024 s) and
in y the period in seconds (`make_wind_time()`, which wraps in double
precision; all zero, the default, gives zero motion);
`wind_frequency_ratios` and `wind_amplitudes` hold per branch level (index 0
level 0, 1 level 1, `c_wind_branch_level_count`) the K = 4 sinusoids of
"Wind spectrum"; `wind_gust_waves` holds the `c_wind_gust_wave_count` = 3
plane waves of "Gusts" (xy the wave vector, z the advected phase, w the
amplitude); `wind_leaf_waves` (xyz the wave vector, w the advected phase) and
`wind_leaf_amplitudes` hold the `c_wind_leaf_wave_count` = 4 waves of "Leaf
flutter". The advected phases come from "Advection". `Camera_buffer::update()` / `update_views()` take it after
`Sky_parameters` and write it into the camera block fields of the same names
(`vec4 wind`, `vec4 wind_time`, `vec4 wind_frequency_ratios[2]`,
`vec4 wind_amplitudes[2]`, `vec4 wind_gust_waves[3]`, `vec4 wind_leaf_waves[4]`,
`vec4 wind_leaf_amplitudes` at the end of `Camera`; the GLSL declaration is
generated from the same `Shader_resource`). `Wind_parameters` compares with
`==`; the shadow map cache redraws a pass with a swaying caster when it
changes. It reaches the passes that draw
scene meshes through `Base_render_parameters::wind_parameters` (forward,
depth-only and draw-list passes) and `Shadow_renderer::Render_parameters::
wind_parameters` (every 2D and cube shadow pass); the default is zero wind
and time, which the other passes (sky, cube, texel, ray trace) write. The
editor fills it from the scene's `Wind_config`
(`doc/editor/settings_codegen_scene_reference.md` "Wind") and its
simulation time.

### Wind spectrum

`wind_spectrum.hpp` samples the motion spectrum of thesis 4.5 on the CPU;
the editor calls `set_wind_spectra(parameters, speed)` in
`Scene_root::update_wind()`, when the effective `Wind_config` changes, and
leaves the spectra zero when the wind is disabled.

- A branch level (`sample_branch_spectrum(fh, zeta, vm)`) has the amplitude
  spectrum `A(f) = sqrt(Pw(f)) / sqrt((fh^2 - f^2)^2 + (gamma f)^2)` with
  the wind power spectrum `Pw(f) = vm / (1 + f / vm)^(5/3)`
  (`get_wind_power()`, thesis 4.15, 4.16; vm below 0.1 m/s takes the shape
  at 0.1 m/s). The damping is `gamma = 2 zeta fh` in Hz, so the damping
  ratio `zeta` is 1 at critical damping. The leaf level
  (`sample_leaf_spectrum(vm)`) is `sqrt(Pw(f))` alone over 0.5 - 8 Hz;
  the leaf waves weigh the same spectrum at their own frequencies ("Leaf
  flutter").
- Sampling: K = 4 (`erhe::scene::c_wind_spectrum_sample_count`) logarithmic
  bands tile the range; a branch level's range is `[2 fh / 2^(8/3), 2 fh]`
  (bands of ratio `2^(2/3)`, so fh lies inside the third band), the leaf's
  0.5 - 8 Hz. Each sample sits at a fixed fraction of its band's
  logarithmic width (0.5858, 0.4495, 0.4142, 0.5352), so the frequency
  ratios are incommensurate (thesis 4.5.3). Sample k has the amplitude
  `A(f_k) sqrt(band width)`; the amplitudes are scaled so the summed
  signal has a root mean square of 1 (`sum a_k^2 / 2 = 1`). A sample's
  frequency ratio is `f_k / fh` (for the leaf, f_k in Hz).
- Levels: level 0 is a 4 m trunk (`c_wind_level0_reference_length`,
  `fh = 2.55 L^-0.59` Hz = 1.13 Hz, `get_branch_resonance_hz()`, thesis
  4.20) with `zeta = 0.9`; level 1 a 1 m limb (2.55 Hz) with `zeta = 0.4`.
  A branch of another length uses the same ratios times its own fh.
- Time: the shader rounds every branch sinusoid's frequency to whole cycles per
  period and multiplies the whole cycle count by the period fraction
  (`round(f P) * x`), so the motion is continuous across the wrap and the
  phase error stays about 1e-3 cycle at 10 Hz however long the session.

### Gusts

The gust field (thesis 2.3.2) is a factor `1 + g(x, t)` on the wind
strength, `g` a sum of three plane waves over the world xz plane, a pattern
fixed in space that the wind carries along (frozen turbulence), so a meadow
shows gust patches drifting downwind at the wind speed.
`set_wind_gusts(parameters, strength, size)` (`wind_spectrum.hpp`) computes
the waves in `Scene_root::update_wind()`, when the effective `Wind_config`
changes, and leaves them zero (a factor of exactly 1) when the wind is
disabled or the strength is 0.

- Wave k has the fixed world direction `c_wind_gust_angles_deg` (0, 60,
  120 degrees from +X toward +Z, whatever the heading), the wavelength
  `size * c_wind_gust_wavelength_ratios` (1, 0.7549, 1.3247:
  incommensurate) and the amplitude `strength * c_wind_gust_shares` (a
  third each; the shares sum to 1, so `|g| <= strength`).
- `wind_gust_waves[k]`: xy the wave vector `k0_k` in cycles per metre, z
  the advected phase `k0_k . D` in turns ("Advection"), w the amplitude. The
  shader's `erhe_wind_gust_factor()` sums `w sin(2 pi (fract(k0 . x) - z))`,
  that is `g(x - D)`: the whole pattern moves with the wind velocity.
  `get_wind_gust_factor()` is its C++ mirror.
- A wave whose direction is perpendicular to the wind does not travel: for
  every heading at most one wave (a third of the strength) is nearly
  still, and the other two have at least cos 30 = 0.87 of their wave vector
  along the wind.
- Edits: a speed or heading edit changes only how fast and which way D
  grows, so the pattern keeps its place and the motion stays continuous; a
  strength edit scales the amplitudes; a gust size edit rescales `k0`,
  which shifts the pattern in proportion to the distance from the world
  origin (accepted for a rarely edited size).
- The sample point is the node's world origin (`world_from_node[3]`,
  `doc/plans/foliage_wind.md` D7): the whole plant has one gust value, so
  it moves as one and pieces a few metres apart catch a front at different
  times. Both levels take the factor: linearly on the turbulent amplitude,
  squared on the lean.

### Wind response

A mesh sways in the wind when it carries an `erhe::scene::Wind_response`
(`Mesh::set_wind_response()`, none by default; `erhe_scene/wind_response.hpp`):
the level 0 length (the plant height in node space), the level 0
flexibility, the level 0 taper as the c4 share of the beam deflection (thesis
table 4.1, constants `c_wind_c4_share_taper_*`), the level 1 flexibility
and c4 share ("Branch level"), the length of the longest branch (which only
the bounds read) and the leaf amplitude ("Leaf flutter"). A change of the response takes the route of a
primitive change (`Scene_host::on_mesh_primitives_changed()`), so the draw
lists register the mesh again: its shader keys, cached records and bounds
follow the new response.

- Shader key: `get_vertex_motion(mesh)` gives `Vertex_motion::wind` for a mesh
  with a response; `Shader_key::derive()` sets `USE_WIND` from it for
  `Vertex_space::node`, and `get_vertex_space(mesh)` gives `node` for a mesh
  with a response that is not skinned, also when every node to it has the
  identity transform (`Item_flags::world_space`; the node path is exact for
  an identity `world_from_node`). A skinned mesh keeps its rest pose.
  `derive()` also sets `USE_WIND_VERTEX_STREAM` when `USE_WIND` is set and
  the vertex format has the three wind attributes ("Wind vertex stream").
  The draw-list shadow keys and the depth-only, ID and tint keys keep both
  axes next to `USE_SKINNING`, so the casters and the ID image sway with
  the lit surface.
- Primitive record: `wind_response` (`vec4`, after the texcoord affine;
  `get_wind_record(mesh, world_from_node)`): x the level 0 length, y the
  level 0 flexibility, z the c4 share, w the level 0 resonance fh in Hz of
  the plant's world height (the level 0 length times the length of the
  node's +Y axis), at most `c_wind_level0_max_resonance_hz` (4 Hz: thesis
  4.20 is fitted to branches, and a 0.2 m tuft would get 6.6 Hz with
  sinusoids up to 10.6 Hz, which buzz and alias); zero for a mesh without a response. Both
  record writers of `Primitive_buffer` and the draw-list record writer write
  it, the draw lists with the transform fields, so a scale change updates
  fh.
- Shader: `res/shaders/erhe_wind.glsl`, included by `standard.vert`, under
  `ERHE_USE_WIND` adds `erhe_wind_node_displacement()` to the decoded
  node-space position, after the level 1 displacement under
  `ERHE_USE_WIND_VERTEX_STREAM` ("Branch level"); every output derived from the position (clip
  position, `v_position`, the shadow distance and cube varyings, the PVS
  depth, the point size distance) takes the moved position, while the node
  position and tangent texgen varyings keep the rest position, so textures
  stay on the surface. Normals and tangents turn with the offsets
  ("Normals").
- Level 0 bend (thesis 4.8 - 4.11): the axis is the node +Y axis through the
  node origin and `x = max(y, 0) / length`. The unit deflection is
  `U(x) = c2 x^2 + c4 x^4` with `c2 = 1 - c4`; above `x = 1` the axis
  continues straight along the tip's corrected tangent ("Normals"). The
  tip amplitude `a` is a 2D vector in the
  node's xz plane: the world-space amplitude projected on the node's
  normalized x and z axes, so a yawed, tilted or uniformly scaled node bends
  toward the wind. With `s = sqrt(1 + |a|^2 U'^2)` the axis point moves
  to `(x - d / s, |a| U / s)` (`d = |a|^2 U U' / (s + 1)`, the length
  correction written without a division by `U'`), and a vertex's horizontal
  offset `q` from the axis turns with the tangent of the curve the axis
  points follow ("Normals"): its component along `a` tilts by the tangent
  angle, the rest is unchanged. The displacement is
  a sum of terms that each carry a factor of `a`, so a zero amplitude gives
  the rest position bit for bit. Both levels use one beam function,
  `erhe_wind_beam_axis_displacement()`, in the frame (deflection axis 1,
  beam axis, deflection axis 2): it gives the axis point's displacement and
  the corrected tangent angle's turn, which the level applies to the offset
  (`erhe_wind_turn_change()`, "Normals"), an offset component along the
  beam axis included (level 0 has none).
- The editor clamps the wind to the top of the `Wind_config` ranges
  (`c_wind_bound_speed`, `c_wind_bound_turbulence`,
  `c_wind_bound_gust_strength`; `Scene_root::update_wind()`), the `hard_max`
  of those fields.
- Motion: per horizontal axis the sum of level 0's four sinusoids of
  "Wind spectrum", sinusoid k at `ratio_k * fh` (fh from the record) with
  amplitude `a_k`, the same frequencies on both axes and a fixed phase per
  axis and per k. Each sinusoid adds a phase of `dot(origin.xz, g_k)` turns
  from the node's world origin, `g_k` a different direction and wavelength
  per k (0.37, 0.23 / -0.19, 0.41 / 0.29, -0.31 / -0.43, -0.17 turns per
  metre), smooth in the position, so pieces that share a mesh or stand a
  few metres apart move differently and a dragged piece moves
  continuously. With `G` the gust factor ("Gusts"), the world-space amplitude
  is `flexibility * (G turbulence c_wind_sway_gain speed sum + G^2
  c_wind_lean_gain speed velocity)` in the xz plane (sway gain 0.015, lean
  gain 0.01). The two terms saturate separately and are then added
  (`erhe_wind_combine()`): the lean smoothly to `c_wind_lean_share` (0.6)
  of the tip share `c_wind_max_tip_share` (0.6), the sway to
  `c_wind_sway_share` (0.4) of it (`a / sqrt(1 + (|a| / m)^2)` with m the
  share), so the sum stays below the tip share and a strong lean leaves the
  sway its range. The second term is
  the lean (thesis 4.21, 4.22): the wind velocity projected on the
  deflection axes, which in world xz are the axes themselves, times a gain
  that grows with the speed (a force goes with the speed squared), so the
  plant leans downwind and leans further in a gust (`erhe_wind_lean()`).
  The constants reach the shader as the defines
  `ERHE_WIND_SWAY_GAIN`, `ERHE_WIND_LEAN_GAIN`, `ERHE_WIND_LEAN_SHARE`,
  `ERHE_WIND_SWAY_SHARE`, `ERHE_WIND_MAX_TIP_SHARE`,
  `ERHE_WIND_LEVEL1_MAX_TIP_SHARE`, `ERHE_WIND_MAX_BRANCH_RESONANCE` and
  `ERHE_WIND_GUST_WAVE_COUNT` (`Program_interface::add_program_defines()`).
- Bounds: `Mesh::get_aabb_world()` stays the rest bounds (level tools,
  picking, ray tracing and the lightmap baker use them);
  `Mesh::get_render_aabb_world()` pads each primitive's node-space box by
  `Wind_response::get_node_padding()` before the world transform, and the
  draw lists (entry and piece bounds, the caster node extent), the bucket
  shadow path and the editor's color culling use it. The padding is the
  largest displacement the scene's wind gives a vertex of the box: it
  follows the configured wind, so a light breeze pads by centimetres and
  no wind pads by nothing. Its input is the scene's `erhe::scene::Wind_bound`
  (`Scene::get_wind_bound()`; a mesh outside a scene pads by nothing):
  the speed, the turbulence, the largest gust factor `G` (1 plus the sum
  of the gust wave amplitudes) and per level the spectral peak `P` (the
  sum of the level's amplitudes, the largest value of one axis's sum).
  `erhe::scene_renderer::get_wind_bound()` derives it from the
  `Wind_parameters` the scene draws with, and `Scene_root::update_wind()`,
  the change site of the effective `Wind_config`, sets it on the scene and,
  when it changed, queues the bounds of every mesh of the scene with a
  response (`Draw_list_scene::enqueue_bounds_update()`, the route of a
  bounds change that rewrites the entry, piece and GPU cull bounds and
  records the old and new caster bounds for the shadow map cache).
  `get_wind_bound_limit()` is the bound at the top of the ranges for any
  RMS 1 spectrum (`P = sqrt(2 K)`).
- The amplitudes (`get_max_tip_share()`, `get_max_level1_tip_share()`):
  the raw lean per unit flexibility is at most `G^2 c_wind_lean_gain
  speed^2` (the projected wind is at most the speed), the raw sway at most
  `G turbulence c_wind_sway_gain speed sqrt(2) P` (two axes), and the
  level's tip share bound `A` is the two saturated as the shader saturates
  them and added - below the level's limit (0.6 at level 0, 0.4 at level
  1) whatever the wind.
- Sheared nodes: where the node's normalized axes are not orthogonal (a
  non-uniformly scaled parent over a rotated child), the node-space wind
  and level 0 amplitude can exceed their world lengths; both tip shares
  are multiplied by `get_wind_axis_factor()`, `sqrt(1 +` the largest row
  sum of the absolute cosines between the axes`)` (Gershgorin), which is 1
  for orthogonal axes. `Mesh::get_wind_node_padding()` takes it from the
  node's world transform.
- One level's bend: for a point at beam coordinate `x` the length corrected
  axis point moves by `d = L U(x) a sqrt(2 / (s (s + 1)))`,
  `s = sqrt(1 + (a U'(x))^2)`, which grows with `a`, in a direction that
  drops below the deflection axis by half the uncorrected tangent angle
  `atan(a U'(x))`. The offset `q` from it turns with the corrected tangent,
  by an angle at most that one, and sweeps a chord of at most `c |q|`,
  `c = 2 sin(atan(a U'(x)) / 2)`. The chords of the parts of `q` along and
  across the axis are orthogonal; the across chord leans toward the axis
  motion by half the difference of the two angles, at most half the
  uncorrected angle. So a bound `qa` along and `qc` across gives
  `sqrt((d + c qa)^2 + (c qc)^2 + 2 d c qc sin(atan(a U') / 2))`, all at
  `a = A`. Above the tip (`x > 1`) the axis continues straight from the tip
  along its corrected tangent, so such a point is the tip's axis point with
  an offset longer along the axis by `L (x - 1)`.
  `Wind_response.node_padding_bounds_a_thin_plant` checks the bound where
  the axis term dominates (a box 0.08 of the level 0 length wide).
- The levels add: the leaf padding `PL` ("Leaf flutter" bounds), then
  level 1 at `x = 1` with an offset of any direction of at most
  `Wind_response::level1_offset + PL` (`level1_offset` the largest distance
  of a branch vertex from its axis point), then level 0 for the box grown
  by `PI = PL + P1`: `x` the grown box top over the length, the offset
  across the axis at most the box's largest horizontal distance from +Y
  plus `PI`. The padding is `PI` plus the level 0 term. `Level_kits` sets
  `level1_length`, `level1_offset` and `leaf_offset` when it builds the
  piece's response, from the decoded wind vertex stream of the piece's
  geometry (`erhe::primitive::compute_wind_branch_offsets()`), the two
  offsets grown by the snorm16 position quantum (the box diagonal over
  32768), or the box diagonal for each where the geometry is not
  published. The optimized variant and its levels of detail draw the
  same vertices with the same wind extent (the optimizer welds and
  reorders, the levels are index ranges), so the original geometry's
  offsets hold for every drawn variant.
- MCP: `level_get_pieces` reports a piece's `render_aabb` beside its rest
  `world_aabb`.
- Shadow map cache (`doc/erhe/shadows.md` "Shadow map cache"): the wind is
  an input of the passes whose culling view a swaying caster's render
  bounds reach, on the CPU command path and under GPU-generated commands.
- Bakes: a mesh with a response is dynamic content
  (`erhe::scene::is_static_shape()`, `doc/editor/pvs.md` D3,
  `doc/editor/lightmap_baking.md`, `doc/editor/world_space_bake.md`): the
  PVS bake gives it no column, `Draw_list_scene` registers its entries
  untracked, the lightmap baker leaves it out and the world-space bake of
  prepared assets keeps it in its node space, so it sways in a prepared
  scene.

### Wind vertex stream

The per-vertex wind data of `doc/plans/foliage_wind.md` D5 (the level 1
branch and the leaf) travels in a vertex stream of its own, which only meshes
built with `Mesh_memory::make_wind_primitive_buffer_info()` have
(`doc/erhe/mesh_memory.md` "Wind vertex format"). The shader moves vertices
by the branch values ("Branch level") and the leaf coordinate ("Leaf flutter").

- Stream: three `format_8_vec4_unorm` attributes, 12 bytes per vertex:
  `custom_attribute_wind_branch_origin` (`a_custom_5`: the level 1 root in
  the wind extent box and w1), `custom_attribute_wind_branch_axis`
  (`a_custom_6`: the octahedral axis direction, the square root of the axis
  length over the extent, the phase in turns) and
  `custom_attribute_wind_leaf` (`a_custom_7`: the leaf coordinate x, a
  reserved byte, the level 1 flexibility factor, the level 1 resonance over
  4 Hz). The encoding is
  `erhe_primitive/wind_vertex_encoding.hpp` (`doc/erhe/primitive.md` "Wind
  vertex stream").
- Shader key: the `USE_WIND_VERTEX_STREAM` axis (`doc/erhe/shader_variants.md`)
  says whether the shader reads the stream. The attributes alone cannot:
  `Shader_variant_cache::get()` looks a variant up by key and compiles it
  against the first vertex format it sees, so a `USE_WIND` variant compiled
  for the unskinned format would serve a wind-format mesh without the
  stream. The forward and shadow prewarm lists warm the wind formats.
- Shader inputs: under `ERHE_USE_WIND_VERTEX_STREAM` `standard.vert` names
  the attributes `a_wind_branch_origin`, `a_wind_branch_axis` and
  `a_wind_leaf` (an `#error` when `ERHE_USE_WIND` or an attribute is
  missing). `erhe_wind.glsl` holds the decode under `ERHE_USE_WIND`, a
  mirror of the C++ decode: `erhe_wind_branch_root()`,
  `erhe_wind_branch_w1()`, `erhe_wind_branch_direction()`,
  `erhe_wind_branch_length()` (0 for a vertex of level 0 only),
  `erhe_wind_branch_phase()`, `erhe_wind_leaf_x()`,
  `erhe_wind_leaf_flexibility()` and `erhe_wind_leaf_resonance()` (`4 Hz *
  v`).
- Primitive record: `wind_branch` (`vec4`, the last field of `Primitive`;
  `get_wind_branch_record(mesh, wind_extent)`): x the drawn variant's
  `Buffer_mesh::wind_extent` (0 without stream data), y the level 1
  flexibility, z the level 1 c4 share, w the leaf amplitude from the mesh's
  `Wind_response`; zero for a mesh without a response. The record writers
  write it with the position quantization fields, from the same
  `Buffer_mesh`.

### Branch level

`erhe_wind_branch_displacement()` bends a vertex with its branch (thesis
4.6 - 4.11, `doc/plans/foliage_wind.md` W1, W2) for a vertex whose decoded
branch length is above zero. `standard.vert` applies it first and level 0 to
the result, `level0(level1(p))`: the limb bends in its rest frame and the
trunk then carries it, which equals deforming level 0 first and carrying the
branch frame along, and keeps a limb's root on the trunk exactly.

- Frame: root `o`, unit axis `t`, length `L` from the stream; two
  deflection axes perpendicular to `t`, `e1 = normalize(cross(r, t))` and
  `e2 = cross(t, e1)` with `r` the +Y axis, or +X where `|t.y| >= 0.99`, so
  a horizontal limb bends up and down along `e2` and sideways along `e1`.
- Coordinate: `x = w1` from the stream (the arc length share). The axis
  point is `o + t L x`; the vertex's offset from it, on `e1`, `t` and `e2`,
  turns with the axis tangent at `x`, so a clump or a fork attached to a
  limb at one w1 follows the limb rigidly. The beam is level 0's, with the
  level 1 c4 share (`wind_branch.z`) and `L`.
- Amplitude per deflection axis: the level 1 flexibility (`wind_branch.y`)
  times the vertex's flexibility factor times the sum of the sway and the
  lean. The sway is the gust factor times turbulence times
  `c_wind_sway_gain * speed` times the level 1 spectral sum: the level 1
  ratio / amplitude pairs of the camera block at the branch's resonance
  from the stream, frequencies rounded to whole cycles per period as level
  0 does, with the stream's per-branch phase plus the node's spatial phase
  and level 0's fixed phase per axis and per k. The lean is level 0's
  (`erhe_wind_lean()`, thesis 4.21, 4.22) on the wind velocity in node
  space (`erhe_wind_node_velocity()`: on the node's normalized axes)
  projected on `e1` and `e2`: a branch across the wind leans downwind, a
  branch along the wind gets no lean. Lean and sway saturate separately to
  their shares of the tip share `c_wind_level1_max_tip_share` (0.4 of `L`)
  and are added, as at level 0.
- Resonance: the encoder stores `min(2.55 L^-0.59, 4) / 4` (thesis 4.20,
  `get_wind_branch_resonance()`, `c_wind_max_branch_resonance`, the same
  4 Hz ceiling as level 0's `c_wind_level0_max_resonance_hz`) from the
  node-space branch length, so a scaled piece keeps the resonance of its
  unscaled branches and the shader takes no power per vertex.
- `w1 = 0` gives exactly zero level 1 displacement (`U = U' = 0`), so a
  limb's root ring stays where level 0 puts it; a zero amplitude gives the
  level 0 result exactly.
- Mirrors: `src/erhe/scene/test/test_wind_response.cpp` mirrors the beam,
  the level 0 and the branch displacement, the lean and the saturation,
  checks the lean direction at both levels and checks the bounds padding
  against both levels with the lean and the largest gust factor;
  `Wind_response.node_padding_bounds_the_mirrored_displacement` composes
  the three levels over a small plant at 2 m/s, 15 m/s and the limits and
  holds the padding within three times the largest mirrored displacement,
  also with a level 0 length below the plant top (the extension above the
  tip); `Wind_response.axis_factor_bounds_sheared_node_axes` checks the
  sheared-axis factor;
  `src/erhe/scene_renderer/test/test_wind_spectrum.cpp` checks the gust
  waves (`Wind_gusts.*`) and `get_wind_bound()` (`Wind_bound.*`).

### Advection

The gust and leaf patterns are fixed functions of space carried by the
accumulated displacement of the air `D(t)`, the time integral of the wind
velocity v: a wave with the fixed wave vector `k0` has the phase
`k0 . (x - D)` at x. `Wind_advection` (`wind_spectrum.hpp`) holds per gust
wave and per leaf wave the phase `k0 . D` in turns, in double precision,
wrapped to [0, 1) at every step, so a long run keeps full precision.
`advance_wind_advection(advection, parameters, dt)` adds `k0 . v dt` with the
wave vectors and wind velocity of `parameters`;
`set_wind_advection_phases(parameters, advection)` writes the phases into the
gust waves' z and the leaf waves' w.

The editor's `Scene_root` keeps one `Wind_advection` beside its
`Wind_parameters` (main thread). `Scene_root::advance_wind()` advances it in
M2, before the frame's render settings capture, by the difference of the
frame's smooth simulation time (`Time::get_smooth_simulation_time_ns()`) and
the one it last advanced to: paused time gives dt = 0, MCP `advance_time`
steps it exactly, and the first frame of a created or loaded scene has
dt = 0. The capture copies the phases into the frame's `Wind_parameters`. A
config edit changes `k0` (gust size only) or v, never the phases, so the
gust and leaf signals stay continuous; only their amplitudes and the lean
follow the edit, in proportion to it. A preview scene (zero wind) does not
advance.

### Leaf flutter

A leaf vertex flutters in a turbulence field that the wind carries through
the plant (thesis 4.7, `doc/plans/foliage_wind.md` W5).
`erhe_wind_leaf_displacement()` is the innermost deformation:
`standard.vert` computes `level0(level1(leaf(p)))` under
`ERHE_USE_WIND_VERTEX_STREAM`, for a vertex whose leaf coordinate x
(`erhe_wind_leaf_x()`, 0 where a leaf is attached and on wood, 1 at a leaf's
tip) is above zero and whose primitive record's leaf amplitude A
(`wind_branch.w`, node-space metres) is above zero.

- Field (thesis 4.7.2): `set_wind_leaf_waves(parameters, heading_xz,
  speed)` (`wind_spectrum.hpp`) writes K = 4 plane waves in
  `Scene_root::update_wind()`, beside the gusts, when the effective
  `Wind_config` changes; they are zero when the wind is disabled or the
  speed is 0. Wave k has the fixed world wave vector
  `c_wind_leaf_wave_vectors[k]` (`wind_leaf_waves[k].xyz`, cycles per
  metre): wavelengths 1, 1.6, 2.5 and 4 m (the shortest is
  `c_wind_leaf_min_wavelength`, so the vertices of one leaf move nearly
  together), horizontal headings 10, 55, 100 and 145 degrees and a vertical
  component each, so leaves side by side and above one another decorrelate.
  The pattern is carried by the wind ("Advection"; the phase in
  `wind_leaf_waves[k].w`), so the frequency a leaf sees is `f_k = |k0_k . v|`
  and rises with the wind speed.
- Amplitudes: `wind_leaf_amplitudes[k]` is `get_leaf_wave_weight(f_k, vm)`,
  `sqrt(Pw(f) f)` (the logarithmic band weighting of "Wind spectrum") times
  a roll-off `1 / sqrt(1 + (f / 8 Hz)^4)` that keeps the flutter below the
  frame rate, normalized to RMS 1 (`sum a_k^2 / 2 = 1`); zero at f = 0.
- A wave perpendicular to the wind does not travel and has amplitude 0.
  For every heading at least two waves have at least 0.71 of their
  horizontal wave vector along the wind (the worst case, 0.707, at the
  headings 10 + 45 n degrees).
- Edits: a speed or heading edit changes the waves' frequencies and
  amplitudes but not their phases, so the flutter stays continuous.
- Signals: `erhe_wind_leaf_signals()` sums the waves at the vertex's rest
  position in world space (`world_from_node` times the rest position), each
  wave as `a_k sin(2 pi (fract(k0 . x) - w_k + phase))`, three times
  with the fixed phases `c_wind_leaf_signal_phases` (per signal and per
  wave): two deflection signals and one torsion signal, each of RMS 1.
  `get_wind_leaf_signals()` is the C++ mirror. The flutter frequency is the
  wind's alone: no branch resonance enters.
- Strength: `turbulence * c_wind_sway_gain * speed * G`, with G the gust
  factor at the node origin, as for the sway.
- Deflection (thesis 4.7.1, `u = A x`): `A x d`, with `d` the two
  deflection signals times the strength, saturated together to
  `c_wind_leaf_max_deflection` (1) by `erhe_wind_saturate()`, along the
  carrying branch's deflection axes `e1`, `e2` ("Branch level"); a vertex
  without a branch (length 0) deflects along the node's x and z axes.
- Torsion: the vertex's offset from its branch's axis point at w1 turns
  about the branch axis by the angle `A x c_wind_leaf_torsion_gain *
  strength * s3` (0.5 radians per metre of amplitude per unit strength),
  smoothly saturated to `c_wind_leaf_max_angle` (30 degrees). A vertex
  without a branch gets no torsion.
- Exactness: x = 0 (wood and every leaf's attachment, so parts stay joined)
  gives exactly zero flutter, and a zero amplitude or strength gives the
  level 1 input exactly.
- Bounds (`Wind_response::get_max_leaf_deflection()`,
  `get_max_leaf_angle()`): with `S = G turbulence c_wind_sway_gain speed
  P` (`P` the leaf spectrum's peak) the deflection is at most `A` times the
  saturation of `sqrt(2) S`, the angle at most the saturation of `A
  c_wind_leaf_torsion_gain S`. The torsion turns a vertex about its branch
  axis, moving it by at most the chord `2 r sin(angle / 2)` with `r` the
  largest distance of a vertex with leaf x above zero from its branch axis
  line (`Wind_response::leaf_offset`). Their sum is the leaf padding `PL`
  of "Wind response", the torsion term only for a response with branches.
- Defines: `ERHE_WIND_LEAF_WAVE_COUNT`, `ERHE_WIND_LEAF_MAX_DEFLECTION`,
  `ERHE_WIND_LEAF_MAX_ANGLE`, `ERHE_WIND_LEAF_TORSION_GAIN` and
  `ERHE_WIND_LEAF_PHASE_0` - `_2` (vec4 literals of
  `c_wind_leaf_signal_phases`).
- Tests: `Wind_leaf_waves.*` (`test_wind_spectrum.cpp`: the frequency
  rounding, the wavelength floor, zero speed, continuity across the wrap,
  the field moving downwind) and `Wind_leaf_flutter.*` and
  `Wind_response.node_padding_bounds_the_leaf_flutter`
  (`test_wind_response.cpp`: zero at x = 0, the bounds, the vertex without
  a branch, leaves moving with zero branch and plant flexibility).

### Normals

The normal and the tangent of a wind vertex turn with the deformation
(`doc/plans/foliage_wind.md` W6): each level computes one turn and applies it
to the vertex's offset and to the frame vectors, composed in the position's
order, `level0(level1(leaf(.)))`.

- Turn: a vec4 `r`, `r.xyz` the sine of the angle times the unit axis and
  `r.w = 1 / (1 + cos)`; `erhe_wind_turn(r, v)` is
  `v + c + r.w (r.xyz x c)` with `c = r.xyz x v` (Rodrigues without the
  angle), and `erhe_wind_turn_change()` the part after `v`. A zero
  `r.xyz` returns `v` exactly, so a still plant keeps its rest normal bit
  for bit. A turn is a rotation, so the frame stays orthonormal and keeps
  its handedness.
- Level 0 and level 1: the turn in the bend plane by the angle of the
  tangent of the length corrected axis curve, the curve the axis points
  follow, so what a branch carries stays perpendicular to the bent axis.
  In units of the beam length the axis point is at lateral `l = U / s`
  (times `a`) and axial `x + h`, `h = -|a|^2 U U' / (s (s + 1))`. With
  `s' = |a|^2 U' U'' / s` their derivatives are
  `l' = U' (1 + |a|^2 (U'^2 - U U'')) / s^3` and
  `1 + h' = 1 - |a|^2 ((U'^2 + U U'') s (s + 1) - U U' s' (2 s + 1))
  / (s (s + 1))^2`;
  with `n = sqrt(|a|^2 l'^2 + (1 + h')^2)` the turn has `sin = |a| l' / n`
  and `cos = (1 + h') / n`. `1 + h'` stays above 0.5 for `|a|` up to 3
  and any c4 share, so `n` needs no guard, and `|a| = 0` gives `l' = U'`,
  `1 + h' = 1` without a division by `|a|`. The corrected angle is at most
  the uncorrected `atan(|a| U')`. Above the tip the turn is the tip's and
  the axis point moves on along the tip's unit corrected tangent, so the
  part above the level 0 length moves rigidly. Level 0 takes the vertex's
  level 0 coordinate, level 1 its w1.
- Leaf: the torsion's turn about the branch axis. A fluttering leaf's
  shading normal follows its torsion only: the deflection's gradient over
  the leaf is left out, since the shader does not know the direction in
  which the leaf coordinate grows.
- `standard.vert` decodes the rest frame, then turns the normal under
  `ERHE_USE_VERTEX_VARYING_NORMAL` and the tangent under
  `ERHE_USE_VERTEX_VARYING_TANGENT`, both outside
  `ERHE_VARIANT_POSITION_PASS`; the bitangent is the cross product of the
  turned world normal and tangent, as for a still mesh. Depth-only, shadow,
  ID, PVS and point variants compute no frame turn; the point variant's
  depth bias keeps the rest normal. The tangent texgen frame keeps the rest
  normal, as its position keeps the rest position.
- Error: `Wind_normals.turned_normal_follows_the_mapped_surface`
  (`test_wind_response.cpp`) measures the angle between the turned rest
  normal and the normal of the mirrored deformed surface (the cross product
  of two central differences, with w1 varying over the surface as the
  vertex data does) on a trunk, limbs, carried clumps and leaf cards with
  torsion alone, and asserts it below the unturned rest normal's angle. On
  the trunk it is below the measurement's resolution at every wind (the
  rest normal is off by 4.4 degrees at a breeze, 35 at the limits); on
  limbs, clumps and leaves it is 1.3, 1.5 and 2.4 degrees at a breeze
  (2 m/s), 11, 18 and 13 at 15 m/s and 13, 21 and 17 at the limits. What remains
  on wood is the level 0 bend's curvature over offsets far from the trunk
  axis, which turns the offset of a limb or a crown clump with its height.
  `Wind_normals.turned_frame_stays_orthonormal_and_zero_wind_keeps_it`
  checks the frame to 1e-5 and the exact zero-wind frame;
  `scripts/foliage_wind_verify.py --only-normals` checks the rendered
  normals.

### Wind edge lines

The edge lines and the selection outline of a mesh with a wind response
(and no skin) draw at the pose its fill draws at. `erhe_wind_sway()` in
`erhe_wind.glsl` is the one sway of a vertex, `level0(level1(leaf(p)))` with
the turns of its frame (`Erhe_wind_turns`, applied by
`erhe_wind_turn_frame()`); `standard.vert` sways each fill vertex with it and
`content_line_ribbon.vert` each edge endpoint, turning the endpoint's face
normal with it (the depth bias and the ribbon plane follow the swayed
surface).

- Data: `Content_wide_line_renderer::prepare_mesh()` gives the record of a
  swaying mesh `Vertex_motion::wind`, the primitive record's
  `wind_response` and `wind_branch` (`get_wind_record()`,
  `get_wind_branch_record()` of the original variant's extent) and the
  primitive's edge-line wind side buffer (`Buffer_mesh::
  edge_line_wind_buffer_range`, `doc/erhe/primitive.md` "Wind vertex
  stream"); the view block carries them for every draw (zero for a still
  mesh), with the side buffer's first word and word stride. The side buffer
  binds from its pool buffer's start, so an endpoint's offset needs no
  storage buffer offset alignment.
- Frame wind: `set_wind_parameters()` takes the scene's `Wind_parameters`
  (the forward pass's), which the first draw of a wind record writes to the
  `line_wind` uniform block, once per frame; the editor calls it beside
  `set_view_params()` in the viewport, the scene image capture and the
  headset.
- Variants: `Content_wide_line_shader_set::single_view_wind` /
  `multiview_wind` (`ERHE_USE_WIND`: level 0, the wind block) and
  `single_view_wind_stream` / `multiview_wind_stream`
  (`ERHE_USE_WIND_VERTEX_STREAM` as well: the edge-line wind words, every
  level), each with its bind group layout (`Content_wide_line_interface::
  wind_bind_group_layout`, `wind_stream_bind_group_layout`). A swaying
  record without wind words (a build without the wind stream, a LOD level
  above 0) draws level 0; without the wind variants it draws at rest. A
  still mesh keeps the plain variant.
- The selection outline is an edge-line pass masked by the selection
  stencil, which the swayed fill writes, so the ring follows the swayed
  silhouette. `scripts/foliage_wind_verify.py --only-lines` checks both in
  the viewport.

### Indexed edge lines

A primitive whose original variant has `Buffer_mesh::indexed_edge_lines`
(`doc/erhe/primitive.md` "Indexed edge lines") draws its edge lines from
that shared edge list over the variant's own position stream; nothing per
mesh is written for them.

- Feed: `prepare_mesh()` fills a record's edge lines in the indexed form
  (`Content_wide_line_level_edges::position_buffer` set, `is_indexed()`):
  `edge_buffer` and `edge_buffer_byte_offset` are the list's pool buffer
  and the byte offset of the level's first edge, `edge_count` the level's
  edge count, and `position_buffer`, `position_byte_offset` (vertex 0's
  position) and `position_stride` the original variant's stream 0, whose
  position is `format_32_vec3_float` in every original variant (a VERIFY).
  Level 0 is the list's level 0; with a LOD chain on the drawn variant,
  level `i` of the chain is the list's level `i`, a level past the list's
  last one its last one. Level selection in `add_feed()` is unchanged. A
  record holds one form, as the mesh does.
- Draw: an indexed record takes `Content_wide_line_shader_set::
  single_view_indexed` / `multiview_indexed` (`ERHE_USE_INDEXED_EDGES`)
  with `Content_wide_line_interface::indexed_bind_group_layout`: the
  storage blocks `indexed_edge_buffer` (`uvec4 edges[]`) and
  `edge_line_position_buffer` (`uint words[]`) and the view block. Both
  buffers bind from their pool buffer's start, so no offset needs the
  storage buffer offset alignment; the view block carries `first_edge`,
  `position_base_word` and `position_stride_words`. A record with indexed
  edges draws at rest: skinning and wind do not combine with the variant
  (the shader rejects the combination). Without the indexed variants the
  record draws nothing, and the first such record logs an error.
- Shader: edge `gl_VertexID / 6` reads `edges[first_edge + edge]`, the
  three words of each vertex's position (`uintBitsToFloat`), and computes
  face normal A = normalize(cross(b - a, third_a - a)) and B =
  normalize(cross(a - b, third_b - b)), or A's when `third_b` is
  0xffffffff, as the endpoint form's boundary edge has; the sentinel is
  replaced by `third_a` before the fetch, so no position is read at it. Endpoint 0 carries
  A's normal and endpoint 1 B's, with the interior signs of "Edge line depth";
  from there `content_line_ribbon.vert` is the endpoint form's code.
- Test: `Content_line_indexed_gpu_test` of `erhe_scene_renderer_gpu_tests`
  draws the five edges of two non-coplanar triangles (a shared edge and
  boundary edges) as endpoint pairs (`write_edge_line_endpoints()` with the
  true face normals and centroids) and as an indexed list whose level 0 lies after
  another level's edges, with the list and the positions at non-zero pool
  offsets; the colors are equal and the depths (which the normals move)
  agree within 1e-6, since the two forms' normals differ in rounding alone.
  A second case gives the primitive a drawn optimized variant with a four
  level chain over the two level list: the feed's level edges are the
  list's levels (chain levels 2 and 3 its last), and `lod_level` 3 draws
  the pixels of level 1's edges as endpoint pairs.

## Future work
- [../plans/clustered_lights.md](../plans/clustered_lights.md): clustered light culling phases 3-5 (GPU binning, the headset grid, refinements)
