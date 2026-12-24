# Mesh_memory

Stability: stable

`erhe::scene_renderer::Mesh_memory` owns the GPU vertex and index storage that
backs every `erhe::primitive::Buffer_mesh` in the editor. Pools grow lazily as
allocations come in; nothing is reserved up front.

## Files

- `src/erhe/scene_renderer/erhe_scene_renderer/mesh_memory.{hpp,cpp}`
- `src/erhe/scene_renderer/erhe_scene_renderer/buffer_pool.{hpp,cpp}`
- `src/erhe/scene_renderer/definitions/mesh_memory_config.py` (config struct
  generated into `generated/mesh_memory_config.hpp`)
- `src/erhe/primitive/erhe_primitive/buffer_range.hpp`
- `src/erhe/primitive/erhe_primitive/buffer_sink.hpp`
- `src/erhe/primitive/erhe_primitive/buffer_info.hpp`

## Types

### Mesh_memory

`Mesh_memory` implements both `erhe::primitive::Vertex_buffer_sink` and
`erhe::primitive::Index_buffer_sink` directly. It holds:

- Public hardcoded vertex formats. The two primary ones are
  `vertex_format_skinned` and `vertex_format_not_skinned`; both use three
  streams (binding 0 = position family, binding 1 =
  normal/tangent/tex_coord/color, binding 2 = wireframe-bias smooth normal plus
  three custom attributes), and only stream 0 differs: the skinned form adds
  `joint_indices` and `joint_weights`. Beside them are
  `vertex_format_not_skinned_wireframe` / `vertex_format_skinned_wireframe`
  (expanded fill geometry for solid wireframe) and `vertex_format_edge_line` /
  `vertex_format_edge_line_joints` (wide-line edges), and
  `vertex_format_indexed_edge_line` (one `format_32_vec4_uint` attribute
  `custom_attribute_edge_vertices` per element: the indexed edge lists of
  `doc/erhe/primitive.md` "Indexed edge lines", which every `Buffer_info`
  of `make_*primitive_buffer_info()` names as `indexed_edge_line_stream`).
  Every vertex pool buffer has `vertex` and `storage` usage, so the edge
  lists and the position streams bind as storage buffers. The constructor also
  derives `vertex_format_{not_,}skinned_optimized` from the content formats
  (facet-id drop plus per-attribute substitutions, see
  doc/erhe/meshoptimizer_attribute_encodings.md); `get_all_vertex_formats()` is the
  single list that repack, lockstep block sizing and vertex-input registration
  read. The wind formats are in "Wind vertex format" below.
- `std::vector<Vertex_input_entry> m_vertex_input_entries` -- a cache of
  `(key, unique_ptr<Vertex_input_state>, Vertex_format)`. The constructor
  pre-warms it with one entry per built-in format; further entries are added
  on demand by `get_vertex_input_from_vertex_format`. The `key` field is the
  entry's index in the vector and is what `Buffer_mesh::vertex_input_key`
  stores.
- `std::vector<Buffer_pool> m_vertex_pools` -- one pool per
  `Vertex_stream` INSTANCE (by address), grown lazily by
  `allocate_vertex_buffer_range`. Note: two Vertex_streams with the same
  byte layout but belonging to different Vertex_formats do NOT share a
  pool; see "Lockstep invariant" below for why.
- `std::vector<Buffer_pool> m_index_pools` -- one pool per index `Format`.
  Grown lazily by `allocate_index_buffer_range`.
- `erhe::graphics::Buffer_transfer_queue m_buffer_transfer_queue` -- the
  INTERACTIVE queue: collects enqueued vertex/index uploads;
  `flush(command_buffer)` submits all of them.
- `erhe::graphics::Buffer_transfer_queue m_loader_transfer_queue` +
  `Loader_buffer_sink m_loader_sink` -- the LOADER queue, drained a budgeted
  amount by `flush_budgeted()`. See "Two transfer queues" below.

The constructor allocates no GPU buffers. It populates the two vertex format
members and pre-warms one `Vertex_input_entry` per format; the pools start
empty.

`make_primitive_buffer_info()` returns a `Buffer_info` configured for the
non-skinned vertex format with 32-bit indices, with `*this` as both the
vertex and index buffer sink. Every editor call site that builds a primitive
without skinning data uses this helper. It takes a `Mesh_memory_queue`
selector defaulting to `interactive`; passing `loader` swaps in
`m_loader_sink` instead (a `Buffer_info` holds a sink *reference* and
`Mesh_memory` itself IS the interactive sink, so the selector is a choice of
sink object, not a parameter on the queue).

### Wind vertex format

`vertex_format_wind` is `vertex_format_not_skinned` plus a fourth stream
(binding 3) of the three wind attributes, 12 bytes per vertex
(`doc/erhe/scene_renderer.md` "Wind vertex stream"); the constructor derives
it, its expanded solid-wireframe form `vertex_format_wind_wireframe` (the
wireframe attribute at binding 4) and its optimized form
`vertex_format_wind_optimized` (the same derivation as the other optimized
formats). Kit pieces reach both variants: their brushes request the
expanded fill and the optimized build follows `optimize_meshes`.
`make_wind_primitive_buffer_info()` returns a `Buffer_info` for the three,
with `edge_line_wind_stream` pointing at `vertex_format_edge_line_wind`: one
stream of the same three attributes, 12 bytes per edge-line endpoint, the
side buffer of the edge lines' wind data (`doc/erhe/primitive.md` "Wind
vertex stream"). Meshes built with the other formats are unchanged.

### Layer weight vertex format

`vertex_format_layer_weights` is `vertex_format_not_skinned` plus a fourth
stream (binding 3) of the two layer weight attributes
(`custom_attribute_layer_weights_low` and `_high`, unorm8 x 4 each) and the
terrain walkability attribute (`custom_attribute_terrain_walkability`, unorm8
x 4), 12 bytes per vertex: the weights of a layered material's eight layer
materials (`doc/erhe/primitive.md` "Layer materials") and the class the
Terrain Walkability debug mode draws (`doc/erhe/shader_variants.md` "Terrain
walkability"). The editor's terrain chunks are its one user, those with a
palette or, while a view shows that mode, every chunk (`doc/editor/terrain.md`
"Walkability"). The stream comes last, so the
unskinned attributes keep their locations and a variant compiled against the
unskinned format (the shadow and ID passes) reads the same locations. The
constructor derives its expanded form `vertex_format_layer_weights_wireframe`
(the wireframe attribute at binding 4) and its optimized form
`vertex_format_layer_weights_optimized`; `make_layer_weights_primitive_buffer_info()`
returns a `Buffer_info` for the three, without an edge-line wind stream.
There are 16 formats of at most 5 streams, 49 streams in all.

### Two transfer queues

Asynchronous asset loading (see
[`async_asset_loading.md`](../editor/async_asset_loading.md)) needs vertex/index uploads
to be spread over frames, but almost every other caller relies on the opposite
guarantee. Hence two queues:

- **interactive** -- full drain in `flush()`. "Enqueued implies uploaded by
  end of frame" holds, which is what lets a caller build a mesh and draw it in
  the SAME command buffer with no gate at all (rendertarget meshes, brush
  previews, the scene builder, the init-command-buffer path of `example`).
- **loader** -- partial FIFO drain in `flush_budgeted(command_buffer, bytes)`,
  called only from `Asset_manager::tick`. "Enqueued" does NOT imply
  "uploaded", so the rule is: **only traffic whose publish gates on the
  watermark may use this queue.**

`Buffer_transfer_queue::enqueue` returns a monotonic `Ticket`; a drain records
the highest ticket drained as `get_watermark()`. A loader consumer snapshots
`get_last_ticket()` when it finishes enqueuing and must not draw until
`get_watermark()` has reached it.

`flush_budgeted` moves its batch out of the queue under the queue mutex,
records it with only the drain mutex held, and then advances the watermark,
so workers enqueuing concurrently (the parallel import build) never wait for
the staging copies. The drain mutex serializes `flush` and `flush_budgeted`.

### Buffer_pool

`Buffer_pool` owns the GPU buffers for one vertex stream layout OR one index
format -- the two roles are selected by which constructor is called. A pool
holds `std::vector<unique_ptr<Pool_block>>`, where each `Pool_block` is
`{ buffer_id, unique_ptr<erhe::graphics::Buffer>, erhe::buffer::Free_list_allocator }`.

`allocate(element_count)` walks existing blocks first-fit (two passes -- the
second pass runs after `create_new_block`). If no block has room, a new block
is created with capacity `max(block_size_bytes, requested_size)`, so a single
allocation larger than the default block size gets a buffer sized exactly to
fit. Hitting `max_blocks` aborts via `ERHE_FATAL`.

The allocation returns a `Buffer_sink_allocation` containing:
- a `Buffer_range { count, element_size, byte_offset, pool_id, buffer_id }`,
- an `erhe::buffer::Buffer_allocation` RAII handle on the pool block's
  allocator that releases the bytes when the owning `Buffer_mesh` is
  destroyed.

`is_compatible(const Vertex_stream&)` checks pointer identity against the
Vertex_stream the pool was constructed from. It does NOT compare layout
fields. Two `Vertex_stream` instances that are byte-for-byte identical
but live in different `Vertex_format` objects therefore land in different
pools -- this is required for the lockstep invariant described below,
not an optimisation. The class-level comment in `buffer_pool.hpp` spells
out the failure mode if the check is loosened.

`is_compatible(Format)` matches the index format exactly.

`get_buffer(buffer_id)` returns the raw `erhe::graphics::Buffer*` for a block.
`get_vertex_stream()` / `get_index_format()` return the pool's keying
metadata for inspection.

### Buffer_range and Pool_buffer_identity

`erhe::primitive::Buffer_range` is the data side of an allocation:
`{ count, element_size, byte_offset, pool_id, buffer_id }`. It does NOT carry
an `erhe::graphics::Buffer*`; consumers resolve the buffer through
`Mesh_memory::get_vertex_buffer` / `get_index_buffer` (overloads accept either
a `Buffer_range` or a `Pool_buffer_identity`).

`Pool_buffer_identity { pool_id, buffer_id }` is the identity-only projection
of a range. It is what `Render_bucket` keys on so a bucket holds primitives
that all bind the same physical buffer set.

`Buffer_mesh` carries `std::vector<Buffer_range> vertex_buffer_ranges`, one
`Buffer_range index_buffer_range`, and a `size_t vertex_input_key` that
indexes into `Mesh_memory::m_vertex_input_entries`.

## Sink protocol

Geometry build code calls into the sinks via `Buffer_info`:

- `allocate_vertex_buffer_range(stream, vertex_count)` -- iterates
  `m_vertex_pools`, returning the first pool whose `is_compatible(stream)`
  returns true. If none match, a new vertex `Buffer_pool` is appended with
  `block_size_bytes = vertex_pool_block_size_mb * MB` and
  `max_blocks = max_buffers_per_pool`, then `allocate` is called on it.
- `allocate_index_buffer_range(index_format, index_count)` -- analogous, using
  `index_pool_block_size_mb`.
- `enqueue_vertex_data` / `enqueue_index_data` -- look up the physical buffer
  via `pool_id` and enqueue the upload through `m_buffer_transfer_queue`.
- `vertex_writer_ready` / `index_writer_ready` -- same path for the writer
  flow that drains a `Vertex_buffer_writer` / `Index_buffer_writer`.
- `enqueue_vertex_data_regions` -- scattered pieces of one vertex buffer as one
  interactive upload, copied from the caller's buffers; a live vertex edit uses
  it once per vertex stream and step.

`flush(command_buffer)` drains the INTERACTIVE transfer queue in full, and
also applies pending pool frees (below). Entries are recorded in enqueue
order and each upload is ordered after the earlier writes to its buffer
(`doc/erhe/graphics.md` "Resource barriers"), so overlapping writes - a live
vertex edit writing one vertex twice before a flush - land last-enqueued-wins. Callers schedule this once per frame
around mesh uploads. `flush_budgeted(command_buffer, max_bytes,
staging_capacity_bytes)` drains only the loader queue and is called only
from `Asset_manager::tick`; its host-visible staging comes from the device's
capped upload staging (doc/erhe/ring_buffer_memory.md "Upload staging cap"),
and an entry that finds no staging room stays at the front of the queue for
the next drain, so the watermark only covers what was recorded. A producer
that paid for its loader-queue bytes with a `erhe::utility::Memory_budget`
lease hands the lease to `get_loader_transfer_queue().hold_until_drained()`
after its last enqueue; the queue drops it once the watermark has passed
every ticket issued before the call (doc/editor/async_asset_loading.md "Load
memory budget").

### Frame-safe frees, and the loader free gate

`flush()` collects the ranges retired since the last call and registers a
device frame-completion handler for them, so a range is never freed while a
frame in flight may still read it.

The handler does not free directly: the pools are **shared** between the two
transfer queues, so a range retired by the interactive path can still be the
target of a queued LOADER write. Freeing it would let it be re-allocated and
re-enqueued while that older write is pending, and the stale write would land
last. The handler therefore parks the batch in `m_pending_frees` together with
the loader queue's ticket high-water mark, and a later `flush()` applies the
batches whose ticket the loader watermark has passed. With no loader traffic
this simply means frees land one `flush()` later than the frame completion --
strictly safer, never earlier.

### Upload order

A mesh built on the interactive queue is drawn correctly only by frames whose
draws are prepared after its upload is recorded. On Metal `flush()` writes the
bytes into the shared-storage pool buffer with a CPU copy; on Vulkan the copy
is recorded into the upload command buffer the render phase submits ahead of
the frame. The hazard is a mesh built after the frame's `flush()` and
registered for the same frame's draws (before `flush_draw_lists`): that frame
draws whatever its freshly allocated ranges held before (the data of a mesh
freed earlier), and the next frame's `flush()` then writes those ranges while
the GPU may still be reading them for the previous frame. The editor's
earlier frame order, with `flush()` before the curve change step, did exactly
this to a stairs layout regenerated on a curve point drag.

The editor calls `flush()` once per frame after the frame's last mesh-building
step: after the operation stack, the curve change subscribers
(`App_scenes::flush_curve_changes`, which regenerate stairs and kit layouts on
a curve point drag), the display color and draw mode proxy rebuilds and
`flush_draw_lists`, and before the composition, ray trace and rendergraph
prepares (`doc/editor/editor.md` "Frame phases and the render thread", steps
13-17). Uploads enqueued in the ImGui phase (M3) are recorded by the next
frame's `flush()`, before that frame prepares its draws.

`begin_draw_prepare()` / `end_draw_prepare()` bracket the rest of the prepare
phase as an ordering convention check: mesh building belongs before
`flush_draw_lists`. The bracket is stricter than the hazard - a mesh built
after `flush_draw_lists` is first drawn by the next frame, whose `flush()`
uploads it - but a build there is out of place in the frame order. The first
interactive enqueue of a frame made on the main thread inside the bracket is
logged as an error naming the frame step (the newest `tick:` breadcrumb of the
main thread); every one is counted in `get_late_upload_count()`, which MCP
`get_memory_usage` reports as `mesh_memory.late_upload_count`. Every other
thread is excluded, the render thread included: a worker's mesh reaches a
scene through the commit queue at the start of a later prepare phase, before
that frame's `flush()`, and the render thread draws only what the main thread
prepared.

## Render bucketing

Multi-draw rendering requires identical vertex/index bindings across the
draw call, so primitives are grouped before draw submission.

`Buffer_set` is the bucket key:
- `vertex_input_key` (index into `m_vertex_input_entries`),
- `Pool_buffer_identity index_buffer`,
- `std::vector<Pool_buffer_identity> vertex_buffers` (one entry per stream).

`Render_bucket` aggregates a `Buffer_set`, a `Shader_key` plus its hash, and
the list of `Mesh_primitive_entry` (mesh + primitive index) that match.

`Render_bucket_list` is the bucket storage a renderer keeps across frames
(`Forward_renderer`, `Shadow_renderer`, the editor's `Id_renderer`): `clear()`
keeps the buckets and their entry vectors for reuse (`Render_bucket::reset()`),
so steady-state bucketing allocates nothing.

`bucket_primitives(buckets, mesh_memory, environment_shader_key, meshes,
primitive_mode, variant_signature_policy)` walks the mesh span, derives a
per-primitive shader key (or reuses the environment key when the policy is
`accept_all_variant_signatures`), and either appends each primitive to an
existing bucket whose `accept()` returns true or starts a new bucket.

`Variant_signature_policy` has two values:
- `accept_all_variant_signatures` -- used by the shadow renderer; the
  environment shader key is reused as-is.
- `require_exact_variant_signature` -- used by the forward renderer; the
  per-primitive key is derived from material + vertex format + skinning state
  so primitives that need different shader variants end up in different
  buckets.

## Config

`Mesh_memory_config` (generated from `definitions/mesh_memory_config.py`):

| Key | Default | Notes |
|-----|---------|-------|
| `vertex_pool_block_size_mb` | 32 | Default capacity of a freshly grown vertex pool block. |
| `index_pool_block_size_mb` | 16 | Default capacity of a freshly grown index pool block. |
| `edge_line_vertex_pool_block_size_mb` | 8 | Currently unused -- the edge-line vertex pool is not implemented; the config key is reserved. |
| `quantize_vertex_positions` | true | Store the optimized mesh variant's positions as snorm16x3 normalized into the primitive AABB (the base variant always stores float3; no effect unless `optimize_meshes` is on). Ignored on a device that cannot use snorm16x3 as vertex input. See `doc/erhe/vertex_position_quantization.md`. |
| `optimize_meshes` | true | Build an additional meshoptimizer-optimized variant of every renderable mesh. See `doc/erhe/meshoptimizer_integration.md`. |
| `max_buffers_per_pool` | 64 | Hard cap. `Buffer_pool::create_new_block` aborts when exceeded. |

## Notes

- The constructor logs the signatures of the base and optimized formats
  (`Vertex format signatures (encoding version N): ...`,
  `erhe::dataformat::get_vertex_format_signature()` and
  `erhe::primitive::vertex_encoding_version`): the layouts GPU-ready vertex
  streams of a mesh item must match (`doc/erhe/gltf.md` "GPU vertex streams on export").
- Thread safety: `Buffer_pool` does not take a mutex internally. Build code
  serializes its own allocation flow.
- `Buffer_mesh::edge_line_vertex_buffer_range` is populated by
  `Build_context_root::allocate_edge_line_vertex_buffer()` whenever the
  primitive request includes edge lines and `Buffer_info::edge_line_vertex_stream`
  is set (which `Mesh_memory::make_primitive_buffer_info()` points at
  `vertex_format_edge_line.streams.front()`). Because pools key on
  `Vertex_stream` pointer identity, the edge-line stream (vec4 position +
  vec4 smooth normal) lives in its own dedicated pool, distinct from
  the main mesh vertex pools. `Content_wide_line_renderer::prepare_mesh`
  consumes the range via `Mesh_memory::get_vertex_buffer(range)` to
  resolve the underlying `Buffer*`.

## Lockstep invariant

The forward renderer issues `multi_draw_indexed_primitives_indirect`.
Each indirect draw command carries a single scalar `vertexOffset` (a.k.a.
`base_vertex`) that the GPU applies uniformly to every vertex binding:

    byte_read_K = (vertexOffset + N) * stride_K

`Buffer_mesh::base_vertex()` (see `src/erhe/primitive/erhe_primitive/buffer_mesh.cpp`)
computes that scalar from stream 0 only:
`vertex_buffer_ranges[0].byte_offset / element_size`. For the GPU's
reads on streams 1, 2, ... to land on the same mesh's bytes, the
quantity `byte_offset_K / stride_K` must be identical for every stream
K of the mesh. We call this the **lockstep invariant**.

Within a single Vertex_format, lockstep holds automatically: every mesh
visits every stream pool in sequence, so all that format's pools advance
by the same vertex count per mesh.

It breaks the moment two Vertex_formats share a pool for some streams
but not for others. Concretely: `vertex_format_skinned.streams[1]` and
`vertex_format_not_skinned.streams[1]` are byte-identical. If they
shared a pool, the shared pool would advance for both formats' meshes,
while each format's private stream-0 pool would advance only for its
own meshes. A skinned mesh allocated after a batch of non-skinned
cubes would end up with:

- stream 0 starting at the beginning of the skinned-stream-0 pool
  (logical vertex offset 0)
- stream 1 starting after all the cubes' stream-1 data in the shared
  pool (logical vertex offset = cumulative cube vertex count)

`vertexOffset` derived from stream 0 would then read stream 1 from the
cubes' bytes -- positions land correctly, normals / tangents /
tex_coords / colors come back as garbage from another mesh.

To make this class of bug impossible, `Buffer_pool::is_compatible`
keys on `Vertex_stream` pointer identity (not layout equality). The
cost is one buffer pool per (Vertex_format, stream-index) tuple
instead of one per unique layout. Memory waste is bounded and small
(a few MB across the editor's current formats); the invariant is
preserved by construction.

There are alternative ways to escape the invariant -- moving per-mesh
offsets into per-binding `set_vertex_buffer` offsets, or padding all
pools to advance globally -- but the first is incompatible with
multi-draw indirect and the second wastes more memory than the
current approach. See the long-form rationale in the `Buffer_pool`
class comment in `src/erhe/scene_renderer/erhe_scene_renderer/buffer_pool.hpp`.

## Pool blocks are never destroyed

`Buffer_pool` only ever appends blocks (`buffer_pool.cpp`, `create_new_block`);
there is no path that destroys one, and `~Buffer_pool` is defaulted. Releasing a
mesh returns its range to the block's `Free_list_allocator` - frame-deferred and
double-gated on frame completion plus the loader watermark - but the committed
`VkBuffer` bytes stay allocated for the process lifetime.

Consequences:

- The process footprint never drops below its high-water mark, even after every
  mesh from a large scene is released. Loading Bistro once permanently commits
  Bistro-sized blocks.
- The per-pool ceiling is `max_buffers_per_pool` (64 by default,
  `config/editor/mesh_memory.json`). Exceeding it does not abort: `allocate()`
  logs and returns an empty allocation, and the caller sets `build_failed`
  (`primitive_builder.cpp`), so meshes silently fail to build.

Per-pool `capacity_bytes` / `used_bytes` / `block_count` are reported by the
`get_memory_usage` MCP tool (see doc/editor/reloadable_asset_loads.md).

## Future work

- [Mesh memory and primitive shapes](../plans/mesh_memory.md) - destroying empty
  pool blocks, ordering in-place Vulkan uploads, shared-primitive swaps,
  vertex position quantization follow-ups.
