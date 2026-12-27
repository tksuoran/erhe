# Init-time GPU prewarm

Stability: stable

## Why

Quest's launch interstitial gives roughly 30 seconds for the first
`xrEndFrame` call to land. A first frame on a cold install otherwise triggers
a burst of glslang -> SPIR-V -> `vkCreateShaderModule` compiles for every
standard-shader variant the forward path asks for, plus
`vkCreateGraphicsPipelines` calls for each new render-pass / format
combination. Cumulatively that can exceed the OS budget, at which point the
process is `SIGKILL`'d with no abort, no validation message, and no log line
beyond the OS's `Process org.libsdl.app.quest has died` notice.

The prewarm moves that work into the init phase, where the trailing
`m_graphics_device->wait_idle()` at the end of init absorbs any GPU work it
enqueues. The cost shows up at init instead of at first frame.

## Pieces

### Shader-module cache (glslang -> SPIR-V -> `vkCreateShaderModule`)

`Forward_renderer::prewarm_standard_variants(const Prewarm_parameters&)` in
`forward_renderer.{hpp,cpp}`. It walks the same buckets
`Forward_renderer::render` would build for each `(pipeline, mesh_span)` pair
and, for every requested view count, resolves the bucket's `Shader_key`
through `Shader_variant_cache::request(...)` ("Need walk"), mirroring the runtime gate that
picks pipelines with a non-null `vertex_format`. Buckets are built for both
mesh variants, so the base and optimized vertex formats - which differ in
position encoding - are warmed side by side.

`Forward_renderer::prewarm_material_variants(...)` keys content-library
materials whose meshes are not yet attached against the fallback
`Vertex_format`s of `Mesh_memory` (content and optimized, in the node,
skinned and world vertex spaces, and the wind formats), so a later runtime
assignment hits the cache; it requests each distinct key once.
`prewarm_standard_variants`' `extra_materials` span goes through it.

`Scene_preview::prewarm_variants(...)` in `scene_preview.{hpp,cpp}` drives
`prewarm_standard_variants` against the preview's own scene root and content
library. Single-view only, since preview render targets are 2D offscreen
textures. `Material_preview` and `Brush_preview` inherit it.

### VkPipeline cache (`vkCreateGraphicsPipelines`)

`Shadow_renderer::prewarm_pipelines(render_passes, mesh_spans, cull_mode)` in
`shadow_renderer.{hpp,cpp}` forces the format-hashed `Render_pipeline` (and
its underlying `VkPipeline` on Vulkan) to be constructed before the first
draw, for every render pass the runtime will use - one per active
`Shadow_render_node`'s shadow atlas. It warms one variant per {skinning state,
position encoding} and only the active graphics preset's shadow filter mode
and cull mode; switching either at runtime compiles the other once, on demand.

`Device::warmup_render_pipeline(const Render_pipeline_create_info&)` in
`device.{hpp,cpp}` constructs and immediately destructs a `Render_pipeline`;
on Vulkan the resulting binary is retained in the driver-level
`VkPipelineCache` (`Device_impl::m_pipeline_cache`), so subsequent
`vkCreateGraphicsPipelines` calls with the same shader modules and state tuple
skip IR optimization. `Forward_renderer::Warmup_target` carries the color /
depth / stencil formats, sample count and usage flags of one render pass the
runtime will use; when `Prewarm_parameters::warmup_targets` is non-empty,
`prewarm_standard_variants` calls `warmup_render_pipeline` once per
`(Render_pipeline_create_info, bucket-variant-key, matching view_count)` tuple
it visits.

### Orchestrator and editor wiring

`prewarm_all(App_context&, init_message)` in
`src/editor/renderers/prewarm.{hpp,cpp}` walks every `Scene_root` returned by
`App_scenes::get_scene_roots()`, snapshots its `Light_layer` counts (via
`compute_light_layer_partition`, using the preset's per-light-type limits so
the prewarmed light-count variants match what the runtime partitions), gathers
the content and controller mesh layers, pulls standard-variant pipelines from
the `Composer`, and calls `Forward_renderer::prewarm_standard_variants`. It
then calls `Shadow_renderer::prewarm_pipelines` for every `Shadow_render_node`
of that scene - or once with an empty render-pass list when there is none, so
the depth-only shader modules exist before the first frame even though shadow
nodes are typically built lazily after init. The content library
materials and the previews are the library walk's ("Library walk").
`prewarm_scene(App_context&, scene_root)` runs a shorter walk over one
scene root ("Scene walk").

### Two passes

`prewarm_all()` runs its walk twice around a parallel build:

1. Collect: between `Shader_variant_cache::begin_collect()` and
   `end_collect()`, a resolution on the calling thread that would build (a
   miss, or an entry `specialized_only` has not built yet) records a
   `Shader_variant_request` and returns null instead of compiling: under
   `specialized_only` each distinct key once, on a generic path each
   distinct generic key once (`doc/erhe/shader_variants.md` "Resolution
   paths", "Collect modes"). A key whose generic
   shader an earlier walk built is not recorded: it resolves as outside a
   collect, which makes its entry and builds nothing. The walk's callers
   already skip a null result, so this pass builds nothing: no shader, no
   pipeline. The walk runs on the main thread and calls nothing that
   resolves for another purpose; keys asked from other threads meanwhile
   (the render thread, the workers) are built as usual.
2. Build: `erhe::task::for_each_index()` on the foreground executor calls
   `Shader_variant_cache::build_request()` once per request; the main
   thread takes indices beside the workers. A specialized request builds
   the key's specialized variant (every key under `specialized_only`), a
   generic request the generic shader alone. A build runs outside the cache's lock and the first entry
   stored is kept when two threads build one key. On OpenGL the driver
   compiles on the thread with the current context, so the loop runs on the
   calling thread there.
3. Resolve: the walk again. Every key is a hit, and the pipeline warmups
   (`warmup_targets`, `Shadow_renderer::prewarm_pipelines` with shadow
   nodes) run on the built stages: on a generic path on the generic
   shaders, whose pipelines the background builds then make for the
   specialized variants. On a generic path this pass makes each key's
   entry, tags it and, on `generic_then_specialized`, queues it. When
   the collect pass recorded nothing it has resolved every key already,
   and this pass is skipped.

The path is the one `Shader_variant_service` applied at its construction
(`doc/erhe/shader_variants.md` "Editor wiring"); the summary line names it.

### Need walk

The walk resolves with `Shader_variant_cache::request()`, never `get()`:
`get()` stamps an entry as drawn in the current frame, which would rank
every prewarmed key as visible. `request()` tags the entry with the need
the walk gives it (`doc/erhe/shader_variants.md` "Build queue"):

| Keys | Need |
|---|---|
| the buckets of a scene root's meshes in each composition pass (`Prewarm_parameters::need`), the shadow caster buckets of `Shadow_renderer::prewarm_pipelines`, and on a scene walk the draw-list occluder keys of the scene's meshes (`Shadow_occluder_keys::given_meshes`) | `scene` |
| the library walk's content library materials (`extra_materials`) against the fallback vertex formats and previews (`Scene_preview::prewarm_variants`); on the init walk the draw-list occluder keys of every caster vertex format (`Shadow_occluder_keys::every_format`) | `library` |

Under `specialized_only` a tag changes nothing. The tags stay current
until `Shader_variant_cache::reset_walk_needs()`, which
`Shader_variant_service` calls at a closed scene and at a graphics preset
edit; keys needed after that are queued by their draws.

The init status display is driven from the main thread only: the collect
pass reports each scene root's name, and the build reports
`Building <n> shader variants` before it starts.

The build runs these steps on several threads at once, and each holds there:
glslang keeps its pool allocator per thread and builds its built-in symbol
tables under its own lock (`glslang::InitializeProcess()` runs once per
`Device`); `Spirv_cache` reads and writes files of its own per call through
uniquely named temporary files; `vkCreateShaderModule` and
`vkSetDebugUtilsObjectNameEXT` take no externally synchronized parameter;
`Shader_monitor`, `Shader_source_cache`, `Shader_variant_report` and
`Build_statistics_accumulator` guard their state with mutexes; the erhe
loggers use the thread-safe spdlog sinks; a `Shader_error_capture` is per
thread.

### Scene walk

A scene whose content becomes ready after init gets a walk before its
first draw. The code that makes the content ready sends
`Scene_content_ready_message` (sync) with the scene root:
`Scene_open_operation` at its first execution (a foreign glTF opened as a
scene, MCP `open_scene`, the `scene.load_scene` of a foreign glTF),
`Operations::on_scene_opened()` (an erhe scene or a USD stage loaded),
`Import_gltf_operation` (a glTF imported into a scene, at each execution)
and `Scene_content_ready_operation`, the last step of the USD import
compound (a USD file imported into a scene, at each execution).
Each sends it after the scene's global tools are homed, so their meshes
are walked too. The editor subscribes right after the init walk, which
covers every scene made before it, and calls `prewarm_scene()` from the
handler.

The scene walk is the collect pass and the parallel build of "Two passes"
over the scene's draws alone:

- It takes what the scene's first draw takes: the enabled composition
  passes, each bucketing the meshes its filter passes
  (`Prewarm_parameters::filter`; the init walk takes every pass and every
  mesh). It leaves out the content library materials against the
  fallback formats (`extra_materials`) and the previews: those are the
  keys of a later assignment, not of the first draw, and an opened
  scene's library holds every material of the file (Bistro: a walk with
  them collected 205 keys, without them 55). The pass filters cut
  Bistro's collect pass from about 65 ms to about 25 ms.
- Its shadow casters' draw-list keys are the occluder keys of the scene's
  meshes (`Shadow_occluder_keys::given_meshes`), in the three shadow
  techniques; the init walk takes those of every caster vertex format
  (`every_format`), formats no mesh has yet included. Bistro: 22 keys
  against 55 with every format, 11 of them drawn.
- It collects with `Shader_variant_collect_mode::specialized_keys`: on
  `generic_then_specialized` every key is built specialized, a key under
  a generic shader that an earlier walk built excepted
  (`doc/erhe/shader_variants.md` "Collect modes"). A scene's batch
  is short (Bistro: 22 keys in about 45 ms on 24 threads), while each
  generic stand-in costs its own pipelines at the first draw (Bistro: 5
  generic shaders added about 1.4 s of pipeline builds and 0.45 s to the
  cold start).
- It has no resolve pass and warms no pipeline: the shadow casters are
  resolved with no render pass. The first draw makes the entries it draws,
  and its frame creates their pipelines in one batch before it draws
  (`doc/erhe/draw_list_renderer.md` "One pipeline batch per frame"). A
  resolve pass and the shadow warmups cost Bistro about 200 ms on the main thread and 18 pipelines its draws
  never use.

The walk runs inside the operation or load step, on the main thread in the
prepare phase, and blocks until its keys are built: like the load that
precedes it, that frame is a load frame outside the frame budget (Bistro
cold: the walk takes about 70 - 100 ms of the load tick, against a
first-draw render phase of about 0.3 s that is mostly the frame's one
pipeline batch: 14 pipelines of the shadow and color draws, the occlusion
test, sky and grid, about 0.23 s together; warm: about 30 ms of a 170 ms
tick). A background batch that the first draw waited on would
save nothing: the first draw needs every key of the batch. A scene whose
keys are all built (a second open of one file, a redo, an empty new scene)
collects nothing, and the walk costs its collect pass alone. Each walk
logs one `prewarm scene '<name>'` line with its key count and times.

### Startup programs

`Programs::load_programs()` (`renderers/programs.cpp`) builds its programs
the same way: on the main thread it sets each program's create info, then
`erhe::task::for_each_index()` on the foreground executor makes each
prototype (which loads the stages from `spirv_cache/` when they are there),
compiles and links it, and the main thread then loads every prototype into
its `Reloadable_shader_stages` and registers it with the `Shader_monitor`.
On OpenGL the loop runs on the calling thread.

Fullscreen composition passes (empty mesh layers) are skipped: they take the
`Forward_renderer::draw_primitives` path with their own fixed shader stages
and never consult the variant cache.

OpenXR builds prewarm both single-view and multiview view counts (sourced from
`Xr_session::get_view_count()`); single-view builds prewarm only
`view_count = 0`, which matches the runtime's `views.size() == 1` path.

It is called from `editor.cpp` between `run_startup_script()` and the
close + submit + `wait_idle` block. `init_message`, when non-empty, is invoked
once per `Scene_root` with the scene name, so `Init_status_display` can show
per-scene progress on the loading screen, and once with the number of keys
before the build. One summary line is logged: scene roots walked, forward
pipelines warmed, shadow prewarm calls and nodes, the keys collected with the
collect, build and resolve milliseconds, the resolve walk's scene
milliseconds, and the total.

### Library walk

The content library materials against the fallback vertex formats
(`extra_materials`) and the previews (`Scene_preview::prewarm_variants`)
are keys of a later assignment or preview, not of the first frame's draws.
The init walk and the scene walks leave them out on every path.
`Library_prewarm::start()` (`renderers/prewarm.{hpp,cpp}`), which
`editor.cpp` calls right after `prewarm_all()`, runs their collect pass over
every scene root's content library and the previews on the main thread
(specialized keys on `specialized_only`, generic keys on a generic path, as
the init walk would) and keeps one `build_request()` per key pending; on
OpenGL they build on the calling thread there.

Each `Scene_root` has its own content library. A scene opened after init is
handed to `add_scene()` by the `scene_content_ready` handler after
`prewarm_scene()`; its library is collected after its first draw. The
first content pipelines after `add_scene()` make `after_frame_pipelines()`
queue a `Library_prewarm_collect_message`; on the main thread
`collect_added_scenes()` collects the added scenes' libraries and starts
their builds at once. The caches the builds fill are `spirv_cache/` and
`pipeline_cache/`; nothing is stored with a scene.

A library's collect (`walk_library_materials()`) makes one
`Forward_renderer::prewarm_material_variants()` call per scene root: the
material keys depend on the environment (view count, shadow tint) and the
material, and the color passes differ only in their force masks. So each
material and fallback format is derived once per environment, the distinct
derived keys take each distinct force mask pair of the passes, and only the
distinct results are requested. Bistro (206 materials, 93 keys) collects in
about 3 ms on the main thread.

The init walk's pending keys start in one `Parallel_batch` (`doc/erhe/task.md`
"Background batch") on the background executor after the first frame
batch in which a scene's draw lists added or found color pipelines: every
`Draw_list_scene` made through `make_draw_list_scene_dependencies()` calls
`Draw_list_scene_create_info::content_pipelines_callback`
(`on_scene_content_pipelines()`) from `add_color_pipelines()`, which a
frame batch's walk runs on a change of the lists and a draw runs on a
missing pipeline - a viewport and the headset alike, and not for an empty
scene. The rendergraph's pre-execute callback calls `after_frame_pipelines()`
after `create_frame_pipelines()`, which starts what is pending. Started
beside that batch, the builds slowed it about fourfold (the default scene's
5 first-draw pipelines: 452 ms against 121 ms).

Nothing waits for it: a library material drawn before its key is built
builds it at that draw, as any key outside the walks. `get_async_status`
counts the started builds (the `library_prewarm` owner of
`Executor_status`); pending keys that wait for scene content are not
background work, so an editor with no drawn scene is idle. Each collect logs
one `prewarm library` line with its key and scene counts and its time; each
batch logs when its last build returns. At shutdown the editor stops
it before the shader variant builds and the executors' `wait_for_all()`.

### Renderer programs

The renderers whose compute pipelines the first frame uses build their
programs in one `erhe::task::Parallel_batch` (`doc/erhe/task.md` "Parallel
batch"), which `editor.cpp` declares before `Gpu_cull_classifier` and runs
in the init step `Renderer programs (build)` after `Lightmap_baker`, with
`run()` on the foreground executor (`run_on_calling_thread()` on OpenGL).
Its entries: `Gpu_cull_classifier`, `Overdraw_counter` and
`Light_cluster_gpu_binner` (`doc/erhe/scene_renderer.md` "Startup builds"),
`Sky_renderer` - 7 of the 33 compute pipelines of a start, about 0.14 s
cold, most of it the `cull_classify` pipeline - and the graphics programs of
`Post_processing`. The other renderers build in the background ("Background
renderer programs"). `Debug_renderer` and the content line ribbons need their
programs before their init step ends and build them in one parallel pass
there (`build_programs` in `editor.cpp`); the ImGui and text renderers build
their one program each in their constructors. A program costs about 60 ms on
Metal 4 without the system's shader cache, so one built on the main thread
alone delays a cold start by that much. Each constructor creates its
blocks, bind group layouts, buffers and samplers on the main thread and
adds one entry per program: the build compiles the stages and creates the
compute pipeline on them; the finish, on the main thread after every build,
registers the stages with the `Shader_monitor`, creates the graphics
pipelines on built stages (`Lightmap_baker`'s G-buffer, origin and seam
pipelines) and applies the order in which a failed build disables what
follows it (`Gpu_cull_classifier::finish_startup_builds()`,
`Lightmap_baker::release_builds_from()`). Nothing reads these renderers'
programs or pipelines between their constructors and the run.

### Background renderer programs

`Ray_trace_renderer`, `Ddgi_renderer`, `Radiance_cascades_renderer` and
`Lightmap_baker` - 25 compute pipelines and the lightmap G-buffer, origin
and seam programs, about 0.45 s of wall time on 24 threads cold - each
own a `Parallel_batch` (`get_program_builds()`) that their constructor
fills as above. `editor.cpp` starts each with `start()` on the background
executor right after the constructors (`doc/erhe/task.md` "Background
batch"); on OpenGL it joins each there instead, since the driver compiles
on the thread with the current context. The first frame of the default
scene and of a loaded scene uses none of them, and init does not wait for
them.

A use waits for its renderer's programs with `join()`, which also runs the
finishes (the shader monitor registration, the lightmap graphics
pipelines and the order in which a failed build disables what follows it)
on the joining thread. The use sites are where the renderer first reads a
program or the support it implies:

| Renderer | Joins in |
|---|---|
| `Ray_trace_renderer` | `is_supported()`: `render()` with the frame's ray trace switch on, `record_output_readback()` of a requested readback, the Ray Trace window |
| `Ddgi_renderer` | `is_supported()`: `tick()` when DDGI is the selected source or a reference query is pending, `is_active()` when selected, the DDGI window, `set_indirect_diffuse`; `begin_irradiance_query()`, `begin_reference_query()` |
| `Radiance_cascades_renderer` | `is_supported()`: `tick()` and `is_active()` when selected, the Radiance Cascades window, `set_indirect_diffuse` |
| `Lightmap_baker` | `is_supported()`, `is_bake_supported()` (the Lightmap windows, the partitioner's relayout, MCP), `bake_gbuffer()`, `bake_direct()`, `start_offline_bake()`, `prepare_tick()` while baking |

A setting that selects DDGI or radiance cascades at start, or a bake
enabled at start, makes the first frame's tick the use: it waits for the
renderer's builds, taking those no worker has begun, and the first frame
renders with the field. Each started batch logs when its last build
returns and when it is joined (`erhe.task.log_task`, at `info` in
`config/editor/logging.json`). At shutdown the editor stops the four
batches before the executors' `wait_for_all()`, so programs no use asked
for are not built then.

Compute pipeline creation from several threads at once holds: on Vulkan,
`vkCreateComputePipelines` takes no externally synchronized parameter and
the device's `VkPipelineCache` is created without
`VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT`, so it is internally
synchronized; `Pipeline_cache_writer::on_pipeline_created()` takes its
mutex; `vkSetDebugUtilsObjectNameEXT` names the new pipeline, which no other
thread holds yet. On Metal 4 `Pipeline_compiler::new_compute_pipeline()`
goes through `MTL4::Compiler` and `MTL4::Archive`, thread-safe protocols,
with its statistics under a mutex and an autorelease pool per call
(`Scoped_transient_object_pool`). The build and shader-module facts of
"Two passes" hold for the programs as well.

## The application-level encoder cache is not prewarmable

`Render_command_encoder_impl`'s `m_pipeline_map` is keyed on
`(pipeline_layout, vertex_module, fragment_module, full pipeline state,
sample_count, color_attachment_count, active_render_pass pointer,
vertex_input)`. It cannot be populated at init time, because the headset
render pass is constructed inside the multiview callback in
`Headset_view::render_headset()` and only exists after the first
`xrWaitFrame`. `Device::warmup_render_pipeline` populates the driver-level
cache only, so this cache misses on the first bind - which is cheap once the
driver cache holds the binary.

## Target

After a clean uninstall and reinstall (which wipes the on-device SPIR-V cache
and the migrated config), first frame should land in under five seconds on
Quest 3 with validation layers enabled - well inside the 30 s OS interstitial
budget.

## Future work

- [Shader variant fast start](../plans/shader_variant_fast_start.md) - generic
  shaders before the first frame, specialized variants built in the background.
- [XR](../plans/xr.md) - pipeline-count reporting, foveated / quad-view view
  counts, disabled composition passes, and the startup cost of the prewarm
  itself.
- Desktop startup, as last profiled (2026-09-21, Windows Debug, 1.68 s to
  frame 12): `prewarm_all` takes about 330 ms (`process_includes` 75 ms,
  `struct_and_block_source` 50 ms generated alike for each
  `Program_interface`, `final_source` through a stringstream 40 ms); the
  280 ms before `run_editor()` carry no profile zone; the Release build and
  a cold SPIR-V cache are unprofiled; and
  `generate_facet_texture_coordinates` became slower with the flat
  connectivity tables (560 -> 830 ms CPU in total, longest call 30 -> 110
  ms), not yet investigated.
