# Asynchronous asset loading

Stability: mostly stable

How a glTF file gets from disk into a scene without blocking the main loop.
Code lives in `src/editor/assets/` (`asset_load_task`, `asset_load_tick_context`,
`gltf_load_task`, `asset_manager`), with supporting parts in `src/erhe/gltf/`,
`src/erhe/graphics/` and `src/erhe/scene_renderer/`.

This document describes the pipeline as it runs. The design record, whose
numbered sections source comments cite, is
[`async_asset_loading_design.md`](async_asset_loading_design.md); asset
identity, ownership and the registry are
[`asset_manager.md`](asset_manager.md).

A load is an `Asset_load_task` owned by `Asset_manager` and advanced a bounded
amount from `Asset_manager::tick()`, called from `Editor::frame_prepare_phase()`
(M2) immediately after `Scene_commit_queue::flush()`. The editor keeps ticking, stays
interactive and keeps presenting while a scene streams in.

## Entry points

| Entry point | Path |
|---|---|
| `--scene`, `commands.json`, File > Load Scene, MCP `load_scene` | erhe-authored scene: opened by the task; foreign glTF: parse handed to `Scene_open_operation` |
| Asset browser Load, MCP `open_scene` | parse handed to `Scene_open_operation`, an erhe-authored scene included (`Erhe_scene_open::as_foreign_gltf`) |
| Asset browser Import, MCP `import_gltf` | import into an existing scene |
| Viewport drop, hierarchy drop, asset browser Instantiate, MCP `instantiate_prefab` | prefab template load |
| Asset browser tooltip / context menu | `scan_gltf` on a background worker |
| Asset browser directory walk (startup and the Scan button) | the walk of `res/editor/assets` and `res/editor/scenes` runs on a background worker and publishes batches the main thread attaches (doc/editor/asset_browser_scan.md) |

Every new-scene glTF open goes through `queue_open_scene_gltf`
(`src/editor/operations/scene_open_operation.hpp`).

Deliberately synchronous: `Asset_manager::get_or_load_container`,
`Prefab_library`'s nested external-asset resolution, MCP `reload_prefab` and
`load_asset_file`, and `Image_transfer`'s blocking-drain mode for callers with
no frame loop (`src/example`, OpenXR controller models).

The master switch is `Load_config::async_gltf_load` (default on). With it off
every path falls back to the blocking code, which is kept intact and is what
an async result is compared against.

## Phases

`Gltf_load_task` is a phase machine. Each phase names the thread it runs on
(design record 2.2):

| Phase | Thread | Bounded by |
|---|---|---|
| `scan` | worker | one task |
| `parse` | worker | one task |
| `build` (`Buffer_mesh` construction) | workers; dispatched from the tick | one task per unique render shape, started while its upload bytes fit the load memory budget |
| `residency` (image decode + textures + samplers) | decode on workers, upload on main, in tick; starts when the parse is done and overlaps `build` | load memory budget, GPU upload bytes/frame, upload staging cap, items/frame, time slice |
| `publish` | main, in tick | atomic, gated on the loader watermark |

The scan decides erhe-authored-scene vs plain glTF asset; it is a whole-file
read plus a full JSON parse, which is why it does not run on the main thread.
Import and prefab modes skip it - neither cares.

The build phase builds the primitives in parallel: `collect_imported_build_jobs`
makes one job per unique render shape (a shape shared by instancing meshes is
built once), and the tick dispatches each job as an executor task
(`run_imported_build_job`) once its upload bytes fit the load memory budget
(below). The phase ends with the `build_imported_buffer_meshes: ...` summary
line when every job has finished.

Three threading invariants hold (design record 2.3): only the main thread
touches `erhe::graphics::Device`, creates GPU objects or records commands, and
only from `Asset_manager::tick` - the one sanctioned exception being the
mesh-memory allocations of the `build` phase and the deferred finalize, which
a worker makes holding a GL worker share context (`Scoped_worker_context`,
narrow-scoped around each build); workers build detached data only, which is
why `parse_gltf` is structurally device-free (`Gltf_parse_arguments` holds no
`Device&` and no `Image_transfer&`, only a `Gltf_device_options` the caller
fills on the main thread through `query_gltf_device_options()`) and parses
into an unhosted root node; and a task is never destroyed while a worker it
spawned is in flight (`Asset_load_task::is_worker_idle`).

## Budget

One `Frame_load_budget` is constructed per frame and shared by every live task
round-robin, so N concurrent loads degrade gracefully instead of multiplying
per-frame cost. The fields come from `Load_config` (v2):

| Field | Default | Meaning |
|---|---|---|
| `async_gltf_load` | `true` | master switch |
| `gpu_upload_bytes_per_frame` | 4 MiB | texture + buffer bytes recorded per frame while no load is in progress |
| `gpu_upload_bytes_per_frame_while_loading` | 0 = platform default: 32 MiB desktop, 16 MiB OpenXR | texture + buffer bytes recorded per frame while a load is in progress (v6) |
| `io_read_bytes_per_frame` | 64 MiB | file bytes per frame |
| `max_in_flight_bytes` | 0 = platform default: 128 MiB desktop, 64 MiB OpenXR | the load memory budget (v7; replaces v2-v6 `max_decoded_bytes_in_flight`, whose key an older file still carries and the load ignores): a standing cap on the CPU bytes waiting for upload, not a per-frame allowance |
| `max_upload_staging_bytes` | 64 MiB (32 MiB in `openxr_editor_settings.json`) | hard cap on the host-visible staging of the budgeted uploads (v4); carried on the tick context |
| `max_residency_items_per_frame` | 64 | guards against many tiny items |
| `max_publish_items_per_frame` | 256 | publish slice |
| `load_time_slice_ms` | 4 | hard cap, checked between items, wins over the byte budgets |

### Mesh build jobs

Where the device supports worker contexts, the load task parses with
`erhe::gltf::Mesh_payload_load::deferred`: the parse reads the JSON and the
structure only, and each soup primitive whose bytes are in the file gets its
`Triangle_soup_source` and counts, no soup. Each build job
(`run_imported_build_job`, one per unique render shape) then:

1. reads the payload (`Primitive::load_payload()`): the soup's byte ranges
   and the prepared mesh data payload views, through the load's shared
   positional read handles (doc/erhe/gltf.md "Reading buffers by range"),
   and validates the prepared data;
2. builds the primitive (`make_prepared_meshes()` or
   `make_renderable_mesh()`), its loader-queue uploads leased from the load
   memory budget;
3. with `load.cpu_mesh_data` release, releases the soup of a primitive that
   reached its final state (the `finalize_imported_meshes` predicate, below),
   so a load never holds every soup at once.

The job takes two leases: its estimated soup bytes, returned when the job
ends, and its upload bytes, handed to the loader queue. When the last job
has finished, the task logs the `build_imported_buffer_meshes` line (with
the prepared and released counts), runs
`erhe::gltf::finish_prepared_mesh_statistics()` (the per-file prepared mesh
data summary) and `erhe::gltf::close_source_files()`. A payload that fails
to load (the file changed since the parse) builds nothing; the finalize pass
reports the primitive. Without worker contexts the parse reads the payloads
itself (`in_parse`).

A scene open of a source asset (an erhe scene or a foreign glTF, not an
import, a prefab template or a prepared run) runs each job through the
file's editor asset (`run_editor_asset_job()` with `Editor_asset_load`): after
step 1 the job keys the soup and builds its Local-space mesh item's core in
place of the soup, from the editor asset or from the item it derives and
stores (doc/editor/prepared_assets.md "The editor's own loading").

### Stored vertex streams

A mesh item stores each prepared
primitive's GPU vertex streams (`ERHE_gpu_vertex_streams`,
doc/erhe/gltf.md "GPU vertex streams on export"). With
`load.use_gpu_vertex_streams` on (the default) and `load.cpu_mesh_data`
release, the job first tries `Primitive::make_stored_meshes()`: when the
stored signatures and encoding version equal the running `Mesh_memory`
layouts, it reads the index and stream ranges, validates the prepared data
against the stored base positions, and enqueues the bytes as they are - no
soup is read or packed. The bounds come from the stored positions, the
quantization affines from the file, and the real raytrace from the positions
with the stored BVH. Any mismatch leaves the primitive to the soup path
above (step 1), which counts the prepared data validation; with
`cpu_mesh_data` keep the soup path runs, so the soup stays resident. The
task logs one line per file that stores streams:
`gpu vertex streams: N stored, M portable (reasons)`.

### Deferred base variant

With `load.base_variant` on_demand (the OpenXR default), a non-skinned
prepared primitive with an optimized variant and a released soup gets only
its optimized variant at load (`Base_mesh_build::deferred`): its base
`Buffer_mesh` is a descriptor (bounds, affines, vertex input key, no
buffers) and every fill pass draws the optimized variant. Features that
need the base variant request its build where they turn on
(`request_deferred_base_build()`, `request_deferred_base_builds_in_all_scenes()`
in `operations/async_raytrace_kickoff_operation.hpp`): a base-only build
(the soup build of the base, the optimized variant kept) for the readers of
the base buffers (DDGI, radiance cascades, GPU ray tracing, lightmap bakes,
MCP buffer reads), the prepared full build for edits and styles. Both run as
deferred finalize tasks and commit on the scene commit queue. The design,
the consumer table and the measurements are in doc/plans/gltf_fast_load.md
"Item 10".

### Load memory budget

One `erhe::utility::Memory_budget`, owned by `Asset_manager` and shared by
every live load (`Asset_load_tick_context::load_memory_budget`), bounds the
CPU memory made ahead of its GPU upload. Its capacity is
`load.max_in_flight_bytes` (0: 128 MiB desktop, 64 MiB OpenXR), applied each
tick.

- A mesh build job starts only with a lease of the bytes its build enqueues
  on the `Mesh_memory` loader queue (every base and optimized vertex stream
  and the index buffers, from the soup's counts). When the build is done the
  lease goes to the queue (`Buffer_transfer_queue::hold_until_drained`), which
  drops it once the watermark has passed everything enqueued before it - so
  the bytes count until the budgeted drain has copied them into upload
  staging, and the loader queue never holds more than the budget.
- An image decode holds a lease of its decoded size from the start of the
  decode until its upload (`Gltf_image_residency::set_memory_budget`, see
  "Image residency").
- A single item larger than the whole budget is granted while nothing else
  holds any of it, so it still makes progress, alone.
- The build jobs are dispatched before the residency step in each tick:
  publish waits for the meshes, the textures may lag.
- The "resident" log line of each load reports the budget's high-water mark
  (overall, meshes, images), the lease counts and the refused requests since
  the load phase began.

On the prepared Bistro the high-water mark reaches the budget (134.2 of
134.2 MB desktop, 67.1 of 67.1 MB on Quest) and the build takes as long as
without the budget (doc/plans/gltf_fast_load.md item 9 step 2).

### Upload budget while loading

`Asset_manager::get_gpu_upload_bytes_per_frame()` hands the per-frame
upload allowance to `Frame_load_budget`. Its phase switches where the task
list changes: queuing the first load task enters "load in progress" and
reaping the last one leaves it (`Asset_manager::set_upload_phase`, which
logs the new allowance on `editor.asset`). While a load is in progress the
allowance is `gpu_upload_bytes_per_frame_while_loading`, otherwise
`gpu_upload_bytes_per_frame`; both are read from the settings each frame, so
an edit applies at once. The large allowance gets a waited-for scene
resident sooner; the small one keeps uploads after the load (deferred
builds and other loader-queue drains) from taking frame time from an
interactive scene. 0 selects the platform default, half of the platform's
upload staging cap (64 MiB desktop, 32 MiB OpenXR) so two frames of uploads
fit the staging ring; a device config written before the setting existed
reads 0 and gets that default. `max_upload_staging_bytes`, the decode
budget and `load_time_slice_ms` (between items) still bound the uploads.
The "async load ... resident" log line reports the allowance in effect.

On Quest 3 the 16 MiB allowance moves Bistro's 1.8 GB of ASTC blocks in
about 4 s instead of 6.5 s; the upload term of the main-thread prepare phase
grows from 1.2-3.5 ms to 4-12 ms per frame (60-frame averages) during
residency, the full tick from 14-16 ms to 14-20 ms, with no XR frame
discards (doc/plans/gltf_fast_load.md item 7).

`gpu_upload_bytes_per_frame` paces the uploads; `max_upload_staging_bytes`
bounds the memory they stage through. Texture uploads (`Image_transfer` in
`frame_recording` mode) and the loader-queue vertex / index uploads take
their host-visible staging from `Device::allocate_upload_staging`, one ring
of that size that never grows: an upload that finds it full waits for the
next frame, and a single upload larger than the cap goes alone through a
one-shot buffer (doc/erhe/ring_buffer_memory.md "Upload staging cap"). The
defaults: 64 MiB on desktop matches the `blocking_drain` private ring, holds
the largest Bistro texture (a 5.6 MB BC7 mip chain) many times over and is
about twice the high-water mark a Bistro load reaches at the 4 MiB per-frame
budget (33-45 MB, frames in flight plus single-image overshoot); 32 MiB
under OpenXR keeps the same headroom over the Quest high-water mark (20-29
MB) on a device where every megabyte of host memory counts.

## Transfer queues and uploads

`Mesh_memory` has two `Buffer_transfer_queue`s (design record 2.6): the
interactive one keeps full-drain semantics in `Mesh_memory::flush`, so a
caller may build a mesh and draw it in the same command buffer with no gate at
all; the loader one is drained a budgeted amount by
`Mesh_memory::flush_budgeted`, called only from `Asset_manager::tick`. Because
`Buffer_info` holds a sink reference and `Mesh_memory` itself is the
interactive sink, selecting the loader queue means a second sink object,
`Mesh_memory::Loader_buffer_sink`; `make_import_build_info` and
`make_primitive_buffer_info` take a `Mesh_memory_queue` selector. The rule is
that only traffic whose publish honours the watermark may use the loader
queue, and the publish gate and the free gate of design record 2.5 are what
make that safe.

`Image_transfer` has two modes (design record 2.6): `blocking_drain` stages
through a private 64 MiB ring and its own transfer command buffer, flushed
with submit-and-wait, and is required by callers with no frame loop, since no
frame completion will ever arrive to reclaim staging; `frame_recording` stages
from the device's capped upload staging and records copies into the frame's
command buffer, returning `budget_exhausted` instead of blocking (no budget
or no staging room), and allocates no private ring at all, so N concurrent
loads do not multiply it. Both take the staging capacity at construction:
the private ring's size, or the cap passed to
`Device::allocate_upload_staging`.

### Image residency

The decode and GPU half of image loading is split out of the parse into
`Gltf_image_residency`, reachable as `Gltf_data::image_residency`. The parse
decodes nothing: it records where each image's encoded stream is (a byte
range of the file, read just in time by the decode and by a later export;
doc/erhe/gltf.md "Image source streams"), the sampler `Sampler_create_info`s and the
material texture bindings. Residency decodes / transcodes the images on
executor workers (`schedule_decodes`, called every residency tick) ahead of
the upload, bounded by the load memory budget: a decode starts only while
its decoded pixels fit the budget (a task opens the image header first and
gives its turn back when the decoded size does not fit; an image larger than
the whole budget decodes while nothing else holds the budget), and uploading
an image releases its lease. So a load never holds every image's pixels at
once - the peak is the budget, shared with the mesh builds. Residency starts as
soon as the parse is done and runs during the `build` phase too; the
material slots are bound once every image is resident, after the build. Texture and sampler objects are created
before publish - creation is cheap and only the pixel copies may lag under the
byte budget - because content-library entries, `Gltf_source_reference` and
`Gltf_data::images` all need real objects by then. Synchronous callers keep
their behavior by calling `Gltf_image_residency::drain()`.

A raw ASTC 4x4 KTX2 image (a quest Scene item or Texture item;
`doc/erhe/gltf.md` "Texture items") is not transcoded: on a device
that samples ASTC its stored levels (inflated from Zstandard) are the
decoded bytes; elsewhere mip level 0 is decoded to RGBA8 on the worker. The
`async load '<file>' images:` line, logged next to the high-water line,
counts the images by path (Basis transcoded, raw ASTC uploaded as stored,
raw ASTC decoded to RGBA8, PNG / JPEG / DDS decoded, failed).

## Publish

Publish happens once, when structure and fill meshes are resident and past the
watermark - not per mesh. It keeps undo/redo atomic and stops the scene
mutating under the tools mid-import. It is one main-thread step and is not
sliced: a tree big enough to overrun the frame overruns it, which is the
accepted trade.

What publish does depends on the mode:

- erhe-authored scene: `finish_open_scene_gltf`, the tail of
  `open_scene_gltf`, shared by both paths.
- foreign glTF / import / prefab: nothing is published by the task. The
  finished parse is handed back as `Asset_load_result::prepared_parse` and the
  caller queues the cheap, still-undoable operation
  (`Scene_open_operation` / `make_import_gltf_operation`) or finishes the
  template (`Prefab_library::finish_load_template`). Operations stay
  synchronous and cheap; only the loading is async.

`make_renderable_mesh` is idempotent, so the main-thread
`finalize_imported_meshes` pass fast-paths over what the worker built and does
only the scene-side work (raytrace proxy, `update_rt_primitives`, node
collection). On a 119-primitive scene that pass costs about 4 ms, against
about 50 ms when it has to build everything itself.

## Deferred load finalize

Three `Load_config` options decide how much of a mesh is built while the load
is still in progress. All three default on; turning one off restores fully
eager, serial behavior, which is how a deferral is compared against the work
it replaces.

| Option | On |
|---|---|
| `deferred_raytrace` | the load gives each primitive an AABB proxy raytrace and a background task builds the real triangle raytrace |
| `deferred_edge_lines` | the load builds a fill-only buffer mesh straight from the triangle soup and a background task builds the `Geometry` (edges, smooth normals) and the full buffer mesh |
| `parallel_gltf_parse` | image decode, mesh parse and animation parse run as parallel tasks inside `erhe::gltf::parse_gltf` (`Gltf_parse_arguments::parallel`) |

Prepared mesh data (`doc/plans/gltf_fast_load.md`) comes from items alone: a
file parse reads none (`Gltf_document::file`, doc/erhe/gltf.md "Notes"), the
parse of a prepared run's Scene item reads it (`Gltf_document::item`), and the
editor's own loading takes it from the editor asset's mesh items
(doc/editor/prepared_assets.md "The editor's own loading").

A primitive loaded with prepared mesh data (`Primitive::is_prepared()`)
reaches its final load state in the build phase and has nothing deferred:
`run_imported_build_job` (worker, before the scene insert, so nothing
draws or traces it yet) calls `Primitive::make_prepared_meshes()`, which
builds the fill-only soup buffer mesh over the core, the optimized variant as
one linear pack of the core into the optimized vertex format (no
meshoptimizer, empty element mappings) and the real raytrace from the stored
BVH with an identity facet map (`doc/erhe/primitive.md` "Prepared mesh data
on load"). `finalize_imported_meshes` gives such a primitive no Geometry, no
soup-path optimizer and no proxy (it calls the idempotent
`make_prepared_meshes()` itself for the synchronous load paths), and
`Async_raytrace_kickoff_operation` queues no task for a mesh whose
primitives are all prepared with a real raytrace and, when meshes are
optimized, their optimized variant; a mixed mesh keeps its task, which skips
the full build of its prepared primitives. The kickoff logs
`Async_raytrace_kickoff: N deferred finalize tasks queued, M meshes skipped`.
A primitive whose stored BVH the backend does not use falls back to the
proxy and the deferred raytrace.

After the load a prepared primitive holds no `Geometry`
(`get_memory_usage` `render_shapes.with_geometry`). `get_geometry()` builds
one on demand from the core and the stored colocation (no `colocate()`, no
geogram lock); mesh colliders, geometry-graph sources and the lightmap baker
take that path. The full build (edge lines, corner points, centroids, solid
wireframe triangles, element mappings, the geometry-path optimized variant)
runs on demand through the same deferred finalize task, queued at the change
site that starts needing it (`request_prepared_full_builds()`):

- a selection change queues it for the newly selected meshes
  (`Selection_tool`): the mesh component tools, paint, weight paint, the
  geometry spreadsheet and the properties all work on the selection, and
  their element-mapping reads find the mesh as the off path leaves it in the
  first moments after a load until the task commits;
- a Visual Style checkbox (or MCP `set_viewport_style`) turning on edge
  lines, points, centroids or solid wireframe queues it for every mesh of
  every scene (`request_prepared_full_builds_in_all_scenes()`);
- a load while some viewport already draws one of those modes builds the
  prepared primitives in full in its kickoff (`viewports_need_full_builds()`).

Until its full build a prepared primitive has no per-facet id in its vertex
data, so the ID buffer cannot resolve its facets; nothing default-on reads
them (hover and click picking use the raytrace, whose triangle t is facet t),
and the mesh component tools that do are reached through the selection,
which requests the full build. `Mesh_primitive` count properties read the
soup counts the shape recorded while there is no `Geometry` (facets and
corners from the index count, vertices from the stored colocation, edges 0),
so a released soup is not read back for them.

`deferred_edge_lines` puts a GPU buffer-mesh build on a worker, which on GL
needs a worker share context; without one (headless, null window) the edge
lines are built eagerly on the main thread whatever the option says. Picking
works from the moment the scene appears, on approximate bounds: a proxy hit
reports the right node but an approximate position and normal and no facet
(`get_mesh_facet_from_triangle` returns `GEO::NO_INDEX`), which hover and
facet tools already tolerate. Mesh-sourced collision shapes need a built
`Geometry`, so `import_gltf_physics` runs after mesh finalization. Per-stage
timings log under `editor.parsers` and `erhe.gltf.log`.

`Async_raytrace_kickoff_operation` runs the deferred half, one task per mesh
node, and commits on the main thread through `Scene_commit_queue`; the shape
level of that swap and what a commit refreshes are in
doc/editor/operations.md and doc/erhe/mesh_memory_deferred_free.md.

The soup-path mesh optimizer (doc/erhe/meshoptimizer_integration.md) runs at
load time only for a primitive the deferred task does not rebuild in full. A
primitive that leaves `finalize_imported_meshes` with buffer-mesh triangles
and no edge lines while `deferred_edge_lines` is in effect - the predicate the
task itself uses to pick the full build - gets its optimized variant from
`prepare_geometry_buffer_mesh`, built from the `Geometry`, and attached by the
commit before the mesh is re-registered with the draw list; until then it
draws its source build. Every other primitive (eager mode, a `Geometry`
restored from the ERHE_geometry extension with edges, no worker contexts) is
optimized at load time, before its first draw list registration.

Both optimizations run the passes at every load: the mesh optimizer keeps
no disk cache. What a source open derives is stored in the file's editor
asset and read by the next open (doc/editor/prepared_assets.md "The
editor's own loading"); these two paths remain for primitives a build job
does not take from items (geometry-normative primitives, loads without
worker contexts) and for the re-optimize that `kickoff_deferred_finalize`
dispatches after an edit commit.

Two process-wide serialization points exist because the work is concurrent:
the soup-to-`Geometry` conversion takes `erhe::geometry::geogram_lock()`
around its `GEO::Geom::colocate()` call only (doc/erhe/geogram.md), and the multi-stream buffer-mesh allocation groups and the
`Buffer_mesh` free paths take
`erhe::primitive::buffer_mesh_allocation_mutex()`, because the per-stream
vertex pools of a format must see identical allocation and free histories or
the build fails with "vertex stream allocations out of lockstep".
`Primitive_shape::make_geometry()` is lazily mutating, so it is guarded too:
an on-demand caller blocks until the build is done, and the deferred task's
own `make_geometry` then no-ops.

## Releasing CPU mesh data

`Load_config::cpu_mesh_data` (`Cpu_mesh_data_retention`, added in v5:
`platform_default` keeps on desktop and releases in OpenXR; `keep`;
`release`; the committed desktop config says `keep`, the OpenXR config
`release`) decides whether a load keeps a primitive's CPU triangle soup.
Every editor glTF parse from a file, prefab templates included, records
triangle soup reload sources (`get_triangle_soup_reload()`, doc/erhe/gltf.md
"Triangle soup reload"), so a load over its mesh budget can release soups
whatever this setting says (doc/plans/memory_budget.md step 10). With
`release`, the build job releases the soup right after its build ("Mesh build jobs"), and
`finalize_imported_meshes` releases (or confirms released) the soup of each
prepared primitive that
is final - its buffers built, its stored-BVH raytrace committed and, when
meshes are optimized, its optimized variant built (the predicate of the
kickoff's skip) - with `Primitive::release_triangle_soup()`; it logs
`triangle soups released = N`. A primitive without a source (not loaded from
a file, an authored or edited shape, a foreign primitive whose soup the
deferred task still builds from) keeps its soup. Readers reload on demand
through `Primitive_shape::get_triangle_soup()`: a selection's full build and
`get_geometry()` read their primitives back, a scene save reads every
released soup once and holds it until the export ends (the glTF exporter
keys its entries by soup), and the display-color rebuild keys its groups by
shape and reads the soup in its task. MCP `get_memory_usage` reports
`cpu_mesh.render_shapes.triangle_soup_released_count` and
`cpu_mesh.triangle_soup_reloads`.

## Display-color rebuild

`App_scenes::rebuild_display_colors` is a kickoff, not a build. It groups the
frame's queued meshes by what decides the built bytes - source geometry or
triangle soup, color, normal style, skinned vertex format - and dispatches one
task per group through `async_for_nodes_with_mesh`, with the contract of
`deferred_finalize_mesh_items`. The worker builds the one recolored
`Primitive` of the group (renderable mesh under a narrow
`Scoped_worker_context`, then the raytrace) and enqueues a commit that swaps
it into every mesh of the group between `begin_mesh_rt_update` and
`end_mesh_rt_update` on the main thread; a mesh that left the scene by then
keeps what it has. Chaining through `async_for_nodes_with_mesh` gives the
later color of a mesh recolored while a build is in flight. A backend without
worker contexts rebuilds on the main thread.

## Cancellation

Cooperative: `Asset_load_handle::request_cancel()` sets a flag the task
notices at its next phase boundary. In-flight workers are not interrupted;
their results are discarded. A task is reaped only once settled and
`is_worker_idle()`.

Three cancellation points:

- User - the Cancel button on the load's progress bar in the Operations
  window. An in-flight load has no operation to undo yet, so cancelling is the
  only thing the user can do to it.
- Scene close - `Asset_manager::on_close_scene` cancels every load importing
  into the closing scene. It does not wait: GPU objects a cancelled load
  recorded are released through frame-completion handlers, which cannot fire
  in the same tick as the close, so waiting here would reintroduce the
  blocking drain the design removes. The task also independently notices its
  target `weak_ptr` expiring.
- Application exit - `~Asset_manager` cancels and blocks until workers are
  idle. This one has to block: the worker lambdas hold `Build_info`s whose
  `Buffer_info` carries references to `Mesh_memory`'s sinks. Member order
  cooperates - `m_asset_manager` is declared after `m_mesh_memory` in
  `Editor`, so it is destroyed first, while `Mesh_memory` is still alive.
  There is a 30 s deadline after which the tasks are leaked rather than
  destroyed under a live worker.

## Observability

`Asset_manager::get_load_task_count()` feeds an `asset_loads` term in
`App_context::get_async_in_flight_count()` and in the MCP `get_async_status`
tool. The scene is settled only when `pending`, `running`, `queued_operations`,
`pending_scene_commits` and `asset_loads` are all zero;
`scripts/creations/common.py` and `scripts/test_editor_mcp.py` poll on that.
The Operations window shows a progress bar per live load with its state and a
Cancel button.

### Failed loads

A failed load's task is reaped in the same tick it fails, and its handle
leaves `get_load_handles()` with it, so a reader of the live handles never
sees a fast failure. The reap is where the outcome is handed on:
`Asset_manager::tick()` records each failed load (path and error) in
`get_failed_loads()` (the most recent eight, oldest first, kept until
`clear_failed_loads()`), and after the reap sends `Asset_load_failed_message`
synchronously on `App_message_bus::asset_load_failed`, before the frame's
prepare phase. With `load.async_gltf_load` off, the blocking paths (scene open,
import, prefab template) record and announce their failures with the same call,
`Asset_manager::report_failed_load()`. Readers:

- The Operations window lists the failed loads under its progress bars, with
  a "Clear failed loads" button.
- MCP `get_async_status` reports them as `failed_loads`; `reset_editor_state`
  clears them.
- The OpenXR loading screen (`doc/editor/editor.md` "Initialization Order")
  subscribes while it is up and shows the error of the failed load of its
  file.

## API surface

```cpp
// editor/assets/asset_load_task.hpp
enum class Asset_load_state { queued, running, resident, done, failed, cancelled };

class Asset_load_request {
    std::filesystem::path     path;
    std::weak_ptr<Scene_root> import_target;           // set: import; empty: open
    bool                      materials_as_references;
    bool                      prefab_template;
    std::string               root_node_name;
};

class Asset_load_result {
    std::shared_ptr<Scene_root>          scene_root;      // erhe-scene open only
    bool                                 foreign_gltf;    // caller should import
    std::shared_ptr<Prepared_gltf_parse> prepared_parse;  // hand to the operation
};

class Asset_load_handle {              // state / progress / error, thread-safe
    auto get_state() const -> Asset_load_state;
    auto get_progress() const -> float;
    void request_cancel();
};

// editor/assets/asset_manager.hpp
auto Asset_manager::queue_load(Asset_load_request, std::function<void(const Asset_load_result&)>)
    -> std::shared_ptr<Asset_load_handle>;   // null when async_gltf_load is off
void Asset_manager::tick(Asset_load_tick_context&);
void Asset_manager::cancel_loads_for_scene(const Scene_root*);
auto Asset_manager::get_load_handles() const -> std::vector<std::shared_ptr<Asset_load_handle>>;
```

The handle is returned before the load has advanced at all. Note the ordering
consequence: the message bus is pumped later in the tick than the asset tick
slot, so a load queued by a message first advances on the following frame.

`Prefab_library::get_or_load_async(path, on_ready)` is the prefab form.
`on_ready` may run inline - when the prefab is already cached, when the path
is bad, or when async loading is off - so callers must not assume it is
deferred. MCP `instantiate_prefab` uses exactly that distinction to decide
whether it can report a `node_id`.

## Verifying changes to this code

The check that works is: export the scene and compare against the same load
with `async_gltf_load=false`. Two pre-existing sources of nondeterminism have
to be excluded, both unrelated to async loading:

- glTF 2.1 `uid`s are minted fresh on import for files that carry none, so a
  foreign glTF never compares byte-identical. Compare ignoring `uid`.
- The `ERHE_brushes` extra-mesh export order after an import varies run to run
  in the same configuration. Ignore mesh order, or re-run.

With both excluded, async and blocking are identical in every top-level glTF
key. erhe-authored scenes, which carry uids in the file, compare
byte-identical outright.

Also count the parses in the log: `grep -c "parse_gltf '<file>'"` must be 1.
A defect that leaves the prepared parse out of the completion payload makes a
foreign open parse the file twice, and nothing else surfaces it.

`scripts/test_editor_mcp.py --unit-only` and its smoke test cover the
surrounding editor.

## Future work

- [plans/asset_loading.md](../plans/asset_loading.md) - dependent child tasks, pending acquires, publish slicing and the remaining synchronous entry points.
